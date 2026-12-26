#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>
#include <weakref/weakref.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "scripting/ScriptEngine.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/FastCallBridge.h"

namespace hl::scripting::tests::stage18_ceiling {

void Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[stage18_ceiling] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

class CeilingHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        lastError = msg;
    }
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "stage18";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 512;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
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
    int budgetMs = 20;
    std::uint64_t budgetSteps = 200000;
    std::string lastError;
};

struct CeilingEnv {
    CeilingHost host;
    ScriptEngine engine;
    ScriptContextPool pool;
    ScriptJitManager jit;

    explicit CeilingEnv(JitMode mode, std::uint32_t stride = 0, int budgetMs = 20, std::uint64_t budgetSteps = 200000) {
        host.budgetMs = budgetMs;
        host.budgetSteps = budgetSteps;
        std::string err;
        Require(engine.Initialize(ScriptEngineConfig{}, err), ("Initialize failed: " + err).c_str());
        RegisterScriptWeakRef(&engine.Ref());
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        if (stride > 0) {
            opts.backedgePollStride = stride;
        }
        Require(jit.Attach(engine.Ref(), opts, err, nullptr), ("JIT attach failed: " + err).c_str());
        BudgetConfig bc;
        bc.budgetMs = budgetMs;
        bc.budgetSteps = budgetSteps;
        Require(pool.Attach(engine.Ref(), host, bc, err), ("Pool attach failed: " + err).c_str());
        pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off,
                              mode == JitMode::SafeFast || mode == JitMode::AdaptiveAuto);
        if (mode == JitMode::AdaptiveAuto) {
            pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
        }
    }

    ~CeilingEnv() {
        pool.EnterShutdownMode();
        pool.DrainAndRelease();
        jit.SetSuppressPromotion(true);
        const int rem = engine.Shutdown();
        if (rem != 0) {
            jit.DetachBeforeEngineShutdown();
        }
        jit.ResetAfterEngineShutdown();
        pool.ResetAfterEngineShutdown();
        Require(rem == 0, "Engine shutdown leaked references");
    }

    asIScriptModule* Build(const char* modName, const char* code) {
        asIScriptModule* mod = engine.Ref().GetModule(modName, asGM_ALWAYS_CREATE);
        Require(mod != nullptr, "GetModule failed");
        Require(mod->AddScriptSection("s18", code) >= 0, "AddScriptSection failed");
        Require(mod->Build() >= 0, "Module Build failed");
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ResetGlobalVars failed");
        return mod;
    }
};

