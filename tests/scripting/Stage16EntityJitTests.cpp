#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/FastCallBridge.h"

namespace hl::scripting::tests::stage16_entity_jit {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage16_entity_jit_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

struct MockRawVars {
    float health = 100.0f;
    Vec3Value origin{};
    Vec3Value velocity{};
};

struct MockEvWrap {
    int refCount = 1;
    MockRawVars* rawPtr = nullptr;
    const std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 1;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 1;
    const std::uint8_t* isLoadingPtr = nullptr;

    void AddRef() noexcept {
        ++refCount;
    }
    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
    float GetHealth() const noexcept {
        return rawPtr ? rawPtr->health : 0.0f;
    }
    void SetHealth(float v) noexcept {
        if (rawPtr) {
            rawPtr->health = v;
        }
    }
    Vec3Value GetOrigin() const noexcept {
        return rawPtr ? rawPtr->origin : Vec3Value{};
    }
    void SetOrigin(const Vec3Value& v) noexcept {
        if (rawPtr) {
            rawPtr->origin = v;
        }
    }
    Vec3Value GetVelocity() const noexcept {
        return rawPtr ? rawPtr->velocity : Vec3Value{};
    }
    void SetVelocity(const Vec3Value& v) noexcept {
        if (rawPtr) {
            rawPtr->velocity = v;
        }
    }
};

class Stage16Host final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage16][err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "stage16";
    }
    float GetTime() const noexcept override {
        return 10.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 4;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 250;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 5000000ULL;
    }
    bool IsEdictSlotLive(int) const noexcept override {
        return false;
    }
    int GetEdictSerial(int) const noexcept override {
        return 0;
    }
    std::string GetEntityClassname(int) const override {
        return "mock";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
    }
    float GetEntityHealth(int) const noexcept override {
        return 0.0f;
    }
    bool SetEntityHealth(int, float) noexcept override {
        return false;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int) noexcept override {
        return false;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
};

struct Stage16Env {
    Stage16Host host;
    MockRawVars vars;
    std::uint64_t epoch = 1;
    int freeFlag = 0;
    int serial = 1;
    std::uint8_t isLoading = 0;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    MockEvWrap* entVars = nullptr;

