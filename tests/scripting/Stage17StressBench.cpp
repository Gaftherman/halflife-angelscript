#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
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
        pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off, mode == JitMode::SafeFast);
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
            AliasedPair p;
            p.a = 7;
            p.b = 1.5f;
            int localKeep = 13;
            float localFloat = 2.5f;
            float acc = 0.0f;
            for (int i = 0; i < n; ++i) {
                AliasedPair nextP;
                MutateAliasedPair(p, i & 7, nextP);
                p = nextP;
                localKeep += 3;
                localFloat += 0.5f;
                acc += float(p.a) * 0.01f + p.b + float(localKeep) * 0.1f + localFloat + pev.health * 0.001f;
            }
            return acc;
        }
    )";

    auto run = [&](JitMode mode, float& outVal) {
        Stage17Env env(mode);
        env.vars.health = 80.0f;
        asIScriptModule* mod = env.BuildModule("s17_alias", kCode);
        asIScriptFunction* fn = mod->GetFunctionByName("TestAlias");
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

struct CppThinkEnt {
    float val = 0.0f;
    virtual ~CppThinkEnt() = default;
    HL_S17_NOINLINE virtual void Think() noexcept {
        val += 1.0f;
    }
};

HL_S17_NOINLINE float CppClientFrame() noexcept {
    const float v = g_clientDt * static_cast<float>(g_clientFrame & 7);
    g_clientAccum += v;
    return v;
}

void RunStressA() {
    constexpr int kEntities = 1000;
    constexpr int kTicks = 100;
    constexpr float kDt = 0.01f;

    std::vector<CppEntBase*> cppEnts;
    cppEnts.reserve(kEntities);
    for (int i = 0; i < kEntities; ++i) {
        CppEntBase* e = nullptr;
        switch (i & 3) {
        case 0:
            e = new CppEntA();
            break;
        case 1:
            e = new CppEntB();
            break;
        case 2:
            e = new CppEntC();
            break;
        default:
            e = new CppEntD();
            break;
        }
        e->origin = {static_cast<float>(i % 17), static_cast<float>(i % 13), static_cast<float>(i % 7)};
        e->velocity = {0.5f, 0.25f, 0.125f};
        e->health = 100.0f + static_cast<float>(i & 15);
        e->mult = 1.0f + static_cast<float>(i & 3) * 0.25f;
        cppEnts.push_back(e);
    }
    const auto ct0 = std::chrono::steady_clock::now();
    float cppSum = 0.0f;
    for (int t = 0; t < kTicks; ++t) {
        for (int i = 0; i < kEntities; ++i) {
            cppSum += cppEnts[static_cast<std::size_t>(i)]->Tick(kDt);
        }
    }
    const auto ct1 = std::chrono::steady_clock::now();
    const double cppNs = std::chrono::duration<double, std::nano>(ct1 - ct0).count() / (kEntities * kTicks);
    for (CppEntBase* e : cppEnts) {
        delete e;
    }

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
    )";

    auto runAs = [&](JitMode mode, double& outNs, float& outSum) {
        Stage17Env env(mode);
        asIScriptModule* mod = env.BuildModule("s17_sa", kCode);
        asIScriptFunction* initFn = mod->GetFunctionByName("InitEnts");
        asIScriptFunction* runFn = mod->GetFunctionByName("RunTicks");
        auto ir1 =
            env.pool.ExecuteFunction(*initFn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, kEntities); });
        Require(ir1.status == ExecutionStatus::Ok,
                "StressA init1 failed mode=" + std::to_string(static_cast<int>(mode)) + ": " + ir1.diagnostic);
        // Warmup so Tier 2 compiles cleanly before timing.
        auto wr = env.pool.ExecuteFunction(*runFn, 1, false, [&](asIScriptContext& c) {
            c.SetArgDWord(0, 1);
            c.SetArgFloat(1, kDt);
        });
        Require(wr.status == ExecutionStatus::Ok,
                "StressA warmup failed mode=" + std::to_string(static_cast<int>(mode)) + ": " + wr.diagnostic);
        auto ir2 =
            env.pool.ExecuteFunction(*initFn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, kEntities); });
        Require(ir2.status == ExecutionStatus::Ok,
                "StressA init2 failed mode=" + std::to_string(static_cast<int>(mode)) + ": " + ir2.diagnostic);
        const auto s0 = std::chrono::steady_clock::now();
        auto r = env.pool.ExecuteFunction(
            *runFn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgDWord(0, kTicks);
                c.SetArgFloat(1, kDt);
            },
            [&](asIScriptContext& c) { outSum = c.GetReturnFloat(); });
        const auto s1 = std::chrono::steady_clock::now();
        Require(r.status == ExecutionStatus::Ok,
                "StressA failed mode=" + std::to_string(static_cast<int>(mode)) + ": " + r.diagnostic);
        outNs = std::chrono::duration<double, std::nano>(s1 - s0).count() / (kEntities * kTicks);
    };

    double vmNs = 0, m1Ns = 0, m2Ns = 0;
    float vmSum = 0, m1Sum = 0, m2Sum = 0;
    runAs(JitMode::Off, vmNs, vmSum);
    runAs(JitMode::SafeFast, m1Ns, m1Sum);
    runAs(JitMode::MaxPerf, m2Ns, m2Sum);
    Require(ApproxEq(cppSum, vmSum, 1e-3), "StressA VM vs C++ mismatch");
    Require(ApproxEq(cppSum, m1Sum, 1e-3), "StressA Mode1 vs C++ mismatch");
    Require(ApproxEq(cppSum, m2Sum, 1e-3), "StressA Mode2 vs C++ mismatch");
    std::cout << "[stage17][stressA_het_ent] cpp=" << cppNs << "ns vm=" << vmNs << "ns m1=" << m1Ns << "ns m2=" << m2Ns
              << "ns (m2/cpp=" << (m2Ns / cppNs) << "x sum=" << m2Sum << ")\n";
}

