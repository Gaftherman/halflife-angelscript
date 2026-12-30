#include <algorithm>
#include <chrono>
#include <climits>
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
#include "scripting/jit/ir/SsaIr.h"

namespace hl::scripting::tests::stage19_hardening {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage19_hardening_tests] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

class NullHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        std::cerr << "[stage19_hardening][err] " << m << "\n";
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

struct TestEnv {
    NullHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;

    void Init(JitMode mode) {
        engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        Require(engine != nullptr, "create engine");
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
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath: " + err);
        BudgetConfig cfg;
        cfg.budgetMs = 500;
        cfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, cfg, err), "pool attach: " + err);
        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        Require(jit.Attach(*engine, opts, err, &desc), "jit attach: " + err);
        pool.SetFastJitPolicy(mode != JitMode::Off, mode != JitMode::MaxPerf);
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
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

int InspectQuestionIn(const void* ref, int typeId) noexcept {
    if (ref == nullptr || typeId != asTYPEID_INT32) {
        return -1;
    }
    return *static_cast<const int*>(ref);
}

int g_alignMismatch = 0;
std::uintptr_t g_observedArgMod16 = 0;

#if defined(_MSC_VER)
__declspec(noinline) void CheckStackAlignment16(int) noexcept {}
#else
__attribute__((noinline)) void CheckStackAlignment16(int arg0) noexcept {
#if defined(__i386__)
    const std::uintptr_t mod = reinterpret_cast<std::uintptr_t>(&arg0) & 15u;
    if (mod != 0u) {
        g_alignMismatch = 1;
        g_observedArgMod16 = mod;
    }
#else
    (void)arg0;
#endif
}
#endif

void TestBug1_Tier1ByFuncUafSafeFast() {
    NullHost host;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    std::string err;
    ScriptContextPool pool;
    ScriptJitManager jit;
    BudgetConfig cfg;
    cfg.budgetMs = 500;
    cfg.budgetSteps = 5000000;
    Require(pool.Attach(*engine, host, cfg, err), "bug1 pool attach");
    // Enable poly-inlining with adaptiveAuto off so DiscardModule invalidates Tier 2 without retaining Tier 1.
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::SafeFast);
    opts.enablePolyInline = true;
    opts.adaptiveAuto = false;
    opts.enableTieredOsr = true;
    Require(jit.Attach(*engine, opts, err, nullptr), "bug1 jit attach");
    pool.SetFastJitPolicy(true, true);

    const char* calleeSrc = R"as(
shared interface ICallee {
    int Compute(int x);
}
class LeafCallee : ICallee {
    int Compute(int x) { return x * 3 + 7; }
}
ICallee@ MakeCallee() { return LeafCallee(); }
)as";
    const char* callerSrc = R"as(
shared interface ICallee {
    int Compute(int x);
}
ICallee@ g_bug1Callee;
void SetBug1Callee(ICallee@ c) { @g_bug1Callee = c; }
int RunCaller(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += g_bug1Callee.Compute(i);
    }
    return sum;
}
)as";

    asIScriptModule* mCallee = engine->GetModule("callee", asGM_ALWAYS_CREATE);
    Require(mCallee->AddScriptSection("callee.as", calleeSrc) >= 0, "add callee");
    Require(mCallee->Build() >= 0, "build callee");
    asIScriptModule* mCaller = engine->GetModule("caller", asGM_ALWAYS_CREATE);
    Require(mCaller->AddScriptSection("caller.as", callerSrc) >= 0, "add caller");
    Require(mCaller->Build() >= 0, "build caller");

    asIScriptFunction* makeFn = mCallee->GetFunctionByDecl("ICallee@ MakeCallee()");
    asIScriptFunction* setFn = mCaller->GetFunctionByDecl("void SetBug1Callee(ICallee@)");
    asIScriptFunction* runFn = mCaller->GetFunctionByDecl("int RunCaller(int)");
    Require(makeFn != nullptr && setFn != nullptr && runFn != nullptr, "lookup bug1 fns");

    asIScriptObject* obj = nullptr;
    auto r0 = pool.ExecuteFunction(*makeFn, 1, false, {}, [&](asIScriptContext& c) {
        obj = static_cast<asIScriptObject*>(c.GetReturnObject());
        if (obj != nullptr) {
            obj->AddRef();
        }
    });
    Require(r0.status == ExecutionStatus::Ok && obj != nullptr, "make callee");
    Require(pool.ExecuteFunction(*setFn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj); }).status ==
                ExecutionStatus::Ok,
            "set bug1 callee");

    int last = 0;
    for (int it = 0; it < 40; ++it) {
        auto r = pool.ExecuteFunction(
            *runFn, 2, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 200); },
            [&](asIScriptContext& c) { last = static_cast<int>(c.GetReturnDWord()); });
        Require(r.status == ExecutionStatus::Ok, "run caller pre-discard");
    }
    Require(jit.GetStats().tier2Functions >= 1 && jit.GetStats().inlinedCallees >= 1,
            "bug1 expected RunCaller promoted to Tier 2 with poly-inlined callee before discard");
    // Discard before reclaiming retired Tier 1 so stale m_tier1ByFunc entries would be reused on fallback.
    Require(pool.ExecuteFunction(*setFn, 1, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); }).status ==
                ExecutionStatus::Ok,
            "clear bug1 callee");
    obj->Release();
    obj = nullptr;
    engine->DiscardModule("callee");
    engine->GarbageCollect(asGC_FULL_CYCLE);
    for (int f = 0; f < 4; ++f) {
        jit.NotifyFrameBoundary();
    }

    // SafeFast must leave RunCaller without a registered JIT pointer after Tier 2 invalidation.
    jit::FastJitArgKind i32Arg = jit::FastJitArgKind::I32;
    jit::PreparedFastCall postDiscardPrep;
    Require(!jit::PrepareFastJitCall(runFn, &i32Arg, 1, jit::FastJitRetKind::I32, postDiscardPrep, nullptr),
            "BUG-1 SafeFast must not restore retired Tier 1 pointer after discard");

    asIScriptModule* mCallee2 = engine->GetModule("callee2", asGM_ALWAYS_CREATE);
    Require(mCallee2->AddScriptSection("callee2.as", calleeSrc) >= 0, "add callee2");
    Require(mCallee2->Build() >= 0, "build callee2");
    asIScriptFunction* makeFn2 = mCallee2->GetFunctionByDecl("ICallee@ MakeCallee()");
    auto r1 = pool.ExecuteFunction(*makeFn2, 3, false, {}, [&](asIScriptContext& c) {
        obj = static_cast<asIScriptObject*>(c.GetReturnObject());
        if (obj != nullptr) {
            obj->AddRef();
        }
    });
    Require(r1.status == ExecutionStatus::Ok && obj != nullptr, "make callee2");
    Require(pool.ExecuteFunction(*setFn, 3, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj); }).status ==
                ExecutionStatus::Ok,
            "set bug1 callee2");

    int after = 0;
    for (int it = 0; it < 10; ++it) {
        auto r2 = pool.ExecuteFunction(
            *runFn, 2, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 20); },
            [&](asIScriptContext& c) { after = static_cast<int>(c.GetReturnDWord()); });
        Require(r2.status == ExecutionStatus::Ok && after == 710, "bug1 post-discard");
    }
    Require(pool.ExecuteFunction(*setFn, 3, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); }).status ==
                ExecutionStatus::Ok,
            "clear bug1 callee2");
    (void)last;
    obj->Release();
    pool.EnterShutdownMode();
    jit.DetachBeforeEngineShutdown();
    pool.DetachCallbacks();
    pool.DrainAndRelease();
    engine->ShutDownAndRelease();
    pool.ResetAfterEngineShutdown();
    jit.ResetAfterEngineShutdown();
    std::cout << "[stage19_hardening] TestBug1_Tier1ByFuncUafSafeFast PASS\n";
}

void TestBug2_TtQuestionDirectNative() {
    TestEnv env;
    env.Init(JitMode::MaxPerf);
    Require(env.engine->RegisterGlobalFunction("int InspectAny(const ?&in)", asFUNCTION(InspectQuestionIn),
                                               asCALL_CDECL) >= 0,
            "reg InspectAny");
    const char* src = R"as(
int RunQ(int x) {
    return InspectAny(x);
}
)as";
    asIScriptModule* mod = env.engine->GetModule("q", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("q.as", src) >= 0 && mod->Build() >= 0, "build q");
    asIScriptFunction* fn = mod->GetFunctionByDecl("int RunQ(int)");
    Require(fn != nullptr, "lookup RunQ");
    int got = 0;
    auto r = env.pool.ExecuteFunction(
        *fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 42); },
        [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
    Require(r.status == ExecutionStatus::Ok && got == 42, "BUG-2 ttQuestion mismatch got=" + std::to_string(got));
    env.Shutdown();
    std::cout << "[stage19_hardening] TestBug2_TtQuestionDirectNative PASS\n";
}

void RaiseBoom() noexcept {
    if (asIScriptContext* ctx = asGetActiveContext()) {
        ctx->SetException("boom");
    }
}

void CheckStackAlignment16_2(int arg0, int) noexcept {
#if defined(__i386__) && !defined(_MSC_VER)
    const std::uintptr_t mod = reinterpret_cast<std::uintptr_t>(&arg0) & 15u;
    if (mod != 0u) {
        g_alignMismatch = 1;
        g_observedArgMod16 = mod;
    }
#else
    (void)arg0;
#endif
}

void CheckStackAlignment16_3(int arg0, int, int) noexcept {
#if defined(__i386__) && !defined(_MSC_VER)
    const std::uintptr_t mod = reinterpret_cast<std::uintptr_t>(&arg0) & 15u;
    if (mod != 0u) {
        g_alignMismatch = 1;
        g_observedArgMod16 = mod;
    }
#else
    (void)arg0;
#endif
}

void TestBug3_LinuxX86CallStackAlignment() {
    TestEnv env;
    env.Init(JitMode::MaxPerf);
    g_alignMismatch = 0;
    g_observedArgMod16 = 0;
    Require(env.engine->RegisterGlobalFunction("void CheckAlign16(int)", asFUNCTION(CheckStackAlignment16),
                                               asCALL_CDECL) >= 0,
            "reg CheckAlign16");
    Require(env.engine->RegisterGlobalFunction("void CheckAlign16_2(int, int)", asFUNCTION(CheckStackAlignment16_2),
                                               asCALL_CDECL) >= 0,
            "reg CheckAlign16_2");
    Require(env.engine->RegisterGlobalFunction("void CheckAlign16_3(int, int, int)",
                                               asFUNCTION(CheckStackAlignment16_3), asCALL_CDECL) >= 0,
            "reg CheckAlign16_3");
    const char* src = R"as(
void RunAlign(int n) {
    for (int i = 0; i < n; ++i) {
        CheckAlign16(i);
        CheckAlign16_2(i, i + 1);
        CheckAlign16_3(i, i + 1, i + 2);
    }
}
void RunAlignTier1(int x) {
    CheckAlign16(x);
    CheckAlign16_2(x, x + 1);
    CheckAlign16_3(x, x + 1, x + 2);
}
)as";
    asIScriptModule* mod = env.engine->GetModule("al", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("al.as", src) >= 0 && mod->Build() >= 0, "build al");
    asIScriptFunction* fn = mod->GetFunctionByDecl("void RunAlign(int)");
    asIScriptFunction* fn1 = mod->GetFunctionByDecl("void RunAlignTier1(int)");
    auto r = env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); });
    auto r1 = env.pool.ExecuteFunction(*fn1, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 7); });
    Require(r.status == ExecutionStatus::Ok && r1.status == ExecutionStatus::Ok, "RunAlign exec");
    if (g_alignMismatch != 0) {
        std::cerr << "[stage19_hardening] BUG-3 CONFIRMED: Linux x86-32 arg0 mod 16 = " << g_observedArgMod16 << "\n";
    } else {
        std::cout << "[stage19_hardening] TestBug3_LinuxX86CallStackAlignment PASS (16B aligned)\n";
    }
    env.Shutdown();
}

void TestBug5_PicBoundIneligibleTarget() {
    TestEnv env;
    env.Init(JitMode::MaxPerf);
    Require(env.engine->RegisterGlobalFunction("void RaiseBoom()", asFUNCTION(RaiseBoom), asCALL_CDECL) >= 0,
            "reg RaiseBoom");
    const char* targetSrc = R"as(
int BoundWithTry(int x) {
    try {
        if (x == 999) {
            RaiseBoom();
        }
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
int PolluteVmStack(int seed) {
    int a = seed ^ 0x11111111;
    int b = seed ^ 0x22222222;
    int c = seed ^ 0x33333333;
    int d = seed ^ 0x44444444;
    return (a ^ b) + (c ^ d);
}
int RunBound(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += BoundWithTry(i == n - 1 ? 999 : i);
    }
    return sum;
}
int RunBoundObj(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += BoundWithLocalObj(i);
    }
    return sum;
}
int RunBoundHandle(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += BoundWithLocalHandle(i);
    }
    return sum;
}
int RunBoundEligible(int n) {
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        sum += BoundEligibleLeaf(i);
    }
    return sum;
}
)as";
    asIScriptModule* mTarget = env.engine->GetModule("b5_target", asGM_ALWAYS_CREATE);
    Require(mTarget->AddScriptSection("t.as", targetSrc) >= 0 && mTarget->Build() >= 0, "build b5 target");
    asIScriptModule* mCaller = env.engine->GetModule("b5_caller", asGM_ALWAYS_CREATE);
    Require(mCaller->AddScriptSection("c.as", callerSrc) >= 0 && mCaller->Build() >= 0, "build b5 caller");
    Require(mCaller->BindAllImportedFunctions() >= 0, "bind imported");
    asIScriptFunction* fn = mCaller->GetFunctionByDecl("int RunBound(int)");
    asIScriptFunction* fnObj = mCaller->GetFunctionByDecl("int RunBoundObj(int)");
    asIScriptFunction* fnH = mCaller->GetFunctionByDecl("int RunBoundHandle(int)");
    asIScriptFunction* fnElig = mCaller->GetFunctionByDecl("int RunBoundEligible(int)");
    asIScriptFunction* fnPollute = mCaller->GetFunctionByDecl("int PolluteVmStack(int)");
    int got = 0;
    int gotObj = 0;
    int gotH = 0;
    int gotElig = 0;
    for (int pass = 0; pass < 10; ++pass) {
        (void)env.pool.ExecuteFunction(*fnPollute, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, pass + 7); });
        auto r = env.pool.ExecuteFunction(
            *fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
            [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
        Require(r.status == ExecutionStatus::Ok && got == 80, "BUG-5 RunBound got=" + std::to_string(got));
        auto ro = env.pool.ExecuteFunction(
            *fnObj, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
            [&](asIScriptContext& c) { gotObj = static_cast<int>(c.GetReturnDWord()); });
        Require(ro.status == ExecutionStatus::Ok && gotObj == 55, "BUG-5 RunBoundObj got=" + std::to_string(gotObj));
        (void)env.pool.ExecuteFunction(*fnPollute, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, pass + 13); });
        auto rh = env.pool.ExecuteFunction(
            *fnH, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
            [&](asIScriptContext& c) { gotH = static_cast<int>(c.GetReturnDWord()); });
        Require(rh.status == ExecutionStatus::Ok && gotH == 1045, "BUG-5 RunBoundHandle got=" + std::to_string(gotH));
        auto re = env.pool.ExecuteFunction(
            *fnElig, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
            [&](asIScriptContext& c) { gotElig = static_cast<int>(c.GetReturnDWord()); });
        Require(re.status == ExecutionStatus::Ok && gotElig == 155,
                "BUG-5 RunBoundEligible got=" + std::to_string(gotElig));
    }
    env.Shutdown();
    std::cout << "[stage19_hardening] TestBug5_PicBoundIneligibleTarget PASS\n";
}

void MutateViaOutRef(int& outVal, int val) noexcept {
    outVal = val;
}

struct LargePod5 {
    float a;
    float b;
    float c;
    float d;
    float e;
};

void TestBug6_And_Bug7_LdvAndVecSlotReuse() {
    for (JitMode mode : {JitMode::Off, JitMode::SafeFast, JitMode::MaxPerf}) {
        TestEnv env;
        env.Init(mode);
        Require(env.engine->RegisterGlobalFunction("void MutateViaOutRef(int &out, int)", asFUNCTION(MutateViaOutRef),
                                                   asCALL_CDECL) >= 0,
                "reg MutateViaOutRef");
        Require(env.engine->RegisterObjectType("LargePod5", sizeof(LargePod5),
                                               asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS) >= 0,
                "reg LargePod5");
        Require(env.engine->RegisterObjectProperty("LargePod5", "float a", asOFFSET(LargePod5, a)) >= 0, "prop a");
        Require(env.engine->RegisterObjectProperty("LargePod5", "float b", asOFFSET(LargePod5, b)) >= 0, "prop b");
        Require(env.engine->RegisterObjectProperty("LargePod5", "float c", asOFFSET(LargePod5, c)) >= 0, "prop c");
        Require(env.engine->RegisterObjectProperty("LargePod5", "float d", asOFFSET(LargePod5, d)) >= 0, "prop d");
        Require(env.engine->RegisterObjectProperty("LargePod5", "float e", asOFFSET(LargePod5, e)) >= 0, "prop e");
        const char* src = R"as(
int TestVecReuse(int seed) {
    int outVal = 0;
    {
        Vector v(float(seed), float(seed + 1), float(seed + 2));
        outVal += int(v.x + v.y + v.z);
    }
    {
        int a = seed * 3;
        int b = a + 7;
        float c = float(b) * 0.5f;
        outVal += a + b + int(c);
    }
    return outVal;
}
int TestLdvAlias(int n) {
    int acc = 0;
    int total = 0;
    for (int i = 0; i < n; ++i) {
        acc = i;
        MutateViaOutRef(acc, i * 2 + 1);
        total += acc;
    }
    return total;
}
int TestLdvTernaryAlias(int n) {
    int a = 0;
    int b = 0;
    int total = 0;
    for (int i = 0; i < n; ++i) {
        a = i;
        b = i + 1;
        MutateViaOutRef((i & 1) == 0 ? a : b, i * 2 + 1);
        total += a + b;
    }
    return total;
}
int TestLargePod(int seed) {
    LargePod5 p;
    p.a = float(seed);
    p.b = float(seed + 1);
    p.c = float(seed + 2);
    p.d = float(seed + 3);
    p.e = float(seed + 4);
    float s = p.a + p.b + p.c + p.d + p.e;
    p.e = p.d * 2.0f;
    return int(s + p.e);
}
)as";
        asIScriptModule* mod = env.engine->GetModule("reuse", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("reuse.as", src) >= 0 && mod->Build() >= 0, "build reuse");
        asIScriptFunction* fn = mod->GetFunctionByDecl("int TestVecReuse(int)");
        asIScriptFunction* fnLdv = mod->GetFunctionByDecl("int TestLdvAlias(int)");
        asIScriptFunction* fnLdvTern = mod->GetFunctionByDecl("int TestLdvTernaryAlias(int)");
        asIScriptFunction* fnLarge = mod->GetFunctionByDecl("int TestLargePod(int)");
        int got = 0;
        auto r = env.pool.ExecuteFunction(
            *fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
            [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
        Require(r.status == ExecutionStatus::Ok && got == (33 + 30 + 37 + 18),
                "TestVecReuse got=" + std::to_string(got));
        int gotLdv = 0;
        auto rLdv = env.pool.ExecuteFunction(
            *fnLdv, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); },
            [&](asIScriptContext& c) { gotLdv = static_cast<int>(c.GetReturnDWord()); });
        int expected = 0;
        for (int i = 0; i < 100; ++i) {
            expected += i * 2 + 1;
        }
        Require(rLdv.status == ExecutionStatus::Ok && gotLdv == expected,
                "TestLdvAlias got=" + std::to_string(gotLdv) + " expected=" + std::to_string(expected));
        int gotLdvTern = 0;
        auto rLdvTern = env.pool.ExecuteFunction(
            *fnLdvTern, 2, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); },
            [&](asIScriptContext& c) { gotLdvTern = static_cast<int>(c.GetReturnDWord()); });
        int expectedTern = 0;
        for (int i = 0; i < 100; ++i) {
            int a = i;
            int b = i + 1;
            if ((i & 1) == 0) {
                a = i * 2 + 1;
            } else {
                b = i * 2 + 1;
            }
            expectedTern += a + b;
        }
        Require(rLdvTern.status == ExecutionStatus::Ok && gotLdvTern == expectedTern,
                "TestLdvTernaryAlias got=" + std::to_string(gotLdvTern) + " expected=" + std::to_string(expectedTern));
        int gotLarge = 0;
        auto rLarge = env.pool.ExecuteFunction(
            *fnLarge, 3, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); },
            [&](asIScriptContext& c) { gotLarge = static_cast<int>(c.GetReturnDWord()); });
        Require(rLarge.status == ExecutionStatus::Ok && gotLarge == (5 + 6 + 7 + 8 + 9 + 16),
                "TestLargePod got=" + std::to_string(gotLarge));
        env.Shutdown();
    }
    std::cout << "[stage19_hardening] TestBug6_And_Bug7_LdvAndVecSlotReuse PASS\n";
}

void TestBug10_ScalarSlotReuseCmpuFloat() {
    TestEnv env;
    env.Init(JitMode::AdaptiveAuto);
    const char* src = R"as(
class Base {
    float v;
    Base(float x) { v = x; }
    float Step(float dt) { return v + dt; }
}
class A : Base { A(float x) { super(x); } float Step(float dt) override { return v + dt * 1.0f; } }
class B : Base { B(float x) { super(x); } float Step(float dt) override { return v + dt * 2.0f; } }
class C : Base { C(float x) { super(x); } float Step(float dt) override { return v + dt * 3.0f; } }
class D : Base { D(float x) { super(x); } float Step(float dt) override { return v + dt * 4.0f; } }
array<Base@> g_arr;
void Setup() {
    g_arr.resize(0);
    for (int i = 0; i < 16; ++i) {
        int t = i % 4;
        if (t == 0) g_arr.insertLast(A(1.0f));
        else if (t == 1) g_arr.insertLast(B(1.0f));
        else if (t == 2) g_arr.insertLast(C(1.0f));
        else g_arr.insertLast(D(1.0f));
    }
}
float Run(float dt) {
    float sum = 0.0f;
    for (uint i = 0; i < g_arr.length(); ++i) {
        sum += g_arr[i].Step(dt);
    }
    return sum;
}
void Clear() { g_arr.resize(0); }
)as";
    asIScriptModule* mod = env.engine->GetModule("b10", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("b10.as", src) >= 0 && mod->Build() >= 0, "build b10");
    Require(env.pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "reset globals b10");
    asIScriptFunction* setupFn = mod->GetFunctionByDecl("void Setup()");
    asIScriptFunction* runFn = mod->GetFunctionByDecl("float Run(float)");
    asIScriptFunction* clearFn = mod->GetFunctionByDecl("void Clear()");
    Require(env.pool.ExecuteFunction(*setupFn, 1, false).status == ExecutionStatus::Ok, "setup b10");
    for (int i = 0; i < 15; ++i) {
        env.jit.NotifyFrameBoundary();
        float got = 0.0f;
        auto rw = env.pool.ExecuteFunction(
            *runFn, 1, false, [](asIScriptContext& c) { c.SetArgFloat(0, 0.5f); },
            [&](asIScriptContext& c) { got = c.GetReturnFloat(); });
        Require(rw.status == ExecutionStatus::Ok && got == 36.0f,
                "b10 i=" + std::to_string(i) + " got=" + std::to_string(got) + " diag=" + rw.diagnostic);
    }
    Require(env.pool.ExecuteFunction(*clearFn, 1, false).status == ExecutionStatus::Ok, "clear b10");
    env.Shutdown();
    std::cout << "[stage19_hardening] TestBug10_ScalarSlotReuseCmpuFloat PASS\n";
}

