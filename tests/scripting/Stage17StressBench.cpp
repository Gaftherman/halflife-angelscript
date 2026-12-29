#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/FastCallBridge.h"

#if defined(_MSC_VER)
#define HL_S17_NOINLINE __declspec(noinline)
#else
#define HL_S17_NOINLINE __attribute__((noinline))
#endif

namespace hl::scripting::tests::stage17_stress {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage17_stress_bench] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

bool ApproxEq(double a, double b, double tol) noexcept {
    return std::fabs(a - b) <= tol * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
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

struct RayAabbTarget {
    Vec3Value bmin{};
    Vec3Value bmax{};
};

struct TraceOut {
    float frac = 1.0f;
    int hitIdx = -1;
};

struct AliasedPair {
    int a = 0;
    float b = 0.0f;
};

alignas(16) std::array<RayAabbTarget, 16> g_targets{};

void InitTargets() noexcept {
    for (int i = 0; i < 16; ++i) {
        const float cx = 48.0f + static_cast<float>((i & 3) * 64);
        const float cy = -72.0f + static_cast<float>(((i >> 2) & 3) * 48);
        const float cz = 16.0f + static_cast<float>((i % 3) * 20);
        g_targets[static_cast<std::size_t>(i)].bmin = {cx - 12.0f, cy - 12.0f, cz - 18.0f};
        g_targets[static_cast<std::size_t>(i)].bmax = {cx + 12.0f, cy + 12.0f, cz + 18.0f};
    }
}

HL_S17_NOINLINE void RayTraceTargets(const Vec3Value& start, const Vec3Value& end, TraceOut& out) noexcept {
    const float dx = end.x - start.x;
    const float dy = end.y - start.y;
    const float dz = end.z - start.z;
    float bestT = 1.0f;
    int bestIdx = -1;
    for (int i = 0; i < 16; ++i) {
        const RayAabbTarget& box = g_targets[static_cast<std::size_t>(i)];
        float tmin = 0.0f;
        float tmax = bestT;
        auto slab = [&](float s, float d, float lo, float hi) noexcept {
            if (std::fabs(d) < 1e-6f) {
                return s >= lo && s <= hi;
            }
            const float inv = 1.0f / d;
            float t1 = (lo - s) * inv;
            float t2 = (hi - s) * inv;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            return tmin <= tmax;
        };
        if (slab(start.x, dx, box.bmin.x, box.bmax.x) && slab(start.y, dy, box.bmin.y, box.bmax.y) &&
            slab(start.z, dz, box.bmin.z, box.bmax.z)) {
            if (tmin < bestT) {
                bestT = tmin;
                bestIdx = i;
            }
        }
    }
    out.frac = bestT;
    out.hitIdx = bestIdx;
}

HL_S17_NOINLINE void MutateAliasedPair(const AliasedPair& inPair, int delta, AliasedPair& outPair) noexcept {
    outPair.a = static_cast<int>(static_cast<std::uint32_t>(inPair.a) * 3u + static_cast<std::uint32_t>(delta));
    outPair.b = inPair.b + static_cast<float>(delta) * 0.25f;
}

HL_S17_NOINLINE void BumpIntOut(int& outVal) noexcept {
    outVal = static_cast<int>(static_cast<std::uint32_t>(outVal) * 3u + 5u);
}

float g_clientAccum = 0.0f;
float g_clientDt = 0.016f;
int g_clientFrame = 0;

void ClientAccumAdd(float v) noexcept {
    g_clientAccum += v;
}

float ClientGetDt() noexcept {
    return g_clientDt;
}

int ClientGetFrame() noexcept {
    return g_clientFrame;
}

class Stage17Host final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage17][err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "stage17";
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
        return 2000;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 50000000ULL;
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

struct Stage17Env {
    Stage17Host host;
    MockRawVars vars;
    std::uint64_t epoch = 1;
    int freeFlag = 0;
    int serial = 1;
    std::uint8_t isLoading = 0;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    MockEvWrap* entVars = nullptr;

    explicit Stage17Env(JitMode mode, int tier2Entry = 4, int tier2Backedge = 16,
                        std::uint64_t budgetSteps = 50000000ULL) {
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

        Require(engine->RegisterObjectType("TraceOut", sizeof(TraceOut), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS) >=
                    0,
                "TraceOut");
        Require(engine->RegisterObjectProperty("TraceOut", "float frac", asOFFSET(TraceOut, frac)) >= 0,
                "TraceOut::frac");
        Require(engine->RegisterObjectProperty("TraceOut", "int hitIdx", asOFFSET(TraceOut, hitIdx)) >= 0,
                "TraceOut::hitIdx");
        Require(
            engine->RegisterGlobalFunction("void RayTraceTargets(const Vector &in, const Vector &in, TraceOut &out)",
                                           asFUNCTION(RayTraceTargets), asCALL_CDECL) >= 0,
            "RayTraceTargets");

        Require(engine->RegisterObjectType("AliasedPair", sizeof(AliasedPair),
                                           asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS) >= 0,
                "AliasedPair");
        Require(engine->RegisterObjectProperty("AliasedPair", "int a", asOFFSET(AliasedPair, a)) >= 0,
                "AliasedPair::a");
        Require(engine->RegisterObjectProperty("AliasedPair", "float b", asOFFSET(AliasedPair, b)) >= 0,
                "AliasedPair::b");
        Require(engine->RegisterGlobalFunction("void MutateAliasedPair(const AliasedPair &in, int, AliasedPair &out)",
                                               asFUNCTION(MutateAliasedPair), asCALL_CDECL) >= 0,
                "MutateAliasedPair");
        Require(engine->RegisterGlobalFunction("void BumpIntOut(int &out)", asFUNCTION(BumpIntOut), asCALL_CDECL) >= 0,
                "BumpIntOut");

        Require(
            engine->RegisterGlobalFunction("void ClientAccumAdd(float)", asFUNCTION(ClientAccumAdd), asCALL_CDECL) >= 0,
            "ClientAccumAdd");
        Require(engine->RegisterGlobalFunction("float ClientGetDt()", asFUNCTION(ClientGetDt), asCALL_CDECL) >= 0,
                "ClientGetDt");
        Require(engine->RegisterGlobalFunction("int ClientGetFrame()", asFUNCTION(ClientGetFrame), asCALL_CDECL) >= 0,
                "ClientGetFrame");

        Require(pool.Attach(*engine, host, BudgetConfig{2000, budgetSteps, 16, 16}, err), "pool.Attach failed: " + err);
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
        desc.pureNoEntityDestroyDecls = {
            "void RayTraceTargets(const Vector &in, const Vector &in, TraceOut &out)",
            "void MutateAliasedPair(const AliasedPair &in, int, AliasedPair &out)",
        };
        desc.nativeEffectDecls = {
            {"void ClientAccumAdd(float)", jit::NativeEffectFlags::kThinCallSafe},
            {"float ClientGetDt()", jit::NativeEffectFlags::kThinCallSafe | jit::NativeEffectFlags::kNoMemoryWrites},
            {"int ClientGetFrame()", jit::NativeEffectFlags::kThinCallSafe | jit::NativeEffectFlags::kNoMemoryWrites},
            {"void RayTraceTargets(const Vector &in, const Vector &in, TraceOut &out)",
             jit::NativeEffectFlags::kNoThrow | jit::NativeEffectFlags::kNoContextObserve |
                 jit::NativeEffectFlags::kNoReentry | jit::NativeEffectFlags::kNoLifetimeChanges |
                 jit::NativeEffectFlags::kNoEntityDestroy},
            {"void MutateAliasedPair(const AliasedPair &in, int, AliasedPair &out)",
             jit::NativeEffectFlags::kNoThrow | jit::NativeEffectFlags::kNoContextObserve |
                 jit::NativeEffectFlags::kNoReentry | jit::NativeEffectFlags::kNoLifetimeChanges |
                 jit::NativeEffectFlags::kNoEntityDestroy},
        };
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
            opts.tier2EntryThreshold = tier2Entry;
            opts.tier2BackedgeThreshold = tier2Backedge;
        }
        Require(jit.Attach(*engine, opts, err, &desc), "jit.Attach failed: " + err);
        pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off,
                              mode == JitMode::SafeFast || mode == JitMode::AdaptiveAuto);
        if (mode == JitMode::AdaptiveAuto) {
            pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
        }
    }

    ~Stage17Env() {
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
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok,
                std::string("ResetGlobalVars failed for ") + name);
        return mod;
    }
};

void TestCallIntfSpeculativeGuardSubclass() {
    const char* kCode = R"(
        class BaseActor {
            float Tick(entvars_t@ pev, float dt) {
                Vector o = pev.origin;
                float h = pev.health - dt * 2.0f;
                pev.health = h;
                return o.x + h;
            }
        }
        class SubActor : BaseActor {
            float Tick(entvars_t@ pev, float dt) override {
                Vector o = pev.origin;
                float h = pev.health - dt * 5.0f;
                pev.health = h;
                return o.y + h * 2.0f;
            }
        }
        float RunMixed(BaseActor@ a, BaseActor@ b, entvars_t@ pev, float dt, int n) {
            float acc = 0.0f;
            for (int i = 0; i < n; ++i) {
                acc += a.Tick(pev, dt);
                if ((i & 3) == 2) {
                    acc += b.Tick(pev, dt);
                }
            }
            return acc;
        }
        BaseActor@ MakeBase() { return BaseActor(); }
        BaseActor@ MakeSub() { return SubActor(); }
    )";

    auto run = [&](JitMode mode, float& outRes, float& outHp, JitStats& outStats) {
        Stage17Env env(mode);
        env.vars.origin = {3.0f, 7.0f, 11.0f};
        env.vars.health = 100.0f;
        asIScriptModule* mod = env.BuildModule("s17_guard", kCode);
        asIScriptFunction* mkBase = mod->GetFunctionByName("MakeBase");
        asIScriptFunction* mkSub = mod->GetFunctionByName("MakeSub");
        asIScriptFunction* runFn = mod->GetFunctionByName("RunMixed");
        asIScriptObject* objBase = nullptr;
        asIScriptObject* objSub = nullptr;
        env.pool.ExecuteFunction(*mkBase, 1, false, {}, [&](asIScriptContext& c) {
            objBase = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (objBase) {
                objBase->AddRef();
            }
        });
        env.pool.ExecuteFunction(*mkSub, 1, false, {}, [&](asIScriptContext& c) {
            objSub = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (objSub) {
                objSub->AddRef();
            }
        });
        for (int r = 0; r < 12; ++r) {
            env.vars.health = 100.0f;
            auto res = env.pool.ExecuteFunction(
                *runFn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, objBase);
                    c.SetArgObject(1, objSub);
                    c.SetArgObject(2, env.entVars);
                    c.SetArgFloat(3, 0.25f);
                    c.SetArgDWord(4, 32);
                },
                [&](asIScriptContext& c) { outRes = c.GetReturnFloat(); });
            Require(res.status == ExecutionStatus::Ok, "RunMixed failed: " + res.diagnostic);
        }
        outHp = env.vars.health;
        outStats = env.jit.GetStats();
        if (objBase) {
            objBase->Release();
        }
        if (objSub) {
            objSub->Release();
        }
    };

    float r0 = 0, r1 = 0, r2 = 0;
    float h0 = 0, h1 = 0, h2 = 0;
    JitStats s0, s1, s2;
    run(JitMode::Off, r0, h0, s0);
    run(JitMode::SafeFast, r1, h1, s1);
    run(JitMode::MaxPerf, r2, h2, s2);
    Require(ApproxEq(r0, r1, 1e-5) && ApproxEq(r0, r2, 1e-5), "Speculative guard result mismatch");
    Require(ApproxEq(h0, h1, 1e-5) && ApproxEq(h0, h2, 1e-5), "Speculative guard health mismatch");
    Require(s1.inlinedCallees > 0 && s2.inlinedCallees > 0, "Expected CALLINTF speculative inlining");
    std::cout << "[stage17] TestCallIntfSpeculativeGuardSubclass PASS (res=" << r2 << " inlined=" << s2.inlinedCallees
              << ")\n";
}