void TestAdaptiveAutoLifecycleAndCooldown() {
    const char* kCode = R"(
        int g_acc = 0;
        array<int> g_arr = {1, 2};
        int HotSum(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += (i * 3 + 1);
            }
            g_acc = s;
            return s;
        }
        int HotThrower(int n, int boom) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += i;
            }
            if (boom != 0) {
                return g_arr[5];
            }
            return s;
        }
        int HotA(int n) { int s = 0; for (int i = 0; i < n; ++i) s += i; return s; }
        int HotB(int n) { int s = 0; for (int i = 0; i < n; ++i) s += i; return s; }
        int HotC(int n) { int s = 0; for (int i = 0; i < n; ++i) s += i; return s; }
    )";
    CeilingEnv env(JitMode::AdaptiveAuto);
    asIScriptModule* m = env.Build("m3_life", kCode);
    Require(env.jit.GetMode() == JitMode::AdaptiveAuto, "Effective mode must be AdaptiveAuto(3)");
    auto callI = [&](const char* name, int arg0, int arg1 = -1) -> ExecutionResult {
        asIScriptFunction* fn = m->GetFunctionByName(name);
        Require(fn != nullptr, "Missing function");
        return env.pool.ExecuteFunction(*fn, 1, false, [&](asIScriptContext& c) {
            c.SetArgDWord(0, static_cast<asDWORD>(arg0));
            if (arg1 >= 0) {
                c.SetArgDWord(1, static_cast<asDWORD>(arg1));
            }
        });
    };

    for (int i = 0; i < 4; ++i) {
        Require(callI("HotSum", 200).status == ExecutionStatus::Ok, "HotSum warmup failed");
    }
    const auto afterPromo = env.jit.GetStats();
    Require(afterPromo.autoPromotions >= 1, "HotSum must promote in AdaptiveAuto");

    env.jit.NotifyFrameBoundary();
    for (int i = 0; i < 4; ++i) {
        Require(callI("HotA", 200).status == ExecutionStatus::Ok, "HotA failed");
        Require(callI("HotB", 200).status == ExecutionStatus::Ok, "HotB failed");
        Require(callI("HotC", 200).status == ExecutionStatus::Ok, "HotC failed");
    }
    const auto afterCap = env.jit.GetStats();
    Require(afterCap.autoPromotions - afterPromo.autoPromotions <= 2,
            "AdaptiveAuto must cap promotions per frame to 2");

    env.jit.NotifyFrameBoundary();
    for (int i = 0; i < 4; ++i) {
        Require(callI("HotThrower", 200, 0).status == ExecutionStatus::Ok, "HotThrower warmup failed");
    }
    const auto preDemote = env.jit.GetStats();
    Require(preDemote.autoPromotions == afterCap.autoPromotions + 1, "HotThrower must promote before fault test");
    Require(callI("HotThrower", 200, 1).status == ExecutionStatus::Exception, "HotThrower must throw");
    const auto postDemote = env.jit.GetStats();
    Require(postDemote.autoDemotions >= preDemote.autoDemotions + 1, "Fault must trigger auto demotion");

    for (int f = 0; f < 65; ++f) {
        env.jit.NotifyFrameBoundary();
    }
    Require(callI("HotThrower", 200, 0).status == ExecutionStatus::Ok, "Recovery after cooldown failed");
    Require(env.jit.GetStats().autoPromotions > postDemote.autoPromotions,
            "HotThrower should be eligible to re-promote after cooldown");

    std::cout << "[stage18_ceiling] TestAdaptiveAutoLifecycleAndCooldown PASS (promos="
              << env.jit.GetStats().autoPromotions << " demotos=" << env.jit.GetStats().autoDemotions << ")\n";
}

void RunWatchdogChild() {
    const char* kCode = R"(
        int HotThenLoop(int iters, int infiniteMode) {
            int s = 0;
            if (infiniteMode == 0) {
                for (int i = 0; i < iters; ++i) {
                    s += i;
                }
                return s;
            }
            while (true) {
                s += 1;
            }
            return s;
        }
    )";
    CeilingEnv env(JitMode::AdaptiveAuto, 4096, 15, 200000);
    asIScriptModule* m = env.Build("m3_wd", kCode);
    asIScriptFunction* fn = m->GetFunctionByName("HotThenLoop");
    Require(fn != nullptr, "Missing HotThenLoop");
    for (int i = 0; i < 4; ++i) {
        auto r = env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, 200);
            c.SetArgDWord(1, 0);
        });
        Require(r.status == ExecutionStatus::Ok, "Warmup failed");
    }
    Require(env.jit.GetStats().autoPromotions >= 1, "HotThenLoop must be promoted before infinite input");
    auto r = env.pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) {
        c.SetArgDWord(0, 1);
        c.SetArgDWord(1, 1);
    });
    Require(r.status == ExecutionStatus::Timeout, "Promoted hot function must cooperatively time out");
    Require(env.jit.GetStats().autoDemotions >= 1, "Timeout must demote promoted hot function");
    std::cout << "[stage18_ceiling] WATCHDOG_CHILD_TIMEOUT_OK\n";
}

