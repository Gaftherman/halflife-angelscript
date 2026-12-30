#include <climits>
#include <cmath>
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
#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/FastCallBridge.h"
#include "scripting/jit/JitCpuFeatures.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting::tests::stage19_observer {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage19_observer_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

class NullHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage19_observer][err] " << m << "\n";
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "test";
    }
    float GetTime() const noexcept override {
        return 10.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 64;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 500;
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

struct ObsVars {
    float health = 0.0f;
};

struct ObsVarsWrap {
    ObsVars* rawPtr = nullptr;
    const std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 0;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 0;
    const std::uint8_t* isLoadingPtr = nullptr;
    int refCount = 1;

    void AddRef() noexcept {
        ++refCount;
    }
    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
    bool IsValid() const noexcept {
        return rawPtr != nullptr && (liveEpochPtr == nullptr || *liveEpochPtr == cachedEpoch) &&
               (liveFreePtr == nullptr || *liveFreePtr == 0) &&
               (liveSerialPtr == nullptr || *liveSerialPtr == cachedSerial) &&
               (isLoadingPtr == nullptr || *isLoadingPtr == 0);
    }
    float GetHealth() const noexcept {
        if (!IsValid()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return 0.0f;
        }
        return rawPtr->health;
    }
    void SetHealth(float v) noexcept {
        if (!IsValid()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return;
        }
        rawPtr->health = v;
    }
};

struct ObsEnv {
    NullHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;

    void Init(JitMode mode, bool useSsa = false, bool ssaAuto = false, bool allowAvx2 = true,
              const JitIntrinsicDescriptors* customDesc = nullptr, std::uint64_t budgetSteps = 5000000ULL,
              bool forcePoll = false) {
        engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        Require(engine != nullptr, "create engine");
        RegisterStdString(engine);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath");
        BudgetConfig cfg;
        cfg.budgetMs = 2000;
        cfg.budgetSteps = budgetSteps;
        Require(pool.Attach(*engine, host, cfg, err), "pool attach");
        JitIntrinsicDescriptors desc;
        const JitIntrinsicDescriptors* descPtr = customDesc;
        if (descPtr == nullptr) {
            FillVec3JitDescriptors(desc.vec3, desc.podCtors);
            FillMathJitDescriptors(desc.mathIntrinsics);
            descPtr = &desc;
        }
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.useSsaTier2 = useSsa;
        opts.ssaAutoProfitable = ssaAuto;
        opts.allowAvx2 = allowAvx2;
        if (forcePoll) {
            opts.ignoreSuspend = false;
            opts.backedgeSuspendPoll = true;
            opts.backedgePollStride = 256;
        }
        Require(jit.Attach(*engine, opts, err, descPtr), "jit attach");
        pool.SetFastJitPolicy(mode != JitMode::Off, mode != JitMode::MaxPerf || forcePoll);
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }

    jit::AsmJitCompiler* Compiler() const noexcept {
        return static_cast<jit::AsmJitCompiler*>(engine->GetJITCompiler());
    }

    void Shutdown() {
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        if (engine != nullptr) {
            engine->ShutDownAndRelease();
            engine = nullptr;
        }
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }
};

std::size_t CountEvents(const std::vector<jit::JitExecEvent>& evs, jit::JitExecEventKind kind,
                        asIScriptFunction* fn = nullptr, jit::JitExecRoute route = jit::JitExecRoute::None,
                        jit::JitIsaKind isa = jit::JitIsaKind::None,
                        jit::JitFallbackReason reason = jit::JitFallbackReason::None) {
    std::size_t n = 0;
    for (const auto& e : evs) {
        if (e.kind != kind) {
            continue;
        }
        if (fn != nullptr && e.func != fn) {
            continue;
        }
        if (route != jit::JitExecRoute::None && e.route != route) {
            continue;
        }
        if (isa != jit::JitIsaKind::None && e.isa != isa) {
            continue;
        }
        if (reason != jit::JitFallbackReason::None && e.reason != reason) {
            continue;
        }
        ++n;
    }
    return n;
}

void TestM28_Tier1ByFuncStateAndReachability() {
    const char* calleeSrc = R"as(
shared interface ICallee { int Compute(int x); }
class LeafCallee : ICallee { int Compute(int x) { return x * 3 + 7; } }
ICallee@ MakeCallee() { return LeafCallee(); }
)as";
    const char* callerSrc = R"as(
shared interface ICallee { int Compute(int x); }
ICallee@ g_obsCallee;
void SetObsCallee(ICallee@ c) { @g_obsCallee = c; }
int RunCaller(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += g_obsCallee.Compute(i);
    }
    return sum;
}
)as";
    // SafeFast with poly-inline enabled must leave zero registered JIT pointer after Tier 2 invalidation.
    {
        ObsEnv env;
        env.engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterStdString(env.engine);
        RegisterScriptArray(env.engine, true);
        std::string err;
        BudgetConfig cfg;
        cfg.budgetMs = 2000;
        cfg.budgetSteps = 5000000ULL;
        Require(env.pool.Attach(*env.engine, env.host, cfg, err), "m28 pool");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::SafeFast);
        opts.enablePolyInline = true;
        opts.adaptiveAuto = false;
        opts.enableTieredOsr = true;
        Require(env.jit.Attach(*env.engine, opts, err, nullptr), "m28 jit");
        env.pool.SetFastJitPolicy(true, true);
        asIScriptModule* mCallee = env.engine->GetModule("callee", asGM_ALWAYS_CREATE);
        Require(mCallee->AddScriptSection("callee.as", calleeSrc) >= 0 && mCallee->Build() >= 0, "m28 callee");
        asIScriptModule* mCaller = env.engine->GetModule("caller", asGM_ALWAYS_CREATE);
        Require(mCaller->AddScriptSection("caller.as", callerSrc) >= 0 && mCaller->Build() >= 0, "m28 caller");
        auto* makeFn = mCallee->GetFunctionByDecl("ICallee@ MakeCallee()");
        auto* setFn = mCaller->GetFunctionByDecl("void SetObsCallee(ICallee@)");
        auto* runFn = mCaller->GetFunctionByDecl("int RunCaller(int)");
        asIScriptObject* obj = nullptr;
        env.pool.ExecuteFunction(*makeFn, 1, false, {}, [&](asIScriptContext& c) {
            obj = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (obj != nullptr) {
                obj->AddRef();
            }
        });
        Require(obj != nullptr, "m28 obj");
        env.pool.ExecuteFunction(*setFn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj); });
        for (int i = 0; i < 40; ++i) {
            Require(
                env.pool.ExecuteFunction(*runFn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 200); }).status ==
                    ExecutionStatus::Ok,
                "m28 warm");
        }
        const auto preSnap = env.Compiler()->QueryFunctionJitState(runFn);
        Require(preSnap.activeTier == 2 && preSnap.rawJitPtrRegistered && env.jit.GetStats().inlinedCallees >= 1,
                "m28 expected Tier 2 with poly-inlined callee before discard");

        env.pool.ExecuteFunction(*setFn, 1, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); });
        obj->Release();
        env.engine->DiscardModule("callee");
        env.engine->GarbageCollect(asGC_FULL_CYCLE);
        for (int f = 0; f < 4; ++f) {
            env.jit.NotifyFrameBoundary();
        }
        const auto postSnap = env.Compiler()->QueryFunctionJitState(runFn);
        Require(postSnap.activeTier == 0 && !postSnap.hasRawJitPtr && !postSnap.rawJitPtrRegistered,
                "m28 SafeFast must not retain/restore Tier 1 after discard");

        asIScriptModule* mCallee2 = env.engine->GetModule("callee2", asGM_ALWAYS_CREATE);
        Require(mCallee2->AddScriptSection("callee2.as", calleeSrc) >= 0 && mCallee2->Build() >= 0, "m28 callee2");
        asIScriptObject* obj2 = nullptr;
        env.pool.ExecuteFunction(*mCallee2->GetFunctionByDecl("ICallee@ MakeCallee()"), 3, false, {},
                                 [&](asIScriptContext& c) {
                                     obj2 = static_cast<asIScriptObject*>(c.GetReturnObject());
                                     if (obj2 != nullptr) {
                                         obj2->AddRef();
                                     }
                                 });
        env.pool.ExecuteFunction(*setFn, 3, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj2); });
        jit::ScopedExecObserver obs;
        int got = 0;
        Require(env.pool.ExecuteFunction(
                            *runFn, 3, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); },
                            [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); })
                            .status == ExecutionStatus::Ok &&
                    got == 710,
                "m28 post-discard run");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::Tier1Entry, runFn) == 0 &&
                    CountEvents(obs.Events(), jit::JitExecEventKind::Tier2Entry, runFn) == 0,
                "m28 SafeFast post-discard must execute in VM, not retired JIT");
        env.pool.ExecuteFunction(*setFn, 3, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); });
        obj2->Release();
        env.Shutdown();
    }

    // Positive control: AdaptiveAuto retains a live registered Tier 1 fallback on discard.
    {
        ObsEnv env;
        env.Init(JitMode::AdaptiveAuto);
        asIScriptModule* mCallee = env.engine->GetModule("callee", asGM_ALWAYS_CREATE);
        Require(mCallee->AddScriptSection("callee.as", calleeSrc) >= 0 && mCallee->Build() >= 0, "m28a callee");
        asIScriptModule* mCaller = env.engine->GetModule("caller", asGM_ALWAYS_CREATE);
        Require(mCaller->AddScriptSection("caller.as", callerSrc) >= 0 && mCaller->Build() >= 0, "m28a caller");
        auto* setFn = mCaller->GetFunctionByDecl("void SetObsCallee(ICallee@)");
        auto* runFn = mCaller->GetFunctionByDecl("int RunCaller(int)");
        asIScriptObject* obj = nullptr;
        env.pool.ExecuteFunction(*mCallee->GetFunctionByDecl("ICallee@ MakeCallee()"), 1, false, {},
                                 [&](asIScriptContext& c) {
                                     obj = static_cast<asIScriptObject*>(c.GetReturnObject());
                                     if (obj != nullptr) {
                                         obj->AddRef();
                                     }
                                 });
        env.pool.ExecuteFunction(*setFn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj); });
        for (int i = 0; i < 40; ++i) {
            (void)env.pool.ExecuteFunction(*runFn, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 200); });
        }
        env.pool.ExecuteFunction(*setFn, 1, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); });
        obj->Release();
        env.engine->DiscardModule("callee");
        env.engine->GarbageCollect(asGC_FULL_CYCLE);
        for (int f = 0; f < 4; ++f) {
            env.jit.NotifyFrameBoundary();
        }
        const auto postSnap = env.Compiler()->QueryFunctionJitState(runFn);
        Require(postSnap.activeTier == 1 && postSnap.hasRawJitPtr && postSnap.rawJitPtrRegistered,
                "m28 AdaptiveAuto positive control must retain live Tier 1");
        env.Shutdown();
    }
    std::cout << "[stage19_observer] TestM28_Tier1ByFuncStateAndReachability PASS\n";
}