    explicit Stage16Env(JitMode mode) {
        engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        Require(engine != nullptr, "asCreateScriptEngine failed");
        engine->SetMessageCallback(asFUNCTION(+[](const asSMessageInfo* msg, void*) {
                                       if (msg != nullptr) {
                                           std::cerr << "[as] " << (msg->section ? msg->section : "") << ":" << msg->row
                                                     << ":" << msg->col << ": " << (msg->message ? msg->message : "")
                                                     << "\n";
                                       }
                                   }),
                                   nullptr, asCALL_CDECL);
        RegisterStdString(engine);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath failed: " + err);
        Require(engine->RegisterObjectType("entvars_t", 0, asOBJ_REF) >= 0, "entvars_t");
        Require(engine->RegisterObjectBehaviour("entvars_t", asBEHAVE_ADDREF, "void f()", asMETHOD(MockEvWrap, AddRef),
                                                asCALL_THISCALL) >= 0,
                "entvars_t addref");
        Require(engine->RegisterObjectBehaviour("entvars_t", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(MockEvWrap, Release), asCALL_THISCALL) >= 0,
                "entvars_t release");
        Require(engine->RegisterObjectMethod("entvars_t", "float get_health() const property",
                                             asMETHOD(MockEvWrap, GetHealth), asCALL_THISCALL) >= 0,
                "get_health");
        Require(engine->RegisterObjectMethod("entvars_t", "void set_health(float) property",
                                             asMETHOD(MockEvWrap, SetHealth), asCALL_THISCALL) >= 0,
                "set_health");
        Require(engine->RegisterObjectMethod("entvars_t", "Vector get_origin() const property",
                                             asMETHOD(MockEvWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "get_origin");
        Require(engine->RegisterObjectMethod("entvars_t", "void set_origin(const Vector &in) property",
                                             asMETHOD(MockEvWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "set_origin");
        Require(engine->RegisterObjectMethod("entvars_t", "Vector get_velocity() const property",
                                             asMETHOD(MockEvWrap, GetVelocity), asCALL_THISCALL) >= 0,
                "get_velocity");
        Require(engine->RegisterObjectMethod("entvars_t", "void set_velocity(const Vector &in) property",
                                             asMETHOD(MockEvWrap, SetVelocity), asCALL_THISCALL) >= 0,
                "set_velocity");

        Require(pool.Attach(*engine, host, BudgetConfig{2000, 50000000ULL, 16, 16}, err), "pool.Attach failed: " + err);
        entVars = new MockEvWrap();
        entVars->rawPtr = &vars;
        entVars->liveEpochPtr = &epoch;
        entVars->cachedEpoch = epoch;
        entVars->liveFreePtr = &freeFlag;
        entVars->liveSerialPtr = &serial;
        entVars->cachedSerial = serial;
        entVars->isLoadingPtr = &isLoading;

        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        desc.directNativeNoThrow = true;
        auto& ev = desc.entVars;
        ev.typeName = "entvars_t";
        ev.rawPtrOffset = offsetof(MockEvWrap, rawPtr);
        ev.liveEpochPtrOffset = offsetof(MockEvWrap, liveEpochPtr);
        ev.cachedEpochOffset = offsetof(MockEvWrap, cachedEpoch);
        ev.liveFreePtrOffset = offsetof(MockEvWrap, liveFreePtr);
        ev.liveSerialPtrOffset = offsetof(MockEvWrap, liveSerialPtr);
        ev.cachedSerialOffset = offsetof(MockEvWrap, cachedSerial);
        ev.isLoadingPtrOffset = offsetof(MockEvWrap, isLoadingPtr);
        ev.refCountOffset = offsetof(MockEvWrap, refCount);
        ev.inlineRefcount = true;
        ev.fields = {
            {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(MockRawVars, health)},
            {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(MockRawVars, health)},
            {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(MockRawVars, origin)},
            {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(MockRawVars, origin)},
            {"get_velocity", jit::EntVarsFieldKind::VecGet, offsetof(MockRawVars, velocity)},
            {"set_velocity", jit::EntVarsFieldKind::VecSet, offsetof(MockRawVars, velocity)},
        };
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        if (mode == JitMode::SafeFast) {
            opts.tier2EntryThreshold = 4;
            opts.tier2BackedgeThreshold = 16;
        }
        Require(jit.Attach(*engine, opts, err, &desc), "jit.Attach failed: " + err);
        pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off, mode == JitMode::SafeFast);
    }

    ~Stage16Env() {
        if (entVars != nullptr) {
            entVars->Release();
            entVars = nullptr;
        }
        jit.DetachBeforeEngineShutdown();
        pool.EnterShutdownMode();
        pool.DrainAndRelease();
        if (engine != nullptr) {
            engine->ShutDownAndRelease();
            engine = nullptr;
        }
        jit.ResetAfterEngineShutdown();
        pool.ResetAfterEngineShutdown();
    }

    asIScriptModule* BuildModule(const char* name, const char* code) {
        asIScriptModule* mod = engine->GetModule(name, asGM_ALWAYS_CREATE);
        Require(mod != nullptr, std::string("GetModule failed for ") + name);
        Require(mod->AddScriptSection(name, code) >= 0, std::string("AddScriptSection failed for ") + name);
        Require(mod->Build() >= 0, std::string("Build failed for ") + name);
        return mod;
    }
};

void TestMultiMethodInliningAndOpcodes() {
    const char* kCode = R"(
        class BaseThing {
            int kind;
            BaseThing() { kind = 1; }
            int Bonus(int x) { return x * 4 + kind; }
        }
        class SubThing : BaseThing {
            SubThing() { kind = 3; }
        }
        int ComputeEntity(int iters, float dt, entvars_t@ pev) {
            SubThing@ st = SubThing();
            BaseThing@ bt = cast<BaseThing>(st);
            int acc = bt !is null ? bt.Bonus(5) : 0;
            double d = 1.5;
            int64 wide = 100000;
            Vector orig = pev.origin;
            Vector vel = pev.velocity;
            for (int i = 0; i < iters; ++i) {
                orig = orig + vel * dt;
                switch (i & 3) {
                    case 0: acc += 1; break;
                    case 1: acc += 2; break;
                    case 2: acc += 3; break;
                    default: acc += 5; break;
                }
                d = d + 0.25;
                wide += 7;
            }
            pev.origin = orig;
            return acc + int(d) + int(wide - 100000);
        }
        class HelperObj {
            int mul;
            HelperObj(int m) { mul = m; }
            int AddMul(int a, int b) { return (a + b) * mul; }
        }
        int RunInlined(int n) {
            HelperObj h(8);
            int total = 0;
            for (int i = 0; i < n; ++i) {
                total += h.AddMul(i, 3);
            }
            return total;
        }
    )";

    auto runMode = [&](JitMode mode, JitStats& outStats, int& outA, int& outB, float& outX) {
        Stage16Env env(mode);
        env.vars.origin = {1.0f, 2.0f, 3.0f};
        env.vars.velocity = {4.0f, -2.0f, 0.5f};
        asIScriptModule* mod = env.BuildModule("m1", kCode);
        asIScriptFunction* fnA = mod->GetFunctionByName("ComputeEntity");
        asIScriptFunction* fnB = mod->GetFunctionByName("RunInlined");
        Require(fnA != nullptr && fnB != nullptr, "Test1 functions missing");
        for (int r = 0; r < 10; ++r) {
            auto rA = env.pool.ExecuteFunction(
                *fnA, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgDWord(0, 64);
                    c.SetArgFloat(1, 0.5f);
                    c.SetArgObject(2, env.entVars);
                },
                [&](asIScriptContext& c) { outA = static_cast<int>(c.GetReturnDWord()); });
            Require(rA.status == ExecutionStatus::Ok, "ComputeEntity failed: " + rA.diagnostic);
            auto rB = env.pool.ExecuteFunction(
                *fnB, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 32); },
                [&](asIScriptContext& c) { outB = static_cast<int>(c.GetReturnDWord()); });
            Require(rB.status == ExecutionStatus::Ok, "RunInlined failed: " + rB.diagnostic);
        }
        outX = env.vars.origin.x;
        outStats = env.jit.GetStats();
    };

    JitStats s0, s1, s2;
    int a0 = 0, a1 = 0, a2 = 0, b0 = 0, b1 = 0, b2 = 0;
    float x0 = 0.0f, x1 = 0.0f, x2 = 0.0f;
    runMode(JitMode::Off, s0, a0, b0, x0);
    runMode(JitMode::SafeFast, s1, a1, b1, x1);
    runMode(JitMode::MaxPerf, s2, a2, b2, x2);

    Require(a1 == a0 && a2 == a0, "ComputeEntity mismatch vs VM");
    Require(b1 == b0 && b2 == b0, "RunInlined mismatch vs VM");
    Require(std::fabs(x1 - x0) < 1e-3f && std::fabs(x2 - x0) < 1e-3f, "Vector FMA origin.x mismatch vs VM");
    Require(s2.tier2Functions > 0, "Expected tier2Functions > 0 in MaxPerf");
    Require(s2.inlinedCallees > 0, "Expected inlinedCallees > 0 in MaxPerf");
    std::cout << "[stage16] test1 PASS a=" << a2 << " b=" << b2 << " tier2=" << s2.tier2Functions
              << " inlined=" << s2.inlinedCallees << "\n";
}