void RunStressB() {
    constexpr int kBursts = 10000;
    const auto ct0 = std::chrono::steady_clock::now();
    float cppSum = 0.0f;
    for (int i = 0; i < kBursts; ++i) {
        const Vec3Value start{0.0f, static_cast<float>((i & 15) * 6 - 45), 24.0f};
        const Vec3Value end{320.0f, static_cast<float>((i % 13) * 8 - 48), 24.0f};
        TraceOut tr;
        RayTraceTargets(start, end, tr);
        cppSum += tr.frac + static_cast<float>(tr.hitIdx + 1) * 0.01f;
    }
    const auto ct1 = std::chrono::steady_clock::now();
    const double cppNs = std::chrono::duration<double, std::nano>(ct1 - ct0).count() / kBursts;

    const char* kCode = R"(
        float RunBursts(int count) {
            float acc = 0.0f;
            TraceOut tr;
            for (int i = 0; i < count; ++i) {
                Vector start(0.0f, float((i & 15) * 6 - 45), 24.0f);
                Vector end(320.0f, float((i % 13) * 8 - 48), 24.0f);
                RayTraceTargets(start, end, tr);
                acc += tr.frac + float(tr.hitIdx + 1) * 0.01f;
            }
            return acc;
        }
    )";

    auto runAs = [&](JitMode mode, double& outNs, float& outSum) {
        Stage17Env env(mode);
        asIScriptModule* mod = env.BuildModule("s17_sb", kCode);
        asIScriptFunction* fn = mod->GetFunctionByName("RunBursts");
        env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); });
        const auto s0 = std::chrono::steady_clock::now();
        auto r = env.pool.ExecuteFunction(
            *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, kBursts); },
            [&](asIScriptContext& c) { outSum = c.GetReturnFloat(); });
        const auto s1 = std::chrono::steady_clock::now();
        Require(r.status == ExecutionStatus::Ok, "StressB failed: " + r.diagnostic);
        outNs = std::chrono::duration<double, std::nano>(s1 - s0).count() / kBursts;
    };

    double vmNs = 0, m1Ns = 0, m2Ns = 0;
    float vmSum = 0, m1Sum = 0, m2Sum = 0;
    runAs(JitMode::Off, vmNs, vmSum);
    runAs(JitMode::SafeFast, m1Ns, m1Sum);
    runAs(JitMode::MaxPerf, m2Ns, m2Sum);
    Require(ApproxEq(cppSum, vmSum, 1e-4) && ApproxEq(cppSum, m1Sum, 1e-4) && ApproxEq(cppSum, m2Sum, 1e-4),
            "StressB checksum mismatch");
    std::cout << "[stage17][stressB_ray_aabb] cpp=" << cppNs << "ns vm=" << vmNs << "ns m1=" << m1Ns << "ns m2=" << m2Ns
              << "ns (m2/cpp=" << (m2Ns / cppNs) << "x sum=" << m2Sum << ")\n";
}