void TestCallIntfInlineCrossModuleReload() {
    const char* kCodeV1 = R"(
        class Worker {
            float Compute(float x) { return x * 2.0f + 1.0f; }
        }
        float Run(Worker@ w, float x) {
            float s = 0.0f;
            for (int i = 0; i < 16; ++i) {
                s += w.Compute(x);
            }
            return s;
        }
        Worker@ MakeWorker() { return Worker(); }
    )";
    const char* kCodeV2 = R"(
        class Worker {
            float Compute(float x) { return x * 3.0f + 10.0f; }
        }
        float Run(Worker@ w, float x) {
            float s = 0.0f;
            for (int i = 0; i < 16; ++i) {
                s += w.Compute(x);
            }
            return s;
        }
        Worker@ MakeWorker() { return Worker(); }
    )";

    for (JitMode mode : {JitMode::SafeFast, JitMode::MaxPerf}) {
        Stage17Env env(mode);
        auto runVersion = [&](const char* code, float expected) {
            asIScriptModule* mod = env.BuildModule("s17_reload", code);
            asIScriptFunction* mk = mod->GetFunctionByName("MakeWorker");
            asIScriptFunction* fn = mod->GetFunctionByName("Run");
            asIScriptObject* w = nullptr;
            env.pool.ExecuteFunction(*mk, 1, false, {}, [&](asIScriptContext& c) {
                w = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (w) {
                    w->AddRef();
                }
            });
            float got = 0.0f;
            for (int r = 0; r < 10; ++r) {
                auto res = env.pool.ExecuteFunction(
                    *fn, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgObject(0, w);
                        c.SetArgFloat(1, 4.0f);
                    },
                    [&](asIScriptContext& c) { got = c.GetReturnFloat(); });
                Require(res.status == ExecutionStatus::Ok, "Reload Run failed: " + res.diagnostic);
            }
            if (w) {
                w->Release();
            }
            Require(ApproxEq(got, expected, 1e-5), "Reload result mismatch");
            env.engine->DiscardModule("s17_reload");
        };
        runVersion(kCodeV1, 16.0f * (4.0f * 2.0f + 1.0f));
        runVersion(kCodeV2, 16.0f * (4.0f * 3.0f + 10.0f));
    }
    std::cout << "[stage17] TestCallIntfInlineCrossModuleReload PASS\n";
}

void TestSelectiveNativeSyncAliasing() {
    const char* kCode = R"(
        float TestAlias(entvars_t@ pev, int n) {
            entvars_t@ tmp = pev;
            AliasedPair p;
            p.a = 7;
            p.b = 1.5f;
            int localKeep = 13;
            int localAliased = 4;
            float localFloat = 2.5f;
            float acc = 0.0f;
            for (int i = 0; i < n; ++i) {
                AliasedPair nextP;
                MutateAliasedPair(p, i & 7, nextP);
                p = nextP;
                localAliased += 1;
                BumpIntOut(localAliased);
                localKeep += 3;
                localFloat += 0.5f;
                acc += float(p.a) * 0.01f + p.b + float(localKeep) * 0.1f + float(localAliased) * 0.001f + localFloat + tmp.health * 0.001f;
            }
            return acc;
        }
    )";

    auto run = [&](JitMode mode, float& outVal) {
        Stage17Env env(mode);
        env.vars.health = 80.0f;
        asIScriptModule* mod = env.BuildModule("s17_alias", kCode);
        asIScriptFunction* fn = mod->GetFunctionByName("TestAlias");
        const int initialRc = env.entVars->refCount;
        for (int r = 0; r < 10; ++r) {
            auto res = env.pool.ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, env.entVars);
                    c.SetArgDWord(1, 20);
                },
                [&](asIScriptContext& c) { outVal = c.GetReturnFloat(); });
            Require(res.status == ExecutionStatus::Ok, "TestAlias failed: " + res.diagnostic);
        }
        Require(env.entVars->refCount == initialRc, "entVars refCount leaked after JIT release");
    };

    float v0 = 0, v1 = 0, v2 = 0;
    run(JitMode::Off, v0);
    run(JitMode::SafeFast, v1);
    run(JitMode::MaxPerf, v2);
    Require(ApproxEq(v0, v1, 1e-4) && ApproxEq(v0, v2, 1e-4), "Selective sync aliasing mismatch");
    std::cout << "[stage17] TestSelectiveNativeSyncAliasing PASS (val=" << v2 << ")\n";
}

void TestPreparedFastCallLeafAndNonLeaf() {
    const char* kLeafV1 = R"(
        float LeafAdd(float a, int b) {
            return a + float(b * 2);
        }
    )";
    const char* kLeafV2 = R"(
        float LeafAdd(float a, int b) {
            return a + float(b * 5);
        }
    )";
    const char* kThrowAndLoop = R"(
        int g_sink = 0;
        void ThrowDiv(int d) {
            g_sink = 100 / d;
        }
        void SpinLoop(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += (i & 3);
            }
            g_sink = s;
        }
    )";

    Stage17Env env(JitMode::MaxPerf, 4, 16, 200);
    asIScriptModule* m1 = env.BuildModule("s17_pfc", kLeafV1);
    asIScriptFunction* leafFn = m1->GetFunctionByName("LeafAdd");
    jit::FastJitArgKind kinds[2] = {jit::FastJitArgKind::F32, jit::FastJitArgKind::I32};
    jit::PreparedFastCall prep;
    // Trigger compilation on MaxPerf by running once through pool.
    Require(env.pool.ExecuteFunction(*leafFn, 1, false,
                                     [](asIScriptContext& c) {
                                         c.SetArgFloat(0, 1.0f);
                                         c.SetArgDWord(1, 2);
                                     })
                    .status == ExecutionStatus::Ok,
            "LeafAdd warmup failed");
    Require(jit::PrepareFastJitCall(leafFn, kinds, 2, jit::FastJitRetKind::F32, prep), "PrepareFastJitCall failed");
    Require(prep.isLeafPure, "Expected LeafAdd to be leaf-pure");

    jit::FastJitArg args[2] = {jit::FastJitArg::MakeF32(3.5f), jit::FastJitArg::MakeI32(4)};
    jit::FastJitReturn ret{jit::FastJitRetKind::F32, 0};
    const ExecutionStatus stOk = env.pool.ExecutePreparedFastCall(prep, nullptr, 1, args, &ret);
    Require(stOk == ExecutionStatus::Ok && ApproxEq(ret.AsF32(), 11.5, 1e-5), "LeafAdd prepared result mismatch");

    // Verify stale PreparedFastCall is rejected when jitFunction changes (e.g. Tier 1->2 or detach).
    jit::PreparedFastCall stalePrep = prep;
    stalePrep.jitFn = nullptr;
    asIScriptContext* rawCtx = env.engine->CreateContext();
    const int staleRc = jit::ExecutePreparedFastJitCall(rawCtx, stalePrep, nullptr, args, &ret, false);
    rawCtx->Release();
    Require(staleRc == -1, "Expected stale PreparedFastCall to return -1 after jitFunction change");
    env.engine->DiscardModule("s17_pfc");
    Require(jit::IsPreparedCallEpochStale(prep), "Expected IsPreparedCallEpochStale after DiscardModule");
    jit::PreparedFastCall prepNoPtr = prep;
    prepNoPtr.codeEpochPtr = nullptr;
    Require(jit::IsPreparedCallEpochStale(prepNoPtr),
            "Expected IsPreparedCallEpochStale without epoch pointer after DiscardModule");
    const ExecutionStatus discardedSt = env.pool.ExecutePreparedFastCall(prep, nullptr, 1, args, &ret);
    Require(discardedSt == ExecutionStatus::EngineError,
            "Expected EngineError for PreparedFastCall after DiscardModule");
    asIScriptModule* m2 = env.BuildModule("s17_pfc", kLeafV2);
    asIScriptFunction* leafFn2 = m2->GetFunctionByName("LeafAdd");
    Require(env.pool.ExecuteFunction(*leafFn2, 1, false,
                                     [](asIScriptContext& c) {
                                         c.SetArgFloat(0, 1.0f);
                                         c.SetArgDWord(1, 2);
                                     })
                    .status == ExecutionStatus::Ok,
            "LeafAdd v2 warmup failed");
    jit::PreparedFastCall prep2;
    Require(jit::PrepareFastJitCall(leafFn2, kinds, 2, jit::FastJitRetKind::F32, prep2),
            "PrepareFastJitCall v2 failed");
    jit::FastJitReturn ret2{jit::FastJitRetKind::F32, 0};
    Require(env.pool.ExecutePreparedFastCall(prep2, nullptr, 1, args, &ret2) == ExecutionStatus::Ok &&
                ApproxEq(ret2.AsF32(), 23.5, 1e-5),
            "LeafAdd v2 prepared result mismatch");

    asIScriptModule* m3 = env.BuildModule("s17_exc", kThrowAndLoop);
    asIScriptFunction* throwFn = m3->GetFunctionByName("ThrowDiv");
    Require(env.pool.ExecuteFunction(*throwFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 1); }).status ==
                ExecutionStatus::Ok,
            "ThrowDiv warmup failed");
    jit::FastJitArgKind i1[1] = {jit::FastJitArgKind::I32};
    jit::PreparedFastCall throwPrep;
    Require(jit::PrepareFastJitCall(throwFn, i1, 1, jit::FastJitRetKind::Void, throwPrep), "Prepare ThrowDiv failed");
    Require(!throwPrep.isLeafPure, "ThrowDiv with DIVi must not be leaf-pure");
    jit::FastJitArg zeroArg[1] = {jit::FastJitArg::MakeI32(0)};
    Require(env.pool.ExecutePreparedFastCall(throwPrep, nullptr, 1, zeroArg, nullptr) == ExecutionStatus::Exception,
            "Expected exception from ThrowDiv(0)");

    Stage17Env safeEnv(JitMode::SafeFast, 4, 16, 200);
    asIScriptModule* m4 = safeEnv.BuildModule("s17_susp", kThrowAndLoop);
    asIScriptFunction* spinFn = m4->GetFunctionByName("SpinLoop");
    for (int w = 0; w < 10; ++w) {
        Require(
            safeEnv.pool.ExecuteFunction(*spinFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); }).status ==
                ExecutionStatus::Ok,
            "SpinLoop warmup failed");
    }
    jit::PreparedFastCall spinPrep;
    Require(jit::PrepareFastJitCall(spinFn, i1, 1, jit::FastJitRetKind::Void, spinPrep), "Prepare SpinLoop failed");
    jit::FastJitArg hugeArg[1] = {jit::FastJitArg::MakeI32(100000)};
    Require(!spinPrep.isLoopFree, "SpinLoop must not be marked loop-free");
    const ExecutionStatus timeoutSt = safeEnv.pool.ExecutePreparedFastCall(spinPrep, nullptr, 1, hugeArg, nullptr);
    Require(timeoutSt == ExecutionStatus::Timeout,
            "Expected ExecutionStatus::Timeout when allowSuspendPoll=true and budget exceeded");

    std::cout << "[stage17] TestPreparedFastCallLeafAndNonLeaf PASS\n";
}