void TestDirectJitCallsAndExceptions() {
    const char* kCode = R"(
        int BigCallee(int x, int doThrow) {
            int s = x;
            s = s + 1; s = s + 2; s = s + 3; s = s + 4; s = s + 5;
            s = s + 6; s = s + 7; s = s + 8; s = s + 9; s = s + 10;
            s = s + 11; s = s + 12; s = s + 13; s = s + 14; s = s + 15;
            s = s + 16; s = s + 17; s = s + 18; s = s + 19; s = s + 20;
            s = s + 21; s = s + 22; s = s + 23; s = s + 24; s = s + 25;
            if (doThrow != 0) {
                int z = 0;
                return s / z;
            }
            return s;
        }
        int Caller(int n, int doThrow) {
            int sum = 0;
            for (int i = 0; i < n; ++i) {
                sum += BigCallee(i, doThrow);
            }
            return sum;
        }
        int Recurse(int n) {
            if (n <= 0) return 0;
            return n + Recurse(n - 1);
        }
        int SpinNested(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += BigCallee(i, 0);
            }
            return s;
        }
    )";

    Stage16Env env(JitMode::MaxPerf);
    asIScriptModule* mod = env.BuildModule("m2", kCode);
    asIScriptFunction* fnCaller = mod->GetFunctionByName("Caller");
    asIScriptFunction* fnRec = mod->GetFunctionByName("Recurse");
    Require(fnCaller != nullptr && fnRec != nullptr, "Test2 functions missing");

    int sum = 0;
    auto r1 = env.pool.ExecuteFunction(
        *fnCaller, 1, false,
        [](asIScriptContext& c) {
            c.SetArgDWord(0, 10);
            c.SetArgDWord(1, 0);
        },
        [&](asIScriptContext& c) { sum = static_cast<int>(c.GetReturnDWord()); });
    Require(r1.status == ExecutionStatus::Ok && sum == 10 * 325 + 45, "Caller direct JIT sum mismatch");

    int rec = 0;
    auto r2 = env.pool.ExecuteFunction(
        *fnRec, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); },
        [&](asIScriptContext& c) { rec = static_cast<int>(c.GetReturnDWord()); });
    Require(r2.status == ExecutionStatus::Ok && rec == 210, "Recursive direct JIT mismatch");

    auto rExc = env.pool.ExecuteFunction(*fnCaller, 1, false, [](asIScriptContext& c) {
        c.SetArgDWord(0, 3);
        c.SetArgDWord(1, 1);
    });
    Require(rExc.status == ExecutionStatus::Exception, "Expected exception from nested direct JIT callee");

    const JitStats st = env.jit.GetStats();
    Require(st.directJitCalls > 0, "Expected directJitCalls > 0");
    std::cout << "[stage16] test2 PASS sum=" << sum << " rec=" << rec << " direct_jit_calls=" << st.directJitCalls
              << "\n";

    Stage16Env senv(JitMode::SafeFast);
    asIScriptModule* smod = senv.BuildModule("m2s", kCode);
    asIScriptFunction* sfn = smod->GetFunctionByName("SpinNested");
    senv.pool.UpdateBudget(200, 1500);
    auto rTo = senv.pool.ExecuteFunction(*sfn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 500000); });
    Require(rTo.status == ExecutionStatus::Timeout, "Expected timeout abort in nested JIT call");
    std::cout << "[stage16] test2 timeout PASS\n";
}