void TestPromotedInfiniteLoopIsolated(const char* argv0) {
#ifdef _WIN32
    std::string cmd = std::string("\"") + argv0 + "\" --watchdog-child";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    Require(CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0,
            "CreateProcessA failed");
    const DWORD waitRc = WaitForSingleObject(pi.hProcess, 5000);
    if (waitRc != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Require(false, "Child watchdog killed hung AdaptiveAuto loop");
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    Require(exitCode == 0, "Watchdog child exited nonzero");
#else
    pid_t pid = fork();
    Require(pid >= 0, "fork failed");
    if (pid == 0) {
        execl(argv0, argv0, "--watchdog-child", static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (true) {
        const pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, 9);
            waitpid(pid, &status, 0);
            Require(false, "Child watchdog killed hung AdaptiveAuto loop");
        }
        usleep(5000);
    }
    Require(WIFEXITED(status) && WEXITSTATUS(status) == 0, "Watchdog child exited nonzero");
#endif
    std::cout << "[stage18_ceiling] TestPromotedInfiniteLoopIsolated PASS\n";
}

void TestWeakHandlesAndDtorOrderParity() {
    const char* kCode = R"(
        array<int> g_order;
        class WObj {
            int id = 0;
            WObj(int i) { id = i; }
            ~WObj() { g_order.insertLast(id); }
        }
        int RunWeakAndOrder() {
            g_order.resize(0);
            WObj@ a = WObj(1);
            WObj@ b = WObj(2);
            weakref<WObj> wa(a);
            weakref<WObj> wb(b);
            @a = null;
            int aliveA = (wa.get() !is null) ? 1 : 0;
            int aliveB = (wb.get() !is null) ? 1 : 0;
            @b = null;
            int aliveBAfter = (wb.get() !is null) ? 1 : 0;
            int ord = 0;
            for (uint i = 0; i < g_order.length(); ++i) {
                ord = ord * 10 + g_order[i];
            }
            return aliveA * 1000 + aliveB * 100 + aliveBAfter * 10 + ord;
        }
    )";
    CeilingEnv env0(JitMode::Off);
    CeilingEnv env2(JitMode::MaxPerf);
    asIScriptModule* m0 = env0.Build("wk0", kCode);
    asIScriptModule* m2 = env2.Build("wk2", kCode);
    int r0 = 0, r2 = 0;
    auto s0 = env0.pool.ExecuteFunction(*m0->GetFunctionByName("RunWeakAndOrder"), 1, false, nullptr,
                                        [&](asIScriptContext& c) { r0 = static_cast<int>(c.GetReturnDWord()); });
    auto s2 = env2.pool.ExecuteFunction(*m2->GetFunctionByName("RunWeakAndOrder"), 1, false, nullptr,
                                        [&](asIScriptContext& c) { r2 = static_cast<int>(c.GetReturnDWord()); });
    if (s0.status != ExecutionStatus::Ok || s2.status != ExecutionStatus::Ok) {
        std::cerr << "[stage18_ceiling] s0=" << static_cast<int>(s0.status) << " '" << s0.diagnostic
                  << "' s2=" << static_cast<int>(s2.status) << " '" << s2.diagnostic << "'\n";
        Require(false, "Weak handle status failed");
    }
    if (r0 != r2 || r0 != 112) {
        std::cerr << "[stage18_ceiling] r0=" << r0 << " r2=" << r2 << "\n";
        Require(false, "Weak handle / destructor order mismatch");
    }
    std::cout << "[stage18_ceiling] TestWeakHandlesAndDtorOrderParity PASS (res=" << r2 << ")\n";
}