void TestBug8_ArrayHandleIdiomGuardMiss() {
    TestEnv env;
    env.Init(JitMode::AdaptiveAuto);
    const char* src = R"as(
interface IBase {
    float Step();
}
class A : IBase { float v; A(float x) { v = x; } float Step() { return v + 1.0f; } }
class B : IBase { float v; B(float x) { v = x; } float Step() { return v + 2.0f; } }
class C : IBase { float v; C(float x) { v = x; } float Step() { return v + 3.0f; } }
class D : IBase { float v; D(float x) { v = x; } float Step() { return v + 4.0f; } }
class E : IBase { float v; E(float x) { v = x; } float Step() { return v + 5.0f; } }
array<IBase@> g_arr;
void Setup(int includeFifth) {
    g_arr.resize(0);
    for (int i = 0; i < 16; ++i) {
        int t = i % (includeFifth != 0 ? 5 : 4);
        if (t == 0) g_arr.insertLast(A(1.0f));
        else if (t == 1) g_arr.insertLast(B(1.0f));
        else if (t == 2) g_arr.insertLast(C(1.0f));
        else if (t == 3) g_arr.insertLast(D(1.0f));
        else g_arr.insertLast(E(1.0f));
    }
}
float Run() {
    float sum = 0.0f;
    for (uint i = 0; i < g_arr.length(); ++i) {
        sum += g_arr[i].Step();
    }
    return sum;
}
void Clear() { g_arr.resize(0); }
)as";
    asIScriptModule* mod = env.engine->GetModule("b8", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("b8.as", src) >= 0 && mod->Build() >= 0, "build b8");
    Require(env.pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "reset globals b8");
    asIScriptFunction* setupFn = mod->GetFunctionByDecl("void Setup(int)");
    asIScriptFunction* runFn = mod->GetFunctionByDecl("float Run()");
    asIScriptFunction* clearFn = mod->GetFunctionByDecl("void Clear()");
    auto rs4 = env.pool.ExecuteFunction(*setupFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 0); });
    Require(rs4.status == ExecutionStatus::Ok,
            "setup 4: " + rs4.diagnostic + " asResult=" + std::to_string(rs4.asResult));
    for (int i = 0; i < 40; ++i) {
        env.jit.NotifyFrameBoundary();
        auto rw = env.pool.ExecuteFunction(*runFn, 1, false);
        Require(rw.status == ExecutionStatus::Ok,
                "warmup 4 i=" + std::to_string(i) + ": " + rw.diagnostic + " asResult=" + std::to_string(rw.asResult));
    }
    auto rs5 = env.pool.ExecuteFunction(*setupFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 1); });
    Require(rs5.status == ExecutionStatus::Ok, "setup 5: " + rs5.diagnostic);
    for (int i = 0; i < 30; ++i) {
        env.jit.NotifyFrameBoundary();
        auto r5 = env.pool.ExecuteFunction(*runFn, 1, false);
        Require(r5.status == ExecutionStatus::Ok,
                "run 5 i=" + std::to_string(i) + ": " + r5.diagnostic + " asResult=" + std::to_string(r5.asResult));
    }
    const JitStats st = env.jit.GetStats();
    Require(st.guardExits > 0 || st.autoDemotions > 0, "BUG-8: expected guardExits > 0 on 5th subtype");
    Require(env.pool.ExecuteFunction(*clearFn, 1, false).status == ExecutionStatus::Ok, "clear");
    env.Shutdown();
    std::cout << "[stage19_hardening] TestBug8_ArrayHandleIdiomGuardMiss PASS (guard_exits=" << st.guardExits
              << " demotions=" << st.autoDemotions << ")\n";
}

void TestBug9_RefCpySmoke() {
    TestEnv env;
    env.Init(JitMode::MaxPerf);
    const char* src = R"as(
class RefItem {
    int id;
    RefItem(int x) { id = x; }
}
int RunRefCpy(int n) {
    RefItem@ a = null;
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        RefItem@ b = RefItem(i + 1);
        @a = b;
        sum += a.id;
    }
    @a = null;
    return sum;
}
)as";
    asIScriptModule* mod = env.engine->GetModule("b9", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("b9.as", src) >= 0 && mod->Build() >= 0, "build b9");
    asIScriptFunction* fn = mod->GetFunctionByDecl("int RunRefCpy(int)");
    int got = 0;
    auto r = env.pool.ExecuteFunction(
        *fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); },
        [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
    Require(r.status == ExecutionStatus::Ok && got == 210, "BUG-9 RunRefCpy got=" + std::to_string(got));
    env.Shutdown();
    std::cout << "[stage19_hardening] TestBug9_RefCpySmoke PASS\n";
}

void TestInlineCompoundAssignValueReg() {
    const char* src = R"as(
interface IAcc { float Tick(float d); }
class Box { float y; Box(float v) { y = v; } }
class AccA : IAcc {
    float x;
    Box@ sub;
    AccA(float a, float b) { x = a; @sub = Box(b); }
    float Tick(float d) {
        x += d * 1.5f;
        sub.y += d * 0.5f;
        return x + sub.y;
    }
}
class AccB : IAcc {
    float x;
    AccB(float a) { x = a; }
    float Tick(float d) {
        x += d * 2.0f;
        return x;
    }
}
array<IAcc@> g_accs;
void Setup() {
    g_accs.resize(0);
    g_accs.insertLast(AccA(1.0f, 2.0f));
    g_accs.insertLast(AccB(3.0f));
    g_accs.insertLast(AccA(4.0f, 5.0f));
    g_accs.insertLast(AccB(6.0f));
}
float Run(int iters) {
    float sum = 0.0f;
    for (int it = 0; it < iters; ++it) {
        for (uint i = 0; i < g_accs.length(); ++i) {
            sum += g_accs[i].Tick(0.25f);
        }
    }
    return sum;
}
void Clear() { g_accs.resize(0); }
)as";
    auto runMode = [&](JitMode mode) -> float {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("vr", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("vr.as", src) >= 0 && mod->Build() >= 0, "build vr");
        Require(env.pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "reset globals vr");
        asIScriptFunction* setupFn = mod->GetFunctionByDecl("void Setup()");
        asIScriptFunction* runFn = mod->GetFunctionByDecl("float Run(int)");
        asIScriptFunction* clearFn = mod->GetFunctionByDecl("void Clear()");
        Require(env.pool.ExecuteFunction(*setupFn, 1, false).status == ExecutionStatus::Ok, "setup vr");
        float out = 0.0f;
        for (int r = 0; r < 6; ++r) {
            env.jit.NotifyFrameBoundary();
            auto res = env.pool.ExecuteFunction(
                *runFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); },
                [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
            Require(res.status == ExecutionStatus::Ok, "run vr: " + res.diagnostic);
        }
        Require(env.pool.ExecuteFunction(*clearFn, 1, false).status == ExecutionStatus::Ok, "clear vr");
        env.Shutdown();
        return out;
    };
    const float ref = runMode(JitMode::Off);
    const float m2 = runMode(JitMode::MaxPerf);
    const float m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m2 && ref == m3, "inline compound assign mismatch ref=" + std::to_string(ref) +
                                        " m2=" + std::to_string(m2) + " m3=" + std::to_string(m3));
    std::cout << "[stage19_hardening] TestInlineCompoundAssignValueReg PASS (val=" << ref << ")\n";
}

void TestConstDivModStrengthReduction() {
    const char* src = R"as(
int TestSignedAll(int x) {
    uint acc = 0;
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 1) ^ ((uint(x % 1) << 1) | (uint(x % 1) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 2) ^ ((uint(x % 2) << 1) | (uint(x % 2) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -2) ^ ((uint(x % -2) << 1) | (uint(x % -2) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 3) ^ ((uint(x % 3) << 1) | (uint(x % 3) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -3) ^ ((uint(x % -3) << 1) | (uint(x % -3) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 4) ^ ((uint(x % 4) << 1) | (uint(x % 4) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -4) ^ ((uint(x % -4) << 1) | (uint(x % -4) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 5) ^ ((uint(x % 5) << 1) | (uint(x % 5) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 7) ^ ((uint(x % 7) << 1) | (uint(x % 7) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -7) ^ ((uint(x % -7) << 1) | (uint(x % -7) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 10) ^ ((uint(x % 10) << 1) | (uint(x % 10) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 13) ^ ((uint(x % 13) << 1) | (uint(x % 13) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -13) ^ ((uint(x % -13) << 1) | (uint(x % -13) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 16) ^ ((uint(x % 16) << 1) | (uint(x % 16) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 100) ^ ((uint(x % 100) << 1) | (uint(x % 100) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / -100) ^ ((uint(x % -100) << 1) | (uint(x % -100) >> 31));
    acc = ((acc << 3) | (acc >> 29)) ^ uint(x / 2147483647) ^
          ((uint(x % 2147483647) << 1) | (uint(x % 2147483647) >> 31));
    return int(acc);
}
int TestSignedNegOne(int x) {
    return int(((uint(x / -1) << 3) | (uint(x / -1) >> 29)) ^ uint(x % -1));
}
int TestSignedVarDiv(int x, int d) {
    return x / d;
}
int TestSignedVarMod(int x, int d) {
    return x % d;
}
int TestSignedConstNegOneMod(int x) {
    return x % -1;
}
uint TestUnsignedAll(uint x) {
    uint acc = 0;
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(1)) ^ ((x % uint(1)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(2)) ^ ((x % uint(2)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(3)) ^ ((x % uint(3)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(4)) ^ ((x % uint(4)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(5)) ^ ((x % uint(5)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(7)) ^ ((x % uint(7)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(10)) ^ ((x % uint(10)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(13)) ^ ((x % uint(13)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(16)) ^ ((x % uint(16)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(100)) ^ ((x % uint(100)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(641)) ^ ((x % uint(641)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(2147483647)) ^ ((x % uint(2147483647)) << 1);
    acc = ((acc << 3) | (acc >> 29)) ^ (x / uint(2147483649)) ^ ((x % uint(2147483649)) << 1);
    return acc;
}
int TestSignedLoop(int iters, int base) {
    uint acc = 0;
    for (int i = 0; i < iters; ++i) {
        int v = base + i;
        acc ^= uint(v / 7) ^ ((uint(v % 13) << 1) | (uint(v % 13) >> 31)) ^
               ((uint(v / -5) << 2) | (uint(v / -5) >> 30)) ^ ((uint(v % -11) << 3) | (uint(v % -11) >> 29));
    }
    return int(acc);
}
uint TestUnsignedLoop(int iters, uint base) {
    uint acc = 0;
    for (int i = 0; i < iters; ++i) {
        uint v = base + (uint(i) << 5) + uint(i);
        acc ^= (v / uint(3)) ^ ((v % uint(13)) << 1) ^ ((v / uint(7)) << 2) ^ ((v % uint(100)) << 3);
    }
    return acc;
}
)as";
    const std::int32_t sVals[] = {INT_MIN, INT_MIN + 1, -1000, -13, -7, -1, 0, 1, 7, 13, 1000, INT_MAX - 1, INT_MAX};
    const std::uint32_t uVals[] = {0u, 1u, 7u, 13u, 1000u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu};

    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("cdiv", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("cdiv.as", src) >= 0 && mod->Build() >= 0, "build cdiv");
        asIScriptFunction* fs = mod->GetFunctionByDecl("int TestSignedAll(int)");
        asIScriptFunction* fneg = mod->GetFunctionByDecl("int TestSignedNegOne(int)");
        asIScriptFunction* fnegm = mod->GetFunctionByDecl("int TestSignedConstNegOneMod(int)");
        asIScriptFunction* fvd = mod->GetFunctionByDecl("int TestSignedVarDiv(int, int)");
        asIScriptFunction* fvm = mod->GetFunctionByDecl("int TestSignedVarMod(int, int)");
        asIScriptFunction* fu = mod->GetFunctionByDecl("uint TestUnsignedAll(uint)");
        asIScriptFunction* fsl = mod->GetFunctionByDecl("int TestSignedLoop(int, int)");
        asIScriptFunction* ful = mod->GetFunctionByDecl("uint TestUnsignedLoop(int, uint)");
        std::vector<std::uint32_t> out;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            for (std::int32_t x : sVals) {
                std::uint32_t r = 0;
                auto res = env.pool.ExecuteFunction(
                    *fs, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(x)); },
                    [&](asIScriptContext& c) { r = c.GetReturnDWord(); });
                Require(res.status == ExecutionStatus::Ok, "TestSignedAll: " + res.diagnostic);
                if (w == 7) {
                    out.push_back(r);
                }
                if (x != INT_MIN) {
                    std::uint32_t rn = 0;
                    auto resn = env.pool.ExecuteFunction(
                        *fneg, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(x)); },
                        [&](asIScriptContext& c) { rn = c.GetReturnDWord(); });
                    Require(resn.status == ExecutionStatus::Ok, "TestSignedNegOne: " + resn.diagnostic);
                    if (w == 7) {
                        out.push_back(rn);
                    }
                }
            }
            for (std::uint32_t x : uVals) {
                std::uint32_t r = 0;
                auto res = env.pool.ExecuteFunction(
                    *fu, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(x)); },
                    [&](asIScriptContext& c) { r = c.GetReturnDWord(); });
                Require(res.status == ExecutionStatus::Ok, "TestUnsignedAll: " + res.diagnostic);
                if (w == 7) {
                    out.push_back(r);
                }
            }
        }
        std::uint32_t rl = 0;
        Require(env.pool.ExecuteFunction(
                            *fsl, 1, false,
                            [](asIScriptContext& c) {
                                c.SetArgDWord(0, 200);
                                c.SetArgDWord(1, static_cast<asDWORD>(-100));
                            },
                            [&](asIScriptContext& c) { rl = c.GetReturnDWord(); })
                        .status == ExecutionStatus::Ok,
                "TestSignedLoop");
        out.push_back(rl);
        Require(env.pool.ExecuteFunction(
                            *ful, 1, false,
                            [](asIScriptContext& c) {
                                c.SetArgDWord(0, 200);
                                c.SetArgDWord(1, 0x80000000u);
                            },
                            [&](asIScriptContext& c) { rl = c.GetReturnDWord(); })
                        .status == ExecutionStatus::Ok,
                "TestUnsignedLoop");
        out.push_back(rl);
        auto checkOverflow = [&](asIScriptFunction* fn, bool twoArg, const char* label) {
            for (int w = 0; w < 8; ++w) {
                env.jit.NotifyFrameBoundary();
                auto r = env.pool.ExecuteFunction(*fn, 1, false, [&](asIScriptContext& c) {
                    c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
                    if (twoArg) {
                        c.SetArgDWord(1, static_cast<asDWORD>(-1));
                    }
                });
                Require(r.status == ExecutionStatus::Exception &&
                            r.diagnostic.find("Overflow in integer division") != std::string::npos,
                        std::string(label) + " expected overflow exc, got status=" +
                            std::to_string(static_cast<int>(r.status)) + " diag=" + r.diagnostic);
            }
        };
        checkOverflow(fneg, false, "const div -1");
        checkOverflow(fnegm, false, "const mod -1");
        checkOverflow(fvd, true, "var div -1");
        checkOverflow(fvm, true, "var mod -1");
        env.Shutdown();
        return out;
    };

    const auto ref = runMode(JitMode::Off);
    const auto m2 = runMode(JitMode::MaxPerf);
    const auto m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref.size() == m2.size() && ref.size() == m3.size(), "cdiv size mismatch");
    for (std::size_t i = 0; i < ref.size(); ++i) {
        Require(ref[i] == m2[i] && ref[i] == m3[i],
                "cdiv mismatch at i=" + std::to_string(i) + " ref=" + std::to_string(ref[i]) +
                    " m2=" + std::to_string(m2[i]) + " m3=" + std::to_string(m3[i]));
    }
    std::cout << "[stage19_hardening] TestConstDivModStrengthReduction PASS (" << ref.size() << " cases)\n";
}

void TestFusedFloatCmpJumpNanParity() {
    const char* src = R"as(
int EvalOps(float a, float b) {
    int mask = 0;
    if (a == b) mask |= 1;
    if (a != b) mask |= 2;
    if (a < b) mask |= 4;
    if (a <= b) mask |= 8;
    if (a > b) mask |= 16;
    if (a >= b) mask |= 32;
    if (a == 0.0f) mask |= 64;
    if (a != 0.0f) mask |= 128;
    if (a < 0.0f) mask |= 256;
    if (a <= 0.0f) mask |= 512;
    if (a > 0.0f) mask |= 1024;
    if (a >= 0.0f) mask |= 2048;
    return mask;
}
)as";
    const float vals[] = {
        -std::numeric_limits<float>::infinity(), -1.5f, -0.0f, 0.0f, 1.5f, std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN()};
    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("fcmp", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("fcmp.as", src) >= 0 && mod->Build() >= 0, "build fcmp");
        asIScriptFunction* fn = mod->GetFunctionByDecl("int EvalOps(float, float)");
        std::vector<int> out;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            for (float a : vals) {
                for (float b : vals) {
                    int m = 0;
                    auto res = env.pool.ExecuteFunction(
                        *fn, 1, false,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, a);
                            c.SetArgFloat(1, b);
                        },
                        [&](asIScriptContext& c) { m = static_cast<int>(c.GetReturnDWord()); });
                    Require(res.status == ExecutionStatus::Ok, "EvalOps: " + res.diagnostic);
                    if (w == 7) {
                        out.push_back(m);
                    }
                }
            }
        }
        env.Shutdown();
        return out;
    };
    const auto ref = runMode(JitMode::Off);
    const auto m2 = runMode(JitMode::MaxPerf);
    const auto m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m2 && ref == m3, "fcmp NaN/zero parity mismatch");
    std::cout << "[stage19_hardening] TestFusedFloatCmpJumpNanParity PASS (" << ref.size() << " pairs)\n";
}

struct TrackedRefObj {
    int refCount = 1;
    int value = 0;
    static int liveInstances;

    void AddRef() {
        ++refCount;
    }
    void Release() {
        if (--refCount == 0) {
            --liveInstances;
            delete this;
        }
    }
};
int TrackedRefObj::liveInstances = 0;

void TestInlinePshVPtrAddSiFusion() {
    const char* src = R"as(
interface ISim {
    void Step(float dt);
    float ReadSum();
}
class BodyA : ISim {
    Vector pos;
    Vector vel;
    BodyA(float x) {
        pos = Vector(x, x + 1.0f, x + 2.0f);
        vel = Vector(1.5f, -0.5f, 2.0f);
    }
    void Step(float dt) {
        pos.x += vel.x * dt;
        pos.y = pos.y + vel.y * dt;
        pos.z += vel.z * dt;
        vel.x = vel.x * 0.99f;
    }
    float ReadSum() { return pos.x + pos.y + pos.z + vel.x; }
}
class BodyB : ISim {
    Vector origin;
    float bias;
    BodyB(float x) {
        origin = Vector(x * 0.5f, 2.0f, -1.0f);
        bias = 3.0f;
    }
    void Step(float dt) {
        origin.x += bias * dt;
        origin.y -= dt;
        bias += 0.1f * dt;
    }
    float ReadSum() { return origin.x + origin.y + origin.z + bias; }
}
float RunAll(array<ISim@>@ items, int ticks, float dt) {
    for (int t = 0; t < ticks; ++t) {
        for (uint i = 0; i < items.length(); ++i) {
            items[i].Step(dt);
        }
    }
    float s = 0.0f;
    for (uint i = 0; i < items.length(); ++i) {
        s += items[i].ReadSum();
    }
    return s;
}
)as";
    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("inlf", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("inlf.as", src) >= 0 && mod->Build() >= 0, "build inlf");
        asIScriptFunction* fn = mod->GetFunctionByDecl("float RunAll(array<ISim@>@, int, float)");
        asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<ISim@>");
        Require(arrTi != nullptr, "arrTi");
        asITypeInfo* tiA = mod->GetTypeInfoByName("BodyA");
        asITypeInfo* tiB = mod->GetTypeInfoByName("BodyB");
        CScriptArray* arr = CScriptArray::Create(arrTi);
        for (int i = 0; i < 6; ++i) {
            asITypeInfo* ti = (i % 2 == 0) ? tiA : tiB;
            const char* decl = (i % 2 == 0) ? "BodyA@ BodyA(float)" : "BodyB@ BodyB(float)";
            asIScriptFunction* fac = ti->GetFactoryByDecl(decl);
            asIScriptObject* obj = nullptr;
            auto r = env.pool.ExecuteFunction(
                *fac, 1, false, [&](asIScriptContext& c) { c.SetArgFloat(0, static_cast<float>(i)); },
                [&](asIScriptContext& c) {
                    auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                    if (o != nullptr) {
                        o->AddRef();
                    }
                    obj = o;
                });
            Require(r.status == ExecutionStatus::Ok && obj != nullptr, "spawn body");
            arr->InsertLast(&obj);
            obj->Release();
        }
        float out = 0.0f;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            auto r = env.pool.ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, arr);
                    c.SetArgDWord(1, 32);
                    c.SetArgFloat(2, 0.016f);
                },
                [&](asIScriptContext& c) { out = c.GetReturnFloat(); });
            Require(r.status == ExecutionStatus::Ok, "RunAll: " + r.diagnostic);
        }
        arr->Release();
        env.Shutdown();
        return out;
    };
    const float ref = runMode(JitMode::Off);
    const float m1 = runMode(JitMode::SafeFast);
    const float m2 = runMode(JitMode::MaxPerf);
    const float m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "inline PshVPtr+ADDSi fusion mismatch");
    std::cout << "[stage19_hardening] TestInlinePshVPtrAddSiFusion PASS\n";
}

void TestFastCallBridgeLocalHandlesAndPods() {
    const char* src = R"as(
class Holder {
    TrackedRef@ ref;
    Holder(TrackedRef@ r) { @ref = r; }
    int UseLocalPodAndHandle(int scale) {
        Vector v(1.0f, 2.0f, 3.0f);
        TrackedRef@ local = ref;
        if (local is null) return -1;
        return local.value * scale + int(v.x + v.y + v.z);
    }
    int ThrowWithLocalHandle(int denom) {
        TrackedRef@ local = ref;
        if (local is null) return -1;
        return local.value / denom;
    }
    int DirtyStack() {
        int a = -559038737;
        int b = -559038737;
        int c = -559038737;
        int d = -559038737;
        int e = -559038737;
        int f = -559038737;
        int g = -559038737;
        int h = -559038737;
        return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h;
    }
}
)as";
    for (JitMode mode : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
        TestEnv env;
        env.Init(mode);
        Require(env.engine->RegisterObjectType("TrackedRef", 0, asOBJ_REF) >= 0, "reg TrackedRef");
        Require(env.engine->RegisterObjectBehaviour("TrackedRef", asBEHAVE_ADDREF, "void f()",
                                                    asMETHOD(TrackedRefObj, AddRef), asCALL_THISCALL) >= 0,
                "reg addref");
        Require(env.engine->RegisterObjectBehaviour("TrackedRef", asBEHAVE_RELEASE, "void f()",
                                                    asMETHOD(TrackedRefObj, Release), asCALL_THISCALL) >= 0,
                "reg release");
        Require(env.engine->RegisterObjectProperty("TrackedRef", "int value", asOFFSET(TrackedRefObj, value)) >= 0,
                "reg value");
        asIScriptModule* mod = env.engine->GetModule("fcb", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("fcb.as", src) >= 0 && mod->Build() >= 0, "build fcb");
        asITypeInfo* ti = mod->GetTypeInfoByName("Holder");
        asIScriptFunction* fac = ti->GetFactoryByDecl("Holder@ Holder(TrackedRef@)");
        asIScriptFunction* fnOk = ti->GetMethodByDecl("int UseLocalPodAndHandle(int)");
        asIScriptFunction* fnThrow = ti->GetMethodByDecl("int ThrowWithLocalHandle(int)");
        asIScriptFunction* fnDirty = ti->GetMethodByDecl("int DirtyStack()");

        TrackedRefObj::liveInstances = 1;
        auto* tracked = new TrackedRefObj();
        tracked->value = 7;

        asIScriptObject* obj = nullptr;
        auto rFac = env.pool.ExecuteFunction(
            *fac, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, tracked); },
            [&](asIScriptContext& c) {
                auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (o != nullptr) {
                    o->AddRef();
                }
                obj = o;
            });
        Require(rFac.status == ExecutionStatus::Ok && obj != nullptr, "spawn Holder");
        const int baseRef = tracked->refCount;
        Require(baseRef == 2, "expected refCount == 2");

        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            jit::FastJitArg a0 = jit::FastJitArg::MakeI32(3);
            jit::FastJitReturn ret;
            ret.kind = jit::FastJitRetKind::I32;
            auto st = env.pool.ExecuteFastCall(
                *fnOk, obj, 1, &a0, 1, &ret, [&](asIScriptContext& c) { c.SetArgDWord(0, 3); },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
            Require(st == ExecutionStatus::Ok && ret.AsI32() == 27, "UseLocalPodAndHandle result");
        }
        {
            auto dRes =
                env.pool.ExecuteFunction(*fnDirty, 1, false, [&](asIScriptContext& c) { c.SetObject(obj); }, {});
            Require(dRes.status == ExecutionStatus::Ok, "DirtyStack");
            jit::ResetFastEntryCount();
            jit::FastJitArg a0 = jit::FastJitArg::MakeI32(5);
            jit::FastJitReturn ret;
            ret.kind = jit::FastJitRetKind::I32;
            Require(env.pool.ExecuteFastCall(
                        *fnOk, obj, 1, &a0, 1, &ret, [&](asIScriptContext& c) { c.SetArgDWord(0, 5); },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) == ExecutionStatus::Ok,
                    "UseLocalPodAndHandle after DirtyStack");
            Require(ret.AsI32() == 41, "UseLocalPodAndHandle value after DirtyStack");
            Require(jit::GetFastEntryCount() >= 1, "expected FastCallBridge hit for local handle method");
            Require(tracked->refCount == baseRef, "refCount leak on normal return");
        }
        {
            jit::FastJitArg z = jit::FastJitArg::MakeI32(0);
            jit::FastJitReturn ret;
            ret.kind = jit::FastJitRetKind::I32;
            auto st = env.pool.ExecuteFastCall(
                *fnThrow, obj, 1, &z, 1, &ret, [&](asIScriptContext& c) { c.SetArgDWord(0, 0); },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); });
            Require(st == ExecutionStatus::Exception, "expected exception in ThrowWithLocalHandle");
            Require(tracked->refCount == baseRef, "refCount leak on exception unwind");
        }
        obj->Release();
        tracked->Release();
        Require(TrackedRefObj::liveInstances == 0, "TrackedRefObj leaked");
        env.Shutdown();
    }
    std::cout << "[stage19_hardening] TestFastCallBridgeLocalHandlesAndPods PASS\n";
}