struct CppEntBase {
    Vec3Value origin{};
    Vec3Value velocity{};
    float health = 100.0f;
    float mult = 1.0f;
    virtual ~CppEntBase() = default;
    virtual float Tick(float dt) noexcept = 0;
};

struct CppEntA final : CppEntBase {
    HL_S17_NOINLINE float Tick(float dt) noexcept override {
        origin.x += velocity.x * dt;
        origin.y += velocity.y * dt;
        origin.z += velocity.z * dt;
        health -= dt * mult;
        return origin.x + health;
    }
};

struct CppEntB final : CppEntBase {
    HL_S17_NOINLINE float Tick(float dt) noexcept override {
        origin.x += velocity.x * dt * 1.5f;
        origin.y -= velocity.y * dt;
        origin.z += velocity.z * dt * 0.5f;
        health -= dt * mult * 1.25f;
        return origin.y + health;
    }
};

struct CppEntC final : CppEntBase {
    HL_S17_NOINLINE float Tick(float dt) noexcept override {
        origin.x -= velocity.x * dt * 0.5f;
        origin.y += velocity.y * dt * 2.0f;
        origin.z -= velocity.z * dt;
        health -= dt * mult * 0.75f;
        return origin.z + health;
    }
};

struct CppEntD final : CppEntBase {
    HL_S17_NOINLINE float Tick(float dt) noexcept override {
        origin.x += velocity.z * dt;
        origin.y += velocity.x * dt;
        origin.z += velocity.y * dt;
        health -= dt * mult * 0.5f;
        return origin.x + origin.y + health;
    }
};

struct BenchStats {
    double median = 0.0;
    double iqr = 0.0;
    double minVal = 0.0;
    double maxVal = 0.0;
};

BenchStats SummarizeSamples(std::vector<double> vals) {
    BenchStats s;
    if (vals.empty()) {
        return s;
    }
    std::sort(vals.begin(), vals.end());
    const std::size_t n = vals.size();
    s.minVal = vals.front();
    s.maxVal = vals.back();
    auto pct = [&](double p) -> double {
        const double idx = p * static_cast<double>(n - 1);
        const auto lo = static_cast<std::size_t>(std::floor(idx));
        const auto hi = static_cast<std::size_t>(std::ceil(idx));
        const double t = idx - static_cast<double>(lo);
        return vals[lo] * (1.0 - t) + vals[hi] * t;
    };
    s.median = pct(0.5);
    s.iqr = pct(0.75) - pct(0.25);
    return s;
}

std::uint64_t HashMix(std::uint64_t h, std::uint32_t bits) noexcept {
    h ^= static_cast<std::uint64_t>(bits);
    h *= 1099511628211ULL;
    return h;
}

std::uint32_t FloatBits(float v) noexcept {
    std::uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    return b;
}

struct BenchOptions {
    int rounds = 11;
    std::uint32_t seed = 0x51801801u;
    bool aaCheck = false;
    std::string jsonPath;
};

std::string g_rawJsonLines;

void RecordJsonCase(const char* name, const char* label, const std::vector<double>& samples, const BenchStats& st) {
    if (!g_rawJsonLines.empty()) {
        g_rawJsonLines += ",\n";
    }
    g_rawJsonLines += "  {\"case\":\"";
    g_rawJsonLines += name;
    g_rawJsonLines += "\",\"mode\":\"";
    g_rawJsonLines += label;
    g_rawJsonLines += "\",\"median\":";
    g_rawJsonLines += std::to_string(st.median);
    g_rawJsonLines += ",\"iqr\":";
    g_rawJsonLines += std::to_string(st.iqr);
    g_rawJsonLines += ",\"min\":";
    g_rawJsonLines += std::to_string(st.minVal);
    g_rawJsonLines += ",\"max\":";
    g_rawJsonLines += std::to_string(st.maxVal);
    g_rawJsonLines += ",\"samples\":[";
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (i > 0) {
            g_rawJsonLines += ",";
        }
        g_rawJsonLines += std::to_string(samples[i]);
    }
    g_rawJsonLines += "]}";
}

struct CppThinkBase {
    float val = 0.0f;
    virtual ~CppThinkBase() = default;
    virtual void Think() noexcept = 0;
};

struct CppThinkHeap final : CppThinkBase {
    HL_S17_NOINLINE void Think() noexcept override {
        val += 1.0f;
    }
};

struct CppThinkEnt {
    float val = 0.0f;
    HL_S17_NOINLINE void Think() noexcept {
        val += 1.0f;
    }
};

HL_S17_NOINLINE void ClientAccumAddNoInline(float v) noexcept {
    g_clientAccum += v;
}

HL_S17_NOINLINE float ClientGetDtNoInline() noexcept {
    return g_clientDt;
}

HL_S17_NOINLINE int ClientGetFrameNoInline() noexcept {
    return g_clientFrame;
}

void (*volatile g_fnClientAccumAdd)(float) noexcept = &ClientAccumAddNoInline;
float (*volatile g_fnClientGetDt)() noexcept = &ClientGetDtNoInline;
int (*volatile g_fnClientGetFrame)() noexcept = &ClientGetFrameNoInline;

HL_S17_NOINLINE float CppClientFrameMin() noexcept {
    const float v = g_clientDt * static_cast<float>(g_clientFrame & 7);
    g_clientAccum += v;
    return v;
}

HL_S17_NOINLINE float CppClientFrameEquiv() noexcept {
    const float v = g_fnClientGetDt() * static_cast<float>(g_fnClientGetFrame() & 7);
    g_fnClientAccumAdd(v);
    return v;
}