void RunStressC() {
    constexpr int kFrames = 2000;
    g_clientAccum = 0.0f;
    g_clientDt = 0.016f;
    const auto ct0 = std::chrono::steady_clock::now();
    for (int f = 0; f < kFrames; ++f) {
        g_clientFrame = f;
        CppClientFrame();
    }
    const auto ct1 = std::chrono::steady_clock::now();
    const float cppSum = g_clientAccum;
    const double cppNs = std::chrono::duration<double, std::nano>(ct1 - ct0).count() / kFrames;

    const char* kCode = R"(
        void ClientFrame() {
            ClientAccumAdd(ClientGetDt() * float(ClientGetFrame() & 7));
        }
    )";

    auto runAs = [&](JitMode mode, double& outNs, float& outSum) {
        Stage17Env env(mode);
        asIScriptModule* mod = env.BuildModule("s17_sc", kCode);
        asIScriptFunction* fn = mod->GetFunctionByName("ClientFrame");
        g_clientAccum = 0.0f;
        for (int w = 0; w < 32; ++w) {
            g_clientFrame = w;
            Require(env.pool.ExecuteVoidNoArgFast(*fn, nullptr, 1) == ExecutionStatus::Ok, "StressC warmup failed");
        }
        g_clientAccum = 0.0f;
        const auto s0 = std::chrono::steady_clock::now();
        for (int f = 0; f < kFrames; ++f) {
            g_clientFrame = f;
            Require(env.pool.ExecuteVoidNoArgFast(*fn, nullptr, 1) == ExecutionStatus::Ok, "StressC failed");
        }
        const auto s1 = std::chrono::steady_clock::now();
        outSum = g_clientAccum;
        outNs = std::chrono::duration<double, std::nano>(s1 - s0).count() / kFrames;
    };

    double vmNs = 0, m1Ns = 0, m2Ns = 0;
    float vmSum = 0, m1Sum = 0, m2Sum = 0;
    runAs(JitMode::Off, vmNs, vmSum);
    runAs(JitMode::SafeFast, m1Ns, m1Sum);
    runAs(JitMode::MaxPerf, m2Ns, m2Sum);
    Require(ApproxEq(cppSum, vmSum, 1e-4) && ApproxEq(cppSum, m1Sum, 1e-4) && ApproxEq(cppSum, m2Sum, 1e-4),
            "StressC checksum mismatch");
    std::cout << "[stage17][stressC_client_frame] cpp=" << cppNs << "ns vm=" << vmNs << "ns m1=" << m1Ns
              << "ns m2=" << m2Ns << "ns (m2/cpp=" << (m2Ns / cppNs) << "x sum=" << m2Sum << ")\n";
}