void TestM30_BoundPicCacheEligibility() {
    const char* targetSrc = R"as(
int BoundWithTry(int x) {
    try {
        return x * 2 + 1;
    } catch {
        return -1;
    }
}
int BoundWithLocalObj(int x) {
    array<int> a;
    a.insertLast(x);
    return int(a.length()) + x;
}
int BoundWithLocalHandle(int x) {
    array<int>@ h;
    if (h is null) {
        return x + 100;
    }
    return -1;
}
int BoundEligibleLeaf(int x) {
    return x * 3 + 2;
}
)as";
    const char* callerSrc = R"as(
import int BoundWithTry(int x) from "b5_target";
import int BoundWithLocalObj(int x) from "b5_target";
import int BoundWithLocalHandle(int x) from "b5_target";
import int BoundEligibleLeaf(int x) from "b5_target";
int RunBoundTry(int n) { int s = 0; for (int i = 0; i < n; ++i) s += BoundWithTry(i); return s; }
int RunBoundObj(int n) { int s = 0; for (int i = 0; i < n; ++i) s += BoundWithLocalObj(i); return s; }
int RunBoundHandle(int n) { int s = 0; for (int i = 0; i < n; ++i) s += BoundWithLocalHandle(i); return s; }
int RunBoundEligible(int n) { int s = 0; for (int i = 0; i < n; ++i) s += BoundEligibleLeaf(i); return s; }
)as";
    ObsEnv env;
    env.Init(JitMode::MaxPerf);
    asIScriptModule* mTarget = env.engine->GetModule("b5_target", asGM_ALWAYS_CREATE);
    Require(mTarget->AddScriptSection("t.as", targetSrc) >= 0 && mTarget->Build() >= 0, "m30 target");
    asIScriptModule* mCaller = env.engine->GetModule("b5_caller", asGM_ALWAYS_CREATE);
    Require(mCaller->AddScriptSection("c.as", callerSrc) >= 0 && mCaller->Build() >= 0, "m30 caller");
    Require(mCaller->BindAllImportedFunctions() >= 0, "m30 bind");

    auto checkIneligible = [&](const char* callerDecl) {
        auto* fn = mCaller->GetFunctionByDecl(callerDecl);
        Require(fn != nullptr, "m30 lookup");
        for (int i = 0; i < 6; ++i) {
            Require(env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 8); }).status ==
                        ExecutionStatus::Ok,
                    "m30 exec");
        }
        const auto slots = env.Compiler()->QueryBoundPicSlotsForTest(fn);
        Require(!slots.empty(), std::string("m30 expected PIC slot for ") + callerDecl);
        for (const auto& s : slots) {
            Require(s.cachedBoundId == -1 && !s.hasCachedJit && !s.hasCachedFunc,
                    std::string("m30 ineligible target cached in ") + callerDecl);
        }
    };
    checkIneligible("int RunBoundTry(int)");
    checkIneligible("int RunBoundObj(int)");
    checkIneligible("int RunBoundHandle(int)");

    auto* fnElig = mCaller->GetFunctionByDecl("int RunBoundEligible(int)");
    auto* targetElig = mTarget->GetFunctionByDecl("int BoundEligibleLeaf(int)");
    for (int i = 0; i < 6; ++i) {
        Require(env.pool.ExecuteFunction(*fnElig, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 8); }).status ==
                    ExecutionStatus::Ok,
                "m30 eligible exec");
    }
    const auto eligSlots = env.Compiler()->QueryBoundPicSlotsForTest(fnElig);
    Require(!eligSlots.empty(), "m30 expected eligible PIC slot");
    bool sawCached = false;
    for (const auto& s : eligSlots) {
        if (s.cachedBoundId == targetElig->GetId() && s.hasCachedJit && s.hasCachedFunc) {
            sawCached = true;
        }
    }
    Require(sawCached, "m30 positive control BoundEligibleLeaf must be cached in PIC");
    env.Shutdown();
    std::cout << "[stage19_observer] TestM30_BoundPicCacheEligibility PASS\n";
}