void RunStressA(const BenchOptions& opt) {
    constexpr int kEntities = 1000;
    constexpr int kTicks = 100;
    constexpr float kDt = 0.01f;

    const char* kCode = R"(
        class EntBase {
            Vector origin;
            Vector velocity;
            float health;
            float mult;
            float Tick(float dt) { return 0.0f; }
        }
        class EntA : EntBase {
            float Tick(float dt) override {
                origin.x += velocity.x * dt;
                origin.y += velocity.y * dt;
                origin.z += velocity.z * dt;
                health -= dt * mult;
                return origin.x + health;
            }
        }
        class EntB : EntBase {
            float Tick(float dt) override {
                origin.x += velocity.x * dt * 1.5f;
                origin.y -= velocity.y * dt;
                origin.z += velocity.z * dt * 0.5f;
                health -= dt * mult * 1.25f;
                return origin.y + health;
            }
        }
        class EntC : EntBase {
            float Tick(float dt) override {
                origin.x -= velocity.x * dt * 0.5f;
                origin.y += velocity.y * dt * 2.0f;
                origin.z -= velocity.z * dt;
                health -= dt * mult * 0.75f;
                return origin.z + health;
            }
        }
        class EntD : EntBase {
            float Tick(float dt) override {
                origin.x += velocity.z * dt;
                origin.y += velocity.x * dt;
                origin.z += velocity.y * dt;
                health -= dt * mult * 0.5f;
                return origin.x + origin.y + health;
            }
        }
        array<EntBase@> g_ents;
        void InitEnts(int count) {
            g_ents.resize(count);
            for (int i = 0; i < count; ++i) {
                EntBase@ e;
                int k = i & 3;
                if (k == 0) @e = EntA();
                else if (k == 1) @e = EntB();
                else if (k == 2) @e = EntC();
                else @e = EntD();
                e.origin = Vector(float(i % 17), float(i % 13), float(i % 7));
                e.velocity = Vector(0.5f, 0.25f, 0.125f);
                e.health = 100.0f + float(i & 15);
                e.mult = 1.0f + float(i & 3) * 0.25f;
                @g_ents[i] = e;
            }
        }
        float RunTicks(int ticks, float dt) {
            float acc = 0.0f;
            int n = int(g_ents.length());
            for (int t = 0; t < ticks; ++t) {
                for (int i = 0; i < n; ++i) {
                    acc += g_ents[i].Tick(dt);
                }
            }
            return acc;
        }
        float GetEntHealth(int i) { return g_ents[i].health; }
        float GetEntOriginX(int i) { return g_ents[i].origin.x; }
    )";

    std::vector<CppEntBase*> cppEnts(kEntities, nullptr);
    auto resetCppEquiv = [&]() {
        for (int i = 0; i < kEntities; ++i) {
            if (cppEnts[static_cast<std::size_t>(i)] == nullptr) {
                switch (i & 3) {
                case 0:
                    cppEnts[static_cast<std::size_t>(i)] = new CppEntA();
                    break;
                case 1:
                    cppEnts[static_cast<std::size_t>(i)] = new CppEntB();
                    break;
                case 2:
                    cppEnts[static_cast<std::size_t>(i)] = new CppEntC();
                    break;
                default:
                    cppEnts[static_cast<std::size_t>(i)] = new CppEntD();
                    break;
                }
            }
            CppEntBase* e = cppEnts[static_cast<std::size_t>(i)];
            e->origin = {static_cast<float>(i % 17), static_cast<float>(i % 13), static_cast<float>(i % 7)};
            e->velocity = {0.5f, 0.25f, 0.125f};
            e->health = 100.0f + static_cast<float>(i & 15);
            e->mult = 1.0f + static_cast<float>(i & 3) * 0.25f;
        }
    };
    resetCppEquiv();
    std::vector<CppEntA> minA(kEntities / 4);
    std::vector<CppEntB> minB(kEntities / 4);
    std::vector<CppEntC> minC(kEntities / 4);
    std::vector<CppEntD> minD(kEntities / 4);
    auto resetCppMin = [&]() {
        for (int i = 0; i < kEntities; ++i) {
            const Vec3Value o{static_cast<float>(i % 17), static_cast<float>(i % 13), static_cast<float>(i % 7)};
            const Vec3Value v{0.5f, 0.25f, 0.125f};
            const float h = 100.0f + static_cast<float>(i & 15);
            const float m = 1.0f + static_cast<float>(i & 3) * 0.25f;
            const auto j = static_cast<std::size_t>(i >> 2);
            switch (i & 3) {
            case 0:
                minA[j].origin = o;
                minA[j].velocity = v;
                minA[j].health = h;
                minA[j].mult = m;
                break;
            case 1:
                minB[j].origin = o;
                minB[j].velocity = v;
                minB[j].health = h;
                minB[j].mult = m;
                break;
            case 2:
                minC[j].origin = o;
                minC[j].velocity = v;
                minC[j].health = h;
                minC[j].mult = m;
                break;
            default:
                minD[j].origin = o;
                minD[j].velocity = v;
                minD[j].health = h;
                minD[j].mult = m;
                break;
            }
        }
    };

    Stage17Env env0(JitMode::Off);
    Stage17Env env1(JitMode::SafeFast);
    Stage17Env env2(JitMode::MaxPerf);
    Stage17Env env3(JitMode::AdaptiveAuto);
    auto setupEnv = [&](Stage17Env& env, asIScriptFunction*& initFn, asIScriptFunction*& runFn,
                        asIScriptFunction*& ghFn, asIScriptFunction*& gxFn) {
        asIScriptModule* mod = env.BuildModule("s17_sa", kCode);
        initFn = mod->GetFunctionByName("InitEnts");
        runFn = mod->GetFunctionByName("RunTicks");
        ghFn = mod->GetFunctionByName("GetEntHealth");
        gxFn = mod->GetFunctionByName("GetEntOriginX");
        Require(env.pool.ExecuteFunction(*initFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, kEntities); })
                        .status == ExecutionStatus::Ok,
                "StressA init failed");
        for (int w = 0; w < 4; ++w) {
            Require(env.pool.ExecuteFunction(*runFn, 1, false,
                                             [](asIScriptContext& c) {
                                                 c.SetArgDWord(0, 2);
                                                 c.SetArgFloat(1, kDt);
                                             })
                            .status == ExecutionStatus::Ok,
                    "StressA warmup failed");
            env.jit.NotifyFrameBoundary();
        }
    };
    asIScriptFunction *i0 = nullptr, *r0 = nullptr, *gh0 = nullptr, *gx0 = nullptr;
    asIScriptFunction *i1 = nullptr, *r1 = nullptr, *gh1 = nullptr, *gx1 = nullptr;
    asIScriptFunction *i2 = nullptr, *r2 = nullptr, *gh2 = nullptr, *gx2 = nullptr;
    asIScriptFunction *i3 = nullptr, *r3 = nullptr, *gh3 = nullptr, *gx3 = nullptr;
    setupEnv(env0, i0, r0, gh0, gx0);
    setupEnv(env1, i1, r1, gh1, gx1);
    setupEnv(env2, i2, r2, gh2, gx2);
    setupEnv(env3, i3, r3, gh3, gx3);

    // Warmup C++ references.
    resetCppMin();
    resetCppEquiv();
    float refSum = 0.0f;
    for (int i = 0; i < kEntities; ++i) {
        refSum += cppEnts[static_cast<std::size_t>(i)]->Tick(kDt);
    }
    (void)refSum;

    std::vector<double> sMin, sEq, sM0, sM1, sM2, sM3;
    std::vector<float> sums(6, 0.0f);
    std::mt19937 rng(opt.seed);
    std::vector<int> order = {0, 1, 2, 3, 4, 5};
    for (int rd = 0; rd < opt.rounds; ++rd) {
        std::shuffle(order.begin(), order.end(), rng);
        for (int slot : order) {
            if (slot == 0) {
                resetCppMin();
                const auto t0 = std::chrono::steady_clock::now();
                float acc = 0.0f;
                for (int t = 0; t < kTicks; ++t) {
                    for (std::size_t j = 0; j < kEntities / 4; ++j) {
                        acc += minA[j].Tick(kDt);
                        acc += minB[j].Tick(kDt);
                        acc += minC[j].Tick(kDt);
                        acc += minD[j].Tick(kDt);
                    }
                }
                const auto t1 = std::chrono::steady_clock::now();
                sMin.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / (kEntities * kTicks));
                sums[0] = acc;
            } else if (slot == 1) {
                resetCppEquiv();
                const auto t0 = std::chrono::steady_clock::now();
                float acc = 0.0f;
                for (int t = 0; t < kTicks; ++t) {
                    for (int i = 0; i < kEntities; ++i) {
                        acc += cppEnts[static_cast<std::size_t>(i)]->Tick(kDt);
                    }
                }
                const auto t1 = std::chrono::steady_clock::now();
                sEq.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / (kEntities * kTicks));
                sums[1] = acc;
            } else {
                Stage17Env& env = (slot == 2) ? env0 : ((slot == 3) ? env1 : ((slot == 4) ? env2 : env3));
                asIScriptFunction* initFn = (slot == 2) ? i0 : ((slot == 3) ? i1 : ((slot == 4) ? i2 : i3));
                asIScriptFunction* runFn = (slot == 2) ? r0 : ((slot == 3) ? r1 : ((slot == 4) ? r2 : r3));
                env.pool.ExecuteFunction(*initFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, kEntities); });
                float acc = 0.0f;
                const auto t0 = std::chrono::steady_clock::now();
                auto r = env.pool.ExecuteFunction(
                    *runFn, 1, false,
                    [](asIScriptContext& c) {
                        c.SetArgDWord(0, kTicks);
                        c.SetArgFloat(1, kDt);
                    },
                    [&](asIScriptContext& c) { acc = c.GetReturnFloat(); });
                const auto t1 = std::chrono::steady_clock::now();
                Require(r.status == ExecutionStatus::Ok, "StressA run failed");
                const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / (kEntities * kTicks);
                if (slot == 2) {
                    sM0.push_back(ns);
                    sums[2] = acc;
                } else if (slot == 3) {
                    sM1.push_back(ns);
                    sums[3] = acc;
                } else if (slot == 4) {
                    sM2.push_back(ns);
                    sums[4] = acc;
                } else {
                    sM3.push_back(ns);
                    sums[5] = acc;
                }
            }
        }
    }
    Require(ApproxEq(sums[0], sums[1], 1e-3) && ApproxEq(sums[1], sums[2], 1e-3) && ApproxEq(sums[2], sums[3], 1e-3) &&
                ApproxEq(sums[2], sums[4], 1e-3) && ApproxEq(sums[2], sums[5], 1e-3),
            "StressA aggregate checksum mismatch");
    // Per-object state verification across all 1000 entities.
    for (int i = 0; i < kEntities; i += 17) {
        float h0 = 0, h1 = 0, h2 = 0, x0 = 0, x1 = 0, x2 = 0;
        env0.pool.ExecuteFunction(
            *gh0, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { h0 = c.GetReturnFloat(); });
        env1.pool.ExecuteFunction(
            *gh1, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { h1 = c.GetReturnFloat(); });
        env2.pool.ExecuteFunction(
            *gh2, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { h2 = c.GetReturnFloat(); });
        env0.pool.ExecuteFunction(
            *gx0, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { x0 = c.GetReturnFloat(); });
        env1.pool.ExecuteFunction(
            *gx1, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { x1 = c.GetReturnFloat(); });
        env2.pool.ExecuteFunction(
            *gx2, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, i); },
            [&](asIScriptContext& c) { x2 = c.GetReturnFloat(); });
        const float ch = cppEnts[static_cast<std::size_t>(i)]->health;
        const float cx = cppEnts[static_cast<std::size_t>(i)]->origin.x;
        Require(ApproxEq(ch, h0, 1e-4) && ApproxEq(h0, h1, 1e-4) && ApproxEq(h0, h2, 1e-4) && ApproxEq(cx, x0, 1e-4) &&
                    ApproxEq(x0, x1, 1e-4) && ApproxEq(x0, x2, 1e-4),
                "StressA per-object mismatch at i=" + std::to_string(i));
    }
    for (CppEntBase* e : cppEnts) {
        delete e;
    }

    const BenchStats stMin = SummarizeSamples(sMin);
    const BenchStats stEq = SummarizeSamples(sEq);
    const BenchStats stM0 = SummarizeSamples(sM0);
    const BenchStats stM1 = SummarizeSamples(sM1);
    const BenchStats stM2 = SummarizeSamples(sM2);
    const BenchStats stM3 = SummarizeSamples(sM3);
    RecordJsonCase("stressA_het_ent", "cpp_min", sMin, stMin);
    RecordJsonCase("stressA_het_ent", "cpp_equiv", sEq, stEq);
    RecordJsonCase("stressA_het_ent", "m0", sM0, stM0);
    RecordJsonCase("stressA_het_ent", "m1", sM1, stM1);
    RecordJsonCase("stressA_het_ent", "m2", sM2, stM2);
    RecordJsonCase("stressA_het_ent", "m3", sM3, stM3);
    const auto a2Stats = env2.jit.GetStats();
    const auto a3Stats = env3.jit.GetStats();
    std::cout << "[stage17][stressA_het_ent] cpp_min=" << stMin.median << "ns(iqr=" << stMin.iqr
              << ") cpp_equiv=" << stEq.median << "ns(iqr=" << stEq.iqr << ") vm=" << stM0.median
              << "ns m1=" << stM1.median << "ns(iqr=" << stM1.iqr << ") m2=" << stM2.median << "ns(iqr=" << stM2.iqr
              << ",min=" << stM2.minVal << ",max=" << stM2.maxVal << ") m3=" << stM3.median << "ns(iqr=" << stM3.iqr
              << ") m3_of_m2=" << (100.0 * stM2.median / stM3.median) << "% m3_promo=" << a3Stats.autoPromotions
              << " m2/eq=" << (stM2.median / stEq.median) << "x inlined=" << a2Stats.inlinedCallees
              << " hoisted=" << a2Stats.hoistedGuards << " intr=" << a2Stats.intrinsicHits
              << " pic=" << a2Stats.picSites << " bytes=" << a2Stats.activeCodeBytes << " comp_us=" << a2Stats.compileUs
              << " sum=" << sums[4] << "\n";
}