void TestDenseSwitchJumpTable() {
    const char* src = R"as(
int Dispatch(int x) {
    switch (x) {
    case 0: return 11;
    case 1: return 23;
    case 2: return 37;
    case 3: return 53;
    case 4: return 71;
    case 5: return 89;
    case 6: return 101;
    case 7: return 127;
    case 8: return 149;
    case 9: return 173;
    case 10: return 199;
    case 11: return 223;
    default: return -999;
    }
}
)as";
    const int inputs[] = {INT_MIN, -100, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 1000, INT_MAX};
    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("swjt", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("swjt.as", src) >= 0 && mod->Build() >= 0, "build swjt");
        asIScriptFunction* fn = mod->GetFunctionByDecl("int Dispatch(int)");
        std::vector<int> out;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            for (int v : inputs) {
                int rVal = 0;
                auto r = env.pool.ExecuteFunction(
                    *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(v)); },
                    [&](asIScriptContext& c) { rVal = static_cast<int>(c.GetReturnDWord()); });
                Require(r.status == ExecutionStatus::Ok, "Dispatch: " + r.diagnostic);
                if (w == 7) {
                    out.push_back(rVal);
                }
            }
        }
        env.Shutdown();
        return out;
    };
    const auto ref = runMode(JitMode::Off);
    const auto m1 = runMode(JitMode::SafeFast);
    const auto m2 = runMode(JitMode::MaxPerf);
    const auto m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "dense switch jump table mismatch");
    std::cout << "[stage19_hardening] TestDenseSwitchJumpTable PASS (" << ref.size() << " cases)\n";
}

void TestUnsignedFloatAndX64Int64Parity() {
    const char* src = R"as(
float UToF(uint u) { return float(u); }
uint FToU(float f) { return uint(f); }
double UToD(uint u) { return double(u); }
uint DToU(double d) { return uint(d); }
int I64ToI(int64 v) { return int(v); }
int64 UToI64(uint u) { return int64(u); }
int64 IToI64(int i) { return int64(i); }
int64 OpsI64(int64 a, int64 b, uint sh) {
    int64 s = (a + b) - (a ^ b);
    int64 m = (a * 3) + (~b) - (-a);
    int64 bw = (a & b) | (a ^ (b + 1));
    int64 sl = a << sh;
    int64 sr = a >> sh;
    return s ^ m ^ bw ^ sl ^ sr;
}
uint64 OpsU64(uint64 a, uint64 b, uint sh) {
    return (a >> sh) ^ (a << (sh & 31)) ^ (a + b);
}
int64 DivI64(int64 a, int64 b) { return a / b; }
int64 ModI64(int64 a, int64 b) { return a % b; }
uint64 DivU64(uint64 a, uint64 b) { return a / b; }
uint64 ModU64(uint64 a, uint64 b) { return a % b; }
int CmpI64(int64 a, int64 b) {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}
int CmpU64(uint64 a, uint64 b) {
    if (a < b) return -1;
    if (a > b) return 1;
    return 0;
}
)as";
    const asDWORD uInputs[] = {0u, 1u, 42u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFF00u, 0xFFFFFFFFu};
    const float fInputs[] = {0.0f, 1.5f, -1.5f, -2147483648.0f, 2147483520.0f, 2147483648.0f, 4294967040.0f};
    const double dInputs[] = {0.0, 1.75, -1.75, -2147483648.0, 2147483647.9, 2147483648.0, 4294967295.0};
    const std::int64_t i64Pairs[][2] = {
        {0, 1},
        {1234567890123LL, -987654321LL},
        {std::numeric_limits<std::int64_t>::max(), 7},
        {std::numeric_limits<std::int64_t>::min(), 2},
        {-42, -5},
    };
    const std::int64_t i64ArithPairs[][2] = {
        {0, 1},
        {1234567890123LL, -987654321LL},
        {std::numeric_limits<std::int64_t>::max() / 8, 7},
        {std::numeric_limits<std::int64_t>::min() / 8, 2},
        {-42, -5},
    };
    const asQWORD u64Pairs[][2] = {
        {0ULL, 1ULL},
        {0xFFFFFFFFFFFFFFFFULL, 0x123456789ABCDEFULL},
        {0x8000000000000000ULL, 3ULL},
    };
    const asDWORD shifts[] = {0u, 1u, 31u, 32u, 63u};

    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("conv64", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("conv64.as", src) >= 0 && mod->Build() >= 0, "build conv64");
        auto* fnUToF = mod->GetFunctionByDecl("float UToF(uint)");
        auto* fnFToU = mod->GetFunctionByDecl("uint FToU(float)");
        auto* fnUToD = mod->GetFunctionByDecl("double UToD(uint)");
        auto* fnDToU = mod->GetFunctionByDecl("uint DToU(double)");
        auto* fnI64ToI = mod->GetFunctionByDecl("int I64ToI(int64)");
        auto* fnUToI64 = mod->GetFunctionByDecl("int64 UToI64(uint)");
        auto* fnIToI64 = mod->GetFunctionByDecl("int64 IToI64(int)");
        auto* fnOpsI64 = mod->GetFunctionByDecl("int64 OpsI64(int64, int64, uint)");
        auto* fnOpsU64 = mod->GetFunctionByDecl("uint64 OpsU64(uint64, uint64, uint)");
        auto* fnDivI64 = mod->GetFunctionByDecl("int64 DivI64(int64, int64)");
        auto* fnModI64 = mod->GetFunctionByDecl("int64 ModI64(int64, int64)");
        auto* fnDivU64 = mod->GetFunctionByDecl("uint64 DivU64(uint64, uint64)");
        auto* fnModU64 = mod->GetFunctionByDecl("uint64 ModU64(uint64, uint64)");
        auto* fnCmpI64 = mod->GetFunctionByDecl("int CmpI64(int64, int64)");
        auto* fnCmpU64 = mod->GetFunctionByDecl("int CmpU64(uint64, uint64)");

        std::vector<std::uint64_t> out;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            const bool rec = (w == 7);
            for (asDWORD u : uInputs) {
                float fv = 0.0f;
                double dv = 0.0;
                asQWORD qv = 0;
                auto r1 = env.pool.ExecuteFunction(
                    *fnUToF, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, u); },
                    [&](asIScriptContext& c) { fv = c.GetReturnFloat(); });
                auto r2 = env.pool.ExecuteFunction(
                    *fnUToD, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, u); },
                    [&](asIScriptContext& c) { dv = c.GetReturnDouble(); });
                auto r3 = env.pool.ExecuteFunction(
                    *fnUToI64, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, u); },
                    [&](asIScriptContext& c) { qv = c.GetReturnQWord(); });
                Require(r1.status == ExecutionStatus::Ok && r2.status == ExecutionStatus::Ok &&
                            r3.status == ExecutionStatus::Ok,
                        "unsigned conversions failed");
                if (rec) {
                    std::uint32_t fb = 0;
                    std::uint64_t db = 0;
                    std::memcpy(&fb, &fv, sizeof(fb));
                    std::memcpy(&db, &dv, sizeof(db));
                    out.push_back(fb);
                    out.push_back(db);
                    out.push_back(qv);
                }
            }
            for (float f : fInputs) {
                asDWORD rv = 0;
                auto r = env.pool.ExecuteFunction(
                    *fnFToU, 1, false, [&](asIScriptContext& c) { c.SetArgFloat(0, f); },
                    [&](asIScriptContext& c) { rv = c.GetReturnDWord(); });
                Require(r.status == ExecutionStatus::Ok, "FToU failed");
                if (rec) {
                    out.push_back(rv);
                }
            }
            for (double d : dInputs) {
                asDWORD rv = 0;
                auto r = env.pool.ExecuteFunction(
                    *fnDToU, 1, false, [&](asIScriptContext& c) { c.SetArgDouble(0, d); },
                    [&](asIScriptContext& c) { rv = c.GetReturnDWord(); });
                Require(r.status == ExecutionStatus::Ok, "DToU failed");
                if (rec) {
                    out.push_back(rv);
                }
            }
            for (int iv : {INT_MIN, -1, 0, 1, INT_MAX}) {
                asQWORD qv = 0;
                auto r = env.pool.ExecuteFunction(
                    *fnIToI64, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(iv)); },
                    [&](asIScriptContext& c) { qv = c.GetReturnQWord(); });
                Require(r.status == ExecutionStatus::Ok, "IToI64 failed");
                if (rec) {
                    out.push_back(qv);
                }
            }
            for (const auto& pair : i64Pairs) {
                asDWORD lo = 0;
                asQWORD d = 0, m = 0;
                int cmp = 0;
                auto rLo = env.pool.ExecuteFunction(
                    *fnI64ToI, 1, false, [&](asIScriptContext& c) { c.SetArgQWord(0, static_cast<asQWORD>(pair[0])); },
                    [&](asIScriptContext& c) { lo = c.GetReturnDWord(); });
                auto rD = env.pool.ExecuteFunction(
                    *fnDivI64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, static_cast<asQWORD>(pair[0]));
                        c.SetArgQWord(1, static_cast<asQWORD>(pair[1]));
                    },
                    [&](asIScriptContext& c) { d = c.GetReturnQWord(); });
                auto rM = env.pool.ExecuteFunction(
                    *fnModI64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, static_cast<asQWORD>(pair[0]));
                        c.SetArgQWord(1, static_cast<asQWORD>(pair[1]));
                    },
                    [&](asIScriptContext& c) { m = c.GetReturnQWord(); });
                auto rC = env.pool.ExecuteFunction(
                    *fnCmpI64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, static_cast<asQWORD>(pair[0]));
                        c.SetArgQWord(1, static_cast<asQWORD>(pair[1]));
                    },
                    [&](asIScriptContext& c) { cmp = static_cast<int>(c.GetReturnDWord()); });
                Require(rLo.status == ExecutionStatus::Ok && rD.status == ExecutionStatus::Ok &&
                            rM.status == ExecutionStatus::Ok && rC.status == ExecutionStatus::Ok,
                        "i64 ops failed");
                if (rec) {
                    out.push_back(lo);
                    out.push_back(d);
                    out.push_back(m);
                    out.push_back(static_cast<std::uint64_t>(static_cast<std::int64_t>(cmp)));
                }
            }
            for (const auto& pair : i64ArithPairs) {
                for (asDWORD sh : shifts) {
                    asQWORD op = 0;
                    auto rOp = env.pool.ExecuteFunction(
                        *fnOpsI64, 1, false,
                        [&](asIScriptContext& c) {
                            c.SetArgQWord(0, static_cast<asQWORD>(pair[0]));
                            c.SetArgQWord(1, static_cast<asQWORD>(pair[1]));
                            c.SetArgDWord(2, sh);
                        },
                        [&](asIScriptContext& c) { op = c.GetReturnQWord(); });
                    Require(rOp.status == ExecutionStatus::Ok, "OpsI64 failed");
                    if (rec) {
                        out.push_back(op);
                    }
                }
            }
            for (const auto& pair : u64Pairs) {
                asQWORD d = 0, m = 0;
                int cmp = 0;
                auto rD = env.pool.ExecuteFunction(
                    *fnDivU64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, pair[0]);
                        c.SetArgQWord(1, pair[1]);
                    },
                    [&](asIScriptContext& c) { d = c.GetReturnQWord(); });
                auto rM = env.pool.ExecuteFunction(
                    *fnModU64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, pair[0]);
                        c.SetArgQWord(1, pair[1]);
                    },
                    [&](asIScriptContext& c) { m = c.GetReturnQWord(); });
                auto rC = env.pool.ExecuteFunction(
                    *fnCmpU64, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgQWord(0, pair[0]);
                        c.SetArgQWord(1, pair[1]);
                    },
                    [&](asIScriptContext& c) { cmp = static_cast<int>(c.GetReturnDWord()); });
                Require(rD.status == ExecutionStatus::Ok && rM.status == ExecutionStatus::Ok &&
                            rC.status == ExecutionStatus::Ok,
                        "u64 ops failed");
                if (rec) {
                    out.push_back(d);
                    out.push_back(m);
                    out.push_back(static_cast<std::uint64_t>(static_cast<std::int64_t>(cmp)));
                }
                for (asDWORD sh : shifts) {
                    asQWORD op = 0;
                    auto rOp = env.pool.ExecuteFunction(
                        *fnOpsU64, 1, false,
                        [&](asIScriptContext& c) {
                            c.SetArgQWord(0, pair[0]);
                            c.SetArgQWord(1, pair[1]);
                            c.SetArgDWord(2, sh);
                        },
                        [&](asIScriptContext& c) { op = c.GetReturnQWord(); });
                    Require(rOp.status == ExecutionStatus::Ok, "OpsU64 failed");
                    if (rec) {
                        out.push_back(op);
                    }
                }
            }
            if (rec) {
                const asQWORD minI64 = static_cast<asQWORD>(std::numeric_limits<std::int64_t>::min());
                const asQWORD negOne = static_cast<asQWORD>(-1LL);
                Require(env.pool.ExecuteFunction(*fnDivI64, 1, false,
                                                 [&](asIScriptContext& c) {
                                                     c.SetArgQWord(0, minI64);
                                                     c.SetArgQWord(1, negOne);
                                                 },
                                                 {})
                                .status == ExecutionStatus::Exception,
                        "DIVi64 INT64_MIN/-1 must throw");
                Require(env.pool.ExecuteFunction(*fnModI64, 1, false,
                                                 [&](asIScriptContext& c) {
                                                     c.SetArgQWord(0, minI64);
                                                     c.SetArgQWord(1, negOne);
                                                 },
                                                 {})
                                .status == ExecutionStatus::Exception,
                        "MODi64 INT64_MIN/-1 must throw");
                Require(env.pool.ExecuteFunction(*fnDivI64, 1, false,
                                                 [&](asIScriptContext& c) {
                                                     c.SetArgQWord(0, 7ULL);
                                                     c.SetArgQWord(1, 0ULL);
                                                 },
                                                 {})
                                .status == ExecutionStatus::Exception,
                        "DIVi64 by 0 must throw");
                Require(env.pool.ExecuteFunction(*fnDivU64, 1, false,
                                                 [&](asIScriptContext& c) {
                                                     c.SetArgQWord(0, 7ULL);
                                                     c.SetArgQWord(1, 0ULL);
                                                 },
                                                 {})
                                .status == ExecutionStatus::Exception,
                        "DIVu64 by 0 must throw");
            }
        }
        env.Shutdown();
        return out;
    };
    const auto ref = runMode(JitMode::Off);
    const auto m1 = runMode(JitMode::SafeFast);
    const auto m2 = runMode(JitMode::MaxPerf);
    const auto m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "unsigned/float/i64 parity mismatch");
    std::cout << "[stage19_hardening] TestUnsignedFloatAndX64Int64Parity PASS (" << ref.size() << " values)\n";
}

struct HardeningVars {
    float health = 100.0f;
    Vec3Value origin{};
};

struct HardeningVarsWrap {
    int refCount = 1;
    HardeningVars* rawPtr = nullptr;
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
        if (rawPtr == nullptr || (liveEpochPtr != nullptr && *liveEpochPtr != cachedEpoch) ||
            (liveFreePtr != nullptr && *liveFreePtr != 0) ||
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return 0.0f;
        }
        return rawPtr->health;
    }
    void SetHealth(float v) noexcept {
        if (rawPtr == nullptr || (liveEpochPtr != nullptr && *liveEpochPtr != cachedEpoch) ||
            (liveFreePtr != nullptr && *liveFreePtr != 0) ||
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial) ||
            (isLoadingPtr != nullptr && *isLoadingPtr != 0)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars write");
            }
            return;
        }
        rawPtr->health = v;
    }
    Vec3Value GetOrigin() const noexcept {
        if (rawPtr == nullptr || (liveEpochPtr != nullptr && *liveEpochPtr != cachedEpoch) ||
            (liveFreePtr != nullptr && *liveFreePtr != 0) ||
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return {};
        }
        return rawPtr->origin;
    }
    void SetOrigin(const Vec3Value& v) noexcept {
        if (rawPtr == nullptr || (liveEpochPtr != nullptr && *liveEpochPtr != cachedEpoch) ||
            (liveFreePtr != nullptr && *liveFreePtr != 0) ||
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial) ||
            (isLoadingPtr != nullptr && *isLoadingPtr != 0)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars write");
            }
            return;
        }
        rawPtr->origin = v;
    }
};

static int* g_hardeningFreePtr = nullptr;

float PureNoDestroyHelper(float x) noexcept {
    return x * 0.5f + 1.0f;
}

void MaybeDestroyHelper() noexcept {
    if (g_hardeningFreePtr != nullptr) {
        *g_hardeningFreePtr = 1;
    }
}