void TestPicPolymorphismAndHotReload() {
    const char* kIfCode = R"(
        shared interface ICalc { int Eval(int x); }
        class A : ICalc { int Eval(int x) { return x + 1; } }
        class B : ICalc { int Eval(int x) { return x * 2; } }
        class C : ICalc { int Eval(int x) { return x - 3; } }
        int RunPic(ICalc@ c, int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += c.Eval(i);
            }
            return s;
        }
        ICalc@ MakeA() { return A(); }
        ICalc@ MakeB() { return B(); }
        ICalc@ MakeC() { return C(); }
    )";

    Stage16Env env(JitMode::MaxPerf);
    asIScriptModule* mod = env.BuildModule("pic_m", kIfCode);
    asIScriptFunction* runFn = mod->GetFunctionByName("RunPic");
    auto makeObj = [&](const char* name) -> asIScriptObject* {
        asIScriptObject* out = nullptr;
        asIScriptFunction* f = mod->GetFunctionByName(name);
        auto r = env.pool.ExecuteFunction(*f, 1, false, {}, [&](asIScriptContext& c) {
            out = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (out != nullptr) {
                out->AddRef();
            }
        });
        Require(r.status == ExecutionStatus::Ok && out != nullptr, std::string("Factory failed: ") + name);
        return out;
    };

    asIScriptObject* a = makeObj("MakeA");
    asIScriptObject* b = makeObj("MakeB");
    asIScriptObject* c = makeObj("MakeC");
    auto eval = [&](asIScriptObject* o, int n) -> int {
        int out = 0;
        auto r = env.pool.ExecuteFunction(
            *runFn, 1, false,
            [&](asIScriptContext& ctx) {
                ctx.SetArgObject(0, o);
                ctx.SetArgDWord(1, static_cast<asDWORD>(n));
            },
            [&](asIScriptContext& ctx) { out = static_cast<int>(ctx.GetReturnDWord()); });
        Require(r.status == ExecutionStatus::Ok, "RunPic failed: " + r.diagnostic);
        return out;
    };

    Require(eval(a, 10) == 55, "PIC mono A mismatch");
    Require(eval(b, 10) == 90, "PIC 2-way B mismatch");
    Require(eval(c, 10) == 15, "PIC 3rd-type C mismatch");
    Require(eval(a, 10) == 55, "PIC re-hit A mismatch");

    auto rNull = env.pool.ExecuteFunction(*runFn, 1, false, [](asIScriptContext& ctx) {
        ctx.SetArgObject(0, nullptr);
        ctx.SetArgDWord(1, 4);
    });
    Require(rNull.status == ExecutionStatus::Exception, "PIC null receiver must throw");

    const JitStats st = env.jit.GetStats();
    Require(st.picSites > 0, "Expected picSites > 0");

    a->Release();
    b->Release();
    c->Release();

    env.engine->DiscardModule("pic_m");
    mod = env.BuildModule("pic_m", kIfCode);
    runFn = mod->GetFunctionByName("RunPic");
    asIScriptObject* a2 = makeObj("MakeA");
    Require(eval(a2, 10) == 55, "PIC post-reload A mismatch");
    a2->Release();
    std::cout << "[stage16] test3 PIC PASS pic_sites=" << st.picSites << "\n";
}