void RunStressB(const BenchOptions& opt) {
    constexpr int kBursts = 10000;
    const char* kCode = R"(
        float RunBursts(int count, int seedOff) {
            float acc = 0.0f;
            TraceOut tr;
            for (int i = 0; i < count; ++i) {
                int k = i + seedOff;
                Vector start(0.0f, float((k & 15) * 6 - 45), 24.0f);
                Vector end(320.0f, float((k % 13) * 8 - 48), 24.0f);
                RayTraceTargets(start, end, tr);
                acc += tr.frac + float(tr.hitIdx + 1) * 0.01f;
            }
            return acc;
        }
    )";
    Stage17Env env0(JitMode::Off);
    Stage17Env env1(JitMode::SafeFast);
    Stage17Env env2(JitMode::MaxPerf);
    Stage17Env env3(JitMode::AdaptiveAuto);
    asIScriptFunction* f0 = env0.BuildModule("s17_sb", kCode)->GetFunctionByName("RunBursts");
    asIScriptFunction* f1 = env1.BuildModule("s17_sb", kCode)->GetFunctionByName("RunBursts");
    asIScriptFunction* f2 = env2.BuildModule("s17_sb", kCode)->GetFunctionByName("RunBursts");
    asIScriptFunction* f3 = env3.BuildModule("s17_sb", kCode)->GetFunctionByName("RunBursts");
    auto warm = [](Stage17Env& env, asIScriptFunction* fn) {
        for (int w = 0; w < 4; ++w) {
            env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) {
                c.SetArgDWord(0, 64);
                c.SetArgDWord(1, 0);
            });
        }
        env.jit.NotifyFrameBoundary();
    };
    warm(env0, f0);
    warm(env1, f1);
    warm(env2, f2);
    warm(env3, f3);

    const int seedOff = static_cast<int>(opt.seed & 1023u);
    std::vector<double> sEq, sM0, sM1, sM2, sM3;
    std::vector<float> sums(5, 0.0f);
    std::mt19937 rng(opt.seed ^ 0xB00B1001u);
    std::vector<int> order = {0, 1, 2, 3, 4};
    for (int rd = 0; rd < opt.rounds; ++rd) {
        std::shuffle(order.begin(), order.end(), rng);
        for (int slot : order) {
            if (slot == 0) {
                const auto t0 = std::chrono::steady_clock::now();
                float acc = 0.0f;
                for (int i = 0; i < kBursts; ++i) {
                    const int k = i + seedOff;
                    const Vec3Value start{0.0f, static_cast<float>((k & 15) * 6 - 45), 24.0f};
                    const Vec3Value end{320.0f, static_cast<float>((k % 13) * 8 - 48), 24.0f};
                    TraceOut tr;
                    RayTraceTargets(start, end, tr);
                    acc += tr.frac + static_cast<float>(tr.hitIdx + 1) * 0.01f;
                }
                const auto t1 = std::chrono::steady_clock::now();
                sEq.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / kBursts);
                sums[0] = acc;
            } else {
                Stage17Env& env = (slot == 1) ? env0 : ((slot == 2) ? env1 : ((slot == 3) ? env2 : env3));
                asIScriptFunction* fn = (slot == 1) ? f0 : ((slot == 2) ? f1 : ((slot == 3) ? f2 : f3));
                float acc = 0.0f;
                const auto t0 = std::chrono::steady_clock::now();
                auto r = env.pool.ExecuteFunction(
                    *fn, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgDWord(0, kBursts);
                        c.SetArgDWord(1, seedOff);
                    },
                    [&](asIScriptContext& c) { acc = c.GetReturnFloat(); });
                const auto t1 = std::chrono::steady_clock::now();
                Require(r.status == ExecutionStatus::Ok, "StressB failed");
                const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kBursts;
                if (slot == 1) {
                    sM0.push_back(ns);
                    sums[1] = acc;
                } else if (slot == 2) {
                    sM1.push_back(ns);
                    sums[2] = acc;
                } else if (slot == 3) {
                    sM2.push_back(ns);
                    sums[3] = acc;
                } else {
                    sM3.push_back(ns);
                    sums[4] = acc;
                }
            }
        }
    }
    Require(ApproxEq(sums[0], sums[1], 1e-4) && ApproxEq(sums[0], sums[2], 1e-4) && ApproxEq(sums[0], sums[3], 1e-4) &&
                ApproxEq(sums[0], sums[4], 1e-4),
            "StressB checksum mismatch");
    const BenchStats stEq = SummarizeSamples(sEq);
    const BenchStats stM0 = SummarizeSamples(sM0);
    const BenchStats stM1 = SummarizeSamples(sM1);
    const BenchStats stM2 = SummarizeSamples(sM2);
    const BenchStats stM3 = SummarizeSamples(sM3);
    RecordJsonCase("stressB_ray_aabb", "cpp_equiv", sEq, stEq);
    RecordJsonCase("stressB_ray_aabb", "m0", sM0, stM0);
    RecordJsonCase("stressB_ray_aabb", "m1", sM1, stM1);
    RecordJsonCase("stressB_ray_aabb", "m2", sM2, stM2);
    RecordJsonCase("stressB_ray_aabb", "m3", sM3, stM3);
    const auto b3Stats = env3.jit.GetStats();
    std::cout << "[stage17][stressB_ray_aabb] cpp_equiv=" << stEq.median << "ns(iqr=" << stEq.iqr
              << ") vm=" << stM0.median << "ns m1=" << stM1.median << "ns(iqr=" << stM1.iqr << ") m2=" << stM2.median
              << "ns(iqr=" << stM2.iqr << ",min=" << stM2.minVal << ",max=" << stM2.maxVal << ") m3=" << stM3.median
              << "ns(iqr=" << stM3.iqr << ") m3_of_m2=" << (100.0 * stM2.median / stM3.median)
              << "% m3_promo=" << b3Stats.autoPromotions << " m3_t2=" << b3Stats.tier2Functions
              << " m3_fb=" << b3Stats.fallbackFunctions << " m2/eq=" << (stM2.median / stEq.median)
              << "x sum=" << sums[3] << "\n";
}