void TestM45_FastCacheNoFallbackEvents() {
    const char* src = R"as(
class BaseVert { int Val(int x, int y, int z) { return x + y + z; } }
class V0 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 100; } }
class V1 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 200; } }
class V2 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 300; } }
class V3 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 400; } }
class V4 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 500; } }
class V5 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 600; } }
class V6 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 700; } }
class V7 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 800; } }
class V8 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 900; } }
class V9 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1000; } }
class V10 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1100; } }
class V11 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1200; } }
class V12 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1300; } }
class V13 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1400; } }
class V14 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1500; } }
class V15 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1600; } }
class V16 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1700; } }
)as";
    ObsEnv env;
    env.Init(JitMode::MaxPerf);
    asIScriptModule* mod = env.engine->GetModule("m45", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("m45.as", src) >= 0 && mod->Build() >= 0, "m45 build");
    auto* valFn = mod->GetTypeInfoByName("BaseVert")->GetMethodByDecl("int Val(int, int, int)");
    asIScriptObject* objs[17] = {};
    for (int k = 0; k < 17; ++k) {
        std::string name = "V" + std::to_string(k);
        objs[k] = static_cast<asIScriptObject*>(env.engine->CreateScriptObject(mod->GetTypeInfoByName(name.c_str())));
        Require(objs[k] != nullptr, "m45 obj");
    }
    auto callOne = [&](int k, int r) {
        jit::FastJitArg args[3] = {jit::FastJitArg::MakeI32(r), jit::FastJitArg::MakeI32(1),
                                   jit::FastJitArg::MakeI32(2)};
        jit::FastJitReturn ret;
        ret.kind = jit::FastJitRetKind::I32;
        Require(env.pool.ExecuteFastCall(
                    *valFn, objs[k], 1, args, 3, &ret,
                    [&](asIScriptContext& c) {
                        c.SetArgDWord(0, static_cast<asDWORD>(r));
                        c.SetArgDWord(1, 1);
                        c.SetArgDWord(2, 2);
                    },
                    [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) == ExecutionStatus::Ok,
                "m45 call");
        Require(ret.AsI32() == r + 3 + (k + 1) * 100, "m45 mismatch");
    };
    for (int r = 0; r < 2; ++r) {
        for (int k = 0; k < 17; ++k) {
            callOne(k, r);
        }
    }
    jit::ResetFastEntryCount();
    jit::ScopedExecObserver obs;
    for (int r = 0; r < 24; ++r) {
        for (int k = 0; k < 17; ++k) {
            callOne(k, r);
        }
    }
    Require(jit::GetFastEntryCount() == 24u * 17u, "m45 must enter fast JIT for all 408 calls");
    Require(CountEvents(obs.Events(), jit::JitExecEventKind::Tier2Entry) == 408u, "m45 expected 408 Tier2Entry events");
    Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail) == 0u, "m45 zero fallback bails");
    for (int k = 0; k < 17; ++k) {
        objs[k]->Release();
    }
    env.Shutdown();
    std::cout << "[stage19_observer] TestM45_FastCacheNoFallbackEvents PASS\n";
}