void TestIeeeFloatEdgeCases() {
    const char* kCode = R"(
        int CheckNegZeroSqrt() {
            float z = -0.0f;
            float r = sqrtf_host(z);
            return (r == 0.0f) ? 1 : 0;
        }
        int CheckBranchJoin(int x) {
            float a = (x & 1) == 0 ? 1.5f : -2.5f;
            float b = (x & 2) == 0 ? 0.5f : 3.0f;
            return int((a + b) * 10.0f);
        }
    )";
    CeilingEnv env0(JitMode::Off);
    CeilingEnv env2(JitMode::MaxPerf);
    auto reg = [](CeilingEnv& e) {
        Require(e.engine.Ref().RegisterGlobalFunction(
                    "float sqrtf_host(float)", asFUNCTION(static_cast<float (*)(float)>(std::sqrt)), asCALL_CDECL) >= 0,
                "Register sqrtf_host failed");
    };
    reg(env0);
    reg(env2);
    auto* m0 = env0.Build("fl0", kCode);
    auto* m2 = env2.Build("fl2", kCode);
    int r0 = 0, r2 = 0;
    env0.pool.ExecuteFunction(*m0->GetFunctionByName("CheckNegZeroSqrt"), 1, false, nullptr,
                              [&](asIScriptContext& c) { r0 = static_cast<int>(c.GetReturnDWord()); });
    env2.pool.ExecuteFunction(*m2->GetFunctionByName("CheckNegZeroSqrt"), 1, false, nullptr,
                              [&](asIScriptContext& c) { r2 = static_cast<int>(c.GetReturnDWord()); });
    Require(r0 == r2 && r0 == 1, "CheckNegZeroSqrt mismatch");
    for (int x = 0; x < 4; ++x) {
        env0.pool.ExecuteFunction(
            *m0->GetFunctionByName("CheckBranchJoin"), 1, false,
            [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(x)); },
            [&](asIScriptContext& c) { r0 = static_cast<int>(c.GetReturnDWord()); });
        env2.pool.ExecuteFunction(
            *m2->GetFunctionByName("CheckBranchJoin"), 1, false,
            [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(x)); },
            [&](asIScriptContext& c) { r2 = static_cast<int>(c.GetReturnDWord()); });
        Require(r0 == r2, "CheckBranchJoin mismatch");
    }
    std::cout << "[stage18_ceiling] TestIeeeFloatEdgeCases PASS\n";
}

void TestMetamorphicAndUnseenSizes() {
    const char* kBase = R"(
        int ComputeSum(int n) {
            int acc = 0;
            for (int i = 0; i < n; ++i) {
                acc += (i * 5 + 3) ^ (i >> 1);
            }
            return acc;
        }
    )";
    const char* kTransformed = R"(
        int UnusedHelper(int q) { return q + 42; }
        int TransformedSum(int count_arg) {
            int total_val = 0;
            int idx = 0;
            while (idx < count_arg) {
                int t1 = idx * 5;
                int t2 = t1 + 3;
                int t3 = idx >> 1;
                total_val += t2 ^ t3;
                idx += 1;
            }
            return total_val;
        }
    )";
    const int sizes[] = {0, 1, 499, 500, 501, 999, 1000, 1001};
    CeilingEnv env0(JitMode::Off);
    CeilingEnv env2(JitMode::MaxPerf);
    CeilingEnv env3(JitMode::AdaptiveAuto);
    auto* m0 = env0.Build("meta0", kBase);
    auto* m2 = env2.Build("meta2", kTransformed);
    auto* m3 = env3.Build("meta3", kTransformed);
    for (int sz : sizes) {
        int r0 = 0, r2 = 0, r3 = 0;
        auto s0 = env0.pool.ExecuteFunction(
            *m0->GetFunctionByName("ComputeSum"), 1, false,
            [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(sz)); },
            [&](asIScriptContext& c) { r0 = static_cast<int>(c.GetReturnDWord()); });
        auto s2 = env2.pool.ExecuteFunction(
            *m2->GetFunctionByName("TransformedSum"), 1, false,
            [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(sz)); },
            [&](asIScriptContext& c) { r2 = static_cast<int>(c.GetReturnDWord()); });
        auto s3 = env3.pool.ExecuteFunction(
            *m3->GetFunctionByName("TransformedSum"), 1, false,
            [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(sz)); },
            [&](asIScriptContext& c) { r3 = static_cast<int>(c.GetReturnDWord()); });
        Require(s0.status == ExecutionStatus::Ok && s2.status == ExecutionStatus::Ok &&
                    s3.status == ExecutionStatus::Ok,
                "Metamorphic status failed");
        Require(r0 == r2 && r0 == r3, "Metamorphic result mismatch");
    }
    Require(env2.jit.GetStats().tier2Functions >= 1, "M2 must actually compile TransformedSum");
    Require(env3.jit.GetStats().autoPromotions >= 1, "M3 must actually promote TransformedSum");
    std::cout << "[stage18_ceiling] TestMetamorphicAndUnseenSizes PASS (m2_t2=" << env2.jit.GetStats().tier2Functions
              << " m3_promo=" << env3.jit.GetStats().autoPromotions << ")\n";
}