void RunStressC(const BenchOptions& opt) {
    constexpr int kFrames = 2000;
    const char* kCode = R"(
        void ClientFrame() {
            ClientAccumAdd(ClientGetDt() * float(ClientGetFrame() & 7));
        }
    )";
    Stage17Env env0(JitMode::Off);
    Stage17Env env1(JitMode::SafeFast);
    Stage17Env env2(JitMode::MaxPerf);
    Stage17Env env3(JitMode::AdaptiveAuto);
    asIScriptFunction* f0 = env0.BuildModule("s17_sc", kCode)->GetFunctionByName("ClientFrame");
    asIScriptFunction* f1 = env1.BuildModule("s17_sc", kCode)->GetFunctionByName("ClientFrame");
    asIScriptFunction* f2 = env2.BuildModule("s17_sc", kCode)->GetFunctionByName("ClientFrame");
    asIScriptFunction* f3 = env3.BuildModule("s17_sc", kCode)->GetFunctionByName("ClientFrame");
    auto warm = [](Stage17Env& env, asIScriptFunction* fn) {
        g_clientAccum = 0.0f;
        g_clientDt = 0.016f;
        for (int w = 0; w < 64; ++w) {
            g_clientFrame = w;
            env.pool.ExecuteVoidNoArgFast(*fn, nullptr, 1);
        }
        env.jit.NotifyFrameBoundary();
    };
    warm(env0, f0);
    warm(env1, f1);
    warm(env2, f2);
    warm(env3, f3);
    for (int w = 0; w < 32; ++w) {
        g_clientFrame = w;
        CppClientFrameMin();
        CppClientFrameEquiv();
    }

    std::vector<double> sMin, sEq, sM0, sM1, sM2, sM3;
    std::vector<float> sums(6, 0.0f);
    std::mt19937 rng(opt.seed ^ 0xC00C2002u);
    std::vector<int> order = {0, 1, 2, 3, 4, 5};
    for (int rd = 0; rd < opt.rounds; ++rd) {
        std::shuffle(order.begin(), order.end(), rng);
        for (int slot : order) {
            g_clientAccum = 0.0f;
            g_clientDt = 0.016f;
            bool ok = true;
            const auto t0 = std::chrono::steady_clock::now();
            if (slot == 0) {
                for (int f = 0; f < kFrames; ++f) {
                    g_clientFrame = f;
                    CppClientFrameMin();
                }
            } else if (slot == 1) {
                for (int f = 0; f < kFrames; ++f) {
                    g_clientFrame = f;
                    CppClientFrameEquiv();
                }
            } else {
                Stage17Env& env = (slot == 2) ? env0 : ((slot == 3) ? env1 : ((slot == 4) ? env2 : env3));
                asIScriptFunction* fn = (slot == 2) ? f0 : ((slot == 3) ? f1 : ((slot == 4) ? f2 : f3));
                for (int f = 0; f < kFrames; ++f) {
                    g_clientFrame = f;
                    ok = ok && (env.pool.ExecuteVoidNoArgFast(*fn, nullptr, 1) == ExecutionStatus::Ok);
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            Require(ok, "StressC failed");
            const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kFrames;
            sums[static_cast<std::size_t>(slot)] = g_clientAccum;
            if (slot == 0) {
                sMin.push_back(ns);
            } else if (slot == 1) {
                sEq.push_back(ns);
            } else if (slot == 2) {
                sM0.push_back(ns);
            } else if (slot == 3) {
                sM1.push_back(ns);
            } else if (slot == 4) {
                sM2.push_back(ns);
            } else {
                sM3.push_back(ns);
            }
        }
    }
    Require(ApproxEq(sums[0], sums[1], 1e-4) && ApproxEq(sums[0], sums[2], 1e-4) && ApproxEq(sums[0], sums[3], 1e-4) &&
                ApproxEq(sums[0], sums[4], 1e-4) && ApproxEq(sums[0], sums[5], 1e-4),
            "StressC checksum mismatch");
    const BenchStats stMin = SummarizeSamples(sMin);
    const BenchStats stEq = SummarizeSamples(sEq);
    const BenchStats stM0 = SummarizeSamples(sM0);
    const BenchStats stM1 = SummarizeSamples(sM1);
    const BenchStats stM2 = SummarizeSamples(sM2);
    const BenchStats stM3 = SummarizeSamples(sM3);
    RecordJsonCase("stressC_client_frame", "cpp_min", sMin, stMin);
    RecordJsonCase("stressC_client_frame", "cpp_equiv", sEq, stEq);
    RecordJsonCase("stressC_client_frame", "m0", sM0, stM0);
    RecordJsonCase("stressC_client_frame", "m1", sM1, stM1);
    RecordJsonCase("stressC_client_frame", "m2", sM2, stM2);
    RecordJsonCase("stressC_client_frame", "m3", sM3, stM3);
    const auto m2Stats = env2.jit.GetStats();
    const auto m3Stats = env3.jit.GetStats();
    Require(m2Stats.thinEntries > 0 && m3Stats.thinEntries > 0, "Expected thinEntries > 0 in StressC");
    std::cout << "[stage17][stressC_client_frame] cpp_min=" << stMin.median << "ns(iqr=" << stMin.iqr
              << ") cpp_equiv=" << stEq.median << "ns(iqr=" << stEq.iqr << ") vm=" << stM0.median
              << "ns m1=" << stM1.median << "ns(iqr=" << stM1.iqr << ") m2=" << stM2.median << "ns(iqr=" << stM2.iqr
              << ",min=" << stM2.minVal << ",max=" << stM2.maxVal << ") m3=" << stM3.median << "ns(iqr=" << stM3.iqr
              << ") m3_of_m2=" << (100.0 * stM2.median / stM3.median) << "% m3_thin=" << m3Stats.thinEntries
              << " m3_promo=" << m3Stats.autoPromotions << " m3_t2=" << m3Stats.tier2Functions
              << " m2/eq=" << (stM2.median / stEq.median) << "x thin=" << m2Stats.thinEntries
              << " miss=" << m2Stats.thinMisses << " comp_us=" << m2Stats.compileUs << " sum=" << sums[4] << "\n";
}

void RunStressD(const BenchOptions& opt) {
    constexpr int kEnts = 500;
    constexpr int kCalls = 50000;
    std::vector<CppThinkEnt> cppMin(kEnts);
    std::vector<CppThinkBase*> cppHeap(kEnts, nullptr);
    for (int i = 0; i < kEnts; ++i) {
        cppHeap[static_cast<std::size_t>(i)] = new CppThinkHeap();
    }

    const char* kCode = R"(
        class ThinkEnt {
            float val;
            void Think() { val += 1.0f; }
        }
        ThinkEnt@ MakeThink() { return ThinkEnt(); }
        float GetVal(ThinkEnt@ e) { return e.val; }
        void ResetVal(ThinkEnt@ e) { e.val = 0.0f; }
    )";

    struct StressDEnv {
        Stage17Env env;
        asIScriptFunction* thinkFn = nullptr;
        asIScriptFunction* getFn = nullptr;
        asIScriptFunction* resetFn = nullptr;
        std::vector<asIScriptObject*> objs;

        explicit StressDEnv(JitMode mode, const char* code) : env(mode), objs(kEnts, nullptr) {
            asIScriptModule* mod = env.BuildModule("s17_sd", code);
            asIScriptFunction* mk = mod->GetFunctionByName("MakeThink");
            getFn = mod->GetFunctionByName("GetVal");
            resetFn = mod->GetFunctionByName("ResetVal");
            asITypeInfo* ti = mod->GetTypeInfoByName("ThinkEnt");
            thinkFn = ti->GetMethodByName("Think");
            for (int i = 0; i < kEnts; ++i) {
                env.pool.ExecuteFunction(*mk, 1, false, {}, [&](asIScriptContext& c) {
                    objs[static_cast<std::size_t>(i)] = static_cast<asIScriptObject*>(c.GetReturnObject());
                    objs[static_cast<std::size_t>(i)]->AddRef();
                });
            }
            for (int w = 0; w < 64; ++w) {
                env.pool.ExecuteVoidNoArgFast(*thinkFn, objs[static_cast<std::size_t>(w % kEnts)], 1);
            }
        }
        void ResetAll() {
            for (int i = 0; i < kEnts; ++i) {
                env.pool.ExecuteFunction(*resetFn, 1, false, [&](asIScriptContext& c) {
                    c.SetArgObject(0, objs[static_cast<std::size_t>(i)]);
                });
            }
        }
        void VerifyAll(float expectedPerObj, const char* label) {
            for (int i = 0; i < kEnts; ++i) {
                float v = 0.0f;
                env.pool.ExecuteFunction(
                    *getFn, 1, false,
                    [&](asIScriptContext& c) { c.SetArgObject(0, objs[static_cast<std::size_t>(i)]); },
                    [&](asIScriptContext& c) { v = c.GetReturnFloat(); });
                Require(ApproxEq(v, expectedPerObj, 1e-4),
                        std::string("StressD per-object mismatch in ") + label + " i=" + std::to_string(i));
            }
        }
        ~StressDEnv() {
            for (asIScriptObject* o : objs) {
                if (o != nullptr) {
                    o->Release();
                }
            }
        }
    };

    StressDEnv d0(JitMode::Off, kCode);
    StressDEnv d1(JitMode::SafeFast, kCode);
    StressDEnv d2(JitMode::MaxPerf, kCode);
    StressDEnv d3(JitMode::AdaptiveAuto, kCode);
    d3.env.jit.NotifyFrameBoundary();
    StressDEnv d2b(JitMode::MaxPerf, kCode);

    for (int w = 0; w < 64; ++w) {
        cppMin[static_cast<std::size_t>(w % kEnts)].Think();
        cppHeap[static_cast<std::size_t>(w % kEnts)]->Think();
    }

    const int maxSlots = opt.aaCheck ? 7 : 6;
    std::vector<int> order(static_cast<std::size_t>(maxSlots));
    std::iota(order.begin(), order.end(), 0);
    std::vector<double> sMin, sEq, sM0, sM1, sM2, sM3, sM2b;
    std::mt19937 rng(opt.seed ^ 0xD00D3003u);

    for (int rd = 0; rd < opt.rounds; ++rd) {
        std::shuffle(order.begin(), order.end(), rng);
        for (int slot : order) {
            bool ok = true;
            if (slot == 0) {
                for (auto& e : cppMin) {
                    e.val = 0.0f;
                }
                const auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < kCalls; ++i) {
                    cppMin[static_cast<std::size_t>(i % kEnts)].Think();
                }
                const auto t1 = std::chrono::steady_clock::now();
                sMin.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / kCalls);
            } else if (slot == 1) {
                for (auto* e : cppHeap) {
                    e->val = 0.0f;
                }
                const auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < kCalls; ++i) {
                    cppHeap[static_cast<std::size_t>(i % kEnts)]->Think();
                }
                const auto t1 = std::chrono::steady_clock::now();
                sEq.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / kCalls);
            } else {
                StressDEnv& sd = (slot == 2) ? d0 : ((slot == 3) ? d1 : ((slot == 4) ? d2 : ((slot == 5) ? d3 : d2b)));
                sd.ResetAll();
                const auto t0 = std::chrono::steady_clock::now();
                for (int i = 0; i < kCalls; ++i) {
                    ok = ok &&
                         (sd.env.pool.ExecuteVoidNoArgFast(*sd.thinkFn, sd.objs[static_cast<std::size_t>(i % kEnts)],
                                                           1) == ExecutionStatus::Ok);
                }
                const auto t1 = std::chrono::steady_clock::now();
                Require(ok, "StressD Think failed");
                const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / kCalls;
                if (slot == 2) {
                    sM0.push_back(ns);
                } else if (slot == 3) {
                    sM1.push_back(ns);
                } else if (slot == 4) {
                    sM2.push_back(ns);
                } else if (slot == 5) {
                    sM3.push_back(ns);
                } else {
                    sM2b.push_back(ns);
                }
            }
        }
    }

    const float expectedPerObj = static_cast<float>(kCalls / kEnts);
    for (int i = 0; i < kEnts; ++i) {
        Require(ApproxEq(cppMin[static_cast<std::size_t>(i)].val, expectedPerObj, 1e-4) &&
                    ApproxEq(cppHeap[static_cast<std::size_t>(i)]->val, expectedPerObj, 1e-4),
                "StressD C++ per-object mismatch");
    }
    d0.VerifyAll(expectedPerObj, "m0");
    d1.VerifyAll(expectedPerObj, "m1");
    d2.VerifyAll(expectedPerObj, "m2");
    d3.VerifyAll(expectedPerObj, "m3");
    if (opt.aaCheck) {
        d2b.VerifyAll(expectedPerObj, "m2_aa");
    }
    for (auto* e : cppHeap) {
        delete e;
    }

    const BenchStats stMin = SummarizeSamples(sMin);
    const BenchStats stEq = SummarizeSamples(sEq);
    const BenchStats stM0 = SummarizeSamples(sM0);
    const BenchStats stM1 = SummarizeSamples(sM1);
    const BenchStats stM2 = SummarizeSamples(sM2);
    const BenchStats stM3 = SummarizeSamples(sM3);
    RecordJsonCase("stressD_think_500", "cpp_min", sMin, stMin);
    RecordJsonCase("stressD_think_500", "cpp_equiv", sEq, stEq);
    RecordJsonCase("stressD_think_500", "m0", sM0, stM0);
    RecordJsonCase("stressD_think_500", "m1", sM1, stM1);
    RecordJsonCase("stressD_think_500", "m2", sM2, stM2);
    RecordJsonCase("stressD_think_500", "m3", sM3, stM3);
    const auto d2Stats = d2.env.jit.GetStats();
    const auto d3Stats = d3.env.jit.GetStats();
    std::cout << "[stage17][stressD_think_500] cpp_min=" << stMin.median << "ns(iqr=" << stMin.iqr
              << ") cpp_equiv=" << stEq.median << "ns(iqr=" << stEq.iqr << ") vm=" << stM0.median
              << "ns m1=" << stM1.median << "ns(iqr=" << stM1.iqr << ") m2=" << stM2.median << "ns(iqr=" << stM2.iqr
              << ",min=" << stM2.minVal << ",max=" << stM2.maxVal << ") m3=" << stM3.median << "ns(iqr=" << stM3.iqr
              << ") m3_of_m2=" << (100.0 * stM2.median / stM3.median) << "% m3_thin=" << d3Stats.thinEntries
              << " m2/eq=" << (stM2.median / stEq.median) << "x thin=" << d2Stats.thinEntries
              << " miss=" << d2Stats.thinMisses << " comp_us=" << d2Stats.compileUs;
    if (opt.aaCheck) {
        const BenchStats stM2b = SummarizeSamples(sM2b);
        RecordJsonCase("stressD_think_500", "m2_aa", sM2b, stM2b);
        std::cout << " aa_m2b=" << stM2b.median << "ns(iqr=" << stM2b.iqr << ",delta=" << (stM2b.median - stM2.median)
                  << "ns)";
    }
    std::cout << " sum=" << (expectedPerObj * kEnts) << "\n";
}