void TestInlineCalleeCrossModuleInvalidation() {
    const char* kCalleeMod = R"(
        int SharedHelper(int x) { return x * 3 + 7; }
    )";
    const char* kCallerMod = R"(
        import int SharedHelper(int x) from "callee_m";
        int CallShared(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += SharedHelper(i);
            }
            return s;
        }
    )";
    Stage16Env env(JitMode::MaxPerf);
    env.BuildModule("callee_m", kCalleeMod);
    asIScriptModule* callerMod = env.BuildModule("caller_m", kCallerMod);
    callerMod->BindAllImportedFunctions();
    asIScriptFunction* fn = callerMod->GetFunctionByName("CallShared");
    int out = 0;
    auto r1 = env.pool.ExecuteFunction(
        *fn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); },
        [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
    Require(r1.status == ExecutionStatus::Ok && out == 65, "Cross-module shared call mismatch");

    env.engine->DiscardModule("callee_m");
    env.BuildModule("callee_m", "int SharedHelper(int x) { return x * 2 + 1; }");
    env.engine->DiscardModule("caller_m");
    callerMod = env.BuildModule("caller_m", kCallerMod);
    callerMod->BindAllImportedFunctions();
    fn = callerMod->GetFunctionByName("CallShared");
    auto r2 = env.pool.ExecuteFunction(
        *fn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); },
        [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
    Require(r2.status == ExecutionStatus::Ok && out == 25, "Post-reload cross-module call mismatch");
    std::cout << "[stage16] test4 cross-module reload PASS\n";
}