void TestThinArrayAndIsaContracts() {
    static const char* kSrc = R"as(
int SumInt(array<int>@ a) {
    int s = 0;
    for (uint i = 0; i < a.length(); ++i) {
        s += a[i];
    }
    return s;
}
float SumFloat(array<float>@ a) {
    float s = 0.0f;
    for (uint i = 0; i < a.length(); ++i) {
        s += a[i];
    }
    return s;
}
int XorInt(array<int>@ a) {
    int s = 0;
    for (uint i = 0; i < a.length(); ++i) {
        s ^= a[i];
    }
    return s;
}
int NonProfitableNoLoop(int x) {
    return (x > 0) ? (x + 1) : (x - 1);
}
int NonProfitableHelper(int x) { return x * 2 + 3; }
int NonProfitableWithCall(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += NonProfitableHelper(i);
    }
    return s;
}
)as";
    const bool hostAvx2 = jit::DetectCpuCapabilities().hasAvx2;
    const int lens[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 1024};

    auto verifyIsaMode = [&](bool useSsa, bool ssaAuto, bool allowAvx2) {
        const jit::JitIsaKind expIsa = (allowAvx2 && hostAvx2) ? jit::JitIsaKind::Avx2 : jit::JitIsaKind::Sse2;
        const jit::JitBackendKind expReq =
            useSsa ? jit::JitBackendKind::SsaAlwaysTier2
                   : (ssaAuto ? jit::JitBackendKind::SsaAutoTier2 : jit::JitBackendKind::LegacyTier2);

        ObsEnv env;
        env.Init(JitMode::MaxPerf, useSsa, ssaAuto, allowAvx2);
        asIScriptModule* mod = env.engine->GetModule("ta", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ta.as", kSrc) >= 0 && mod->Build() >= 0, "ta build");
        auto* fSumI = mod->GetFunctionByDecl("int SumInt(array<int>@)");
        auto* fSumF = mod->GetFunctionByDecl("float SumFloat(array<float>@)");
        auto* fXorI = mod->GetFunctionByDecl("int XorInt(array<int>@)");
        auto* fNoLoop = mod->GetFunctionByDecl("int NonProfitableNoLoop(int)");
        auto* fCall = mod->GetFunctionByDecl("int NonProfitableWithCall(int)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");

        auto snapI = env.Compiler()->QueryFunctionJitState(fSumI);
        auto snapF = env.Compiler()->QueryFunctionJitState(fSumF);
        auto snapX = env.Compiler()->QueryFunctionJitState(fXorI);
        auto snapNoLoop = env.Compiler()->QueryFunctionJitState(fNoLoop);
        auto snapCall = env.Compiler()->QueryFunctionJitState(fCall);

        Require(snapI.hasThinArray && snapF.hasThinArray && snapX.hasThinArray, "expected ThinArray compiled");
        Require(snapI.requestedBackend == expReq, "requestedBackend mismatch");
        Require(snapI.allowedIsa == expIsa, "allowedIsa mismatch");
        Require(snapI.emittedThinArrayIsa == expIsa, "emittedThinArrayIsa mismatch for SumInt");
        Require(snapX.emittedThinArrayIsa == expIsa, "emittedThinArrayIsa mismatch for XorInt");
        Require(snapF.emittedThinArrayIsa == jit::JitIsaKind::Sse2, "SumFloat must stay SSE2 scalar addss");

        if (useSsa || ssaAuto) {
            Require(snapI.selectedBackend == expReq && snapI.usedSsaTier2, "SumInt must select SSA");
            Require(snapI.emittedTier2Isa == expIsa, "SumInt emittedTier2Isa mismatch");
            Require(snapX.emittedTier2Isa == expIsa, "XorInt emittedTier2Isa mismatch");
            Require(snapI.ssaProfitableDecision, "SumInt profitability flag must be true");
        } else {
            Require(snapI.selectedBackend == jit::JitBackendKind::LegacyTier2 && !snapI.usedSsaTier2,
                    "Legacy must stay LegacyTier2");
        }
        if (ssaAuto) {
            Require(!snapNoLoop.usedSsaTier2 && snapNoLoop.selectedBackend == jit::JitBackendKind::LegacyTier2,
                    "SSA Auto must keep NonProfitableNoLoop on LegacyTier2");
            Require(!snapNoLoop.ssaProfitableDecision, "NonProfitableNoLoop profitable must be false");
            Require(!snapCall.usedSsaTier2 && snapCall.selectedBackend == jit::JitBackendKind::LegacyTier2,
                    "SSA Auto must keep NonProfitableWithCall on LegacyTier2");
            Require(!snapCall.ssaProfitableDecision, "NonProfitableWithCall profitable must be false");
        }

        // Verify ThinArray effective execution, tails, empty arrays, and null bail.
        for (int len : lens) {
            CScriptArray* ai = CScriptArray::Create(aiTi, static_cast<asUINT>(len));
            CScriptArray* af = CScriptArray::Create(afTi, static_cast<asUINT>(len));
            std::int32_t expSumI = 0;
            std::int32_t expXorI = 0;
            float expSumF = 0.0f;
            for (int i = 0; i < len; ++i) {
                std::int32_t vi = (i * 73) - 500 + ((i & 3) * 19);
                float vf = static_cast<float>(i - 19) * 0.125f;
                ai->SetValue(static_cast<asUINT>(i), &vi);
                af->SetValue(static_cast<asUINT>(i), &vf);
                expSumI =
                    static_cast<std::int32_t>(static_cast<std::uint32_t>(expSumI) + static_cast<std::uint32_t>(vi));
                expXorI ^= vi;
                expSumF += vf;
            }
            {
                jit::ScopedExecObserver obs;
                jit::FastJitArg arg = jit::FastJitArg::MakePtr(ai);
                jit::FastJitReturn ret;
                ret.kind = jit::FastJitRetKind::I32;
                auto st = env.pool.ExecuteFastCall(
                    *fSumI, nullptr, 1, &arg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                    [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
                Require(st == ExecutionStatus::Ok && ret.AsI32() == expSumI, "ThinArray SumInt parity");
                Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, fSumI, jit::JitExecRoute::ThinArray,
                                    expIsa) == 1u,
                        "ThinArray SumInt must record exact ISA ThinEntry");
            }
            {
                jit::ScopedExecObserver obs;
                jit::FastJitArg arg = jit::FastJitArg::MakePtr(ai);
                jit::FastJitReturn ret;
                ret.kind = jit::FastJitRetKind::I32;
                auto st = env.pool.ExecuteFastCall(
                    *fXorI, nullptr, 1, &arg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                    [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
                Require(st == ExecutionStatus::Ok && ret.AsI32() == expXorI, "ThinArray XorInt parity");
                Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, fXorI, jit::JitExecRoute::ThinArray,
                                    expIsa) == 1u,
                        "ThinArray XorInt must record exact ISA ThinEntry");
            }
            {
                jit::ScopedExecObserver obs;
                jit::FastJitArg arg = jit::FastJitArg::MakePtr(af);
                jit::FastJitReturn ret;
                ret.kind = jit::FastJitRetKind::F32;
                auto st = env.pool.ExecuteFastCall(
                    *fSumF, nullptr, 1, &arg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
                    [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
                std::uint32_t eb = 0;
                std::memcpy(&eb, &expSumF, sizeof(eb));
                const auto gb = static_cast<std::uint32_t>(ret.raw & 0xFFFFFFFFu);
                Require(st == ExecutionStatus::Ok && gb == eb, "ThinArray SumFloat bit-exact parity");
                Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, fSumF, jit::JitExecRoute::ThinArray,
                                    jit::JitIsaKind::Sse2) == 1u,
                        "ThinArray SumFloat must record SSE2 ThinEntry");
            }
            ai->Release();
            af->Release();
        }

        // Special float bit patterns: -0.0f, subnormal, NaN.
        {
            CScriptArray* af = CScriptArray::Create(afTi, 3u);
            float f0 = -0.0f;
            float f1 = std::numeric_limits<float>::denorm_min();
            float f2 = -0.0f;
            af->SetValue(0u, &f0);
            af->SetValue(1u, &f1);
            af->SetValue(2u, &f2);
            float ref = (0.0f + f0) + f1 + f2;
            jit::FastJitArg arg = jit::FastJitArg::MakePtr(af);
            jit::FastJitReturn ret;
            ret.kind = jit::FastJitRetKind::F32;
            auto st = env.pool.ExecuteFastCall(
                *fSumF, nullptr, 1, &arg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
            std::uint32_t eb = 0;
            std::memcpy(&eb, &ref, sizeof(eb));
            Require(st == ExecutionStatus::Ok && static_cast<std::uint32_t>(ret.raw) == eb, "ThinArray denorm parity");
            float nanV = std::numeric_limits<float>::quiet_NaN();
            af->SetValue(1u, &nanV);
            st = env.pool.ExecuteFastCall(
                *fSumF, nullptr, 1, &arg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
            float gotF = 0.0f;
            std::uint32_t gb = static_cast<std::uint32_t>(ret.raw);
            std::memcpy(&gotF, &gb, sizeof(gotF));
            Require(st == ExecutionStatus::Ok && std::isnan(gotF), "ThinArray NaN parity");
            af->Release();
        }

        // Null array must emit ThinArrayBail and raise Exception.
        {
            jit::ScopedExecObserver obs;
            jit::FastJitArg nullArg = jit::FastJitArg::MakePtr(nullptr);
            jit::FastJitReturn ret;
            ret.kind = jit::FastJitRetKind::I32;
            auto st = env.pool.ExecuteFastCall(
                *fSumI, nullptr, 1, &nullArg, 1, &ret, [&](asIScriptContext& c) { c.SetArgObject(0, nullptr); },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
            Require(st == ExecutionStatus::Exception, "ThinArray null must throw Exception");
            Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail, fSumI, jit::JitExecRoute::ThinArray,
                                expIsa, jit::JitFallbackReason::ThinArrayBail) == 1u,
                    "ThinArray null must emit ThinArrayBail");
        }

        // Verify Tier 2 ExecuteFunction route & emitted ISA directly.
        {
            CScriptArray* ai = CScriptArray::Create(aiTi, 64u);
            for (asUINT i = 0; i < 64u; ++i) {
                int v = static_cast<int>(i) - 10;
                ai->SetValue(i, &v);
            }
            jit::ScopedExecObserver obs;
            Require(env.pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); })
                            .status == ExecutionStatus::Ok,
                    "Tier2 SumInt exec");
            const jit::JitExecRoute expRoute =
                (useSsa || ssaAuto) ? jit::JitExecRoute::SsaTier2 : jit::JitExecRoute::LegacyTier2;
            Require(CountEvents(obs.Events(), jit::JitExecEventKind::Tier2Entry, fSumI, expRoute, expIsa) == 1u,
                    "Tier2Entry route/ISA mismatch for SumInt");
            ai->Release();
        }

        // Module reload invalidates stale PreparedFastCall epoch and erases ThinArray lookup entry.
        {
            jit::FastJitArgKind ptrKind = jit::FastJitArgKind::Ptr;
            jit::PreparedFastCall stalePrep;
            asIScriptFunction* rawSumI = fSumI;
            Require(jit::PrepareFastJitCall(fSumI, &ptrKind, 1, jit::FastJitRetKind::I32, stalePrep, nullptr),
                    "prepare before reload");
            Require(!jit::IsPreparedCallEpochStale(stalePrep), "fresh prep not stale");
            Require(env.Compiler()->LookupThinArray(rawSumI) != nullptr, "ThinArray entry must exist before discard");
            env.engine->DiscardModule("ta");
            env.engine->GarbageCollect(asGC_FULL_CYCLE);
            Require(jit::IsPreparedCallEpochStale(stalePrep), "prep must become stale after DiscardModule");
            Require(env.Compiler()->LookupThinArray(rawSumI) == nullptr,
                    "ThinArray entry must be erased after DiscardModule");
        }
        env.Shutdown();
    };

    verifyIsaMode(false, false, false);
    verifyIsaMode(true, false, false);
    verifyIsaMode(true, false, true);
    verifyIsaMode(false, true, true);

    // Timeout enforcement with polling enabled must never bypass via ThinArray.
    for (bool allowAvx2 : {false, true}) {
        ObsEnv env;
        env.Init(JitMode::AdaptiveAuto, true, false, allowAvx2, nullptr, 4096ULL, true);
        asIScriptModule* mod = env.engine->GetModule("tato", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("tato.as", kSrc) >= 0 && mod->Build() >= 0, "tato build");
        auto* fSumI = mod->GetFunctionByDecl("int SumInt(array<int>@)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        CScriptArray* small = CScriptArray::Create(aiTi, 16u);
        CScriptArray* big = CScriptArray::Create(aiTi, 100000u);
        for (asUINT i = 0; i < 16u; ++i) {
            int v = static_cast<int>(i & 7u) + 1;
            small->SetValue(i, &v);
        }
        for (asUINT i = 0; i < 100000u; ++i) {
            int v = static_cast<int>(i & 15u) - 7;
            big->SetValue(i, &v);
        }
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            (void)env.pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, small); });
        }
        auto snap = env.Compiler()->QueryFunctionJitState(fSumI);
        Require(!snap.hasThinArray, "ThinArray must not be emitted when polling is active");
        auto tr = env.pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, big); });
        Require(tr.status == ExecutionStatus::Timeout, "polling SumInt must time out");
        small->Release();
        big->Release();
        env.Shutdown();
    }
    std::cout << "[stage19_observer] TestThinArrayAndIsaContracts PASS\n";
}