void RunPollCalibration() {
    const std::uint32_t strides[] = {256, 4096, 16384, 65536};
    const char* kCode = R"(
        int CheapLoop(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += (i * 3 + 7);
            }
            return s;
        }
        int InfiniteLoop() {
            int s = 0;
            while (true) {
                s += 1;
            }
            return s;
        }
    )";
    std::cout << "[poll_calib] stride,cheap_500k_us,timeout_ms,steps_used\n";
    for (std::uint32_t stride : strides) {
        CeilingEnv env(JitMode::AdaptiveAuto, stride, 5, 250000);
        asIScriptModule* m = env.Build("pc", kCode);
        asIScriptFunction* cheapFn = m->GetFunctionByName("CheapLoop");
        asIScriptFunction* infFn = m->GetFunctionByName("InfiniteLoop");
        for (int w = 0; w < 3; ++w) {
            env.pool.ExecuteFunction(*cheapFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); });
        }
        env.pool.UpdateBudget(1000, 100000000ULL);
        auto t0 = std::chrono::steady_clock::now();
        auto cheapRes =
            env.pool.ExecuteFunction(*cheapFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 500000); });
        const auto cheapUs =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        Require(cheapRes.status == ExecutionStatus::Ok, "CheapLoop failed");

        env.pool.UpdateBudget(5, 250000);
        auto t1 = std::chrono::steady_clock::now();
        auto infRes = env.pool.ExecuteFunction(*infFn, 1, false);
        const auto infUs =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t1).count();
        Require(infRes.status == ExecutionStatus::Timeout, "InfiniteLoop must time out");
        std::cout << "[poll_calib] " << stride << "," << cheapUs << "," << (static_cast<double>(infUs) / 1000.0) << ","
                  << infRes.stepsUsed << "\n";
    }
}

int g_suspendNativeTicks = 0;
asIScriptContext* g_suspendCtx = nullptr;
bool g_didTriggerSuspend = false;

void SuspendNativeTick(int delta) noexcept {
    g_suspendNativeTicks += delta;
    if (!g_didTriggerSuspend && g_suspendNativeTicks == 2 && g_suspendCtx != nullptr) {
        g_didTriggerSuspend = true;
        g_suspendCtx->Suspend();
    }
}