void TestPolyInlineFiveTypesAndInterface() {
    const char* kPoly5 = R"(
        interface ICalc {
            int Step(int x);
        }
        class CBase {
            int acc = 0;
            int Bump(int x) { acc += x; return acc; }
        }
        class C1 : CBase, ICalc { int Step(int x) { return Bump(x + 1); } }
        class C2 : CBase, ICalc { int Step(int x) { return Bump(x + 2); } }
        class C3 : CBase, ICalc { int Step(int x) { return Bump(x + 3); } }
        class C4 : CBase, ICalc { int Step(int x) { return Bump(x + 4); } }
        class C5 : CBase, ICalc { int Step(int x) { return Bump(x + 5); } }
        class D1 : CBase { int Bump(int x) override { acc += x * 2; return acc; } }
        class D2 : CBase { int Bump(int x) override { acc += x * 3; return acc; } }
        class D3 : CBase { int Bump(int x) override { acc += x * 4; return acc; } }
        class D4 : CBase { int Bump(int x) override { acc += x * 5; return acc; } }
        class D5 : CBase { int Bump(int x) override { acc += x * 6; return acc; } }
        int RunIntf(int rounds) {
            array<ICalc@> objs = { C1(), C2(), C3(), C4(), C5() };
            int s = 0;
            for (int r = 0; r < rounds; ++r) {
                for (uint i = 0; i < objs.length(); ++i) {
                    s += objs[i].Step(r & 7);
                }
            }
            return s;
        }
        int RunBase5(int rounds) {
            array<CBase@> objs = { D1(), D2(), D3(), D4(), D5() };
            int s = 0;
            for (int r = 0; r < rounds; ++r) {
                for (uint i = 0; i < objs.length(); ++i) {
                    s += objs[i].Bump(r & 7);
                }
            }
            return s;
        }
    )";
    Stage17Env env0(JitMode::Off);
    Stage17Env env2(JitMode::MaxPerf);
    asIScriptModule* m0 = env0.BuildModule("s18_poly5", kPoly5);
    asIScriptModule* m2 = env2.BuildModule("s18_poly5", kPoly5);
    int i0 = 0, i2 = 0, b0 = 0, b2 = 0;
    auto runInt = [](Stage17Env& env, asIScriptFunction* fn, int rounds) -> int {
        int out = 0;
        Require(env.pool.ExecuteFunction(
                            *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, rounds); },
                            [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); })
                        .status == ExecutionStatus::Ok,
                "Poly5 call failed");
        return out;
    };
    i0 = runInt(env0, m0->GetFunctionByName("RunIntf"), 64);
    i2 = runInt(env2, m2->GetFunctionByName("RunIntf"), 64);
    b0 = runInt(env0, m0->GetFunctionByName("RunBase5"), 64);
    b2 = runInt(env2, m2->GetFunctionByName("RunBase5"), 64);
    Require(i0 == i2, "Poly5 interface mismatch");
    Require(b0 == b2, "Poly5 virtual mismatch");
    const auto st = env2.jit.GetStats();
    Require(st.inlinedCallees >= 4, "Expected at least 4 polymorphic inlined callees");
    std::cout << "[stage18] TestPolyInlineFiveTypesAndInterface PASS (intf=" << i2 << " base5=" << b2
              << " inlined=" << st.inlinedCallees << " pic=" << st.picSites << ")\n";
}