void TestThinGuardedObserverContracts() {
    ObsEnv env;
    JitIntrinsicDescriptors desc;
    desc.entVars.typeName = "ObsVars";
    desc.entVars.unchecked = false;
    desc.entVars.inlineRefcount = true;
    desc.entVars.rawPtrOffset = offsetof(ObsVarsWrap, rawPtr);
    desc.entVars.liveEpochPtrOffset = offsetof(ObsVarsWrap, liveEpochPtr);
    desc.entVars.cachedEpochOffset = offsetof(ObsVarsWrap, cachedEpoch);
    desc.entVars.liveFreePtrOffset = offsetof(ObsVarsWrap, liveFreePtr);
    desc.entVars.liveSerialPtrOffset = offsetof(ObsVarsWrap, liveSerialPtr);
    desc.entVars.cachedSerialOffset = offsetof(ObsVarsWrap, cachedSerial);
    desc.entVars.isLoadingPtrOffset = offsetof(ObsVarsWrap, isLoadingPtr);
    desc.entVars.refCountOffset = offsetof(ObsVarsWrap, refCount);
    desc.entVars.fields = {{"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(ObsVars, health)},
                           {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(ObsVars, health)}};
    env.engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(env.engine->RegisterObjectType("ObsVars", 0, asOBJ_REF) >= 0, "tg ov");
    Require(env.engine->RegisterObjectBehaviour("ObsVars", asBEHAVE_ADDREF, "void f()", asMETHOD(ObsVarsWrap, AddRef),
                                                asCALL_THISCALL) >= 0,
            "tg ar");
    Require(env.engine->RegisterObjectBehaviour("ObsVars", asBEHAVE_RELEASE, "void f()", asMETHOD(ObsVarsWrap, Release),
                                                asCALL_THISCALL) >= 0,
            "tg rel");
    Require(env.engine->RegisterObjectMethod("ObsVars", "float get_health() const property",
                                             asMETHOD(ObsVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
            "tg gh");
    Require(env.engine->RegisterObjectMethod("ObsVars", "void set_health(float) property",
                                             asMETHOD(ObsVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
            "tg sh");
    std::string err;
    BudgetConfig bcfg;
    bcfg.budgetMs = 500;
    bcfg.budgetSteps = 5000000;
    Require(env.pool.Attach(*env.engine, env.host, bcfg, err), "tg pool");
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
    opts.enableThinEntry = true;
    opts.ignoreSuspend = true;
    opts.entVarsUnchecked = false;
    Require(env.jit.Attach(*env.engine, opts, err, &desc), "tg jit");
    env.pool.SetFastJitPolicy(true, false);

    const char* src = R"as(
class TgEnt {
    ObsVars@ pev;
    int bumps;
    TgEnt(ObsVars@ p) { @pev = p; bumps = 0; }
    void Step() {
        bumps += 1;
        if (pev is null) return;
        pev.health = pev.health + 2.0f;
    }
}
)as";
    asIScriptModule* mod = env.engine->GetModule("tgobs", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("tg.as", src) >= 0 && mod->Build() >= 0, "tg build");
    ObsVars raw{10.0f};
    std::uint64_t epoch = 1;
    int liveFree = 0;
    int liveSerial = 1;
    std::uint8_t loading = 0;
    auto* wrap = new ObsVarsWrap();
    wrap->rawPtr = &raw;
    wrap->liveEpochPtr = &epoch;
    wrap->cachedEpoch = epoch;
    wrap->liveFreePtr = &liveFree;
    wrap->liveSerialPtr = &liveSerial;
    wrap->cachedSerial = liveSerial;
    wrap->isLoadingPtr = &loading;
    asITypeInfo* ti = mod->GetTypeInfoByName("TgEnt");
    asIScriptObject* ent = nullptr;
    env.pool.ExecuteFunction(
        *ti->GetFactoryByDecl("TgEnt@ TgEnt(ObsVars@)"), 1, false,
        [&](asIScriptContext& c) { c.SetArgObject(0, wrap); },
        [&](asIScriptContext& c) {
            ent = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (ent != nullptr) {
                ent->AddRef();
            }
        });
    wrap->Release();
    auto* stepFn = ti->GetMethodByDecl("void Step()", false);
    Require(ent != nullptr && stepFn != nullptr, "tg ent");
    auto* bumpsPtr = static_cast<int*>(ent->GetAddressOfProperty(1));
    Require(bumpsPtr != nullptr, "tg bumps ptr");

    // Warmup & live ThinGuarded hit.
    for (int i = 0; i < 4; ++i) {
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Ok, "tg warm");
    }
    auto snap = env.Compiler()->QueryFunctionJitState(stepFn);
    Require(snap.hasThinGuarded, "expected hasThinGuarded=true");
    {
        jit::ScopedExecObserver obs;
        const int beforeBumps = *bumpsPtr;
        const float beforeHp = raw.health;
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Ok, "tg live");
        Require(*bumpsPtr == beforeBumps + 1 && raw.health == beforeHp + 2.0f, "tg live effect");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, stepFn, jit::JitExecRoute::ThinGuarded) ==
                    1u,
                "tg live must hit ThinGuarded");
    }
    // Stale epoch must bail with zero replayed side effect on bumps.
    epoch = 2;
    {
        jit::ScopedExecObserver obs;
        const int beforeBumps = *bumpsPtr;
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Exception, "tg stale epoch throws");
        Require(*bumpsPtr == beforeBumps + 1, "tg bail must not replay bumps increment");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail, stepFn, jit::JitExecRoute::ThinGuarded,
                            jit::JitIsaKind::None, jit::JitFallbackReason::ThinGuardedBail) == 1u,
                "tg stale epoch must emit ThinGuardedBail");
    }
    // Restore epoch, test loading & freed flags.
    epoch = 1;
    loading = 1;
    {
        jit::ScopedExecObserver obs;
        const int beforeBumps = *bumpsPtr;
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Exception, "tg loading throws");
        Require(*bumpsPtr == beforeBumps + 1, "tg loading must not replay bumps");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail, stepFn, jit::JitExecRoute::ThinGuarded,
                            jit::JitIsaKind::None, jit::JitFallbackReason::ThinGuardedBail) == 1u,
                "tg loading must emit ThinGuardedBail");
    }
    loading = 0;
    liveFree = 1;
    {
        jit::ScopedExecObserver obs;
        const int beforeBumps = *bumpsPtr;
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Exception, "tg freed throws");
        Require(*bumpsPtr == beforeBumps + 1, "tg freed must not replay bumps");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail, stepFn, jit::JitExecRoute::ThinGuarded,
                            jit::JitIsaKind::None, jit::JitFallbackReason::ThinGuardedBail) == 1u,
                "tg freed must emit ThinGuardedBail");
    }
    liveFree = 0;
    liveSerial = 2;
    {
        jit::ScopedExecObserver obs;
        const int beforeBumps = *bumpsPtr;
        Require(env.pool.ExecuteVoidNoArgFast(*stepFn, ent, 1) == ExecutionStatus::Exception, "tg serial throws");
        Require(*bumpsPtr == beforeBumps + 1, "tg serial must not replay bumps");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::FallbackBail, stepFn, jit::JitExecRoute::ThinGuarded,
                            jit::JitIsaKind::None, jit::JitFallbackReason::ThinGuardedBail) == 1u,
                "tg serial must emit ThinGuardedBail");
    }
    ent->Release();
    env.Shutdown();
    std::cout << "[stage19_observer] TestThinGuardedObserverContracts PASS\n";
}