void TestUnifiedLicmAndBbEvGuardCse() {
    const char* src = R"as(
float LoopBoth(MockVars@ ev, array<float>@ arr) {
    float s = 0.0f;
    for (uint i = 0; i < arr.length(); ++i) {
        s += ev.health + arr[i];
    }
    return s;
}
float StraightLineKeep(MockVars@ ev) {
    float h = ev.health;
    Vector o = ev.origin;
    float adj = PureNoDestroy(h);
    ev.health = adj + o.x;
    ev.origin = Vector(o.x + 1.0f, o.y + 2.0f, o.z + 3.0f);
    return ev.health + ev.origin.y;
}
float StraightLineDestroy(MockVars@ ev) {
    float h = ev.health;
    MaybeDestroy();
    return h + ev.health;
}
)as";
    auto runMode = [&](JitMode mode) {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterStdString(engine);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath");
        Require(engine->RegisterObjectType("MockVars", 0, asOBJ_REF) >= 0, "reg MockVars");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_ADDREF, "void f()",
                                                asMETHOD(HardeningVarsWrap, AddRef), asCALL_THISCALL) >= 0,
                "MockVars addref");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(HardeningVarsWrap, Release), asCALL_THISCALL) >= 0,
                "MockVars release");
        Require(engine->RegisterObjectMethod("MockVars", "float get_health() const property",
                                             asMETHOD(HardeningVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "get_health");
        Require(engine->RegisterObjectMethod("MockVars", "void set_health(float) property",
                                             asMETHOD(HardeningVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "set_health");
        Require(engine->RegisterObjectMethod("MockVars", "Vector get_origin() const property",
                                             asMETHOD(HardeningVarsWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "get_origin");
        Require(engine->RegisterObjectMethod("MockVars", "void set_origin(const Vector &in) property",
                                             asMETHOD(HardeningVarsWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "set_origin");
        Require(engine->RegisterGlobalFunction("float PureNoDestroy(float)", asFUNCTION(PureNoDestroyHelper),
                                               asCALL_CDECL) >= 0,
                "reg PureNoDestroy");
        Require(engine->RegisterGlobalFunction("void MaybeDestroy()", asFUNCTION(MaybeDestroyHelper), asCALL_CDECL) >=
                    0,
                "reg MaybeDestroy");

        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "pool attach");
        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        desc.nativeEffectDecls.push_back({"float PureNoDestroy(float)", jit::NativeEffectFlags::kThinCallSafe |
                                                                            jit::NativeEffectFlags::kNoMemoryWrites |
                                                                            jit::NativeEffectFlags::kNoEntityDestroy});
        desc.entVars.typeName = "MockVars";
        desc.entVars.unchecked = false;
        desc.entVars.inlineRefcount = true;
        desc.entVars.rawPtrOffset = offsetof(HardeningVarsWrap, rawPtr);
        desc.entVars.liveEpochPtrOffset = offsetof(HardeningVarsWrap, liveEpochPtr);
        desc.entVars.cachedEpochOffset = offsetof(HardeningVarsWrap, cachedEpoch);
        desc.entVars.liveFreePtrOffset = offsetof(HardeningVarsWrap, liveFreePtr);
        desc.entVars.liveSerialPtrOffset = offsetof(HardeningVarsWrap, liveSerialPtr);
        desc.entVars.cachedSerialOffset = offsetof(HardeningVarsWrap, cachedSerial);
        desc.entVars.isLoadingPtrOffset = offsetof(HardeningVarsWrap, isLoadingPtr);
        desc.entVars.refCountOffset = offsetof(HardeningVarsWrap, refCount);
        desc.entVars.fields = {
            {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(HardeningVars, health)},
            {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(HardeningVars, health)},
            {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(HardeningVars, origin)},
            {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(HardeningVars, origin)},
        };
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.entVarsUnchecked = false;
        Require(jit.Attach(*engine, opts, err, &desc), "jit attach");

        asIScriptModule* mod = engine->GetModule("ulicm", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ulicm.as", src) >= 0 && mod->Build() >= 0, "build ulicm");
        auto* fnLoop = mod->GetFunctionByDecl("float LoopBoth(MockVars@, array<float>@)");
        auto* fnKeep = mod->GetFunctionByDecl("float StraightLineKeep(MockVars@)");
        auto* fnDestroy = mod->GetFunctionByDecl("float StraightLineDestroy(MockVars@)");
        asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<float>");
        CScriptArray* arr = CScriptArray::Create(arrTi);
        for (int i = 0; i < 8; ++i) {
            float v = static_cast<float>(i + 1);
            arr->InsertLast(&v);
        }

        std::uint64_t epoch = 1;
        int isFree = 0;
        int serial = 1;
        std::uint8_t isLoading = 0;
        HardeningVars raw{};
        raw.health = 10.0f;
        raw.origin = {4.0f, 5.0f, 6.0f};
        auto* wrap = new HardeningVarsWrap();
        wrap->rawPtr = &raw;
        wrap->liveEpochPtr = &epoch;
        wrap->cachedEpoch = epoch;
        wrap->liveFreePtr = &isFree;
        wrap->liveSerialPtr = &serial;
        wrap->cachedSerial = serial;
        wrap->isLoadingPtr = &isLoading;
        g_hardeningFreePtr = &isFree;

        std::vector<float> out;
        for (int w = 0; w < 10; ++w) {
            jit.NotifyFrameBoundary();
            isFree = 0;
            serial = 1;
            raw.health = 10.0f;
            raw.origin = {4.0f, 5.0f, 6.0f};
            float loopRes = 0.0f, keepRes = 0.0f;
            auto r1 = pool.ExecuteFunction(
                *fnLoop, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, wrap);
                    c.SetArgObject(1, arr);
                },
                [&](asIScriptContext& c) { loopRes = c.GetReturnFloat(); });
            auto r2 = pool.ExecuteFunction(
                *fnKeep, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, wrap); },
                [&](asIScriptContext& c) { keepRes = c.GetReturnFloat(); });
            Require(r1.status == ExecutionStatus::Ok && r2.status == ExecutionStatus::Ok, "ulicm ok runs");
            if (w == 9) {
                out.push_back(loopRes);
                out.push_back(keepRes);
                isFree = 1;
                auto rStale = pool.ExecuteFunction(*fnLoop, 1, false, [&](asIScriptContext& c) {
                    c.SetArgObject(0, wrap);
                    c.SetArgObject(1, arr);
                });
                Require(rStale.status == ExecutionStatus::Exception, "stale LoopBoth must throw");
                isFree = 0;
                auto rDestroy =
                    pool.ExecuteFunction(*fnDestroy, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, wrap); });
                Require(rDestroy.status == ExecutionStatus::Exception,
                        "StraightLineDestroy must invalidate bbEvGuards and throw");
            }
        }
        g_hardeningFreePtr = nullptr;
        wrap->Release();
        arr->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
        return out;
    };
    const auto ref = runMode(JitMode::Off);
    const auto m1 = runMode(JitMode::SafeFast);
    const auto m2 = runMode(JitMode::MaxPerf);
    const auto m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "unified LICM / bbEvGuards mismatch");
    std::cout << "[stage19_hardening] TestUnifiedLicmAndBbEvGuardCse PASS\n";
}

void TestAdaptiveExponentialBackoffAndMegamorphicDeescalation() {
    const char* src = R"as(
interface IVal { int Eval(int x); }
class ValA : IVal { int Eval(int x) { return x * 2 + 1; } }
class ValB : IVal { int Eval(int x) { return x * 3 - 2; } }
int RunPoly(array<IVal@>@ items, int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += items[i % items.length()].Eval(i);
    }
    return s;
}
)as";
    NullHost host;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    std::string err;
    Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath");
    ScriptContextPool pool;
    ScriptJitManager jit;
    BudgetConfig bcfg;
    bcfg.budgetMs = 500;
    bcfg.budgetSteps = 5000000;
    Require(pool.Attach(*engine, host, bcfg, err), "pool attach");
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
    opts.tier2EntryThreshold = 4;
    opts.tier2BackedgeThreshold = 4;
    opts.adaptiveCooldownFrames = 10;
    opts.adaptiveGuardMissThreshold = 2;
    opts.adaptiveGuardWindowFrames = 16;
    opts.enablePolyInline = true;
    Require(jit.Attach(*engine, opts, err), "jit attach");

    asIScriptModule* mod = engine->GetModule("expbo", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("expbo.as", src) >= 0 && mod->Build() >= 0, "build expbo");
    auto* fn = mod->GetFunctionByDecl("int RunPoly(array<IVal@>@, int)");
    asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<IVal@>");
    asITypeInfo* tiA = mod->GetTypeInfoByName("ValA");
    asITypeInfo* tiB = mod->GetTypeInfoByName("ValB");
    CScriptArray* arr = CScriptArray::Create(arrTi);
    for (int i = 0; i < 4; ++i) {
        asITypeInfo* ti = (i % 2 == 0) ? tiA : tiB;
        const char* decl = (i % 2 == 0) ? "ValA@ ValA()" : "ValB@ ValB()";
        asIScriptObject* obj = nullptr;
        auto r = pool.ExecuteFunction(*ti->GetFactoryByDecl(decl), 1, false, {}, [&](asIScriptContext& c) {
            auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (o != nullptr) {
                o->AddRef();
            }
            obj = o;
        });
        Require(r.status == ExecutionStatus::Ok && obj != nullptr, "spawn val");
        arr->InsertLast(&obj);
        obj->Release();
    }

    auto callHot = [&](int reps) -> int {
        int val = 0;
        for (int k = 0; k < reps; ++k) {
            auto r = pool.ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, arr);
                    c.SetArgDWord(1, 16);
                },
                [&](asIScriptContext& c) { val = static_cast<int>(c.GetReturnDWord()); });
            Require(r.status == ExecutionStatus::Ok, "RunPoly ok");
        }
        return val;
    };

    int expected = 0;
    for (int i = 0; i < 16; ++i) {
        expected += (i % 2 == 0) ? (i * 2 + 1) : (i * 3 - 2);
    }

    asIScriptFunction* evalA = tiA->GetMethodByDecl("int Eval(int)");
    asIScriptFunction* evalB = tiB->GetMethodByDecl("int Eval(int)");
    for (int f = 0; f < 16 && jit.GetStats().autoPromotions < 2; ++f) {
        jit.NotifyFrameBoundary();
        for (int k = 0; k < 8; ++k) {
            pool.ExecuteFunction(*evalA, 1, false, [&](asIScriptContext& c) {
                c.SetObject(*static_cast<asIScriptObject**>(arr->At(0)));
                c.SetArgDWord(0, static_cast<asDWORD>(k));
            });
            pool.ExecuteFunction(*evalB, 1, false, [&](asIScriptContext& c) {
                c.SetObject(*static_cast<asIScriptObject**>(arr->At(1)));
                c.SetArgDWord(0, static_cast<asDWORD>(k));
            });
        }
    }
    const std::size_t leafPromos = jit.GetStats().autoPromotions;
    Require(leafPromos == 2, "expected ValA::Eval and ValB::Eval pre-promoted");

    for (int f = 0; f < 16 && jit.GetStats().autoPromotions <= leafPromos; ++f) {
        jit.NotifyFrameBoundary();
        Require(callHot(8) == expected, "initial RunPoly parity");
    }
    Require(jit.GetStats().autoPromotions == leafPromos + 1, "expected 1st RunPoly promotion");

    const std::size_t expectedCooldowns[3] = {10, 20, 40};
    for (int cycle = 0; cycle < 3; ++cycle) {
        const std::size_t prevPromos = jit.GetStats().autoPromotions;
        const std::size_t prevDemos = jit.GetStats().autoDemotions;
        jit.NotifyAdaptiveGuardMiss(fn);
        jit.NotifyAdaptiveGuardMiss(fn);
        Require(jit.GetStats().autoDemotions == prevDemos + 1, "expected demotion");

        const std::size_t cd = expectedCooldowns[cycle];
        const std::size_t blockedFrames = cd - 2;
        for (std::size_t f = 0; f < blockedFrames; ++f) {
            jit.NotifyFrameBoundary();
            Require(callHot(8) == expected, "cooldown RunPoly parity");
        }
        Require(jit.GetStats().autoPromotions == prevPromos,
                "re-promoted before exponential cooldown elapsed (cycle=" + std::to_string(cycle) + " prev=" +
                    std::to_string(prevPromos) + " cur=" + std::to_string(jit.GetStats().autoPromotions) + ")");

        for (std::size_t f = 0; f < 8 && jit.GetStats().autoPromotions == prevPromos; ++f) {
            jit.NotifyFrameBoundary();
            Require(callHot(8) == expected, "post-cooldown RunPoly parity");
        }
        Require(jit.GetStats().autoPromotions == prevPromos + 1, "expected re-promotion after cooldown");
    }

    arr->Release();
    pool.EnterShutdownMode();
    jit.DetachBeforeEngineShutdown();
    pool.DetachCallbacks();
    pool.DrainAndRelease();
    engine->ShutDownAndRelease();
    pool.ResetAfterEngineShutdown();
    jit.ResetAfterEngineShutdown();
    std::cout << "[stage19_hardening] TestAdaptiveExponentialBackoffAndMegamorphicDeescalation PASS\n";
}

void TestFastCacheSetAssociativeNoCollision() {
    const char* src = R"as(
class BaseEnt {
    int acc = 0;
    void Think() { acc += 1; }
    int Compute(int x) { return acc + x; }
}
class Sub0 : BaseEnt { int a = 1; }
class Sub1 : BaseEnt { int b = 2; }
class Sub2 : BaseEnt { int c = 3; }
class Sub3 : BaseEnt { int d = 4; }
class Sub4 : BaseEnt { int e = 5; }
class Sub5 : BaseEnt { int f = 6; }
class BaseVert {
    int Val(int x, int y, int z) { return x + y + z; }
}
class SubVertA : BaseVert {
    int Val(int x, int y, int z) override { return x + y + z + 100; }
}
class SubVertB : BaseVert {
    int Val(int x, int y, int z) override { return x + y + z + 200; }
}
class SubVert2 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 300; } }
class SubVert3 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 400; } }
class SubVert4 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 500; } }
class SubVert5 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 600; } }
class SubVert6 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 700; } }
class SubVert7 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 800; } }
class SubVert8 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 900; } }
class SubVert9 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1000; } }
class SubVert10 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1100; } }
class SubVert11 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1200; } }
class SubVert12 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1300; } }
class SubVert13 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1400; } }
class SubVert14 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1500; } }
class SubVert15 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1600; } }
class SubVert16 : BaseVert { int Val(int x, int y, int z) override { return x + y + z + 1700; } }
)as";
    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("fc4way", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("fc4way.as", src) >= 0 && mod->Build() >= 0, "build fc4way");
        const char* names[6] = {"Sub0", "Sub1", "Sub2", "Sub3", "Sub4", "Sub5"};
        asIScriptObject* objs[6] = {};
        for (int i = 0; i < 6; ++i) {
            asITypeInfo* ti = mod->GetTypeInfoByName(names[i]);
            Require(ti != nullptr, "missing subclass");
            objs[i] = static_cast<asIScriptObject*>(env.engine->CreateScriptObject(ti));
            Require(objs[i] != nullptr, "create subclass");
        }
        asIScriptFunction* thinkFn = mod->GetTypeInfoByName("BaseEnt")->GetMethodByDecl("void Think()");
        asIScriptFunction* compFn = mod->GetTypeInfoByName("BaseEnt")->GetMethodByDecl("int Compute(int)");
        Require(thinkFn != nullptr && compFn != nullptr, "missing BaseEnt methods");

        jit::ResetFastEntryCount();
        int sum = 0;
        for (int r = 0; r < 120; ++r) {
            for (int i = 0; i < 6; ++i) {
                if (mode == JitMode::Off) {
                    env.pool.ExecuteFunction(*thinkFn, 1, false, [&](asIScriptContext& c) { c.SetObject(objs[i]); });
                    int v = 0;
                    env.pool.ExecuteFunction(
                        *compFn, 1, false,
                        [&](asIScriptContext& c) {
                            c.SetObject(objs[i]);
                            c.SetArgDWord(0, static_cast<asDWORD>(i));
                        },
                        [&](asIScriptContext& c) { v = static_cast<int>(c.GetReturnDWord()); });
                    sum += v;
                } else {
                    Require(env.pool.ExecuteVoidNoArgFast(*thinkFn, objs[i], 1) == ExecutionStatus::Ok,
                            "ExecuteVoidNoArgFast");
                    jit::FastJitArg a0 = jit::FastJitArg::MakeI32(i);
                    jit::FastJitReturn ret;
                    ret.kind = jit::FastJitRetKind::I32;
                    Require(env.pool.ExecuteFastCall(
                                *compFn, objs[i], 1, &a0, 1, &ret,
                                [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(i)); },
                                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) == ExecutionStatus::Ok,
                            "ExecuteFastCall");
                    sum += ret.AsI32();
                }
            }
        }
        const std::uint64_t fastHits = jit::GetFastEntryCount() + env.jit.GetStats().thinEntries;
        if (mode == JitMode::MaxPerf) {
            Require(fastHits >= 1200, "expected >= 1200 fast/thin entries without cache thrashing");
        }
        asITypeInfo* bvTi = mod->GetTypeInfoByName("BaseVert");
        // 3 args bypass thinCallFn so FastCacheSlot::objType is the sole dispatch guard.
        asIScriptFunction* valFn = bvTi->GetMethodByDecl("int Val(int, int, int)");
        static const char* kVertNames[17] = {"SubVertA",  "SubVertB",  "SubVert2",  "SubVert3",  "SubVert4",
                                             "SubVert5",  "SubVert6",  "SubVert7",  "SubVert8",  "SubVert9",
                                             "SubVert10", "SubVert11", "SubVert12", "SubVert13", "SubVert14",
                                             "SubVert15", "SubVert16"};
        asIScriptObject* vobjs[17] = {};
        for (int k = 0; k < 17; ++k) {
            vobjs[k] =
                static_cast<asIScriptObject*>(env.engine->CreateScriptObject(mod->GetTypeInfoByName(kVertNames[k])));
            Require(valFn != nullptr && vobjs[k] != nullptr, "missing BaseVert override fixture");
        }
        // Warm all 17 overrides so every subsequent call must hit the fast path.
        if (mode != JitMode::Off) {
            for (int r = 0; r < 2; ++r) {
                for (int k = 0; k < 17; ++k) {
                    jit::FastJitArg args[3] = {jit::FastJitArg::MakeI32(r), jit::FastJitArg::MakeI32(1),
                                               jit::FastJitArg::MakeI32(2)};
                    jit::FastJitReturn ret;
                    ret.kind = jit::FastJitRetKind::I32;
                    Require(env.pool.ExecuteFastCall(
                                *valFn, vobjs[k], 1, args, 3, &ret,
                                [&](asIScriptContext& c) {
                                    c.SetArgDWord(0, static_cast<asDWORD>(r));
                                    c.SetArgDWord(1, 1);
                                    c.SetArgDWord(2, 2);
                                },
                                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) == ExecutionStatus::Ok,
                            "warmup virtual override");
                    Require(ret.AsI32() == r + 3 + (k + 1) * 100, "warmup virtual override mismatch");
                }
            }
            jit::ResetFastEntryCount();
        }
        for (int r = 0; r < 24; ++r) {
            for (int k = 0; k < 17; ++k) {
                int v = 0;
                if (mode == JitMode::Off) {
                    env.pool.ExecuteFunction(
                        *valFn, 1, false,
                        [&](asIScriptContext& c) {
                            c.SetObject(vobjs[k]);
                            c.SetArgDWord(0, static_cast<asDWORD>(r));
                            c.SetArgDWord(1, 1);
                            c.SetArgDWord(2, 2);
                        },
                        [&](asIScriptContext& c) { v = static_cast<int>(c.GetReturnDWord()); });
                } else {
                    jit::FastJitArg args[3] = {jit::FastJitArg::MakeI32(r), jit::FastJitArg::MakeI32(1),
                                               jit::FastJitArg::MakeI32(2)};
                    jit::FastJitReturn ret;
                    ret.kind = jit::FastJitRetKind::I32;
                    Require(env.pool.ExecuteFastCall(
                                *valFn, vobjs[k], 1, args, 3, &ret,
                                [&](asIScriptContext& c) {
                                    c.SetArgDWord(0, static_cast<asDWORD>(r));
                                    c.SetArgDWord(1, 1);
                                    c.SetArgDWord(2, 2);
                                },
                                [&](asIScriptContext& c) { ret.raw = c.GetReturnDWord(); }) == ExecutionStatus::Ok,
                            "ExecuteFastCall virtual override");
                    v = ret.AsI32();
                }
                Require(v == r + 3 + (k + 1) * 100, "FastCacheSlot objType key mismatch got=" + std::to_string(v));
                sum += v;
            }
        }
        if (mode == JitMode::MaxPerf) {
            const std::uint64_t vertFastHits = jit::GetFastEntryCount();
            Require(vertFastHits == 24u * 17u, "M45 FastCacheSlot objType collision caused slow fallback fastHits=" +
                                                   std::to_string(vertFastHits));
        }
        for (int k = 0; k < 17; ++k) {
            vobjs[k]->Release();
        }
        for (int i = 0; i < 6; ++i) {
            objs[i]->Release();
        }
        env.Shutdown();
        return sum;
    };
    const int ref = runMode(JitMode::Off);
    const int m1 = runMode(JitMode::SafeFast);
    const int m2 = runMode(JitMode::MaxPerf);
    const int m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "4-way FastCacheSlot parity mismatch");
    std::cout << "[stage19_hardening] TestFastCacheSetAssociativeNoCollision PASS (sum=" << ref << ")\n";
}