void TestGeneralizedFastCallBridge() {
    const char* kCode = R"(
        int MixArgs(int a, float b, bool flag, int &out outSum) {
            outSum = a + (flag ? int(b) : 0);
            return outSum * 2;
        }
        float ScaleF(float x, float s) { return x * s; }
        bool CheckPos(int x) { return x > 0; }
        int ThrowDiv(int a) { int z = 0; return a / z; }
        int CaughtExc(int a) {
            try {
                int z = 0;
                return a / z;
            } catch {
                return 77;
            }
        }
        int Spin(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) s += i;
            return s;
        }
    )";
    Stage16Env env(JitMode::SafeFast);
    asIScriptModule* mod = env.BuildModule("fcb_m", kCode);
    jit::ResetFastEntryCount();

    int refVal = 0;
    jit::FastJitArg args4[4] = {
        jit::FastJitArg::MakeI32(10),
        jit::FastJitArg::MakeF32(5.0f),
        jit::FastJitArg::MakeU32(1u),
        jit::FastJitArg::MakePtr(&refVal),
    };
    jit::FastJitReturn retI{jit::FastJitRetKind::I32, 0};
    auto* fnMix = mod->GetFunctionByName("MixArgs");
    auto prepMix = [&](asIScriptContext& c) {
        c.SetArgDWord(0, 10);
        c.SetArgFloat(1, 5.0f);
        c.SetArgByte(2, 1);
        c.SetArgAddress(3, &refVal);
    };
    auto capMix = [&](asIScriptContext& c) { retI.raw = c.GetReturnDWord(); };
    for (int i = 0; i < 8; ++i) {
        refVal = 0;
        retI.raw = 0;
        auto st = env.pool.ExecuteFastCall(*fnMix, nullptr, 1, args4, 4, &retI, prepMix, capMix);
        Require(st == ExecutionStatus::Ok && refVal == 15 && retI.AsI32() == 30, "FastCallBridge 4-arg failed");
    }

    auto* fnF = mod->GetFunctionByName("ScaleF");
    jit::FastJitArg argsF[2] = {jit::FastJitArg::MakeF32(3.5f), jit::FastJitArg::MakeF32(4.0f)};
    jit::FastJitReturn retF{jit::FastJitRetKind::F32, 0};
    auto prepF = [](asIScriptContext& c) {
        c.SetArgFloat(0, 3.5f);
        c.SetArgFloat(1, 4.0f);
    };
    auto capF = [&](asIScriptContext& c) {
        const float r = c.GetReturnFloat();
        retF = jit::FastJitReturn{jit::FastJitRetKind::F32, 0};
        std::uint32_t bits = 0;
        std::memcpy(&bits, &r, sizeof(bits));
        retF.raw = bits;
    };
    for (int i = 0; i < 6; ++i) {
        Require(env.pool.ExecuteFastCall(*fnF, nullptr, 1, argsF, 2, &retF, prepF, capF) == ExecutionStatus::Ok &&
                    std::fabs(retF.AsF32() - 14.0f) < 1e-4f,
                "FastCallBridge float return failed");
    }

    auto* fnB = mod->GetFunctionByName("CheckPos");
    jit::FastJitArg argsB[1] = {jit::FastJitArg::MakeI32(-2)};
    jit::FastJitReturn retB{jit::FastJitRetKind::Bool, 0};
    auto prepBNeg = [](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(-2)); };
    auto prepBPos = [](asIScriptContext& c) { c.SetArgDWord(0, 9); };
    auto capB = [&](asIScriptContext& c) { retB.raw = c.GetReturnByte(); };
    for (int i = 0; i < 5; ++i) {
        Require(env.pool.ExecuteFastCall(*fnB, nullptr, 1, argsB, 1, &retB, prepBNeg, capB) == ExecutionStatus::Ok &&
                    !retB.AsBool(),
                "FastCallBridge bool return false failed");
    }
    argsB[0] = jit::FastJitArg::MakeI32(9);
    Require(env.pool.ExecuteFastCall(*fnB, nullptr, 1, argsB, 1, &retB, prepBPos, capB) == ExecutionStatus::Ok &&
                retB.AsBool(),
            "FastCallBridge bool return true failed");

    auto* fnExc = mod->GetFunctionByName("ThrowDiv");
    jit::FastJitArg argsE[1] = {jit::FastJitArg::MakeI32(10)};
    jit::FastJitReturn retE{jit::FastJitRetKind::I32, 0};
    auto prepE = [](asIScriptContext& c) { c.SetArgDWord(0, 10); };
    auto capE = [&](asIScriptContext& c) { retE.raw = c.GetReturnDWord(); };
    Require(env.pool.ExecuteFastCall(*fnExc, nullptr, 1, argsE, 1, &retE, prepE, capE) == ExecutionStatus::Exception,
            "FastCallBridge uncaught exception failed");

    auto* fnTry = mod->GetFunctionByName("CaughtExc");
    Require(env.pool.ExecuteFastCall(*fnTry, nullptr, 1, argsE, 1, &retE, prepE, capE) == ExecutionStatus::Ok &&
                retE.AsI32() == 77,
            "FastCallBridge try/catch fallback failed");

    auto* fnSpin = mod->GetFunctionByName("Spin");
    jit::FastJitArg argsS[1] = {jit::FastJitArg::MakeI32(1000000)};
    jit::FastJitReturn retS{jit::FastJitRetKind::I32, 0};
    auto prepS = [](asIScriptContext& c) { c.SetArgDWord(0, 1000000); };
    auto capS = [&](asIScriptContext& c) { retS.raw = c.GetReturnDWord(); };
    env.pool.UpdateBudget(200, 1000);
    Require(env.pool.ExecuteFastCall(*fnSpin, nullptr, 1, argsS, 1, &retS, prepS, capS) == ExecutionStatus::Timeout,
            "FastCallBridge timeout abort failed");
    Require(jit::GetFastEntryCount() > 0, "Expected fast entry count > 0");
    std::cout << "[stage16] test5 FastCallBridge PASS fast_entries=" << jit::GetFastEntryCount() << "\n";
}

struct CppEntityBase {
    virtual ~CppEntityBase() = default;
    virtual int EvalHelper(int a, int b) = 0;
    virtual float Tick(MockRawVars& v, float dt) = 0;
};

struct CppEntity final : CppEntityBase {
    int EvalHelper(int a, int b) override {
        return a + b * 2;
    }
    float Tick(MockRawVars& v, float dt) override {
        v.origin.x += v.velocity.x * dt;
        v.origin.y += v.velocity.y * dt;
        v.origin.z += v.velocity.z * dt;
        v.health -= static_cast<float>(EvalHelper(1, 2)) * dt;
        return v.origin.x + v.health;
    }
};