void TestBug16_FastCacheStaleEpochReclaim() {
    const char* src = R"as(
class TickObj {
    float v;
    void Think() { v += 1.0f; }
}
TickObj@ MakeTickObj() { return TickObj(); }
int AddOne(int x) { return x + 1; }
)as";
    ObsEnv env;
    env.Init(JitMode::AdaptiveAuto);
    asIScriptModule* mod = env.engine->GetModule("bug16", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("bug16.as", src) >= 0 && mod->Build() >= 0, "bug16 build");
    auto* mkFn = mod->GetFunctionByDecl("TickObj@ MakeTickObj()");
    auto* ti = mod->GetTypeInfoByName("TickObj");
    auto* thinkFn = ti->GetMethodByName("Think");
    auto* addFn = mod->GetFunctionByDecl("int AddOne(int)");
    asIScriptObject* obj = nullptr;
    Require(env.pool
                .ExecuteFunction(*mkFn, 1, false, {},
                                 [&](asIScriptContext& c) {
                                     obj = static_cast<asIScriptObject*>(c.GetReturnObject());
                                     if (obj != nullptr) {
                                         obj->AddRef();
                                     }
                                 })
                .status == ExecutionStatus::Ok &&
                obj != nullptr,
            "bug16 obj");

    for (int i = 0; i < 64; ++i) {
        env.jit.NotifyFrameBoundary();
        Require(env.pool.ExecuteVoidNoArgFast(*thinkFn, obj, 1) == ExecutionStatus::Ok, "bug16 think warm");
    }
    Require(env.pool.CountStaleFastCacheEntriesForTest() == 0u,
            "bug16 voidFastCache must reclaim stale Tier 1 slot after OSR promotion");
    {
        jit::ScopedExecObserver obs;
        Require(env.pool.ExecuteVoidNoArgFast(*thinkFn, obj, 1) == ExecutionStatus::Ok, "bug16 think obs");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, thinkFn, jit::JitExecRoute::ThinVoid) == 1u,
                "bug16 Think must hit ThinVoid");
    }

    for (int i = 0; i < 64; ++i) {
        env.jit.NotifyFrameBoundary();
        jit::FastJitArg a0 = jit::FastJitArg::MakeI32(i);
        jit::FastJitReturn ret;
        ret.kind = jit::FastJitRetKind::I32;
        Require(env.pool.ExecuteFastCall(*addFn, nullptr, 1, &a0, 1, &ret,
                                         [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(i)); },
                                         [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) ==
                    ExecutionStatus::Ok,
                "bug16 add warm");
        Require(static_cast<int>(ret.raw) == i + 1, "bug16 add parity");
    }
    // Re-enter thinkFn once after addFn's global epoch bump so both caches observe the latest epoch.
    Require(env.pool.ExecuteVoidNoArgFast(*thinkFn, obj, 1) == ExecutionStatus::Ok, "bug16 think refresh");
    Require(env.pool.CountStaleFastCacheEntriesForTest() == 0u,
            "bug16 fastCallCache must reclaim stale Tier 1 slot after OSR promotion");
    {
        jit::ScopedExecObserver obs;
        jit::FastJitArg a0 = jit::FastJitArg::MakeI32(41);
        jit::FastJitReturn ret;
        ret.kind = jit::FastJitRetKind::I32;
        Require(env.pool.ExecuteFastCall(*addFn, nullptr, 1, &a0, 1, &ret,
                                         [&](asIScriptContext& c) { c.SetArgDWord(0, 41u); },
                                         [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) ==
                        ExecutionStatus::Ok &&
                    static_cast<int>(ret.raw) == 42,
                "bug16 add obs");
        Require(CountEvents(obs.Events(), jit::JitExecEventKind::ThinEntry, addFn, jit::JitExecRoute::ThinCall) == 1u,
                "bug16 AddOne must hit ThinCall");
    }
    obj->Release();
    env.Shutdown();
    std::cout << "[stage19_observer] TestBug16_FastCacheStaleEpochReclaim PASS\n";
}

} // namespace hl::scripting::tests::stage19_observer

int main() {
    using namespace hl::scripting::tests::stage19_observer;
    TestM28_Tier1ByFuncStateAndReachability();
    TestM30_BoundPicCacheEligibility();
    TestM45_FastCacheNoFallbackEvents();
    TestThinArrayAndIsaContracts();
    TestThinGuardedObserverContracts();
    TestBug16_FastCacheStaleEpochReclaim();
    std::cout << "[stage19_observer_tests] PASS\n";
    return 0;
}