void TestDirectThinJitToJitCallAndInvalidation() {
    const char* calleeSrc = R"as(
int LargeLeaf(int x, int y) {
    int a = x ^ (y * 3 + 7);
    int b = (a + 13) ^ (x >> 1);
    int c = (b * 5 - y) + (a & 255);
    if ((c & 1) != 0) a += 19; else b += 23;
    if ((a & 2) != 0) c ^= b; else c += a;
    int d = (a + b + c) ^ (x * 11);
    if ((d & 4) != 0) d = d * 3 + 1; else d = d * 2 + 5;
    int e = (d + a) - (b ^ c);
    if ((e & 8) != 0) e += 37; else e -= 17;
    int f = (e ^ d) + (c * 7 - a);
    if ((f & 16) != 0) f ^= 0x55; else f += 0x33;
    int g = (f + e) ^ (d + b);
    if ((g & 32) != 0) g += x; else g -= y;
    int h = (g * 9 + f) ^ (e + c);
    if ((h & 64) != 0) h ^= a; else h += b;
    int i = (h + g + f) - (e ^ d);
    if ((i & 128) != 0) i += 101; else i -= 41;
    int j = (i ^ h) + (g * 3) + (f & 63);
    if (j < 0) j = -j;
    return (j ^ (x + y)) & 0xFFFF;
}
class ThinBox {
    int bias = 5;
    int Mix(int x, int y) {
        int a = x + bias;
        int b = y ^ (a * 3);
        int c = (a + b) ^ (bias + 17);
        if ((c & 1) != 0) a += 11; else b += 13;
        if ((a & 2) != 0) c ^= b; else c += a;
        int d = (a + b + c) ^ (x * 7);
        if ((d & 4) != 0) d = d * 3 + 2; else d = d * 2 + 9;
        int e = (d + a) - (b ^ c);
        if ((e & 8) != 0) e += 29; else e -= 15;
        int f = (e ^ d) + (c * 5 - bias);
        if ((f & 16) != 0) f ^= 0xAA; else f += 0x11;
        return (f + e + d + bias) & 0xFFFF;
    }
}
int CallLargeLeaf(int n) {
    ThinBox box;
    int s = 0;
    for (int k = 0; k < n; ++k) {
        s += LargeLeaf(k, k + 3);
        s += box.Mix(k, k * 2);
    }
    return s;
}
)as";
    auto runMode = [&](JitMode mode) {
        TestEnv env;
        env.Init(mode);
        asIScriptModule* mod = env.engine->GetModule("thinj2j", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("thinj2j.as", calleeSrc) >= 0 && mod->Build() >= 0, "build thinj2j");
        asIScriptFunction* leafFn = mod->GetFunctionByDecl("int LargeLeaf(int, int)");
        asIScriptFunction* callFn = mod->GetFunctionByDecl("int CallLargeLeaf(int)");
        Require(leafFn != nullptr && callFn != nullptr, "lookup thinj2j fns");
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            env.pool.ExecuteFunction(*leafFn, 1, false, [&](asIScriptContext& c) {
                c.SetArgDWord(0, static_cast<asDWORD>(w));
                c.SetArgDWord(1, static_cast<asDWORD>(w + 1));
            });
        }
        int out = 0;
        for (int w = 0; w < 8; ++w) {
            env.jit.NotifyFrameBoundary();
            auto r = env.pool.ExecuteFunction(
                *callFn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 64); },
                [&](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
            Require(r.status == ExecutionStatus::Ok, "CallLargeLeaf: " + r.diagnostic);
        }
        const std::size_t dj = env.jit.GetStats().directJitCalls;
        auto* compiler = static_cast<jit::AsmJitCompiler*>(env.engine->GetJITCompiler());
        asIScriptFunction* leafKey = leafFn;
        const bool hadThinCall = (compiler != nullptr && compiler->LookupThinCall(leafKey) != nullptr);
        leafFn->AddRef();
        env.engine->DiscardModule("thinj2j");
        leafFn->Release();
        env.engine->GarbageCollect(asGC_FULL_CYCLE);
        if (mode == JitMode::MaxPerf) {
            Require(hadThinCall, "expected LargeLeaf to have a thinCallFn before DiscardModule");
            Require(compiler->LookupThinCall(leafKey) == nullptr, "expected m_thinCallByFunc cleared on DiscardModule");
        }
        asIScriptModule* mod2 = env.engine->GetModule("thinj2j", asGM_ALWAYS_CREATE);
        Require(mod2->AddScriptSection("thinj2j.as", calleeSrc) >= 0 && mod2->Build() >= 0, "rebuild thinj2j");
        asIScriptFunction* callFn2 = mod2->GetFunctionByDecl("int CallLargeLeaf(int)");
        int out2 = 0;
        auto r2 = env.pool.ExecuteFunction(
            *callFn2, 2, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 64); },
            [&](asIScriptContext& c) { out2 = static_cast<int>(c.GetReturnDWord()); });
        Require(r2.status == ExecutionStatus::Ok && out2 == out, "CallLargeLeaf reload parity");
        if (mode == JitMode::MaxPerf) {
            Require(dj >= 1, "expected direct thin JIT-to-JIT call count >= 1");
        }
        env.Shutdown();
        return out;
    };
    const int ref = runMode(JitMode::Off);
    const int m1 = runMode(JitMode::SafeFast);
    const int m2 = runMode(JitMode::MaxPerf);
    const int m3 = runMode(JitMode::AdaptiveAuto);
    Require(ref == m1 && ref == m2 && ref == m3, "direct thin JIT-to-JIT parity mismatch");
    std::cout << "[stage19_hardening] TestDirectThinJitToJitCallAndInvalidation PASS (val=" << ref << ")\n";
}

void TestSsaIrVerifierAndParity() {
    // 1. Verifier unit tests: valid IR passes, malformed IR is rejected.
    {
        jit::ir::IrFunction okFn;
        okFn.blocks.resize(1);
        okFn.blocks[0].id = 0;
        jit::ir::IrInst c1;
        c1.id = okFn.AllocValue();
        c1.op = jit::ir::IrOp::ConstI32;
        c1.type = jit::ir::IrType::I32;
        c1.imm = 42;
        jit::ir::IrInst ret;
        ret.op = jit::ir::IrOp::Return;
        ret.type = jit::ir::IrType::Void;
        ret.args = {c1.id};
        okFn.blocks[0].insts.push_back(std::move(c1));
        okFn.blocks[0].insts.push_back(std::move(ret));
        std::string err;
        Require(jit::ir::VerifySsaFunction(okFn, err), "valid SSA IR rejected: " + err);

        // Missing terminator must fail.
        jit::ir::IrFunction noTerm = okFn;
        noTerm.blocks[0].insts.pop_back();
        Require(!jit::ir::VerifySsaFunction(noTerm, err), "missing terminator must fail verifier");

        // Type mismatch (F32 operand into AddI32) must fail.
        jit::ir::IrFunction badType;
        badType.blocks.resize(1);
        badType.blocks[0].id = 0;
        jit::ir::IrInst f1;
        f1.id = badType.AllocValue();
        f1.op = jit::ir::IrOp::ConstF32;
        f1.type = jit::ir::IrType::F32;
        jit::ir::IrInst add;
        add.id = badType.AllocValue();
        add.op = jit::ir::IrOp::AddI32;
        add.type = jit::ir::IrType::I32;
        add.args = {f1.id, f1.id};
        jit::ir::IrInst r2;
        r2.op = jit::ir::IrOp::Return;
        r2.args = {add.id};
        badType.blocks[0].insts.push_back(f1);
        badType.blocks[0].insts.push_back(add);
        badType.blocks[0].insts.push_back(r2);
        Require(!jit::ir::VerifySsaFunction(badType, err), "type mismatch must fail verifier");

        // Non-dominating operand must fail.
        jit::ir::IrFunction badDom;
        badDom.blocks.resize(3);
        badDom.blocks[0].id = 0;
        badDom.blocks[1].id = 1;
        badDom.blocks[2].id = 2;
        badDom.blocks[0].succs = {1, 2};
        badDom.blocks[1].preds = {0};
        badDom.blocks[2].preds = {0};
        jit::ir::IrInst cond;
        cond.id = badDom.AllocValue();
        cond.op = jit::ir::IrOp::ConstI32;
        cond.type = jit::ir::IrType::I32;
        cond.imm = 1;
        jit::ir::IrInst br;
        br.op = jit::ir::IrOp::BranchCond;
        br.args = {cond.id};
        badDom.blocks[0].insts = {cond, br};
        jit::ir::IrInst def1;
        def1.id = badDom.AllocValue();
        def1.op = jit::ir::IrOp::ConstI32;
        def1.type = jit::ir::IrType::I32;
        def1.imm = 7;
        jit::ir::IrInst r1;
        r1.op = jit::ir::IrOp::Return;
        r1.args = {def1.id};
        badDom.blocks[1].insts = {def1, r1};
        jit::ir::IrInst rBad;
        rBad.op = jit::ir::IrOp::Return;
        rBad.args = {def1.id};
        badDom.blocks[2].insts = {rBad};
        Require(!jit::ir::VerifySsaFunction(badDom, err), "non-dominating operand must fail verifier");
    }

    // 2. Compile & verify BCE stats + exact runtime parity across modes.
    struct SsaArrayProbe : CScriptArray {
        static auto BufferMember() {
            return &SsaArrayProbe::buffer;
        }
    };
    auto computeArrayLayout = [](asIScriptEngine* eng) -> jit::ArrayAccessLayout {
        jit::ArrayAccessLayout out;
        asITypeInfo* ti = eng->GetTypeInfoByDecl("array<int>");
        Require(ti != nullptr, "array<int> typeinfo");
        CScriptArray* sample = CScriptArray::Create(ti, asUINT{3});
        Require(sample != nullptr, "sample array");
        struct BufHdr {
            asDWORD capacity;
            asDWORD count;
        };
        auto& buf = (*sample).*SsaArrayProbe::BufferMember();
        sample->Reserve(8);
        out.templateName = "array";
        out.templateNamespace = "";
        out.indexMethod = "opIndex";
        out.bufferOffset = reinterpret_cast<asPWORD>(&buf) - reinterpret_cast<asPWORD>(sample);
        out.countOffset = offsetof(BufHdr, count);
        out.dataOffset = reinterpret_cast<asPWORD>(sample->At(0)) - reinterpret_cast<asPWORD>(buf);
        sample->Release();
        return out;
    };

    const char* src = R"as(
int SumIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
int SumIntArraySigned(array<int>@ arr) {
    int s = 0;
    for (int i = 0; i < int(arr.length()); ++i) {
        s += arr[i];
    }
    return s;
}
float SumFloatArray(array<float>@ arr) {
    float s = 0.0f;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
int XorIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s ^= arr[i];
    }
    return s;
}
int BadLoopOob(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i <= arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
int NegStartOob(array<int>@ arr) {
    int s = 0;
    for (int i = -1; i < int(arr.length()); ++i) {
        s += arr[i];
    }
    return s;
}
int MagicDivMod(int x) {
    return (x / 7) + (x % 13);
}
int DivI32(int a, int b) {
    return a / b;
}
int ScalarLoop(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += (i * 3) ^ (i + 5);
    }
    return s;
}
int ScalarLoopTimeoutSafe(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += ((i & 255) * 3) ^ ((i & 255) + 5);
    }
    return s;
}
)as";
    {
        asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        eng->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);
        RegisterScriptArray(eng, true);
        asIScriptModule* mod = eng->GetModule("ssa_opt_chk", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ssa_opt_chk.as", src) >= 0 && mod->Build() >= 0, "build ssa_opt_chk");
        jit::JitConfig jcfg;
        jcfg.arrayAccessFastPath = true;
        jcfg.arrayAccess = computeArrayLayout(eng);
        jcfg.enableTieredOsr = true;
        jcfg.backedgeSuspendPoll = true;
        jcfg.ignoreSuspend = false;
        for (const char* decl : {"int SumIntArray(array<int>@)", "float SumFloatArray(array<float>@)",
                                 "int XorIntArray(array<int>@)", "int SumIntArraySigned(array<int>@)"}) {
            auto* fn = mod->GetFunctionByDecl(decl);
            Require(fn != nullptr, std::string("missing ") + decl);
            asUINT bcLen = 0;
            asDWORD* bc = fn->GetByteCode(&bcLen);
            Require(bc != nullptr && bcLen > 0, std::string("no bc ") + decl);
            jit::FunctionAnalysis fa;
            Require(jit::AnalyzeBytecode(fn, jcfg, fa), std::string("analyze ") + decl);
            jit::ir::IrFunction irFn;
            Require(jit::ir::BuildSsaFromBytecode(fn, bc, fa, jcfg, irFn), std::string("BuildSsa failed ") + decl);
            jit::ir::SsaOptStats st;
            jit::ir::RunSsaOptPasses(irFn, jcfg, &st);
            std::string verr;
            Require(jit::ir::VerifySsaFunction(irFn, verr), std::string("VerifySsa failed ") + decl + ": " + verr);
            Require(st.boundsChecksEliminated >= 1,
                    std::string("BCE did not fire for ") + decl + " bce=" + std::to_string(st.boundsChecksEliminated) +
                        " licm=" + std::to_string(st.licmHoisted) + " unroll=" + std::to_string(st.unrolledLoops));
            Require(st.licmHoisted >= 2, std::string("LICM did not hoist >=2 for ") + decl +
                                             " bce=" + std::to_string(st.boundsChecksEliminated) +
                                             " licm=" + std::to_string(st.licmHoisted) +
                                             " unroll=" + std::to_string(st.unrolledLoops));
            Require(st.unrolledLoops >= 1, std::string("Reduction loop not planned for ") + decl +
                                               " bce=" + std::to_string(st.boundsChecksEliminated) +
                                               " licm=" + std::to_string(st.licmHoisted) +
                                               " unroll=" + std::to_string(st.unrolledLoops));
        }
        eng->ShutDownAndRelease();
    }

    const int testLens[] = {0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 63, 64, 65, 257};
    auto runMode = [&](JitMode mode, bool useSsa) {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterStdString(engine);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath");
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "pool attach");
        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.useSsaTier2 = useSsa;
        Require(jit.Attach(*engine, opts, err, &desc), "jit attach");

        asIScriptModule* mod = engine->GetModule("ssat", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ssat.as", src) >= 0 && mod->Build() >= 0, "build ssat");
        auto* fnSumI = mod->GetFunctionByDecl("int SumIntArray(array<int>@)");
        auto* fnSumIS = mod->GetFunctionByDecl("int SumIntArraySigned(array<int>@)");
        auto* fnSumF = mod->GetFunctionByDecl("float SumFloatArray(array<float>@)");
        auto* fnXorI = mod->GetFunctionByDecl("int XorIntArray(array<int>@)");
        auto* fnBad = mod->GetFunctionByDecl("int BadLoopOob(array<int>@)");
        auto* fnNeg = mod->GetFunctionByDecl("int NegStartOob(array<int>@)");
        auto* fnDiv = mod->GetFunctionByDecl("int MagicDivMod(int)");
        auto* fnDiv2 = mod->GetFunctionByDecl("int DivI32(int, int)");
        auto* fnSc = mod->GetFunctionByDecl("int ScalarLoop(int)");

        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");
        std::vector<CScriptArray*> iArrs;
        std::vector<CScriptArray*> fArrs;
        for (int len : testLens) {
            CScriptArray* ai = CScriptArray::Create(aiTi);
            CScriptArray* af = CScriptArray::Create(afTi);
            for (int i = 0; i < len; ++i) {
                int iv = (i * 73) - 500 + ((i & 3) * 19);
                float fv = static_cast<float>(i - 37) * 0.125f + 0.03125f * static_cast<float>(i & 7);
                ai->InsertLast(&iv);
                af->InsertLast(&fv);
            }
            iArrs.push_back(ai);
            fArrs.push_back(af);
        }

        std::vector<std::uint32_t> out;
        for (int w = 0; w < 8; ++w) {
            jit.NotifyFrameBoundary();
            int md = 0, sc = 0;
            auto r4 = pool.ExecuteFunction(
                *fnDiv, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(-12345)); },
                [&](asIScriptContext& c) { md = static_cast<int>(c.GetReturnDWord()); });
            auto r5 = pool.ExecuteFunction(
                *fnSc, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 128); },
                [&](asIScriptContext& c) { sc = static_cast<int>(c.GetReturnDWord()); });
            Require(r4.status == ExecutionStatus::Ok && r5.status == ExecutionStatus::Ok, "SSA parity scalar failed");
            for (std::size_t li = 0; li < iArrs.size(); ++li) {
                int si = 0, sis = 0, xi = 0;
                float sf = 0.0f;
                auto r1 = pool.ExecuteFunction(
                    *fnSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, iArrs[li]); },
                    [&](asIScriptContext& c) { si = static_cast<int>(c.GetReturnDWord()); });
                auto r1s = pool.ExecuteFunction(
                    *fnSumIS, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, iArrs[li]); },
                    [&](asIScriptContext& c) { sis = static_cast<int>(c.GetReturnDWord()); });
                auto r2 = pool.ExecuteFunction(
                    *fnSumF, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, fArrs[li]); },
                    [&](asIScriptContext& c) { sf = c.GetReturnFloat(); });
                auto r3 = pool.ExecuteFunction(
                    *fnXorI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, iArrs[li]); },
                    [&](asIScriptContext& c) { xi = static_cast<int>(c.GetReturnDWord()); });
                Require(r1.status == ExecutionStatus::Ok && r1s.status == ExecutionStatus::Ok &&
                            r2.status == ExecutionStatus::Ok && r3.status == ExecutionStatus::Ok,
                        "SSA parity array exec failed");
                if (w == 7) {
                    std::uint32_t fb = 0;
                    std::memcpy(&fb, &sf, sizeof(fb));
                    out.push_back(static_cast<std::uint32_t>(si));
                    out.push_back(static_cast<std::uint32_t>(sis));
                    out.push_back(fb);
                    out.push_back(static_cast<std::uint32_t>(xi));
                }
            }
            if (w == 7) {
                out.push_back(static_cast<std::uint32_t>(md));
                out.push_back(static_cast<std::uint32_t>(sc));
                Require(pool.ExecuteFunction(*fnSumI, 1, false, [](asIScriptContext& c) { c.SetArgObject(0, nullptr); })
                                .status == ExecutionStatus::Exception,
                        "SumIntArray(null) must throw");
                Require(
                    pool.ExecuteFunction(*fnBad, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, iArrs[6]); })
                            .status == ExecutionStatus::Exception,
                    "BadLoopOob must throw");
                Require(
                    pool.ExecuteFunction(*fnNeg, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, iArrs[6]); })
                            .status == ExecutionStatus::Exception,
                    "NegStartOob must throw");
                Require(pool.ExecuteFunction(*fnDiv2, 1, false,
                                             [&](asIScriptContext& c) {
                                                 c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
                                                 c.SetArgDWord(1, static_cast<asDWORD>(-1));
                                             })
                                .status == ExecutionStatus::Exception,
                        "DivI32 INT_MIN/-1 must throw");
            }
        }
        for (auto* a : iArrs) {
            a->Release();
        }
        for (auto* a : fArrs) {
            a->Release();
        }
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
        return out;
    };
    const auto ref = runMode(JitMode::Off, false);
    const auto leg2 = runMode(JitMode::MaxPerf, false);
    const auto ssa1 = runMode(JitMode::SafeFast, true);
    const auto ssa2 = runMode(JitMode::MaxPerf, true);
    const auto ssa3 = runMode(JitMode::AdaptiveAuto, true);
    Require(ref == leg2 && ref == ssa1 && ref == ssa2 && ref == ssa3, "SSA IR parity mismatch");

    // 3. Verify SafeFast SSA deterministic step-budget timeout on a 100k-element array reduction.
    {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 5000;
        bcfg.budgetSteps = 5000;
        Require(pool.Attach(*engine, host, bcfg, err), "ssa to pool attach");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::SafeFast);
        opts.useSsaTier2 = true;
        Require(jit.Attach(*engine, opts, err, nullptr), "ssa to jit attach");
        asIScriptModule* mod = engine->GetModule("ssato", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ssato.as", src) >= 0 && mod->Build() >= 0, "build ssato");
        auto* fnSumI = mod->GetFunctionByDecl("int SumIntArray(array<int>@)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        CScriptArray* smallArr = CScriptArray::Create(aiTi, asUINT{16});
        CScriptArray* bigArr = CScriptArray::Create(aiTi, asUINT{100000});
        for (asUINT i = 0; i < 16u; ++i) {
            int v = static_cast<int>((i & 7u) + 1u);
            smallArr->SetValue(i, &v);
        }
        // Bounded elements keep full 100k reduction strictly below INT32_MAX even if completed.
        for (asUINT i = 0; i < 100000u; ++i) {
            int v = static_cast<int>((i & 7u) + 1u);
            bigArr->SetValue(i, &v);
        }
        for (int w = 0; w < 8; ++w) {
            jit.NotifyFrameBoundary();
            Require(pool.ExecuteFunction(*fnSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, smallArr); })
                            .status == ExecutionStatus::Ok,
                    "ssa to warmup ok");
        }
        const ExecutionResult tr =
            pool.ExecuteFunction(*fnSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, bigArr); });
        Require(tr.status == ExecutionStatus::Timeout, "SafeFast SSA reduction loop must honor step budget timeout");
        smallArr->Release();
        bigArr->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }
    std::cout << "[stage19_hardening] TestSsaIrVerifierAndParity PASS\n";
}

std::int32_t CppSse2SumInt(const std::int32_t* data, std::size_t n) noexcept;
float CppSse2SumFloat(const float* data, std::size_t n) noexcept;
std::int32_t CppSse2XorInt(const std::int32_t* data, std::size_t n) noexcept;
std::int32_t CppSse2ScalarLoop(std::int32_t n) noexcept;
std::int32_t CppSse2MagicDivMod(std::int32_t n) noexcept;

std::int32_t CppAvx2SumInt(const std::int32_t* data, std::size_t n) noexcept;
float CppAvx2SumFloat(const float* data, std::size_t n) noexcept;
std::int32_t CppAvx2XorInt(const std::int32_t* data, std::size_t n) noexcept;
std::int32_t CppAvx2ScalarLoop(std::int32_t n) noexcept;
std::int32_t CppAvx2MagicDivMod(std::int32_t n) noexcept;