void TestArrayLicmAndRefcountElisionEdgeCases() {
    const char* kCode = R"(
        class Node {
            int v = 0;
            int Step(int d) { v += d; return v; }
        }
        class N1 : Node { int Step(int d) override { v += d + 1; return v; } }
        class N2 : Node { int Step(int d) override { v += d + 2; return v; } }
        class N3 : Node { int Step(int d) override { v += d + 3; return v; } }
        class N4 : Node { int Step(int d) override { v += d + 4; return v; } }
        array<Node@> g_nodes;
        class N5Resizer : Node {
            int Step(int d) override {
                g_nodes.resize(1);
                v += d + 100;
                return v;
            }
        }
        int g_dtorCount = 0;
        class DtorObj {
            int id = 0;
            DtorObj(int i) { id = i; }
            ~DtorObj() { g_dtorCount += id; }
        }
        int TestEmptyZeroTrip() {
            array<int> ei;
            array<Node@> en;
            int s = 0;
            for (uint i = 0; i < ei.length(); ++i) { s += ei[i]; }
            for (uint i = 0; i < en.length(); ++i) { s += en[i].Step(1); }
            return s;
        }
        int TestResizeOnFifthType() {
            g_nodes.resize(0);
            g_nodes.insertLast(N1());
            g_nodes.insertLast(N2());
            g_nodes.insertLast(N3());
            g_nodes.insertLast(N4());
            g_nodes.insertLast(N5Resizer());
            int s = 0;
            for (uint i = 0; i < g_nodes.length(); ++i) {
                s += g_nodes[i].Step(2);
            }
            return s * 10 + int(g_nodes.length());
        }
        int TestResizeAliasBoundsThrow() {
            array<int> a = {1, 2, 3, 4};
            array<int>@ alias = a;
            int s = 0;
            for (int i = 0; i < 4; ++i) {
                if (i == 1) alias.resize(2);
                s += a[i];
            }
            return s;
        }
        int TestHoistedArrayOob(int n) {
            array<int> b = {10, 20, 30};
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += b[i];
            }
            return s;
        }
        array<int> g_nums;
        class NonInlineResizer {
            int Mutate(int step, int grow) {
                if (step == 1) {
                    if (grow != 0) {
                        g_nums.resize(10000);
                        g_nums[2] = 777;
                        g_nums[3] = 888;
                    } else {
                        g_nums.resize(1);
                    }
                }
                return 1;
            }
        }
        int TestCallIntfHoistedArrayResize(int grow) {
            g_nums.resize(4);
            g_nums[0] = 10;
            g_nums[1] = 20;
            g_nums[2] = 30;
            g_nums[3] = 40;
            NonInlineResizer@ r = NonInlineResizer();
            int s = 0;
            for (int i = 0; i < 4; ++i) {
                s += g_nums[i];
                s += r.Mutate(i, grow);
            }
            return s;
        }
        int BoolBranchToHoistedLoop(bool flag, int n) {
            array<int> a = {10, 20, 30};
            int i = 0;
            int s = 0;
            if (flag) {
                s = 99;
            } else {
                while (i < n) {
                    s += a[i];
                    ++i;
                }
            }
            return s;
        }
        int SwitchToHoistedLoop(int k, int n) {
            array<int> a = {11, 22, 33};
            int i = 0;
            int s = 0;
            switch (k) {
                case 0:
                    while (i < n) {
                        s += a[i];
                        ++i;
                    }
                    break;
                case 1:
                    s = 55;
                    break;
                case 2:
                    s = 77;
                    break;
                default:
                    s = -1;
                    break;
            }
            return s;
        }
        int TestRefSelfAssignAndDtor() {
            g_dtorCount = 0;
            DtorObj@ a = DtorObj(7);
            DtorObj@ b = a;
            @a = a;
            int before = g_dtorCount;
            @a = null;
            int mid = g_dtorCount;
            @b = null;
            return before * 100 + mid * 10 + g_dtorCount;
        }
    )";
    Stage17Env env0(JitMode::Off);
    Stage17Env env2(JitMode::MaxPerf);
    Stage17Env env3(JitMode::AdaptiveAuto);
    asIScriptModule* m0 = env0.BuildModule("s18_alicm", kCode);
    asIScriptModule* m2 = env2.BuildModule("s18_alicm", kCode);
    asIScriptModule* m3 = env3.BuildModule("s18_alicm", kCode);
    auto runI = [](Stage17Env& env, asIScriptModule* m, const char* fnName, ExecutionStatus& outSt) -> int {
        int val = 0;
        asIScriptFunction* fn = m->GetFunctionByName(fnName);
        outSt = env.pool
                    .ExecuteFunction(*fn, 1, false, nullptr,
                                     [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); })
                    .status;
        return val;
    };
    ExecutionStatus s0, s2;
    const int e0 = runI(env0, m0, "TestEmptyZeroTrip", s0);
    const int e2 = runI(env2, m2, "TestEmptyZeroTrip", s2);
    Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && e0 == 0 && e2 == 0, "TestEmptyZeroTrip mismatch");
    const int r0 = runI(env0, m0, "TestResizeOnFifthType", s0);
    const int r2 = runI(env2, m2, "TestResizeOnFifthType", s2);
    Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && r0 == r2, "TestResizeOnFifthType mismatch");
    runI(env0, m0, "TestResizeAliasBoundsThrow", s0);
    runI(env2, m2, "TestResizeAliasBoundsThrow", s2);
    Require(s0 == ExecutionStatus::Exception && s2 == ExecutionStatus::Exception,
            "TestResizeAliasBoundsThrow must throw on both M0 and M2");
    {
        auto runOob = [](Stage17Env& env, asIScriptModule* m, int n, ExecutionStatus& outSt) -> int {
            int val = 0;
            asIScriptFunction* fn = m->GetFunctionByName("TestHoistedArrayOob");
            outSt = env.pool
                        .ExecuteFunction(
                            *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(n)); },
                            [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); })
                        .status;
            return val;
        };
        const int o0 = runOob(env0, m0, 3, s0);
        const int o2 = runOob(env2, m2, 3, s2);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && o0 == 60 && o2 == 60,
                "TestHoistedArrayOob(3) mismatch");
        runOob(env0, m0, 5, s0);
        runOob(env2, m2, 5, s2);
        Require(s0 == ExecutionStatus::Exception && s2 == ExecutionStatus::Exception,
                "TestHoistedArrayOob(5) must throw on both M0 and M2");
    }
    {
        auto runInt1 = [](Stage17Env& env, asIScriptModule* m, const char* fnName, int a0,
                          ExecutionStatus& outSt) -> int {
            int val = 0;
            asIScriptFunction* fn = m->GetFunctionByName(fnName);
            outSt = env.pool
                        .ExecuteFunction(
                            *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(a0)); },
                            [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); })
                        .status;
            return val;
        };
        auto runInt2 = [](Stage17Env& env, asIScriptModule* m, const char* fnName, int a0, int a1,
                          ExecutionStatus& outSt) -> int {
            int val = 0;
            asIScriptFunction* fn = m->GetFunctionByName(fnName);
            outSt = env.pool
                        .ExecuteFunction(
                            *fn, 1, false,
                            [&](asIScriptContext& c) {
                                c.SetArgDWord(0, static_cast<asDWORD>(a0));
                                c.SetArgDWord(1, static_cast<asDWORD>(a1));
                            },
                            [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); })
                        .status;
            return val;
        };
        auto runBoolInt = [](Stage17Env& env, asIScriptModule* m, const char* fnName, bool a0, int a1,
                             ExecutionStatus& outSt) -> int {
            int val = 0;
            asIScriptFunction* fn = m->GetFunctionByName(fnName);
            outSt = env.pool
                        .ExecuteFunction(
                            *fn, 1, false,
                            [&](asIScriptContext& c) {
                                c.SetArgByte(0, a0 ? 1u : 0u);
                                c.SetArgDWord(1, static_cast<asDWORD>(a1));
                            },
                            [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); })
                        .status;
            return val;
        };
        auto funcHasOpcode = [](asIScriptFunction* fn, asEBCInstr target) -> bool {
            if (fn == nullptr) {
                return false;
            }
            asUINT bcLen = 0;
            asDWORD* bc = fn->GetByteCode(&bcLen);
            if (bc == nullptr) {
                return false;
            }
            for (asUINT pos = 0; pos < bcLen;) {
                const asEBCInstr op = static_cast<asEBCInstr>(*reinterpret_cast<const asBYTE*>(bc + pos));
                if (op == target) {
                    return true;
                }
                const int sz = asBCTypeSize[asBCInfo[op].type];
                if (sz <= 0) {
                    break;
                }
                pos += static_cast<asUINT>(sz);
            }
            return false;
        };
        Require(funcHasOpcode(m2->GetFunctionByName("SwitchToHoistedLoop"), asBC_JMPP),
                "SwitchToHoistedLoop must emit asBC_JMPP");
        const std::size_t beforeGrowPromo = env3.jit.GetStats().autoPromotions;
        for (int w = 0; w < 30; ++w) {
            ExecutionStatus sw;
            Require(runInt1(env3, m3, "TestCallIntfHoistedArrayResize", 1, sw) == 1699 && sw == ExecutionStatus::Ok,
                    "M3 warmup grow resize mismatch");
            env3.jit.NotifyFrameBoundary();
        }
        Require(env3.jit.GetStats().autoPromotions >= beforeGrowPromo + 2,
                "M3 warmup must promote TestCallIntfHoistedArrayResize and its callee");
        const std::size_t beforeBoolPromo = env3.jit.GetStats().autoPromotions;
        const std::size_t beforeBoolHoisted = env3.jit.GetStats().hoistedGuards;
        for (int w = 0; w < 30; ++w) {
            ExecutionStatus sw;
            Require(runBoolInt(env3, m3, "BoolBranchToHoistedLoop", false, 3, sw) == 60 && sw == ExecutionStatus::Ok,
                    "M3 warmup BoolBranchToHoistedLoop mismatch");
            env3.jit.NotifyFrameBoundary();
        }
        Require(env3.jit.GetStats().autoPromotions >= beforeBoolPromo + 1,
                "M3 warmup must promote BoolBranchToHoistedLoop");
        Require(env3.jit.GetStats().hoistedGuards >= beforeBoolHoisted + 1,
                "M3 warmup must hoist BoolBranchToHoistedLoop");
        const std::size_t beforeSwitchPromo = env3.jit.GetStats().autoPromotions;
        const std::size_t beforeSwitchHoisted = env3.jit.GetStats().hoistedGuards;
        for (int w = 0; w < 40; ++w) {
            ExecutionStatus sw;
            Require(runInt2(env3, m3, "SwitchToHoistedLoop", 0, 3, sw) == 66 && sw == ExecutionStatus::Ok,
                    "M3 warmup SwitchToHoistedLoop mismatch");
            env3.jit.NotifyFrameBoundary();
        }
        Require(env3.jit.GetStats().autoPromotions >= beforeSwitchPromo + 1,
                "M3 warmup must promote SwitchToHoistedLoop");
        Require(env3.jit.GetStats().hoistedGuards >= beforeSwitchHoisted + 1,
                "M3 warmup must hoist SwitchToHoistedLoop");
        ExecutionStatus s3;
        const int g0 = runInt1(env0, m0, "TestCallIntfHoistedArrayResize", 1, s0);
        const int g2 = runInt1(env2, m2, "TestCallIntfHoistedArrayResize", 1, s2);
        const int g3 = runInt1(env3, m3, "TestCallIntfHoistedArrayResize", 1, s3);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && s3 == ExecutionStatus::Ok && g0 == 1699 &&
                    g2 == 1699 && g3 == 1699,
                "TestCallIntfHoistedArrayResize(grow) mismatch");
        runInt1(env0, m0, "TestCallIntfHoistedArrayResize", 0, s0);
        runInt1(env2, m2, "TestCallIntfHoistedArrayResize", 0, s2);
        runInt1(env3, m3, "TestCallIntfHoistedArrayResize", 0, s3);
        Require(s0 == ExecutionStatus::Exception && s2 == ExecutionStatus::Exception &&
                    s3 == ExecutionStatus::Exception,
                "TestCallIntfHoistedArrayResize(shrink) must throw on M0/M2/M3");
        const int b0 = runBoolInt(env0, m0, "BoolBranchToHoistedLoop", false, 3, s0);
        const int b2 = runBoolInt(env2, m2, "BoolBranchToHoistedLoop", false, 3, s2);
        const int b3 = runBoolInt(env3, m3, "BoolBranchToHoistedLoop", false, 3, s3);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && s3 == ExecutionStatus::Ok && b0 == 60 &&
                    b2 == 60 && b3 == 60,
                "BoolBranchToHoistedLoop mismatch");
        const int w0 = runInt2(env0, m0, "SwitchToHoistedLoop", 0, 3, s0);
        const int w2 = runInt2(env2, m2, "SwitchToHoistedLoop", 0, 3, s2);
        const int w3 = runInt2(env3, m3, "SwitchToHoistedLoop", 0, 3, s3);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && s3 == ExecutionStatus::Ok && w0 == 66 &&
                    w2 == 66 && w3 == 66,
                "SwitchToHoistedLoop mismatch");
        const int w2_0 = runInt2(env0, m0, "SwitchToHoistedLoop", 2, 3, s0);
        const int w2_2 = runInt2(env2, m2, "SwitchToHoistedLoop", 2, 3, s2);
        const int w2_3 = runInt2(env3, m3, "SwitchToHoistedLoop", 2, 3, s3);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && s3 == ExecutionStatus::Ok && w2_0 == 77 &&
                    w2_2 == 77 && w2_3 == 77,
                "SwitchToHoistedLoop(case 2) mismatch");
        const int wd_0 = runInt2(env0, m0, "SwitchToHoistedLoop", 99, 3, s0);
        const int wd_2 = runInt2(env2, m2, "SwitchToHoistedLoop", 99, 3, s2);
        const int wd_3 = runInt2(env3, m3, "SwitchToHoistedLoop", 99, 3, s3);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && s3 == ExecutionStatus::Ok && wd_0 == -1 &&
                    wd_2 == -1 && wd_3 == -1,
                "SwitchToHoistedLoop(default) mismatch");
    }
    const int d0 = runI(env0, m0, "TestRefSelfAssignAndDtor", s0);
    const int d2 = runI(env2, m2, "TestRefSelfAssignAndDtor", s2);
    Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && d0 == d2 && d2 == 7,
            "TestRefSelfAssignAndDtor mismatch");
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
    {
        const char* kSelfRc1 = R"(
            int g_rc1Dtor = 0;
            class Rc1Obj {
                int id = 0;
                Rc1Obj(int i) { id = i; }
                ~Rc1Obj() { g_rc1Dtor += id; }
            }
            int RunSelfAssignRc1() {
                g_rc1Dtor = 0;
                Rc1Obj@ a = Rc1Obj(9);
                @a = a;
                int before = g_rc1Dtor;
                @a = null;
                return before * 100 + g_rc1Dtor;
            }
        )";
        asIScriptModule* pm0 = env0.BuildModule("s18_rc1", kSelfRc1);
        asIScriptModule* pm2 = env2.BuildModule("s18_rc1", kSelfRc1);
        const int p0 = runI(env0, pm0, "RunSelfAssignRc1", s0);
        const int p2 = runI(env2, pm2, "RunSelfAssignRc1", s2);
        Require(s0 == ExecutionStatus::Ok && s2 == ExecutionStatus::Ok && p0 == p2 && p2 == 9,
                "RunSelfAssignRc1 mismatch");
    }
#endif
    std::cout << "[stage18] TestArrayLicmAndRefcountElisionEdgeCases PASS (fifth=" << r2 << " dtor=" << d2 << ")\n";
}

} // namespace hl::scripting::tests::stage17_stress

int main(int argc, char** argv) {
    using namespace hl::scripting::tests::stage17_stress;
    std::cout << std::unitbuf;
    InitTargets();
    TestCallIntfSpeculativeGuardSubclass();
    TestCallIntfInlineCrossModuleReload();
    TestPolyInlineFiveTypesAndInterface();
    TestArrayLicmAndRefcountElisionEdgeCases();
    TestSelectiveNativeSyncAliasing();
    TestPreparedFastCallLeafAndNonLeaf();
    bool runBench = false;
    BenchOptions opt;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--bench") {
            runBench = true;
        } else if (arg == "--aa-check") {
            opt.aaCheck = true;
        } else if (arg == "--rounds" && i + 1 < argc) {
            opt.rounds = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--seed" && i + 1 < argc) {
            opt.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "--json" && i + 1 < argc) {
            opt.jsonPath = argv[++i];
        }
    }
    if (runBench) {
        std::cout << "[stage17][harness] rounds=" << opt.rounds << " seed=" << opt.seed
                  << " aa=" << (opt.aaCheck ? 1 : 0) << "\n";
        RunStressA(opt);
        RunStressB(opt);
        RunStressC(opt);
        RunStressD(opt);
        if (!opt.jsonPath.empty()) {
            std::ofstream out(opt.jsonPath);
            if (out.is_open()) {
                out << "{\n\"rounds\":" << opt.rounds << ",\"seed\":" << opt.seed << ",\"cases\":[\n"
                    << g_rawJsonLines << "\n]}\n";
            }
        }
    }
    std::cout << "[stage17_stress_bench] ALL TESTS PASSED\n";
    return 0;
}