void RunBench() {
    const char* kBenchCode = R"(
        class AsEnt {
            int EvalHelper(int a, int b) { return a + b * 2; }
            float Tick(entvars_t@ pev, float dt) {
                Vector orig = pev.origin;
                Vector vel = pev.velocity;
                orig = orig + vel * dt;
                pev.origin = orig;
                float hp = pev.health - float(EvalHelper(1, 2)) * dt;
                pev.health = hp;
                return orig.x + hp;
            }
        }
        float BenchLoop(AsEnt@ e, entvars_t@ pev, float dt, int n) {
            float acc = 0.0f;
            for (int i = 0; i < n; ++i) {
                acc += e.Tick(pev, dt);
            }
            return acc;
        }
        AsEnt@ MakeEnt() { return AsEnt(); }
    )";

    constexpr int kIters = 100000;
    CppEntity cppObj;
    CppEntityBase* cppPtr = &cppObj;
    MockRawVars cppVars;
    cppVars.origin = {1.0f, 2.0f, 3.0f};
    cppVars.velocity = {0.5f, 0.25f, 0.1f};
    cppVars.health = 100.0f;
    volatile float sink = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    float cppAcc = 0.0f;
    for (int i = 0; i < kIters; ++i) {
        cppAcc += cppPtr->Tick(cppVars, 0.01f);
    }
    const auto t1 = std::chrono::steady_clock::now();
    sink = cppAcc;
    (void)sink;
    const double cppNs = std::chrono::duration<double, std::nano>(t1 - t0).count() / kIters;

    auto benchMode = [&](JitMode mode) -> std::pair<double, JitStats> {
        Stage16Env env(mode);
        env.vars.origin = {1.0f, 2.0f, 3.0f};
        env.vars.velocity = {0.5f, 0.25f, 0.1f};
        env.vars.health = 100.0f;
        asIScriptModule* mod = env.BuildModule("bench_m", kBenchCode);
        asIScriptFunction* mk = mod->GetFunctionByName("MakeEnt");
        asIScriptFunction* loopFn = mod->GetFunctionByName("BenchLoop");
        asIScriptObject* ent = nullptr;
        env.pool.ExecuteFunction(*mk, 1, false, {}, [&](asIScriptContext& c) {
            ent = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (ent) {
                ent->AddRef();
            }
        });
        for (int w = 0; w < 2; ++w) {
            env.pool.ExecuteFunction(*loopFn, 1, false, [&](asIScriptContext& c) {
                c.SetArgObject(0, ent);
                c.SetArgObject(1, env.entVars);
                c.SetArgFloat(2, 0.01f);
                c.SetArgDWord(3, 100);
            });
        }
        const auto s0 = std::chrono::steady_clock::now();
        auto r = env.pool.ExecuteFunction(*loopFn, 1, false, [&](asIScriptContext& c) {
            c.SetArgObject(0, ent);
            c.SetArgObject(1, env.entVars);
            c.SetArgFloat(2, 0.01f);
            c.SetArgDWord(3, kIters);
        });
        const auto s1 = std::chrono::steady_clock::now();
        Require(r.status == ExecutionStatus::Ok, "BenchLoop failed: " + r.diagnostic);
        if (ent) {
            ent->Release();
        }
        return {std::chrono::duration<double, std::nano>(s1 - s0).count() / kIters, env.jit.GetStats()};
    };

    const auto vm = benchMode(JitMode::Off);
    const auto m1 = benchMode(JitMode::SafeFast);
    const auto m2 = benchMode(JitMode::MaxPerf);
    std::cout << "[stage16][bench] cpp_virtual=" << cppNs << "ns"
              << " vm=" << vm.first << "ns"
              << " mode1=" << m1.first << "ns (" << (vm.first / m1.first) << "x)"
              << " mode2=" << m2.first << "ns (" << (vm.first / m2.first) << "x)"
              << " tier2=" << m2.second.tier2Functions << " inlined=" << m2.second.inlinedCallees
              << " direct_jit=" << m2.second.directJitCalls << " pic_sites=" << m2.second.picSites << "\n";
}

void SetMockVec(Vec3Value* out) {
    if (out != nullptr) {
        out->x = 9.0f;
        out->y = -4.0f;
        out->z = 2.5f;
    }
}