void RunSsaMicrobench() {
    const char* src = R"as(
int SumIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
float SumFloatArray(array<float>@ arr) {
    float s = 0.0f;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
int XorIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s ^= arr[i];
    }
    return s;
}
int ScalarLoop(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += (i * 3) ^ (i + 5);
    }
    return s;
}
int MagicDivMod(int n) {
    int acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += (i / 7) + (i % 13);
    }
    return acc;
}
)as";
    constexpr int kArrLen = 1024;
    constexpr int kScN = 4096;
    constexpr int kDivIters = 1024;
    constexpr int kSamples = 19;
    std::vector<std::int32_t> cppInts(kArrLen);
    std::vector<float> cppFloats(kArrLen);
    for (int i = 0; i < kArrLen; ++i) {
        cppInts[i] = (i * 73) - 500 + ((i & 3) * 19);
        cppFloats[i] = static_cast<float>(i - 37) * 0.125f;
    }
    const std::int32_t expSumI = CppSse2SumInt(cppInts.data(), kArrLen);
    const float expSumF = CppSse2SumFloat(cppFloats.data(), kArrLen);
    std::uint32_t expSumFBits = 0;
    std::memcpy(&expSumFBits, &expSumF, sizeof(expSumFBits));
    const std::int32_t expXorI = CppSse2XorInt(cppInts.data(), kArrLen);
    const std::int32_t expSc = CppSse2ScalarLoop(kScN);
    const std::int32_t expDiv = CppSse2MagicDivMod(kDivIters);

    const bool hostHasAvx2 = hl::scripting::jit::DetectCpuCapabilities().hasAvx2;
    if (hostHasAvx2) {
        Require(CppAvx2SumInt(cppInts.data(), kArrLen) == expSumI, "cpp_avx2 SumInt parity");
        const float af = CppAvx2SumFloat(cppFloats.data(), kArrLen);
        std::uint32_t afb = 0;
        std::memcpy(&afb, &af, sizeof(afb));
        Require(afb == expSumFBits, "cpp_avx2 SumFloat bit-exact parity");
        Require(CppAvx2XorInt(cppInts.data(), kArrLen) == expXorI, "cpp_avx2 XorInt parity");
        Require(CppAvx2ScalarLoop(kScN) == expSc, "cpp_avx2 ScalarLoop parity");
        Require(CppAvx2MagicDivMod(kDivIters) == expDiv, "cpp_avx2 MagicDivMod parity");
    }

    auto emitJsonRow = [](const char* name, const char* mode, const char* reqBackend, const char* allowedIsa,
                          const char* emittedIsa, std::vector<double>& samples, bool last) {
        std::sort(samples.begin(), samples.end());
        const std::size_t n = samples.size();
        const double p50 = samples[n / 2];
        const double p25 = samples[n / 4];
        const double p75 = samples[(n * 3) / 4];
        const double p95 = samples[(n * 95) / 100];
        const double p99 = samples[(n * 99) / 100];
        std::cout << "  {\"case\":\"" << name << "\",\"mode\":\"" << mode << "\",\"requested_backend\":\"" << reqBackend
                  << "\",\"allowed_isa\":\"" << allowedIsa << "\",\"isa\":\"" << emittedIsa << "\",\"emitted_isa\":\""
                  << emittedIsa << "\",\"median_ns\":" << p50 << ",\"p50_ns\":" << p50 << ",\"p95_ns\":" << p95
                  << ",\"p99_ns\":" << p99 << ",\"iqr_ns\":" << (p75 - p25) << ",\"min_ns\":" << samples.front()
                  << ",\"max_ns\":" << samples.back() << "}" << (last ? "\n" : ",\n");
    };
    volatile std::int32_t sinkI = 0;
    volatile float sinkF = 0.0f;
    auto benchCpp = [&](const char* name, const char* mode, const char* isa, auto&& fn, int iters) {
        for (int w = 0; w < 64; ++w) {
            fn();
        }
        std::vector<double> samples;
        samples.reserve(kSamples);
        for (int s = 0; s < kSamples; ++s) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int r = 0; r < iters; ++r) {
                fn();
            }
            const auto t1 = std::chrono::steady_clock::now();
            samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
        }
        emitJsonRow(name, mode, mode, isa, isa, samples, false);
    };
    std::cout << "{\"cases\":[\n";
    benchCpp("SumIntArray_1024", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2SumInt(cppInts.data(), kArrLen); }, 4000);
    benchCpp(
        "SumFloatArray_1024", "cpp_sse2", "sse2", [&]() { sinkF = CppSse2SumFloat(cppFloats.data(), kArrLen); }, 4000);
    benchCpp("XorIntArray_1024", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2XorInt(cppInts.data(), kArrLen); }, 4000);
    benchCpp("ScalarLoop_4096", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2ScalarLoop(kScN); }, 1000);
    benchCpp("MagicDivMod_1024", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2MagicDivMod(kDivIters); }, 2000);
    if (hostHasAvx2) {
        benchCpp(
            "SumIntArray_1024", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2SumInt(cppInts.data(), kArrLen); }, 4000);
        benchCpp(
            "SumFloatArray_1024", "cpp_avx2", "avx2", [&]() { sinkF = CppAvx2SumFloat(cppFloats.data(), kArrLen); },
            4000);
        benchCpp(
            "XorIntArray_1024", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2XorInt(cppInts.data(), kArrLen); }, 4000);
        benchCpp("ScalarLoop_4096", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2ScalarLoop(kScN); }, 1000);
        benchCpp("MagicDivMod_1024", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2MagicDivMod(kDivIters); }, 2000);
    }

    struct ModeSpec {
        const char* label;
        const char* reqBackend;
        JitMode mode;
        bool useSsa;
        bool ssaAuto;
        bool allowAvx2;
        int scale;
    };
    const ModeSpec modes[] = {
        {"m0", "interpreter", JitMode::Off, false, false, false, 1},
        {"legacy_m2", "legacy_tier2", JitMode::MaxPerf, false, false, false, 16},
        {"ssa_m2_sse2", "ssa_always", JitMode::MaxPerf, true, false, false, 16},
        {"ssa_m2_avx2", "ssa_always", JitMode::MaxPerf, true, false, true, 16},
        {"ssa_auto_m2", "ssa_auto", JitMode::MaxPerf, false, true, true, 16},
    };
    for (const auto& ms : modes) {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 5000;
        bcfg.budgetSteps = 50000000;
        Require(pool.Attach(*engine, host, bcfg, err), "mb pool");
        JitOptions opts = ScriptJitManager::MakePreset(ms.mode);
        opts.useSsaTier2 = ms.useSsa;
        opts.ssaAutoProfitable = ms.ssaAuto;
        opts.allowAvx2 = ms.allowAvx2;
        Require(jit.Attach(*engine, opts, err, nullptr), "mb jit");
        pool.SetFastJitPolicy(ms.mode != JitMode::Off, ms.mode != JitMode::MaxPerf);
        asIScriptModule* mod = engine->GetModule("ssamb", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ssamb.as", src) >= 0 && mod->Build() >= 0, "mb build");
        auto* fnSumI = mod->GetFunctionByDecl("int SumIntArray(array<int>@)");
        auto* fnSumF = mod->GetFunctionByDecl("float SumFloatArray(array<float>@)");
        auto* fnXorI = mod->GetFunctionByDecl("int XorIntArray(array<int>@)");
        auto* fnSc = mod->GetFunctionByDecl("int ScalarLoop(int)");
        auto* fnDiv = mod->GetFunctionByDecl("int MagicDivMod(int)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");
        CScriptArray* ai = CScriptArray::Create(aiTi);
        CScriptArray* af = CScriptArray::Create(afTi);
        for (int i = 0; i < kArrLen; ++i) {
            ai->InsertLast(&cppInts[i]);
            af->InsertLast(&cppFloats[i]);
        }
        const char* allowedIsa = ms.mode == JitMode::Off ? "vm" : ((ms.allowAvx2 && hostHasAvx2) ? "avx2" : "sse2");
        const char* floatIsa = ms.mode == JitMode::Off ? "vm" : "sse2";
        const char* intVecIsa = (ms.mode != JitMode::Off && (ms.useSsa || ms.ssaAuto) && ms.allowAvx2 && hostHasAvx2)
                                    ? "avx2"
                                    : (ms.mode == JitMode::Off ? "vm" : "sse2");
        const char* scalarIsa = ms.mode == JitMode::Off ? "vm" : "sse2";

        auto verifyI32 = [&](const char* cname, asIScriptFunction* fn, auto&& prep, std::int32_t expected) {
            std::int32_t got = 0;
            auto r = pool.ExecuteFunction(
                *fn, 1, false, prep, [&](asIScriptContext& c) { got = static_cast<std::int32_t>(c.GetReturnDWord()); });
            Require(r.status == ExecutionStatus::Ok && got == expected, std::string(cname) + " parity mismatch");
        };
        verifyI32("SumIntArray_1024", fnSumI, [&](asIScriptContext& c) { c.SetArgObject(0, ai); }, expSumI);
        verifyI32("XorIntArray_1024", fnXorI, [&](asIScriptContext& c) { c.SetArgObject(0, ai); }, expXorI);
        verifyI32("ScalarLoop_4096", fnSc, [&](asIScriptContext& c) { c.SetArgDWord(0, kScN); }, expSc);
        verifyI32("MagicDivMod_1024", fnDiv, [&](asIScriptContext& c) { c.SetArgDWord(0, kDivIters); }, expDiv);
        {
            float gotF = 0.0f;
            auto r = pool.ExecuteFunction(
                *fnSumF, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
                [&](asIScriptContext& c) { gotF = c.GetReturnFloat(); });
            std::uint32_t gb = 0;
            std::memcpy(&gb, &gotF, sizeof(gb));
            Require(r.status == ExecutionStatus::Ok && gb == expSumFBits, "SumFloatArray_1024 bit-exact parity");
        }

        auto runCase = [&](const char* cname, asIScriptFunction* fn, auto&& prep, int baseIters, const char* emittedIsa,
                           bool last) {
            for (int w = 0; w < 10; ++w) {
                jit.NotifyFrameBoundary();
                (void)pool.ExecuteFunction(*fn, 1, false, prep);
            }
            const int iters = baseIters * ms.scale;
            std::vector<double> samples;
            samples.reserve(kSamples);
            for (int s = 0; s < kSamples; ++s) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int r = 0; r < iters; ++r) {
                    (void)pool.ExecuteFunction(*fn, 1, false, prep);
                }
                const auto t1 = std::chrono::steady_clock::now();
                samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
            }
            emitJsonRow(cname, ms.label, ms.reqBackend, allowedIsa, emittedIsa, samples, last);
        };
        runCase("SumIntArray_1024", fnSumI, [&](asIScriptContext& c) { c.SetArgObject(0, ai); }, 200, intVecIsa, false);
        runCase(
            "SumFloatArray_1024", fnSumF, [&](asIScriptContext& c) { c.SetArgObject(0, af); }, 200, floatIsa, false);
        runCase("XorIntArray_1024", fnXorI, [&](asIScriptContext& c) { c.SetArgObject(0, ai); }, 200, intVecIsa, false);
        runCase("ScalarLoop_4096", fnSc, [&](asIScriptContext& c) { c.SetArgDWord(0, kScN); }, 80, scalarIsa, false);
        runCase(
            "MagicDivMod_1024", fnDiv, [&](asIScriptContext& c) { c.SetArgDWord(0, kDivIters); }, 100, scalarIsa,
            false);
        auto runThinArrayCase = [&](const char* cname, asIScriptFunction* fn, CScriptArray* arr,
                                    jit::FastJitRetKind rkind, std::uint32_t expBits, int baseIters,
                                    const char* emittedIsa, bool last) {
            jit::FastJitArg arg = jit::FastJitArg::MakePtr(arr);
            jit::FastJitReturn ret;
            ret.kind = rkind;
            auto prepFb = [&](asIScriptContext& c) { c.SetArgObject(0, arr); };
            auto capFb = [&](asIScriptContext& c) { ret.raw = static_cast<std::uint32_t>(c.GetReturnDWord()); };
            for (int w = 0; w < 10; ++w) {
                jit.NotifyFrameBoundary();
                Require(pool.ExecuteFastCall(*fn, nullptr, 1, &arg, 1, &ret, prepFb, capFb) == ExecutionStatus::Ok,
                        std::string(cname) + " warm");
                Require(static_cast<std::uint32_t>(ret.raw & 0xFFFFFFFFu) == expBits,
                        std::string(cname) + " parity mismatch");
            }
            const int iters = baseIters * ms.scale;
            std::vector<double> samples;
            samples.reserve(kSamples);
            for (int s = 0; s < kSamples; ++s) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int r = 0; r < iters; ++r) {
                    (void)pool.ExecuteFastCall(*fn, nullptr, 1, &arg, 1, &ret, prepFb, capFb);
                }
                const auto t1 = std::chrono::steady_clock::now();
                samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
            }
            emitJsonRow(cname, ms.label, ms.reqBackend, allowedIsa, emittedIsa, samples, last);
        };
        {
            jit::FastJitArg nullArg = jit::FastJitArg::MakePtr(nullptr);
            jit::FastJitReturn nullRet;
            nullRet.kind = jit::FastJitRetKind::I32;
            const auto stNull = pool.ExecuteFastCall(*fnSumI, nullptr, 1, &nullArg, 1, &nullRet,
                                                     [&](asIScriptContext& c) { c.SetArgObject(0, nullptr); });
            Require(stNull == ExecutionStatus::Exception, "SumIntArray_1024_thin(null) must throw");
        }
        const char* thinIntIsa = ms.mode == JitMode::Off ? "vm" : ((ms.allowAvx2 && hostHasAvx2) ? "avx2" : "sse2");
        runThinArrayCase("SumIntArray_1024_thin", fnSumI, ai, jit::FastJitRetKind::I32,
                         static_cast<std::uint32_t>(expSumI), 200, thinIntIsa, false);
        runThinArrayCase("SumFloatArray_1024_thin", fnSumF, af, jit::FastJitRetKind::F32, expSumFBits, 200, floatIsa,
                         false);
        runThinArrayCase("XorIntArray_1024_thin", fnXorI, ai, jit::FastJitRetKind::I32,
                         static_cast<std::uint32_t>(expXorI), 200, thinIntIsa, std::string(ms.label) == "ssa_auto_m2");
        ai->Release();
        af->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }
    (void)sinkI;
    (void)sinkF;
    std::cout << "]}\n";
}

void RunThinArraySweep() {
    const char* src = R"as(
int SumIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
float SumFloatArray(array<float>@ arr) {
    float s = 0.0f;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
int XorIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s ^= arr[i];
    }
    return s;
}
)as";
    const int lens[] = {0, 16, 64, 256, 1024, 4096};
    constexpr int kSamples = 19;
    const bool hostHasAvx2 = hl::scripting::jit::DetectCpuCapabilities().hasAvx2;

    std::vector<std::int32_t> fullInts(4096);
    std::vector<float> fullFloats(4096);
    for (int i = 0; i < 4096; ++i) {
        fullInts[static_cast<std::size_t>(i)] = (i * 73) - 500 + ((i & 3) * 19);
        fullFloats[static_cast<std::size_t>(i)] = static_cast<float>(i - 37) * 0.125f;
    }

    auto itersForLen = [](int len, int scale) -> int {
        const int base = (len <= 16) ? 12000 : ((len <= 64) ? 6000 : ((len <= 256) ? 2000 : ((len <= 1024) ? 600 : 180)));
        return std::max(10, base / scale);
    };

    bool firstRow = true;
    auto emitRow = [&](const char* cname, int len, const char* mode, const char* isa, std::vector<double>& samples,
                       std::uint64_t thinDelta) {
        std::sort(samples.begin(), samples.end());
        const std::size_t n = samples.size();
        const double p50 = samples[n / 2];
        const double p95 = samples[(n * 95) / 100];
        const double p99 = samples[(n * 99) / 100];
        const double nsPerElem = (len > 0) ? (p50 / static_cast<double>(len)) : 0.0;
        std::cout << (firstRow ? "" : ",\n") << "  {\"case\":\"" << cname << "\",\"len\":" << len << ",\"mode\":\""
                  << mode << "\",\"isa\":\"" << isa << "\",\"median_ns\":" << p50 << ",\"p95_ns\":" << p95
                  << ",\"p99_ns\":" << p99 << ",\"ns_per_elem\":" << nsPerElem << ",\"thin_entries\":" << thinDelta
                  << "}";
        firstRow = false;
    };

    volatile std::int32_t sinkI = 0;
    volatile float sinkF = 0.0f;
    std::cout << "{\"rows\":[\n";

    for (int len : lens) {
        const std::size_t n = static_cast<std::size_t>(len);
        const std::int32_t expSumI = CppSse2SumInt(fullInts.data(), n);
        const float expSumF = CppSse2SumFloat(fullFloats.data(), n);
        std::uint32_t expSumFBits = 0;
        std::memcpy(&expSumFBits, &expSumF, sizeof(expSumFBits));
        const std::int32_t expXorI = CppSse2XorInt(fullInts.data(), n);

        auto benchCpp = [&](const char* cname, const char* mode, const char* isa, auto&& fn) {
            for (int w = 0; w < 64; ++w) {
                fn();
            }
            const int iters = itersForLen(len, 1);
            std::vector<double> samples;
            samples.reserve(kSamples);
            for (int s = 0; s < kSamples; ++s) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int r = 0; r < iters; ++r) {
                    fn();
                }
                const auto t1 = std::chrono::steady_clock::now();
                samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
            }
            emitRow(cname, len, mode, isa, samples, 0u);
        };

        benchCpp("SumIntArray", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2SumInt(fullInts.data(), n); });
        benchCpp("SumFloatArray", "cpp_sse2", "sse2", [&]() { sinkF = CppSse2SumFloat(fullFloats.data(), n); });
        benchCpp("XorIntArray", "cpp_sse2", "sse2", [&]() { sinkI = CppSse2XorInt(fullInts.data(), n); });
        if (hostHasAvx2) {
            Require(CppAvx2SumInt(fullInts.data(), n) == expSumI, "sweep cpp_avx2 SumInt parity");
            const float af = CppAvx2SumFloat(fullFloats.data(), n);
            std::uint32_t afb = 0;
            std::memcpy(&afb, &af, sizeof(afb));
            Require(afb == expSumFBits, "sweep cpp_avx2 SumFloat parity");
            Require(CppAvx2XorInt(fullInts.data(), n) == expXorI, "sweep cpp_avx2 XorInt parity");
            benchCpp("SumIntArray", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2SumInt(fullInts.data(), n); });
            benchCpp("SumFloatArray", "cpp_avx2", "avx2", [&]() { sinkF = CppAvx2SumFloat(fullFloats.data(), n); });
            benchCpp("XorIntArray", "cpp_avx2", "avx2", [&]() { sinkI = CppAvx2XorInt(fullInts.data(), n); });
        }
    }

    struct SweepMode {
        const char* label;
        bool useSsa;
        bool ssaAuto;
        bool allowAvx2;
        bool useThinFast;
        int scale;
    };
    const SweepMode modes[] = {
        {"tier2_legacy", false, false, false, false, 4},
        {"tier2_ssa_always", true, false, true, false, 4},
        {"tier2_ssa_auto", false, true, true, false, 4},
        {"thin_sse2", true, false, false, true, 1},
        {"thin_avx2", true, false, true, true, 1},
        {"ssa_auto_thin", false, true, true, true, 1},
    };

    for (const auto& ms : modes) {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 5000;
        bcfg.budgetSteps = 50000000;
        Require(pool.Attach(*engine, host, bcfg, err), "sweep pool");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
        opts.useSsaTier2 = ms.useSsa;
        opts.ssaAutoProfitable = ms.ssaAuto;
        opts.allowAvx2 = ms.allowAvx2;
        Require(jit.Attach(*engine, opts, err, nullptr), "sweep jit");
        pool.SetFastJitPolicy(true, false);
        asIScriptModule* mod = engine->GetModule("sweep", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("sweep.as", src) >= 0 && mod->Build() >= 0, "sweep build");
        auto* fnSumI = mod->GetFunctionByDecl("int SumIntArray(array<int>@)");
        auto* fnSumF = mod->GetFunctionByDecl("float SumFloatArray(array<float>@)");
        auto* fnXorI = mod->GetFunctionByDecl("int XorIntArray(array<int>@)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");

        const char* intIsa = ((ms.useSsa || ms.ssaAuto) && ms.allowAvx2 && hostHasAvx2) ? "avx2" : "sse2";
        const char* fltIsa = "sse2";

        for (int len : lens) {
            const std::size_t n = static_cast<std::size_t>(len);
            CScriptArray* ai = CScriptArray::Create(aiTi);
            CScriptArray* af = CScriptArray::Create(afTi);
            for (int i = 0; i < len; ++i) {
                ai->InsertLast(&fullInts[static_cast<std::size_t>(i)]);
                af->InsertLast(&fullFloats[static_cast<std::size_t>(i)]);
            }
            const std::int32_t expSumI = CppSse2SumInt(fullInts.data(), n);
            const float expSumF = CppSse2SumFloat(fullFloats.data(), n);
            std::uint32_t expSumFBits = 0;
            std::memcpy(&expSumFBits, &expSumF, sizeof(expSumFBits));
            const std::int32_t expXorI = CppSse2XorInt(fullInts.data(), n);

            auto runOne = [&](const char* cname, asIScriptFunction* fn, CScriptArray* arr, jit::FastJitRetKind rkind,
                              std::uint32_t expBits, const char* isa) {
                if (ms.useThinFast) {
                    jit::FastJitArg arg = jit::FastJitArg::MakePtr(arr);
                    jit::FastJitReturn ret;
                    ret.kind = rkind;
                    auto prepFb = [&](asIScriptContext& c) { c.SetArgObject(0, arr); };
                    auto capFb = [&](asIScriptContext& c) { ret.raw = static_cast<std::uint32_t>(c.GetReturnDWord()); };
                    for (int w = 0; w < 16; ++w) {
                        Require(pool.ExecuteFastCall(*fn, nullptr, 1, &arg, 1, &ret, prepFb, capFb) ==
                                    ExecutionStatus::Ok,
                                "sweep thin warm");
                        Require(static_cast<std::uint32_t>(ret.raw & 0xFFFFFFFFu) == expBits,
                                std::string("sweep thin parity ") + cname + " len=" + std::to_string(len));
                    }
                    const std::uint64_t tBefore = jit.GetStats().thinEntries;
                    const int iters = itersForLen(len, ms.scale);
                    std::vector<double> samples;
                    samples.reserve(kSamples);
                    for (int s = 0; s < kSamples; ++s) {
                        const auto t0 = std::chrono::steady_clock::now();
                        for (int r = 0; r < iters; ++r) {
                            (void)pool.ExecuteFastCall(*fn, nullptr, 1, &arg, 1, &ret, prepFb, capFb);
                        }
                        const auto t1 = std::chrono::steady_clock::now();
                        samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
                    }
                    emitRow(cname, len, ms.label, isa, samples, jit.GetStats().thinEntries - tBefore);
                } else {
                    auto prep = [&](asIScriptContext& c) { c.SetArgObject(0, arr); };
                    std::uint32_t gotBits = 0;
                    for (int w = 0; w < 16; ++w) {
                        const auto r = pool.ExecuteFunction(*fn, 1, false, prep, [&](asIScriptContext& c) {
                            gotBits = static_cast<std::uint32_t>(c.GetReturnDWord());
                        });
                        Require(r.status == ExecutionStatus::Ok && gotBits == expBits,
                                std::string("sweep fn parity ") + cname + " len=" + std::to_string(len));
                    }
                    const int iters = itersForLen(len, ms.scale);
                    std::vector<double> samples;
                    samples.reserve(kSamples);
                    for (int s = 0; s < kSamples; ++s) {
                        const auto t0 = std::chrono::steady_clock::now();
                        for (int r = 0; r < iters; ++r) {
                            (void)pool.ExecuteFunction(*fn, 1, false, prep);
                        }
                        const auto t1 = std::chrono::steady_clock::now();
                        samples.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / iters);
                    }
                    emitRow(cname, len, ms.label, isa, samples, 0u);
                }
            };

            runOne("SumIntArray", fnSumI, ai, jit::FastJitRetKind::I32, static_cast<std::uint32_t>(expSumI), intIsa);
            runOne("SumFloatArray", fnSumF, af, jit::FastJitRetKind::F32, expSumFBits, fltIsa);
            runOne("XorIntArray", fnXorI, ai, jit::FastJitRetKind::I32, static_cast<std::uint32_t>(expXorI), intIsa);
            ai->Release();
            af->Release();
        }

        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }
    (void)sinkI;
    (void)sinkF;
    std::cout << "\n]}\n";
}