void RunStressD() {
    constexpr int kEnts = 500;
    constexpr int kCalls = 50000;
    std::vector<CppThinkEnt> cppEnts(kEnts);
    const auto ct0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kCalls; ++i) {
        cppEnts[static_cast<std::size_t>(i % kEnts)].Think();
    }
    const auto ct1 = std::chrono::steady_clock::now();
    float cppSum = 0.0f;
    for (const auto& e : cppEnts) {
        cppSum += e.val;
    }
    const double cppNs = std::chrono::duration<double, std::nano>(ct1 - ct0).count() / kCalls;

    const char* kCode = R"(
        class ThinkEnt {
            float val;
            void Think() { val += 1.0f; }
        }
        ThinkEnt@ MakeThink() { return ThinkEnt(); }
        float GetVal(ThinkEnt@ e) { return e.val; }
    )";

    auto runAs = [&](JitMode mode, double& outNs, float& outSum) {
        Stage17Env env(mode);
        asIScriptModule* mod = env.BuildModule("s17_sd", kCode);
        asIScriptFunction* mk = mod->GetFunctionByName("MakeThink");
        asIScriptFunction* gv = mod->GetFunctionByName("GetVal");
        asITypeInfo* ti = mod->GetTypeInfoByName("ThinkEnt");
        asIScriptFunction* thinkFn = ti->GetMethodByName("Think");
        std::vector<asIScriptObject*> objs(kEnts, nullptr);
        for (int i = 0; i < kEnts; ++i) {
            env.pool.ExecuteFunction(*mk, 1, false, {}, [&](asIScriptContext& c) {
                objs[static_cast<std::size_t>(i)] = static_cast<asIScriptObject*>(c.GetReturnObject());
                objs[static_cast<std::size_t>(i)]->AddRef();
            });
        }
        for (int w = 0; w < 32; ++w) {
            env.pool.ExecuteVoidNoArgFast(*thinkFn, objs[0], 1);
        }
        // Reset entity 0 counter before timed run.
        asIScriptObject* resetObj = nullptr;
        env.pool.ExecuteFunction(*mk, 1, false, {}, [&](asIScriptContext& c) {
            resetObj = static_cast<asIScriptObject*>(c.GetReturnObject());
            resetObj->AddRef();
        });
        objs[0]->Release();
        objs[0] = resetObj;

        const auto s0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kCalls; ++i) {
            Require(env.pool.ExecuteVoidNoArgFast(*thinkFn, objs[static_cast<std::size_t>(i % kEnts)], 1) ==
                        ExecutionStatus::Ok,
                    "StressD Think failed");
        }
        const auto s1 = std::chrono::steady_clock::now();
        float total = 0.0f;
        for (int i = 0; i < kEnts; ++i) {
            float v = 0.0f;
            env.pool.ExecuteFunction(
                *gv, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, objs[i]); },
                [&](asIScriptContext& c) { v = c.GetReturnFloat(); });
            total += v;
            objs[static_cast<std::size_t>(i)]->Release();
        }
        outSum = total;
        outNs = std::chrono::duration<double, std::nano>(s1 - s0).count() / kCalls;
    };

    double vmNs = 0, m1Ns = 0, m2Ns = 0;
    float vmSum = 0, m1Sum = 0, m2Sum = 0;
    runAs(JitMode::Off, vmNs, vmSum);
    runAs(JitMode::SafeFast, m1Ns, m1Sum);
    runAs(JitMode::MaxPerf, m2Ns, m2Sum);
    Require(ApproxEq(cppSum, vmSum, 1e-4) && ApproxEq(cppSum, m1Sum, 1e-4) && ApproxEq(cppSum, m2Sum, 1e-4),
            "StressD checksum mismatch");
    std::cout << "[stage17][stressD_think_500] cpp=" << cppNs << "ns vm=" << vmNs << "ns m1=" << m1Ns
              << "ns m2=" << m2Ns << "ns (m2/cpp=" << (m2Ns / cppNs) << "x sum=" << m2Sum << ")\n";
}

} // namespace hl::scripting::tests::stage17_stress

int main(int argc, char** argv) {
    using namespace hl::scripting::tests::stage17_stress;
    InitTargets();
    TestCallIntfSpeculativeGuardSubclass();
    TestCallIntfInlineCrossModuleReload();
    TestSelectiveNativeSyncAliasing();
    TestPreparedFastCallLeafAndNonLeaf();
    bool runBench = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--bench") {
            runBench = true;
        }
    }
    if (runBench) {
        RunStressA();
        RunStressB();
        RunStressC();
        RunStressD();
    }
    std::cout << "[stage17_stress_bench] ALL TESTS PASSED\n";
    return 0;
}