void TestPicBoundUnbindAndRebind() {
    const char* kModA = R"(
        int Target(int x) { return x + 10; }
    )";
    const char* kModB = R"(
        int Target(int x) { return x * 3; }
    )";
    const char* kCaller = R"(
        import int Target(int x) from "bound_a";
        int CallImp(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += Target(i);
            }
            return s;
        }
    )";
    Stage16Env env(JitMode::MaxPerf);
    env.BuildModule("bound_a", kModA);
    asIScriptModule* modB = env.BuildModule("bound_b", kModB);
    asIScriptModule* callerMod = env.BuildModule("bound_caller", kCaller);
    Require(callerMod->BindAllImportedFunctions() >= 0, "BindAllImportedFunctions failed");
    asIScriptFunction* fn = callerMod->GetFunctionByName("CallImp");
    asIScriptFunction* fnB = modB->GetFunctionByName("Target");
    Require(fn != nullptr && fnB != nullptr, "Missing functions for CALLBND test");

    int out = 0;
    auto r1 = env.pool.ExecuteFunction(
        *fn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); },
        [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
    Require(r1.status == ExecutionStatus::Ok && out == 60, "CALLBND initial bound_a mismatch");

    Require(callerMod->UnbindImportedFunction(0) >= 0, "UnbindImportedFunction failed");
    auto rUnbound = env.pool.ExecuteFunction(*fn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); });
    Require(rUnbound.status == ExecutionStatus::Exception, "CALLBND unbound must throw exception");

    Require(callerMod->BindImportedFunction(0, fnB) >= 0, "BindImportedFunction to bound_b failed");
    auto r2 = env.pool.ExecuteFunction(
        *fn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); },
        [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
    Require(r2.status == ExecutionStatus::Ok && out == 30, "CALLBND rebound bound_b mismatch");
    std::cout << "[stage16] test6 CALLBND unbind/rebind PASS\n";
}

void TestFmaInvalidation() {
    const char* kCode = R"(
        float CheckFma(entvars_t@ pev, float aX, float bX, float oX) {
            Vector a(aX, 1.5f, -2.0f);
            Vector b(bX, 2.0f, 3.0f);
            Vector other(oX, 7.0f, -1.0f);
            Vector t1 = a * 2.0f;
            t1 = other;
            Vector r1 = b + t1;
            Vector t2 = a * 2.0f;
            t2 = pev.velocity;
            Vector r2 = b + t2;
            Vector t3 = a * 2.0f;
            SetMockVec(t3);
            Vector r3 = b + t3;
            return (r1.x + r1.y + r1.z) + (r2.x + r2.y + r2.z) + (r3.x + r3.y + r3.z);
        }
    )";
    auto eval = [&](JitMode mode) -> float {
        Stage16Env env(mode);
        env.vars.velocity = Vec3Value{5.0f, -3.0f, 1.25f};
        Require(env.engine->RegisterGlobalFunction("void SetMockVec(Vector &out)", asFUNCTION(SetMockVec),
                                                   asCALL_CDECL) >= 0,
                "Register SetMockVec");
        asIScriptModule* mod = env.BuildModule("fma_m", kCode);
        asIScriptFunction* fn = mod->GetFunctionByName("CheckFma");
        float out = 0.0f;
        auto r = env.pool.ExecuteFunction(
            *fn, mode == JitMode::MaxPerf ? 2 : 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, env.entVars);
                c.SetArgFloat(1, 11.0f);
                c.SetArgFloat(2, 4.0f);
                c.SetArgFloat(3, -6.0f);
            },
            [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
        Require(r.status == ExecutionStatus::Ok, "CheckFma failed: " + r.diagnostic);
        return out;
    };
    const float v0 = eval(JitMode::Off);
    const float v1 = eval(JitMode::SafeFast);
    const float v2 = eval(JitMode::MaxPerf);
    std::uint32_t b0 = 0, b1 = 0, b2 = 0;
    std::memcpy(&b0, &v0, sizeof(b0));
    std::memcpy(&b1, &v1, sizeof(b1));
    std::memcpy(&b2, &v2, sizeof(b2));
    Require(b0 == b1 && b0 == b2, "FMA invalidation parity mismatch");
    std::cout << "[stage16] test7 FMA invalidation PASS val=" << v0 << "\n";
}

} // namespace hl::scripting::tests::stage16_entity_jit

int main(int argc, char** argv) {
    bool doBench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--bench") {
            doBench = true;
        }
    }
    hl::scripting::tests::stage16_entity_jit::TestMultiMethodInliningAndOpcodes();
    hl::scripting::tests::stage16_entity_jit::TestDirectJitCallsAndExceptions();
    hl::scripting::tests::stage16_entity_jit::TestPicPolymorphismAndHotReload();
    hl::scripting::tests::stage16_entity_jit::TestInlineCalleeCrossModuleInvalidation();
    hl::scripting::tests::stage16_entity_jit::TestGeneralizedFastCallBridge();
    hl::scripting::tests::stage16_entity_jit::TestPicBoundUnbindAndRebind();
    hl::scripting::tests::stage16_entity_jit::TestFmaInvalidation();
    if (doBench) {
        hl::scripting::tests::stage16_entity_jit::RunBench();
    }
    std::cout << "[stage16_entity_jit_tests] PASS\n";
    return 0;
}