void TestThinGuardedEntVarsAndVectorSroa() {
    static const char* kSrc = R"as(
class GuardedEnt {
    MockVars@ pev;
    float accum;
    int ammo;
    GuardedEnt(MockVars@ p, int a) {
        @pev = p;
        accum = 0.0f;
        ammo = a;
    }
    void Think() {
        if (pev is null) return;
        Vector o = pev.origin;
        Vector v = o * 0.5f + Vector(1.0f, 2.0f, 3.0f);
        pev.origin = v;
        pev.health = PureNoDestroy(pev.health) + 1.0f;
        if (ammo > 0) {
            accum += v.Length() * 0.01f;
        }
    }
    bool CheckAttack(float dot, float dist) {
        if (dist > 100.0f || dot < 0.5f) return false;
        return ammo > 0 && pev.health > 0.0f;
    }
    void OverwriteNullFlag() {
        bool b = (pev is null);
        b = false;
        if (b) return;
        pev.health = 1.0f;
    }
    void ParamSlotReuse(int flag) {
        bool isNull = (pev is null);
        if (flag != 0) {
            flag = flag + 1;
        }
        if (flag == 0) return;
        if (isNull && flag < 0) return;
        pev.health = 2.0f;
    }
    void BranchOverwrite(int cond) {
        if (cond != 0) {
            if (pev is null) return;
        }
        pev.health = 3.0f;
    }
    void MutateBeforeDeref() {
        accum += 1.0f;
        pev.health = 4.0f;
    }
}
)as";

    struct ModeSnap {
        ExecutionStatus thinkNullSt = ExecutionStatus::EngineError;
        ExecutionStatus atkNullSt = ExecutionStatus::EngineError;
        ExecutionStatus staleEpochSt = ExecutionStatus::EngineError;
        ExecutionStatus freeSt = ExecutionStatus::EngineError;
        ExecutionStatus serSt = ExecutionStatus::EngineError;
        ExecutionStatus loadingSt = ExecutionStatus::EngineError;
        ExecutionStatus ovfNullSt = ExecutionStatus::EngineError;
        ExecutionStatus paramNullSt = ExecutionStatus::EngineError;
        ExecutionStatus paramZeroSt = ExecutionStatus::EngineError;
        ExecutionStatus branchNullSt = ExecutionStatus::EngineError;
        ExecutionStatus branchGuardNullSt = ExecutionStatus::EngineError;
        ExecutionStatus mutNullSt = ExecutionStatus::EngineError;
        ExecutionStatus mutStaleSt = ExecutionStatus::EngineError;
        float mutNullAccum = 0.0f;
        float mutStaleAccum = 0.0f;
        float health = 0.0f;
        Vec3Value origin{};
        float accum = 0.0f;
        bool atkLive = false;
        bool atkZeroDist = false;
    };

    auto runMode = [&](JitMode mode) -> ModeSnap {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterStdString(engine);
        std::string err;
        Require(RegisterVectorAndMath(*engine, err) >= 0, "tg vec");
        Require(engine->RegisterObjectType("MockVars", 0, asOBJ_REF) >= 0, "tg mv");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_ADDREF, "void f()",
                                                asMETHOD(HardeningVarsWrap, AddRef), asCALL_THISCALL) >= 0,
                "tg addref");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(HardeningVarsWrap, Release), asCALL_THISCALL) >= 0,
                "tg release");
        Require(engine->RegisterObjectMethod("MockVars", "float get_health() const property",
                                             asMETHOD(HardeningVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "tg gh");
        Require(engine->RegisterObjectMethod("MockVars", "void set_health(float) property",
                                             asMETHOD(HardeningVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "tg sh");
        Require(engine->RegisterObjectMethod("MockVars", "Vector get_origin() const property",
                                             asMETHOD(HardeningVarsWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "tg go");
        Require(engine->RegisterObjectMethod("MockVars", "void set_origin(const Vector &in) property",
                                             asMETHOD(HardeningVarsWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "tg so");
        Require(engine->RegisterGlobalFunction("float PureNoDestroy(float)", asFUNCTION(PureNoDestroyHelper),
                                               asCALL_CDECL) >= 0,
                "tg pure");

        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "tg pool");
        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        desc.nativeEffectDecls.push_back({"float PureNoDestroy(float)", jit::NativeEffectFlags::kThinCallSafe |
                                                                            jit::NativeEffectFlags::kNoMemoryWrites |
                                                                            jit::NativeEffectFlags::kNoEntityDestroy});
        desc.entVars.typeName = "MockVars";
        desc.entVars.unchecked = false;
        desc.entVars.inlineRefcount = true;
        desc.entVars.rawPtrOffset = offsetof(HardeningVarsWrap, rawPtr);
        desc.entVars.liveEpochPtrOffset = offsetof(HardeningVarsWrap, liveEpochPtr);
        desc.entVars.cachedEpochOffset = offsetof(HardeningVarsWrap, cachedEpoch);
        desc.entVars.liveFreePtrOffset = offsetof(HardeningVarsWrap, liveFreePtr);
        desc.entVars.liveSerialPtrOffset = offsetof(HardeningVarsWrap, liveSerialPtr);
        desc.entVars.cachedSerialOffset = offsetof(HardeningVarsWrap, cachedSerial);
        desc.entVars.isLoadingPtrOffset = offsetof(HardeningVarsWrap, isLoadingPtr);
        desc.entVars.refCountOffset = offsetof(HardeningVarsWrap, refCount);
        desc.entVars.fields = {
            {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(HardeningVars, health)},
            {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(HardeningVars, health)},
            {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(HardeningVars, origin)},
            {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(HardeningVars, origin)},
        };
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.entVarsUnchecked = false;
        Require(jit.Attach(*engine, opts, err, &desc), "tg jit");
        pool.SetFastJitPolicy(mode != JitMode::Off, mode != JitMode::MaxPerf);

        asIScriptModule* mod = engine->GetModule("tgev", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("tgev.as", kSrc) >= 0 && mod->Build() >= 0, "tg build");
        asITypeInfo* ti = mod->GetTypeInfoByName("GuardedEnt");
        auto* fac = ti->GetFactoryByDecl("GuardedEnt@ GuardedEnt(MockVars@, int)");
        auto* fnThink = ti->GetMethodByDecl("void Think()");
        auto* fnAtk = ti->GetMethodByDecl("bool CheckAttack(float, float)");
        auto* fnOvf = ti->GetMethodByDecl("void OverwriteNullFlag()");
        auto* fnParam = ti->GetMethodByDecl("void ParamSlotReuse(int)");
        auto* fnBranch = ti->GetMethodByDecl("void BranchOverwrite(int)");
        auto* fnMut = ti->GetMethodByDecl("void MutateBeforeDeref()");
        Require(fac && fnThink && fnAtk && fnOvf && fnParam && fnBranch && fnMut, "tg decls");

        auto spawn = [&](HardeningVarsWrap* w, int ammo) -> asIScriptObject* {
            asIScriptObject* obj = nullptr;
            auto res = pool.ExecuteFunction(
                *fac, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, w);
                    c.SetArgDWord(1, static_cast<asDWORD>(ammo));
                },
                [&](asIScriptContext& c) {
                    auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                    if (o != nullptr) {
                        o->AddRef();
                    }
                    obj = o;
                });
            Require(res.status == ExecutionStatus::Ok && obj != nullptr, "tg spawn");
            return obj;
        };

        std::uint64_t epoch = 1;
        int isFree = 0;
        int serial = 1;
        std::uint8_t isLoading = 0;
        HardeningVars raw{};
        raw.health = 50.0f;
        raw.origin = {4.0f, 8.0f, 12.0f};
        auto* w = new HardeningVarsWrap();
        w->rawPtr = &raw;
        w->liveEpochPtr = &epoch;
        w->cachedEpoch = 1;
        w->liveFreePtr = &isFree;
        w->liveSerialPtr = &serial;
        w->cachedSerial = 1;
        w->isLoadingPtr = &isLoading;

        asIScriptObject* liveObj = spawn(w, 5);
        asIScriptObject* nullObj = spawn(nullptr, 5);
        const int refBefore = w->refCount;

        for (int i = 0; i < 64; ++i) {
            jit.NotifyFrameBoundary();
            Require(pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1) == ExecutionStatus::Ok, "tg warm think");
            jit::FastJitArg args[2] = {jit::FastJitArg::MakeF32(0.8f), jit::FastJitArg::MakeF32(50.0f)};
            jit::FastJitReturn ret{};
            ret.kind = jit::FastJitRetKind::Bool;
            Require(pool.ExecuteFastCall(
                        *fnAtk, liveObj, 1, args, 2, &ret,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, 0.8f);
                            c.SetArgFloat(1, 50.0f);
                        },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); }) == ExecutionStatus::Ok,
                    "tg warm atk");
        }
        Require(w->refCount == refBefore, "tg refcount leak");

        if (jit.GetOptions().enableThinEntry) {
            Require(jit.GetStats().thinEntries > 0, "tg thinEntries");
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            Require(jit.QueryFunctionJitState(fnThink).hasThinEntry, "tg fnThink thin_guarded");
            Require(jit.QueryFunctionJitState(fnAtk).hasThinEntry, "tg fnAtk thin_guarded");
#endif
        }

        ModeSnap snap;
        snap.health = raw.health;
        snap.origin = raw.origin;
        std::memcpy(&snap.accum, liveObj->GetAddressOfProperty(1), sizeof(float));

        {
            jit::FastJitArg args[2] = {jit::FastJitArg::MakeF32(0.8f), jit::FastJitArg::MakeF32(50.0f)};
            jit::FastJitReturn ret{};
            ret.kind = jit::FastJitRetKind::Bool;
            Require(pool.ExecuteFastCall(
                        *fnAtk, liveObj, 1, args, 2, &ret,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, 0.8f);
                            c.SetArgFloat(1, 50.0f);
                        },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); }) == ExecutionStatus::Ok,
                    "tg atk live");
            snap.atkLive = ret.AsBool();
        }
        {
            jit::FastJitArg args[2] = {jit::FastJitArg::MakeF32(0.8f), jit::FastJitArg::MakeF32(200.0f)};
            jit::FastJitReturn ret{};
            ret.kind = jit::FastJitRetKind::Bool;
            Require(pool.ExecuteFastCall(
                        *fnAtk, nullObj, 1, args, 2, &ret,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, 0.8f);
                            c.SetArgFloat(1, 200.0f);
                        },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); }) == ExecutionStatus::Ok,
                    "tg atk short-circuit null");
            snap.atkZeroDist = ret.AsBool();
        }

        snap.thinkNullSt = pool.ExecuteVoidNoArgFast(*fnThink, nullObj, 1);
        {
            jit::FastJitArg args[2] = {jit::FastJitArg::MakeF32(0.8f), jit::FastJitArg::MakeF32(50.0f)};
            jit::FastJitReturn ret{};
            ret.kind = jit::FastJitRetKind::Bool;
            snap.atkNullSt = pool.ExecuteFastCall(
                *fnAtk, nullObj, 1, args, 2, &ret,
                [&](asIScriptContext& c) {
                    c.SetArgFloat(0, 0.8f);
                    c.SetArgFloat(1, 50.0f);
                },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); });
        }

        const float preHealth = raw.health;
        epoch = 2;
        snap.staleEpochSt = pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1);
        Require(raw.health == preHealth,
                "tg stale epoch partial mutation mode=" + std::to_string(static_cast<int>(mode)) +
                    " st=" + std::to_string(static_cast<int>(snap.staleEpochSt)) + " pre=" + std::to_string(preHealth) +
                    " got=" + std::to_string(raw.health));
        epoch = 1;

        isFree = 1;
        snap.freeSt = pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1);
        Require(raw.health == preHealth, "tg free partial mutation");
        isFree = 0;

        serial = 99;
        snap.serSt = pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1);
        Require(raw.health == preHealth, "tg serial partial mutation");
        serial = 1;

        isLoading = 1;
        snap.loadingSt = pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1);
        isLoading = 0;

        for (int i = 0; i < 40; ++i) {
            jit.NotifyFrameBoundary();
            jit::FastJitArg a1[1] = {jit::FastJitArg::MakeI32(1)};
            Require(pool.ExecuteVoidNoArgFast(*fnOvf, liveObj, 1) == ExecutionStatus::Ok, "tg warm ovf");
            Require(pool.ExecuteFastCall(*fnParam, liveObj, 1, a1, 1, nullptr,
                                         [&](asIScriptContext& c) { c.SetArgDWord(0, 1); }, {}) == ExecutionStatus::Ok,
                    "tg warm param");
            Require(pool.ExecuteFastCall(*fnBranch, liveObj, 1, a1, 1, nullptr,
                                         [&](asIScriptContext& c) { c.SetArgDWord(0, 1); }, {}) == ExecutionStatus::Ok,
                    "tg warm branch");
            Require(pool.ExecuteVoidNoArgFast(*fnMut, liveObj, 1) == ExecutionStatus::Ok, "tg warm mut");
        }
        snap.ovfNullSt = pool.ExecuteVoidNoArgFast(*fnOvf, nullObj, 1);
        {
            jit::FastJitArg a1[1] = {jit::FastJitArg::MakeI32(1)};
            jit::FastJitArg a0[1] = {jit::FastJitArg::MakeI32(0)};
            snap.paramNullSt = pool.ExecuteFastCall(*fnParam, nullObj, 1, a1, 1, nullptr,
                                                    [&](asIScriptContext& c) { c.SetArgDWord(0, 1); }, {});
            snap.paramZeroSt = pool.ExecuteFastCall(*fnParam, nullObj, 1, a0, 1, nullptr,
                                                    [&](asIScriptContext& c) { c.SetArgDWord(0, 0); }, {});
            snap.branchNullSt = pool.ExecuteFastCall(*fnBranch, nullObj, 1, a0, 1, nullptr,
                                                     [&](asIScriptContext& c) { c.SetArgDWord(0, 0); }, {});
            snap.branchGuardNullSt = pool.ExecuteFastCall(*fnBranch, nullObj, 1, a1, 1, nullptr,
                                                          [&](asIScriptContext& c) { c.SetArgDWord(0, 1); }, {});
        }
        {
            float zero = 0.0f;
            std::memcpy(nullObj->GetAddressOfProperty(1), &zero, sizeof(float));
            snap.mutNullSt = pool.ExecuteVoidNoArgFast(*fnMut, nullObj, 1);
            std::memcpy(&snap.mutNullAccum, nullObj->GetAddressOfProperty(1), sizeof(float));

            std::memcpy(liveObj->GetAddressOfProperty(1), &zero, sizeof(float));
            epoch = 2;
            snap.mutStaleSt = pool.ExecuteVoidNoArgFast(*fnMut, liveObj, 1);
            std::memcpy(&snap.mutStaleAccum, liveObj->GetAddressOfProperty(1), sizeof(float));
            epoch = 1;
        }

        liveObj->Release();
        nullObj->Release();
        w->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
        return snap;
    };

    const ModeSnap ref = runMode(JitMode::Off);
    for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
        const ModeSnap got = runMode(m);
        Require(got.thinkNullSt == ExecutionStatus::Ok, "tg thinkNull Ok");
        Require(got.atkNullSt == ref.atkNullSt, "tg atkNull parity");
        Require(got.staleEpochSt == ref.staleEpochSt, "tg staleEpoch parity");
        Require(got.freeSt == ref.freeSt, "tg free parity");
        Require(got.serSt == ref.serSt, "tg serial parity");
        Require(got.loadingSt == ref.loadingSt, "tg loading parity");
        Require(got.ovfNullSt == ref.ovfNullSt, "tg ovfNull parity");
        Require(got.paramNullSt == ref.paramNullSt, "tg paramNull parity");
        Require(got.paramZeroSt == ref.paramZeroSt, "tg paramZero parity");
        Require(got.branchNullSt == ref.branchNullSt, "tg branchNull parity");
        Require(got.branchGuardNullSt == ref.branchGuardNullSt, "tg branchGuardNull parity");
        Require(got.mutNullSt == ref.mutNullSt, "tg mutNull parity");
        Require(got.mutStaleSt == ref.mutStaleSt, "tg mutStale parity");
        Require(std::memcmp(&got.mutNullAccum, &ref.mutNullAccum, sizeof(float)) == 0, "tg mutNull accum");
        Require(std::memcmp(&got.mutStaleAccum, &ref.mutStaleAccum, sizeof(float)) == 0, "tg mutStale accum");
        Require(got.atkLive == ref.atkLive && got.atkZeroDist == ref.atkZeroDist, "tg atk parity");
        Require(std::memcmp(&got.health, &ref.health, sizeof(float)) == 0, "tg health bits");
        Require(std::memcmp(&got.origin, &ref.origin, sizeof(Vec3Value)) == 0, "tg origin bits");
        Require(std::memcmp(&got.accum, &ref.accum, sizeof(float)) == 0, "tg accum bits");
    }
    std::cout << "[stage19_hardening] TestThinGuardedEntVarsAndVectorSroa PASS\n";
}

void TestIpcpConstArgAndPicPgoOrdering() {
    static const char* kSrc = R"as(
int DivModHelper(int x, int d) {
    return (x / d) + (x % d);
}
uint DivModHelperU(uint x, uint d) {
    return (x / d) + (x % d);
}
int OverwriteParam(int x, int d) {
    d = (x & 7) + 3;
    return (x / d) + (x % d);
}
int OverwriteParamInPlace(int x, int d) {
    d = d + (x & 3) + 1;
    return (x / d) + (x % d);
}
int TestConstArgs(int n) {
    int acc = 0;
    for (int i = -16; i <= n; ++i) {
        acc += DivModHelper(i, 2);
        acc += DivModHelper(i, -2);
        acc += DivModHelper(i, 3);
        acc += DivModHelper(i, -3);
        acc += DivModHelper(i, 7);
        acc += DivModHelper(i, -7);
        acc += DivModHelper(i, 13);
        acc += DivModHelper(i, 1);
        acc += DivModHelper(i, -1);
        acc += OverwriteParam(i, 5);
        acc += OverwriteParamInPlace(i, 5);
    }
    return acc;
}
uint TestConstArgsU(uint n) {
    uint acc = 0;
    for (uint i = 0; i <= n; ++i) {
        acc += DivModHelperU(i, 2);
        acc += DivModHelperU(i, 3);
        acc += DivModHelperU(i, 7);
        acc += DivModHelperU(i, 13);
        acc += DivModHelperU(i, 1);
    }
    return acc;
}
int TestVarDiv(int x, int d) {
    return DivModHelper(x, d);
}
interface IRecv {
    int Step(int x);
}
class RecvA : IRecv { int Step(int x) { return x + 1; } }
class RecvB : IRecv { int Step(int x) { return x * 2 + 3; } }
class RecvC : IRecv { int Step(int x) { return x * 3 - 5; } }
int RunSkewedPic(array<IRecv@>@ arr, int iters) {
    int acc = 0;
    uint n = arr.length();
    for (int r = 0; r < iters; ++r) {
        for (uint i = 0; i < n; ++i) {
            acc += arr[i].Step(r + int(i));
        }
    }
    return acc;
}
)as";

    struct ModeOut {
        int sVal = 0;
        std::uint32_t uVal = 0;
        ExecutionStatus div0St = ExecutionStatus::Ok;
        ExecutionStatus ovfSt = ExecutionStatus::Ok;
        int picVal = 0;
    };

    auto runMode = [&](JitMode mode) -> ModeOut {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "ipcp pool");
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        Require(jit.Attach(*engine, opts, err, nullptr), "ipcp jit");
        asIScriptModule* mod = engine->GetModule("ipcp", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("ipcp.as", kSrc) >= 0 && mod->Build() >= 0, "ipcp build");
        auto* fnS = mod->GetFunctionByDecl("int TestConstArgs(int)");
        auto* fnU = mod->GetFunctionByDecl("uint TestConstArgsU(uint)");
        auto* fnV = mod->GetFunctionByDecl("int TestVarDiv(int, int)");
        auto* fnPic = mod->GetFunctionByDecl("int RunSkewedPic(array<IRecv@>@, int)");
        asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<IRecv@>");
        CScriptArray* arr = CScriptArray::Create(arrTi);
        auto makeInst = [&](const char* cls) -> asIScriptObject* {
            asITypeInfo* ti = mod->GetTypeInfoByName(cls);
            std::string decl = std::string(cls) + "@ " + cls + "()";
            auto* fac = ti->GetFactoryByDecl(decl.c_str());
            asIScriptObject* obj = nullptr;
            auto res = pool.ExecuteFunction(*fac, 1, false, {}, [&](asIScriptContext& c) {
                obj = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (obj) {
                    obj->AddRef();
                }
            });
            Require(res.status == ExecutionStatus::Ok && obj != nullptr, "ipcp inst");
            return obj;
        };
        asIScriptObject* rA = makeInst("RecvA");
        asIScriptObject* rB = makeInst("RecvB");
        asIScriptObject* rC = makeInst("RecvC");
        for (int i = 0; i < 100; ++i) {
            asIScriptObject* pick = (i == 0) ? rA : ((i < 5) ? rB : rC);
            arr->InsertLast(&pick);
        }
        rA->Release();
        rB->Release();
        rC->Release();

        ModeOut out;
        for (int w = 0; w < 24; ++w) {
            jit.NotifyFrameBoundary();
            auto rs = pool.ExecuteFunction(
                *fnS, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 64); },
                [&](asIScriptContext& c) { out.sVal = static_cast<int>(c.GetReturnDWord()); });
            Require(rs.status == ExecutionStatus::Ok, "ipcp s");
            auto ru = pool.ExecuteFunction(
                *fnU, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 64); },
                [&](asIScriptContext& c) { out.uVal = c.GetReturnDWord(); });
            Require(ru.status == ExecutionStatus::Ok, "ipcp u");
            auto rp = pool.ExecuteFunction(
                *fnPic, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, arr);
                    c.SetArgDWord(1, 4);
                },
                [&](asIScriptContext& c) { out.picVal = static_cast<int>(c.GetReturnDWord()); });
            Require(rp.status == ExecutionStatus::Ok, "ipcp pic");
        }
        out.div0St = pool.ExecuteFunction(*fnV, 1, false,
                                          [&](asIScriptContext& c) {
                                              c.SetArgDWord(0, 42);
                                              c.SetArgDWord(1, 0);
                                          })
                         .status;
        out.ovfSt = pool.ExecuteFunction(*fnV, 1, false,
                                         [&](asIScriptContext& c) {
                                             c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
                                             c.SetArgDWord(1, static_cast<asDWORD>(-1));
                                         })
                        .status;
        arr->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
        return out;
    };

    const ModeOut ref = runMode(JitMode::Off);
    for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
        const ModeOut got = runMode(m);
        Require(got.sVal == ref.sVal, "ipcp signed mismatch mode=" + std::to_string(static_cast<int>(m)) +
                                          " ref=" + std::to_string(ref.sVal) + " got=" + std::to_string(got.sVal));
        Require(got.uVal == ref.uVal, "ipcp unsigned mismatch");
        Require(got.div0St == ref.div0St, "ipcp div0 parity");
        Require(got.ovfSt == ref.ovfSt, "ipcp ovf parity");
        Require(got.picVal == ref.picVal, "ipcp pic mismatch");
    }
    std::cout << "[stage19_hardening] TestIpcpConstArgAndPicPgoOrdering PASS\n";
}