void TestMode3SuspendAfterZeroBookkeepingNative() {
    const char* kCode = R"(
        int RunSuspendedTicks(int n) {
            int acc = 0;
            for (int i = 0; i < n; ++i) {
                SuspendNativeTick(1);
                acc += (i + 1) * 10;
            }
            return acc;
        }
    )";
    CeilingHost host;
    ScriptEngine engine;
    ScriptContextPool pool;
    ScriptJitManager jit;
    std::string err;
    Require(engine.Initialize(ScriptEngineConfig{}, err), ("Initialize failed: " + err).c_str());
    Require(engine.Ref().RegisterGlobalFunction("void SuspendNativeTick(int)", asFUNCTION(SuspendNativeTick),
                                                asCALL_CDECL) >= 0,
            "Register SuspendNativeTick failed");
    JitIntrinsicDescriptors desc;
    desc.directNativeNoThrow = true;
    desc.nativeEffectDecls = {
        {"void SuspendNativeTick(int)", jit::NativeEffectFlags::kNoThrow | jit::NativeEffectFlags::kNoContextObserve |
                                            jit::NativeEffectFlags::kNoReentry |
                                            jit::NativeEffectFlags::kNoLifetimeChanges |
                                            jit::NativeEffectFlags::kNoEntityDestroy},
    };
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
    opts.backedgePollStride = 256;
    Require(jit.Attach(engine.Ref(), opts, err, &desc), ("JIT attach failed: " + err).c_str());
    BudgetConfig bc;
    bc.budgetMs = 500;
    bc.budgetSteps = 5000000;
    Require(pool.Attach(engine.Ref(), host, bc, err), ("Pool attach failed: " + err).c_str());
    pool.SetFastJitPolicy(true, true);
    pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);

    asIScriptModule* mod = engine.Ref().GetModule("m3_susp", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("s18", kCode) >= 0 && mod->Build() >= 0, "Build failed");
    asIScriptFunction* fn = mod->GetFunctionByName("RunSuspendedTicks");
    Require(fn != nullptr, "Missing RunSuspendedTicks");
    g_suspendCtx = nullptr;
    g_didTriggerSuspend = false;
    for (int w = 0; w < 5; ++w) {
        g_suspendNativeTicks = 0;
        Require(pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); }).status ==
                    ExecutionStatus::Ok,
                "Warmup RunSuspendedTicks failed");
    }
    Require(jit.GetStats().autoPromotions >= 1, "RunSuspendedTicks must promote in AdaptiveAuto");

    asIScriptContext* ctx = engine.Ref().CreateContext();
    Require(ctx != nullptr && ctx->Prepare(fn) >= 0 && ctx->SetArgDWord(0, 4) >= 0, "Prepare failed");
    g_suspendNativeTicks = 0;
    g_didTriggerSuspend = false;
    g_suspendCtx = ctx;
    const int rc1 = ctx->Execute();
    Require(rc1 == asEXECUTION_SUSPENDED, "Expected asEXECUTION_SUSPENDED on zero-bookkeeping native");
    Require(g_suspendNativeTicks == 2, "Expected exactly 2 native ticks before suspend");
    const int rc2 = ctx->Execute();
    g_suspendCtx = nullptr;
    Require(rc2 == asEXECUTION_FINISHED, "Expected asEXECUTION_FINISHED after resume");
    const int retVal = static_cast<int>(ctx->GetReturnDWord());
    ctx->Release();
    Require(g_suspendNativeTicks == 4, "Native call replayed or skipped on resume");
    Require(retVal == 100, "Resumed return value mismatch");

    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    jit.SetSuppressPromotion(true);
    const int rem = engine.Shutdown();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "Engine shutdown leaked references in suspend test");
    std::cout << "[stage18_ceiling] TestMode3SuspendAfterZeroBookkeepingNative PASS (ticks=" << g_suspendNativeTicks
              << " ret=" << retVal << ")\n";
}

} // namespace hl::scripting::tests::stage18_ceiling

int main(int argc, char** argv) {
    using namespace hl::scripting::tests::stage18_ceiling;
    if (argc >= 2 && std::strcmp(argv[1], "--watchdog-child") == 0) {
        RunWatchdogChild();
        return 0;
    }
    if (argc >= 2 && std::strcmp(argv[1], "--poll-calib") == 0) {
        RunPollCalibration();
        return 0;
    }
    TestAdaptiveAutoLifecycleAndCooldown();
    TestMode3SuspendAfterZeroBookkeepingNative();
    TestPromotedInfiniteLoopIsolated(argv[0]);
    TestWeakHandlesAndDtorOrderParity();
    TestIeeeFloatEdgeCases();
    TestMetamorphicAndUnseenSizes();
    std::cout << "[stage18_ceiling] ALL TESTS PASSED\n";
    return 0;
}