void TestSsaAvx2AndSse2FallbackAndScalarUnroll() {
    static const char* kSrc = R"as(
int SumInt(array<int>@ a) {
    int acc = 0;
    uint n = a.length();
    for (uint i = 0; i < n; ++i) acc += a[i];
    return acc;
}
int XorInt(array<int>@ a) {
    int acc = 0;
    uint n = a.length();
    for (uint i = 0; i < n; ++i) acc ^= a[i];
    return acc;
}
int OrInt(array<int>@ a) {
    int acc = 0;
    uint n = a.length();
    for (uint i = 0; i < n; ++i) acc |= a[i];
    return acc;
}
int AndInt(array<int>@ a) {
    int acc = -1;
    uint n = a.length();
    for (uint i = 0; i < n; ++i) acc &= a[i];
    return acc;
}
float SumFloat(array<float>@ a) {
    float acc = 0.0f;
    uint n = a.length();
    for (uint i = 0; i < n; ++i) acc += a[i];
    return acc;
}
int ScalarLoop(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += (i * 3) ^ (i + 5);
    }
    return s;
}
int ScalarLoopTimeoutSafe(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        s += ((i & 255) * 3) ^ ((i & 255) + 5);
    }
    return s;
}
int DivModSigned(int n) {
    int acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += (i / 7) + (i % 13) - (i / -3);
    }
    return acc;
}
uint DivModUnsigned(uint n) {
    uint acc = 0;
    for (uint i = 0; i < n; ++i) {
        acc += (i / 7) + (i % 13) + (i / 8) + (i % 8);
    }
    return acc;
}
)as";
    const int arrLens[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 1024};
    const int scLens[] = {INT_MIN, -5, -1, 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 31, 32, 33, 1024, 4096};
    const std::uint32_t uLens[] = {0u, 1u, 2u, 3u, 4u, 5u, 7u, 8u, 15u, 16u, 31u, 32u, 33u, 1024u};

    struct Out {
        std::vector<std::uint32_t> ints;
        std::vector<std::uint32_t> floats;
        std::vector<std::uint32_t> scalars;
        std::vector<std::uint32_t> divs;
    };
    auto runCfg = [&](JitMode mode, bool useSsa, bool ssaAuto, bool allowAvx2, bool testTimeout) -> Out {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = testTimeout ? 2000 : 5000;
        bcfg.budgetSteps = testTimeout ? 4096 : 50000000;
        Require(pool.Attach(*engine, host, bcfg, err), "avx pool");
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.useSsaTier2 = useSsa;
        opts.ssaAutoProfitable = ssaAuto;
        opts.allowAvx2 = allowAvx2;
        if (testTimeout) {
            opts.ignoreSuspend = false;
            opts.backedgeSuspendPoll = true;
            opts.backedgePollStride = 256;
        }
        Require(jit.Attach(*engine, opts, err, nullptr), "avx jit");
        engine->SetMessageCallback(asFUNCTION(+[](const asSMessageInfo* msg, void*) {
                                       std::cerr << "[as] " << msg->section << "(" << msg->row << "," << msg->col
                                                 << "): " << msg->message << "\n";
                                   }),
                                   nullptr, asCALL_CDECL);
        asIScriptModule* mod = engine->GetModule("avx", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("avx.as", kSrc) >= 0 && mod->Build() >= 0, "avx build");
        auto* fSumI = mod->GetFunctionByDecl("int SumInt(array<int>@)");
        auto* fXorI = mod->GetFunctionByDecl("int XorInt(array<int>@)");
        auto* fOrI = mod->GetFunctionByDecl("int OrInt(array<int>@)");
        auto* fAndI = mod->GetFunctionByDecl("int AndInt(array<int>@)");
        auto* fSumF = mod->GetFunctionByDecl("float SumFloat(array<float>@)");
        auto* fSc = mod->GetFunctionByDecl("int ScalarLoop(int)");
        auto* fScTo = mod->GetFunctionByDecl("int ScalarLoopTimeoutSafe(int)");
        auto* fDs = mod->GetFunctionByDecl("int DivModSigned(int)");
        auto* fDu = mod->GetFunctionByDecl("uint DivModUnsigned(uint)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");

        Out out;
        if (testTimeout) {
            CScriptArray* big = CScriptArray::Create(aiTi);
            big->Resize(100000u);
            // Bounded values keep full 100k sums safely below INT32_MAX even if execution finishes.
            for (asUINT i = 0; i < 100000u; ++i) {
                int v = static_cast<int>(i & 15u) - 7;
                big->SetValue(i, &v);
            }
            for (int w = 0; w < 6; ++w) {
                jit.NotifyFrameBoundary();
                (void)pool.ExecuteFunction(*fScTo, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 64); });
            }
            auto rArr = pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, big); });
            auto rSc = pool.ExecuteFunction(*fScTo, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 100000); });
            Require(rArr.status == ExecutionStatus::Timeout, "avx arr timeout");
            Require(rSc.status == ExecutionStatus::Timeout, "avx scalar timeout");
            big->Release();
        } else {
            for (int len : arrLens) {
                CScriptArray* ai = CScriptArray::Create(aiTi);
                CScriptArray* af = CScriptArray::Create(afTi);
                for (int i = 0; i < len; ++i) {
                    int vi = (i * 73) - 500 + ((i & 3) * 19);
                    float vf = static_cast<float>(i - 19) * 0.125f + (i % 5 == 0 ? 1e-4f : 0.0f);
                    ai->InsertLast(&vi);
                    af->InsertLast(&vf);
                }
                for (auto* fn : {fSumI, fXorI, fOrI, fAndI}) {
                    asDWORD r = 0;
                    auto st = pool.ExecuteFunction(
                        *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                        [&](asIScriptContext& c) { r = c.GetReturnDWord(); });
                    Require(st.status == ExecutionStatus::Ok, "avx int red ok");
                    out.ints.push_back(r);
                }
                float rf = 0.0f;
                auto sf = pool.ExecuteFunction(
                    *fSumF, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
                    [&](asIScriptContext& c) { rf = c.GetReturnFloat(); });
                Require(sf.status == ExecutionStatus::Ok, "avx float red ok");
                std::uint32_t fb = 0;
                std::memcpy(&fb, &rf, sizeof(fb));
                out.floats.push_back(fb);
                ai->Release();
                af->Release();
            }
            for (int n : scLens) {
                asDWORD rs = 0, rd = 0;
                auto ss = pool.ExecuteFunction(
                    *fSc, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(n)); },
                    [&](asIScriptContext& c) { rs = c.GetReturnDWord(); });
                auto sd = pool.ExecuteFunction(
                    *fDs, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(n)); },
                    [&](asIScriptContext& c) { rd = c.GetReturnDWord(); });
                Require(ss.status == ExecutionStatus::Ok && sd.status == ExecutionStatus::Ok, "avx scalar ok");
                out.scalars.push_back(rs);
                out.divs.push_back(rd);
            }
            for (std::uint32_t n : uLens) {
                asDWORD ru = 0;
                auto su = pool.ExecuteFunction(
                    *fDu, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, n); },
                    [&](asIScriptContext& c) { ru = c.GetReturnDWord(); });
                Require(su.status == ExecutionStatus::Ok, "avx udiv ok");
                out.divs.push_back(ru);
            }
        }
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
        return out;
    };

    const Out ref = runCfg(JitMode::Off, false, false, false, false);
    const Out sse2 = runCfg(JitMode::MaxPerf, true, false, false, false);
    const Out avx2 = runCfg(JitMode::MaxPerf, true, false, true, false);
    const Out autoSsa = runCfg(JitMode::MaxPerf, false, true, true, false);
    for (const Out* cand : {&sse2, &avx2, &autoSsa}) {
        Require(cand->ints == ref.ints, "avx/sse2 int reduction mismatch");
        Require(cand->floats == ref.floats, "avx/sse2 float bit-exact mismatch");
        Require(cand->scalars == ref.scalars, "avx/sse2 scalar unroll mismatch");
        Require(cand->divs == ref.divs, "avx/sse2 magic div/mod mismatch");
    }
    (void)runCfg(JitMode::AdaptiveAuto, true, false, false, true);
    (void)runCfg(JitMode::AdaptiveAuto, true, false, true, true);
    std::cout << "[stage19_hardening] TestSsaAvx2AndSse2FallbackAndScalarUnroll PASS\n";
}

float WeightedPairHelper(float a, float b) noexcept {
    return a * 100.0f + b;
}

int g_m10Bumps = 0;
void M10BumpHelper() noexcept {
    ++g_m10Bumps;
}

void TestMutantGapRegressions() {
    // M33: call-free SSA division/modulo overflow must throw ExecutionStatus::Exception.
    {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        std::string err;
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "m33 pool");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
        opts.useSsaTier2 = true;
        Require(jit.Attach(*engine, opts, err, nullptr), "m33 jit");
        const char* src = R"as(
int SsaDivOvf(int a, int b) { return a / b; }
int SsaModOvf(int a, int b) { return a % b; }
)as";
        asIScriptModule* mod = engine->GetModule("m33_ssa", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("m33.as", src) >= 0 && mod->Build() >= 0, "m33 build");
        auto* fnD = mod->GetFunctionByDecl("int SsaDivOvf(int, int)");
        auto* fnM = mod->GetFunctionByDecl("int SsaModOvf(int, int)");
        Require(fnD != nullptr && fnM != nullptr, "m33 lookup");
        int dOk = 0;
        int mOk = 0;
        auto rdOk = pool.ExecuteFunction(
            *fnD, 1, false,
            [](asIScriptContext& c) {
                c.SetArgDWord(0, 42);
                c.SetArgDWord(1, 7);
            },
            [&](asIScriptContext& c) { dOk = static_cast<int>(c.GetReturnDWord()); });
        auto rmOk = pool.ExecuteFunction(
            *fnM, 1, false,
            [](asIScriptContext& c) {
                c.SetArgDWord(0, 42);
                c.SetArgDWord(1, 5);
            },
            [&](asIScriptContext& c) { mOk = static_cast<int>(c.GetReturnDWord()); });
        Require(rdOk.status == ExecutionStatus::Ok && dOk == 6, "m33 div ok");
        Require(rmOk.status == ExecutionStatus::Ok && mOk == 2, "m33 mod ok");
        auto rdOvf = pool.ExecuteFunction(*fnD, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
            c.SetArgDWord(1, static_cast<asDWORD>(-1));
        });
        auto rmOvf = pool.ExecuteFunction(*fnM, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
            c.SetArgDWord(1, static_cast<asDWORD>(-1));
        });
        Require(rdOvf.status == ExecutionStatus::Exception, "m33 SsaDivOvf(INT_MIN,-1) must throw");
        Require(rmOvf.status == ExecutionStatus::Exception, "m33 SsaModOvf(INT_MIN,-1) must throw");
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }

    // M35: thin_guarded 2-argument native call materialization order (ignoreSuspend=true enables thinAllowCalls).
    {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        std::string err;
        Require(engine->RegisterObjectType("MockVars", 0, asOBJ_REF) >= 0, "m35 mv");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_ADDREF, "void f()",
                                                asMETHOD(HardeningVarsWrap, AddRef), asCALL_THISCALL) >= 0,
                "m35 addref");
        Require(engine->RegisterObjectBehaviour("MockVars", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(HardeningVarsWrap, Release), asCALL_THISCALL) >= 0,
                "m35 release");
        Require(engine->RegisterObjectMethod("MockVars", "float get_health() const property",
                                             asMETHOD(HardeningVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "m35 gh");
        Require(engine->RegisterObjectMethod("MockVars", "void set_health(float) property",
                                             asMETHOD(HardeningVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "m35 sh");
        Require(engine->RegisterGlobalFunction("float WeightedPair(float, float)", asFUNCTION(WeightedPairHelper),
                                               asCALL_CDECL) >= 0,
                "m35 wp");
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "m35 pool");
        JitIntrinsicDescriptors desc;
        desc.nativeEffectDecls.push_back(
            {"float WeightedPair(float, float)", jit::NativeEffectFlags::kThinCallSafe |
                                                     jit::NativeEffectFlags::kNoMemoryWrites |
                                                     jit::NativeEffectFlags::kNoEntityDestroy});
        desc.entVars.typeName = "MockVars";
        desc.entVars.unchecked = false;
        desc.entVars.inlineRefcount = true;
        desc.entVars.rawPtrOffset = offsetof(HardeningVarsWrap, rawPtr);
        desc.entVars.liveEpochPtrOffset = offsetof(HardeningVarsWrap, liveEpochPtr);
        desc.entVars.cachedEpochOffset = offsetof(HardeningVarsWrap, cachedEpoch);
        desc.entVars.liveFreePtrOffset = offsetof(HardeningVarsWrap, liveFreePtr);
        desc.entVars.liveSerialPtrOffset = offsetof(HardeningVarsWrap, liveSerialPtr);
        desc.entVars.cachedSerialOffset = offsetof(HardeningVarsWrap, cachedSerial);
        desc.entVars.isLoadingPtrOffset = offsetof(HardeningVarsWrap, isLoadingPtr);
        desc.entVars.refCountOffset = offsetof(HardeningVarsWrap, refCount);
        desc.entVars.fields = {{"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(HardeningVars, health)},
                               {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(HardeningVars, health)}};
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
        opts.ignoreSuspend = true;
        opts.enableThinEntry = true;
        opts.enableZeroBookkeepingNative = true;
        Require(jit.Attach(*engine, opts, err, &desc), "m35 jit");
        pool.SetFastJitPolicy(true, false);
        const char* src = R"as(
class ThinArgMatEnt {
    MockVars@ pev;
    int outVal;
    ThinArgMatEnt(MockVars@ p) {
        @pev = p;
        outVal = 0;
    }
    void Run() {
        if (pev is null) return;
        pev.health = WeightedPair(pev.health, 7.0f);
    }
}
)as";
        asIScriptModule* mod = engine->GetModule("m35_tg", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("m35.as", src) >= 0 && mod->Build() >= 0, "m35 build");
        HardeningVars raw{};
        raw.health = 100.0f;
        const std::uint64_t epoch = 1;
        const int liveFree = 0;
        const int liveSerial = 1;
        const std::uint8_t loading = 0;
        auto* wrap = new HardeningVarsWrap();
        wrap->rawPtr = &raw;
        wrap->liveEpochPtr = &epoch;
        wrap->cachedEpoch = epoch;
        wrap->liveFreePtr = &liveFree;
        wrap->liveSerialPtr = &liveSerial;
        wrap->cachedSerial = liveSerial;
        wrap->isLoadingPtr = &loading;
        asITypeInfo* ti = mod->GetTypeInfoByName("ThinArgMatEnt");
        auto* fac = ti->GetFactoryByDecl("ThinArgMatEnt@ ThinArgMatEnt(MockVars@)");
        asIScriptObject* ent = nullptr;
        auto rf = pool.ExecuteFunction(
            *fac, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, wrap); },
            [&](asIScriptContext& c) {
                ent = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (ent != nullptr) {
                    ent->AddRef();
                }
            });
        wrap->Release();
        Require(rf.status == ExecutionStatus::Ok && ent != nullptr, "m35 factory");
        auto* runFn = ti->GetMethodByDecl("void Run()", false);
        Require(runFn != nullptr, "m35 run lookup");
        for (int i = 0; i < 4; ++i) {
            raw.health = 100.0f;
            Require(pool.ExecuteVoidNoArgFast(*runFn, ent, 1) == ExecutionStatus::Ok, "m35 exec");
        }
        auto* compiler = static_cast<jit::AsmJitCompiler*>(engine->GetJITCompiler());
        Require(compiler != nullptr && compiler->LookupThinGuarded(runFn) != nullptr,
                "m35 expected thin_guarded entry for Run()");
        Require(raw.health == 10007.0f, "m35 WeightedPair arg order mismatch got=" + std::to_string(raw.health));
        ent->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }

    // M10: polymorphic interface call inside a hoisted-array loop must invoke the slow path once.
    {
        NullHost host;
        asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterScriptArray(engine, true);
        std::string err;
        Require(engine->RegisterGlobalFunction("void M10Bump()", asFUNCTION(M10BumpHelper), asCALL_CDECL) >= 0,
                "m10 reg");
        ScriptContextPool pool;
        ScriptJitManager jit;
        BudgetConfig bcfg;
        bcfg.budgetMs = 500;
        bcfg.budgetSteps = 5000000;
        Require(pool.Attach(*engine, host, bcfg, err), "m10 pool");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
        opts.enableArrayLicm = true;
        opts.enablePolyInline = false;
        Require(jit.Attach(*engine, opts, err, nullptr), "m10 jit");
        const char* src = R"as(
interface IBump { void Bump(); }
class BumpA : IBump { void Bump() { M10Bump(); } }
class BumpB : IBump { void Bump() { M10Bump(); } }
int RunBumps(array<IBump@>@ arr) {
    uint n = arr.length();
    for (uint i = 0; i < n; ++i) {
        arr[i].Bump();
    }
    return int(n);
}
)as";
        asIScriptModule* mod = engine->GetModule("m10_mod", asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("m10.as", src) >= 0 && mod->Build() >= 0, "m10 build");
        auto* fn = mod->GetFunctionByDecl("int RunBumps(array<IBump@>@)");
        asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<IBump@>");
        CScriptArray* arr = CScriptArray::Create(arrTi);
        auto makeObj = [&](const char* cls) -> asIScriptObject* {
            asITypeInfo* ti = mod->GetTypeInfoByName(cls);
            std::string decl = std::string(cls) + "@ " + cls + "()";
            auto* fac = ti->GetFactoryByDecl(decl.c_str());
            asIScriptObject* o = nullptr;
            pool.ExecuteFunction(*fac, 1, false, {}, [&](asIScriptContext& c) {
                o = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (o != nullptr) {
                    o->AddRef();
                }
            });
            Require(o != nullptr, "m10 obj");
            return o;
        };
        asIScriptObject* oA = makeObj("BumpA");
        asIScriptObject* oB = makeObj("BumpB");
        for (int i = 0; i < 100; ++i) {
            asIScriptObject* pick = ((i & 1) == 0) ? oA : oB;
            arr->InsertLast(&pick);
        }
        oA->Release();
        oB->Release();
        g_m10Bumps = 0;
        for (int r = 0; r < 2; ++r) {
            auto res = pool.ExecuteFunction(*fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, arr); });
            Require(res.status == ExecutionStatus::Ok, "m10 run");
        }
        Require(g_m10Bumps == 200, "m10 slow-path replay detected bumps=" + std::to_string(g_m10Bumps));
        arr->Release();
        pool.EnterShutdownMode();
        jit.DetachBeforeEngineShutdown();
        pool.DetachCallbacks();
        pool.DrainAndRelease();
        engine->ShutDownAndRelease();
        pool.ResetAfterEngineShutdown();
        jit.ResetAfterEngineShutdown();
    }

    std::cout << "[stage19_hardening] TestMutantGapRegressions PASS\n";
}

struct Bug15ExcState {
    bool seen = false;
    bool ok = true;
    int count = 0;
    asDWORD firstSp = 0xFFFFFFFFu;
    std::string failReason;

    void OnException(asIScriptContext* ctx) {
        seen = true;
        ++count;
        const char* exc = ctx->GetExceptionString();
        if (exc == nullptr || std::strcmp(exc, "Null pointer access") != 0) {
            ok = false;
            failReason = std::string("unexpected exception: ") + (exc ? exc : "<null>");
            return;
        }
        asDWORD sp = 0;
        ctx->GetCallStateRegisters(0, nullptr, nullptr, nullptr, &sp, nullptr);
        if (firstSp == 0xFFFFFFFFu) {
            firstSp = sp;
        } else if (firstSp != sp) {
            ok = false;
            failReason = "stackPointer changed from " + std::to_string(firstSp) + " to " + std::to_string(sp) +
                         " at iter " + std::to_string(count);
        }
    }
};

void TestBug15_FusedPshVPtrAddSiNullThrowStackPointer() {
    const JitMode modes[] = {JitMode::SafeFast, JitMode::AdaptiveAuto, JitMode::MaxPerf};
    for (JitMode mode : modes) {
        TestEnv env;
        env.Init(mode);
        auto* mod = env.engine->GetModule("bug15", asGM_ALWAYS_CREATE);
        const char* src = "class Bar {}\n"
                          "class Foo { Bar@ Bar; }\n"
                          "void Main() {\n"
                          "    Foo@ f;\n"
                          "    for (int i = 0; i < 1000; i++) {\n"
                          "        try {\n"
                          "            auto foo = f.Bar;\n"
                          "        } catch {}\n"
                          "    }\n"
                          "}\n";
        Require(mod->AddScriptSection("bug15", src) >= 0, "bug15 section");
        Require(mod->Build() >= 0, "bug15 build");
        auto* fn = mod->GetFunctionByDecl("void Main()");
        Require(fn != nullptr, "bug15 fn");
        auto* ctx = env.engine->CreateContext();
        Require(ctx != nullptr, "bug15 ctx");
        Bug15ExcState st;
        Require(ctx->SetExceptionCallback(asMETHOD(Bug15ExcState, OnException), &st, asCALL_THISCALL) >= 0,
                "bug15 set exc cb");
        Require(ctx->Prepare(fn) >= 0, "bug15 prepare");
        const int r = ctx->Execute();
        Require(r == asEXECUTION_FINISHED, "bug15 execute");
        Require(st.seen && st.ok && st.count == 1000, "bug15 invariant: " + st.failReason);
        ctx->Release();
        env.Shutdown();
    }
    std::cout << "[stage19_hardening] TestBug15_FusedPshVPtrAddSiNullThrowStackPointer PASS\n";
}

} // namespace hl::scripting::tests::stage19_hardening

int main(int argc, char** argv) {
    using namespace hl::scripting::tests::stage19_hardening;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--ssa-microbench") == 0) {
            RunSsaMicrobench();
            return 0;
        }
        if (std::strcmp(argv[i], "--thin-array-sweep") == 0) {
            RunThinArraySweep();
            return 0;
        }
    }
    using namespace hl::scripting::tests::stage19_hardening;
    TestBug1_Tier1ByFuncUafSafeFast();
    TestBug2_TtQuestionDirectNative();
    TestBug3_LinuxX86CallStackAlignment();
    TestBug5_PicBoundIneligibleTarget();
    TestBug6_And_Bug7_LdvAndVecSlotReuse();
    TestBug8_ArrayHandleIdiomGuardMiss();
    TestBug9_RefCpySmoke();
    TestBug10_ScalarSlotReuseCmpuFloat();
    TestBug15_FusedPshVPtrAddSiNullThrowStackPointer();
    TestInlineCompoundAssignValueReg();
    TestConstDivModStrengthReduction();
    TestFusedFloatCmpJumpNanParity();
    TestInlinePshVPtrAddSiFusion();
    TestFastCallBridgeLocalHandlesAndPods();
    TestDenseSwitchJumpTable();
    TestUnsignedFloatAndX64Int64Parity();
    TestUnifiedLicmAndBbEvGuardCse();
    TestAdaptiveExponentialBackoffAndMegamorphicDeescalation();
    TestFastCacheSetAssociativeNoCollision();
    TestDirectThinJitToJitCallAndInvalidation();
    TestSsaIrVerifierAndParity();
    TestThinGuardedEntVarsAndVectorSroa();
    TestIpcpConstArgAndPicPgoOrdering();
    TestSsaAvx2AndSse2FallbackAndScalarUnroll();
    TestMutantGapRegressions();
    std::cout << "[stage19_hardening_tests] PASS\n";
    return 0;
}
