#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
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
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "scripting/ScriptEngine.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/AsmJitCompiler.h"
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

void TestAdaptiveGuardMissProductionWiring() {
    const char* kCode = R"(
        class BaseRx {
            int val = 10;
            int Step(int x) { return val + x; }
        }
        class Sub1 : BaseRx {
            int Step(int x) override { val += x; return val + 1; }
        }
        class Sub2 : BaseRx {
            int Step(int x) override { val += x; return val + 2; }
        }
        class Sub3 : BaseRx {
            int Step(int x) override { val += x; return val + 3; }
        }
        class Sub4 : BaseRx {
            int Step(int x) override { val += x; return val + 4; }
        }
        class Sub5 : BaseRx {
            int Step(int x) override { val += x; return val + 5; }
        }
        int g_sideEffects = 0;
        int CallSpeculative(BaseRx@ r, int n) {
            int acc = 0;
            for (int i = 0; i < n; ++i) {
                acc += r.Step(1);
                ++g_sideEffects;
            }
            return acc;
        }
        int UnrelatedHot(int n) {
            int s = 0;
            for (int i = 0; i < n; ++i) {
                s += (i * 2 + 3);
            }
            return s;
        }
    )";
    CeilingHost host;
    ScriptEngine engine;
    ScriptContextPool pool;
    ScriptJitManager jit;
    std::string err;
    Require(engine.Initialize(ScriptEngineConfig{}, err), ("Initialize failed: " + err).c_str());
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
    Require(opts.adaptiveGuardMissThreshold == 16 && opts.adaptiveGuardWindowFrames == 16 &&
                opts.adaptiveCooldownFrames == 60,
            "Default M3 adaptive parameters must be 16/16/60");
    Require(jit.Attach(engine.Ref(), opts, err, nullptr), ("JIT attach failed: " + err).c_str());
    BudgetConfig bc;
    bc.budgetMs = 500;
    bc.budgetSteps = 5000000;
    Require(pool.Attach(engine.Ref(), host, bc, err), ("Pool attach failed: " + err).c_str());
    pool.SetFastJitPolicy(true, true);
    pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);

    asIScriptModule* mod = engine.Ref().GetModule("m3_gmiss", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("s18gm", kCode) >= 0 && mod->Build() >= 0, "Build failed");
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ResetGlobalVars failed");
    asIScriptFunction* fn = mod->GetFunctionByName("CallSpeculative");
    asIScriptFunction* unrelatedFn = mod->GetFunctionByName("UnrelatedHot");
    Require(fn != nullptr && unrelatedFn != nullptr, "Missing functions");

    asITypeInfo* t1 = mod->GetTypeInfoByName("Sub1");
    asITypeInfo* t2 = mod->GetTypeInfoByName("Sub2");
    asITypeInfo* t3 = mod->GetTypeInfoByName("Sub3");
    asITypeInfo* t4 = mod->GetTypeInfoByName("Sub4");
    asITypeInfo* t5 = mod->GetTypeInfoByName("Sub5");
    Require(t1 && t2 && t3 && t4 && t5, "Missing subtype info");
    auto* o1 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(t1));
    auto* o2 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(t2));
    auto* o3 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(t3));
    auto* o4 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(t4));
    auto* o5 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(t5));

    auto runSpec = [&](asIScriptObject* obj, int n, int& outRet) -> ExecutionStatus {
        return pool
            .ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, obj);
                    c.SetArgDWord(1, static_cast<asDWORD>(n));
                },
                [&](asIScriptContext& c) { outRet = static_cast<int>(c.GetReturnDWord()); })
            .status;
    };

    int ret = 0;
    for (int w = 0; w < 6; ++w) {
        Require(runSpec(o1, 20, ret) == ExecutionStatus::Ok, "Sub1 warmup failed");
        Require(
            pool.ExecuteFunction(*unrelatedFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); }).status ==
                ExecutionStatus::Ok,
            "UnrelatedHot warmup failed");
        jit.NotifyFrameBoundary();
    }
    const auto afterPromo = jit.GetStats();
    Require(afterPromo.autoPromotions >= 2, "CallSpeculative and UnrelatedHot must promote");

    Require(runSpec(o5, 1, ret) == ExecutionStatus::Ok, "Isolated miss failed");
    const auto afterOneMiss = jit.GetStats();
    Require(afterOneMiss.guardExits == afterPromo.guardExits + 1,
            "Production type-miss fallback must increment guardExits");
    Require(afterOneMiss.autoDemotions == afterPromo.autoDemotions, "Single isolated miss must not demote");

    for (int m = 0; m < 14; ++m) {
        Require(runSpec(o5, 1, ret) == ExecutionStatus::Ok, "Pre-threshold miss failed");
    }
    const auto atThresholdMinus1 = jit.GetStats();
    Require(atThresholdMinus1.guardExits == afterPromo.guardExits + 15, "Expected 15 guard exits before threshold");
    Require(atThresholdMinus1.autoDemotions == afterPromo.autoDemotions, "Threshold-1 (15) misses must not demote");

    for (int f = 0; f < 16; ++f) {
        jit.NotifyFrameBoundary();
    }
    Require(runSpec(o5, 1, ret) == ExecutionStatus::Ok, "Post-window miss failed");
    const auto afterWindowReset = jit.GetStats();
    Require(afterWindowReset.guardExits == atThresholdMinus1.guardExits + 1, "Expected 16th total guard exit");
    Require(afterWindowReset.autoDemotions == afterPromo.autoDemotions,
            "Miss after 16-frame stability window must reset count without demotion");

    for (int m = 0; m < 15; ++m) {
        Require(runSpec(o5, 1, ret) == ExecutionStatus::Ok, "Window burst miss failed");
    }
    const auto afterDemote = jit.GetStats();
    Require(afterDemote.autoDemotions == afterPromo.autoDemotions + 1,
            "16th miss inside one window must demote promoted function to Tier 1");
    Require(afterDemote.retiredFunctions >= 1 && afterDemote.retiredCodeBytes > 0,
            "Demotion must record retired code pending safe-point reclamation");

    int unrelatedRet = 0;
    Require(pool.ExecuteFunction(
                    *unrelatedFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 10); },
                    [&](asIScriptContext& c) {
                        unrelatedRet = static_cast<int>(c.GetReturnDWord());
                    }).status == ExecutionStatus::Ok &&
                unrelatedRet == 120,
            "UnrelatedHot must remain healthy after sibling demotion");

    jit.NotifyFrameBoundary();
    const auto afterReclaim = jit.GetStats();
    Require(afterReclaim.retiredFunctions == 0 && afterReclaim.retiredCodeBytes == 0,
            "Safe-point frame boundary must reclaim retired Tier 2 code");

    for (int f = 0; f < 58; ++f) {
        jit.NotifyFrameBoundary();
    }
    for (int w = 0; w < 6; ++w) {
        Require(runSpec(o1, 20, ret) == ExecutionStatus::Ok, "Cooldown run failed");
    }
    Require(jit.GetStats().autoPromotions == afterDemote.autoPromotions,
            "Function must not re-promote before 60-frame cooldown expires");

    jit.NotifyFrameBoundary();
    jit.NotifyFrameBoundary();
    for (int w = 0; w < 6; ++w) {
        Require(runSpec(o1, 20, ret) == ExecutionStatus::Ok, "Recovery warmup failed");
    }
    const auto afterRecovery = jit.GetStats();
    Require(afterRecovery.autoPromotions > afterDemote.autoPromotions,
            "Function must re-promote after 60-frame cooldown");

    int sideIdx = mod->GetGlobalVarIndexByName("g_sideEffects");
    int* gSide = static_cast<int*>(mod->GetAddressOfGlobalVar(sideIdx));
    Require(gSide != nullptr, "Missing g_sideEffects");
    const int sideBefore = *gSide;
    for (int m = 0; m < 16; ++m) {
        Require(runSpec(o5, 1, ret) == ExecutionStatus::Ok, "Second burst miss failed");
    }
    Require(*gSide == sideBefore + 16, "Side effects must execute once per call across demotion");
    Require(jit.GetStats().autoDemotions == afterDemote.autoDemotions + 1,
            "Repeated instability must demote a second time");
    jit.NotifyFrameBoundary();
    Require(jit.GetStats().retiredFunctions == 0 && jit.GetStats().retiredCodeBytes == 0,
            "Retired code must reclaim cleanly on repeated cycles");

    for (int f = 0; f < 60; ++f) {
        jit.NotifyFrameBoundary();
    }
    for (int w = 0; w < 6; ++w) {
        Require(runSpec(o1, 20, ret) == ExecutionStatus::Ok, "2x cooldown run failed");
    }
    Require(jit.GetStats().autoPromotions == afterRecovery.autoPromotions,
            "Second demotion must apply 2x exponential backoff (120 frames)");

    for (int f = 0; f < 62; ++f) {
        jit.NotifyFrameBoundary();
    }
    for (int w = 0; w < 6; ++w) {
        Require(runSpec(o1, 20, ret) == ExecutionStatus::Ok, "Post-120-frame re-warmup failed");
    }
    const auto preDeesc = jit.GetStats();
    Require(preDeesc.autoPromotions > afterRecovery.autoPromotions,
            "Function must re-promote after 120-frame exponential cooldown");
    const int sideDeescBefore = *gSide;
    Require(runSpec(o5, 20, ret) == ExecutionStatus::Ok, "Megamorphic de-escalated burst failed");
    const auto postDeesc = jit.GetStats();
    Require(*gSide == sideDeescBefore + 20, "De-escalated burst must preserve exact 20 side effects");
    Require(postDeesc.autoDemotions == preDeesc.autoDemotions && postDeesc.guardExits == preDeesc.guardExits,
            "Megamorphic de-escalation must disable polyInline and stop guard-miss thrashing");

    {
        CeilingHost hMid;
        ScriptEngine eMid;
        ScriptContextPool pMid;
        ScriptJitManager jMid;
        std::string errMid;
        Require(eMid.Initialize(ScriptEngineConfig{}, errMid), "eMid init failed");
        JitOptions midOpts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
        Require(jMid.Attach(eMid.Ref(), midOpts, errMid, nullptr), "jMid attach failed");
        BudgetConfig bcMid;
        bcMid.budgetMs = 500;
        bcMid.budgetSteps = 5000000;
        Require(pMid.Attach(eMid.Ref(), hMid, bcMid, errMid), "pMid attach failed");
        pMid.SetFastJitPolicy(true, true);
        pMid.SetAdaptiveFaultCallback(&jMid, &ScriptJitManager::AdaptiveFaultTrampoline);
        asIScriptModule* mMid = eMid.Ref().GetModule("m3_gmiss_mid", asGM_ALWAYS_CREATE);
        Require(mMid != nullptr && mMid->AddScriptSection("s18gmm", kCode) >= 0 && mMid->Build() >= 0,
                "mMid build failed");
        Require(pMid.ResetGlobalVars(*mMid, 1, false).status == ExecutionStatus::Ok, "mMid globals failed");
        asIScriptFunction* fnMid = mMid->GetFunctionByName("CallSpeculative");
        asITypeInfo* t1Mid = mMid->GetTypeInfoByName("Sub1");
        asITypeInfo* t5Mid = mMid->GetTypeInfoByName("Sub5");
        auto* o1Mid = static_cast<asIScriptObject*>(eMid.Ref().CreateScriptObject(t1Mid));
        auto* o5Mid = static_cast<asIScriptObject*>(eMid.Ref().CreateScriptObject(t5Mid));
        auto runMid = [&](asIScriptObject* obj, int n) -> ExecutionStatus {
            return pMid
                .ExecuteFunction(*fnMid, 1, false,
                                 [&](asIScriptContext& c) {
                                     c.SetArgObject(0, obj);
                                     c.SetArgDWord(1, static_cast<asDWORD>(n));
                                 })
                .status;
        };
        for (int w = 0; w < 6; ++w) {
            Require(runMid(o1Mid, 20) == ExecutionStatus::Ok, "Mid-loop warmup failed");
            jMid.NotifyFrameBoundary();
        }
        int* gSideMid = static_cast<int*>(mMid->GetAddressOfGlobalVar(mMid->GetGlobalVarIndexByName("g_sideEffects")));
        Require(gSideMid != nullptr, "Missing mid g_sideEffects");
        const auto preMidLoop = jMid.GetStats();
        const int sideMidBefore = *gSideMid;
        Require(runMid(o5Mid, 20) == ExecutionStatus::Ok, "Single active-frame mid-loop demotion call failed");
        const auto postMidLoop = jMid.GetStats();
        Require(*gSideMid == sideMidBefore + 20, "Mid-loop demotion must preserve exact 20 side effects");
        Require(postMidLoop.autoDemotions == preMidLoop.autoDemotions + 1,
                "Single n=20 active-frame miss burst must demote cleanly mid-loop");
        jMid.NotifyFrameBoundary();
        Require(jMid.GetStats().retiredFunctions == 0 && jMid.GetStats().retiredCodeBytes == 0,
                "Mid-loop retired code must reclaim cleanly after call returns");
        o1Mid->Release();
        o5Mid->Release();
        eMid.Ref().DiscardModule("m3_gmiss_mid");
        pMid.EnterShutdownMode();
        pMid.DrainAndRelease();
        jMid.SetSuppressPromotion(true);
        Require(eMid.Shutdown() == 0, "eMid shutdown leaked references");
        jMid.ResetAfterEngineShutdown();
        pMid.ResetAfterEngineShutdown();
    }

    o1->Release();
    o2->Release();
    o3->Release();
    o4->Release();
    o5->Release();

    engine.Ref().DiscardModule("m3_gmiss");
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    jit.SetSuppressPromotion(true);
    const int rem = engine.Shutdown();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "Engine shutdown leaked references in guard-miss test");

    {
        CeilingHost hEdge;
        ScriptEngine eEdge;
        ScriptContextPool pEdge;
        ScriptJitManager jEdge;
        std::string errEdge;
        Require(eEdge.Initialize(ScriptEngineConfig{}, errEdge), "eEdge init failed");
        JitOptions edgeOpts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
        edgeOpts.adaptiveGuardMissThreshold = 4;
        edgeOpts.adaptiveGuardWindowFrames = 4;
        edgeOpts.adaptiveCooldownFrames = 8;
        Require(jEdge.Attach(eEdge.Ref(), edgeOpts, errEdge, nullptr), "eEdge jit attach failed");
        Require(pEdge.Attach(eEdge.Ref(), hEdge, bc, errEdge), "eEdge pool attach failed");
        pEdge.SetFastJitPolicy(true, true);
        pEdge.SetAdaptiveFaultCallback(&jEdge, &ScriptJitManager::AdaptiveFaultTrampoline);
        static bool s_pendingUnload = false;
        s_pendingUnload = false;
        auto markUnload = +[]() { s_pendingUnload = true; };
        Require(eEdge.Ref().RegisterGlobalFunction("void RequestDeferredUnload()", asFUNCTION(markUnload),
                                                   asCALL_CDECL) >= 0,
                "Register RequestDeferredUnload failed");
        const char* kEdgeCode = R"(
            class EBase { int Step(int x) { return x; } }
            class E1 : EBase { int Step(int x) override { return x + 1; } }
            class E2 : EBase { int Step(int x) override { return x + 2; } }
            class E3 : EBase { int Step(int x) override { return x + 3; } }
            class E4 : EBase { int Step(int x) override { return x + 4; } }
            class E5 : EBase { int Step(int x) override { return x + 5; } }
            array<int> g_ebuf = {10, 20};
            int EdgeRun(EBase@ r, int n, int doThrow, int doUnload) {
                int s = 0;
                for (int i = 0; i < n; ++i) {
                    s += r.Step(1);
                }
                if (doUnload != 0) {
                    RequestDeferredUnload();
                }
                if (doThrow != 0) {
                    return g_ebuf[9];
                }
                return s;
            }
        )";
        asIScriptModule* mEdge = eEdge.Ref().GetModule("m3_edge", asGM_ALWAYS_CREATE);
        Require(mEdge != nullptr && mEdge->AddScriptSection("s18e", kEdgeCode) >= 0 && mEdge->Build() >= 0,
                "mEdge build failed");
        Require(pEdge.ResetGlobalVars(*mEdge, 1, false).status == ExecutionStatus::Ok, "mEdge ResetGlobalVars failed");
        asIScriptFunction* fEdge = mEdge->GetFunctionByName("EdgeRun");
        auto* e1 = static_cast<asIScriptObject*>(eEdge.Ref().CreateScriptObject(mEdge->GetTypeInfoByName("E1")));
        auto* e2 = static_cast<asIScriptObject*>(eEdge.Ref().CreateScriptObject(mEdge->GetTypeInfoByName("E2")));
        for (int w = 0; w < 6; ++w) {
            Require(pEdge.ExecuteFunction(*fEdge, 1, false,
                                          [&](asIScriptContext& c) {
                                              c.SetArgObject(0, e1);
                                              c.SetArgDWord(1, 20);
                                              c.SetArgDWord(2, 0);
                                              c.SetArgDWord(3, 0);
                                          })
                            .status == ExecutionStatus::Ok,
                    "EdgeRun warmup failed");
        }
        const auto stPromoted = jEdge.GetStats();
        Require(stPromoted.autoPromotions >= 1, "EdgeRun must promote");

        asIScriptModule* badMod = eEdge.Ref().GetModule("m3_edge_bad", asGM_ALWAYS_CREATE);
        Require(badMod != nullptr && badMod->AddScriptSection("bad", "int broken( @@@") >= 0 && badMod->Build() < 0,
                "Failed reload probe unexpectedly succeeded");
        eEdge.Ref().DiscardModule("m3_edge_bad");
        Require(pEdge.ExecuteFunction(*fEdge, 1, false,
                                      [&](asIScriptContext& c) {
                                          c.SetArgObject(0, e1);
                                          c.SetArgDWord(1, 5);
                                          c.SetArgDWord(2, 0);
                                          c.SetArgDWord(3, 0);
                                      })
                        .status == ExecutionStatus::Ok,
                "EdgeRun must stay healthy after failed reload");
        Require(jEdge.GetStats().autoDemotions == stPromoted.autoDemotions,
                "Failed staging reload must not demote live module");

        const auto stPreExc = jEdge.GetStats();
        Require(pEdge.ExecuteFunction(*fEdge, 1, false,
                                      [&](asIScriptContext& c) {
                                          c.SetArgObject(0, e1);
                                          c.SetArgDWord(1, 2);
                                          c.SetArgDWord(2, 1);
                                          c.SetArgDWord(3, 0);
                                      })
                        .status == ExecutionStatus::Exception,
                "EdgeRun exception expected");
        Require(jEdge.GetStats().autoDemotions == stPreExc.autoDemotions + 1,
                "Runtime exception must demote promoted function");
        jEdge.NotifyFrameBoundary();
        Require(jEdge.GetStats().retiredFunctions == 0 && jEdge.GetStats().retiredCodeBytes == 0,
                "Exception demotion must reclaim retired code at safe point");

        for (int f = 0; f < 10; ++f) {
            jEdge.NotifyFrameBoundary();
        }
        for (int w = 0; w < 6; ++w) {
            Require(pEdge.ExecuteFunction(*fEdge, 1, false,
                                          [&](asIScriptContext& c) {
                                              c.SetArgObject(0, e1);
                                              c.SetArgDWord(1, 20);
                                              c.SetArgDWord(2, 0);
                                              c.SetArgDWord(3, 0);
                                          })
                            .status == ExecutionStatus::Ok,
                    "EdgeRun re-warmup failed");
        }
        Require(pEdge.ExecuteFunction(*fEdge, 1, false,
                                      [&](asIScriptContext& c) {
                                          c.SetArgObject(0, e1);
                                          c.SetArgDWord(1, 2);
                                          c.SetArgDWord(2, 0);
                                          c.SetArgDWord(3, 1);
                                      })
                        .status == ExecutionStatus::Ok,
                "Deferred unload callback failed");
        Require(s_pendingUnload, "Deferred unload flag not set");
        e1->Release();
        e2->Release();
        pEdge.DiscardModuleBounded("m3_edge");
        jEdge.NotifyFrameBoundary();
        Require(jEdge.GetStats().retiredFunctions == 0 && jEdge.GetStats().retiredCodeBytes == 0,
                "Deferred unload must leave 0 retired code bytes");

        mEdge = eEdge.Ref().GetModule("m3_edge", asGM_ALWAYS_CREATE);
        Require(mEdge != nullptr && mEdge->AddScriptSection("s18e2", kEdgeCode) >= 0 && mEdge->Build() >= 0,
                "mEdge rebuild failed");
        Require(pEdge.ResetGlobalVars(*mEdge, 2, false).status == ExecutionStatus::Ok,
                "mEdge rebuild ResetGlobalVars failed");
        fEdge = mEdge->GetFunctionByName("EdgeRun");
        auto* ne1 = static_cast<asIScriptObject*>(eEdge.Ref().CreateScriptObject(mEdge->GetTypeInfoByName("E1")));
        auto* ne5 = static_cast<asIScriptObject*>(eEdge.Ref().CreateScriptObject(mEdge->GetTypeInfoByName("E5")));
        const auto stRebuiltBefore = jEdge.GetStats();
        for (int w = 0; w < 6; ++w) {
            Require(pEdge.ExecuteFunction(*fEdge, 2, false,
                                          [&](asIScriptContext& c) {
                                              c.SetArgObject(0, ne1);
                                              c.SetArgDWord(1, 20);
                                              c.SetArgDWord(2, 0);
                                              c.SetArgDWord(3, 0);
                                          })
                            .status == ExecutionStatus::Ok,
                    "Rebuilt EdgeRun warmup failed");
        }
        jEdge.NotifyAdaptiveGuardMiss(fEdge, 999u);
        Require(jEdge.GetStats().guardExits == stRebuiltBefore.guardExits,
                "Stale generation miss after module rebuild must be ignored");
        Require(pEdge.ExecuteFunction(*fEdge, 2, false,
                                      [&](asIScriptContext& c) {
                                          c.SetArgObject(0, ne5);
                                          c.SetArgDWord(1, 1);
                                          c.SetArgDWord(2, 0);
                                          c.SetArgDWord(3, 0);
                                      })
                        .status == ExecutionStatus::Ok,
                "Rebuilt EdgeRun E5 miss failed");
        Require(jEdge.GetStats().guardExits >= stRebuiltBefore.guardExits + 1,
                ("Live generation miss after rebuild must still be attributed: " + jEdge.FormatStatus()).c_str());
        ne1->Release();
        ne5->Release();
        pEdge.DiscardModuleBounded("m3_edge");
        pEdge.EnterShutdownMode();
        pEdge.DrainAndRelease();
        jEdge.SetSuppressPromotion(true);
        const int remEdge = eEdge.Shutdown();
        jEdge.ResetAfterEngineShutdown();
        pEdge.ResetAfterEngineShutdown();
        Require(remEdge == 0, "Edge guard-miss engine leaked references");
    }

    {
        CeilingHost h2;
        ScriptEngine e2;
        ScriptContextPool p2;
        ScriptJitManager j2;
        std::string err2;
        Require(e2.Initialize(ScriptEngineConfig{}, err2), "e2 init failed");
        JitOptions customOpts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
        customOpts.adaptiveGuardMissThreshold = 4;
        customOpts.adaptiveGuardWindowFrames = 4;
        customOpts.adaptiveCooldownFrames = 8;
        Require(j2.Attach(e2.Ref(), customOpts, err2, nullptr), "e2 jit attach failed");
        Require(p2.Attach(e2.Ref(), h2, bc, err2), "e2 pool attach failed");
        p2.SetFastJitPolicy(true, true);
        p2.SetAdaptiveFaultCallback(&j2, &ScriptJitManager::AdaptiveFaultTrampoline);
        asIScriptModule* m2 = e2.Ref().GetModule("m3_custom", asGM_ALWAYS_CREATE);
        Require(m2 != nullptr && m2->AddScriptSection("s18c", kCode) >= 0 && m2->Build() >= 0, "m2 build failed");
        asIScriptFunction* f2 = m2->GetFunctionByName("CallSpeculative");
        auto* c1 = static_cast<asIScriptObject*>(e2.Ref().CreateScriptObject(m2->GetTypeInfoByName("Sub1")));
        auto* c5 = static_cast<asIScriptObject*>(e2.Ref().CreateScriptObject(m2->GetTypeInfoByName("Sub5")));
        for (int cycle = 0; cycle < 4; ++cycle) {
            for (int w = 0; w < 6; ++w) {
                Require(p2.ExecuteFunction(
                              *f2, 1, false,
                              [&](asIScriptContext& c) {
                                  c.SetArgObject(0, c1);
                                  c.SetArgDWord(1, 20);
                              }).status == ExecutionStatus::Ok,
                        "custom warmup failed");
            }
            const auto pStart = j2.GetStats();
            for (int m = 0; m < 3; ++m) {
                Require(p2.ExecuteFunction(
                              *f2, 1, false,
                              [&](asIScriptContext& c) {
                                  c.SetArgObject(0, c5);
                                  c.SetArgDWord(1, 1);
                              }).status == ExecutionStatus::Ok,
                        "custom miss failed");
            }
            Require(j2.GetStats().autoDemotions == pStart.autoDemotions, "Custom threshold-1 must not demote");
            if (cycle == 0) {
                for (int f = 0; f < 4; ++f) {
                    j2.NotifyFrameBoundary();
                }
                Require(p2.ExecuteFunction(
                              *f2, 1, false,
                              [&](asIScriptContext& c) {
                                  c.SetArgObject(0, c5);
                                  c.SetArgDWord(1, 1);
                              }).status == ExecutionStatus::Ok,
                        "custom post-window miss failed");
                Require(j2.GetStats().autoDemotions == pStart.autoDemotions, "Custom window reset must prevent demote");
                for (int m = 0; m < 3; ++m) {
                    Require(p2.ExecuteFunction(
                                  *f2, 1, false,
                                  [&](asIScriptContext& c) {
                                      c.SetArgObject(0, c5);
                                      c.SetArgDWord(1, 1);
                                  }).status == ExecutionStatus::Ok,
                            "custom burst miss failed");
                }
            } else {
                Require(p2.ExecuteFunction(
                              *f2, 1, false,
                              [&](asIScriptContext& c) {
                                  c.SetArgObject(0, c5);
                                  c.SetArgDWord(1, 1);
                              }).status == ExecutionStatus::Ok,
                        "custom 4th miss failed");
            }
            if (cycle < 2) {
                Require(j2.GetStats().autoDemotions == pStart.autoDemotions + 1, "Custom threshold=4 must demote");
            } else {
                Require(j2.GetStats().autoDemotions == pStart.autoDemotions &&
                            j2.GetStats().guardExits == pStart.guardExits,
                        "Megamorphic de-escalation must stop guard-miss demotions on cycle >= 2");
            }
            const int waitFrames = (8 << cycle);
            for (int f = 0; f < waitFrames; ++f) {
                j2.NotifyFrameBoundary();
            }
            Require(j2.GetStats().retiredFunctions == 0 && j2.GetStats().retiredCodeBytes == 0,
                    "Custom cycle retired memory must stay bounded at 0");
        }
        c1->Release();
        c5->Release();
        p2.EnterShutdownMode();
        p2.DrainAndRelease();
        j2.SetSuppressPromotion(true);
        const int rem2 = e2.Shutdown();
        j2.ResetAfterEngineShutdown();
        p2.ResetAfterEngineShutdown();
        Require(rem2 == 0, "Custom guard-miss engine leaked references");
    }

    for (JitMode nonAuto : {JitMode::SafeFast, JitMode::MaxPerf}) {
        CeilingHost hx;
        ScriptEngine ex;
        ScriptContextPool px;
        ScriptJitManager jx;
        std::string errx;
        Require(ex.Initialize(ScriptEngineConfig{}, errx), "ex init failed");
        Require(jx.Attach(ex.Ref(), ScriptJitManager::MakePreset(nonAuto), errx, nullptr), "ex jit attach failed");
        Require(px.Attach(ex.Ref(), hx, bc, errx), "ex pool attach failed");
        px.SetFastJitPolicy(true, nonAuto == JitMode::SafeFast);
        asIScriptModule* mx = ex.Ref().GetModule("nonauto", asGM_ALWAYS_CREATE);
        Require(mx != nullptr && mx->AddScriptSection("sx", kCode) >= 0 && mx->Build() >= 0, "mx build failed");
        asIScriptFunction* fx = mx->GetFunctionByName("CallSpeculative");
        auto* x1 = static_cast<asIScriptObject*>(ex.Ref().CreateScriptObject(mx->GetTypeInfoByName("Sub1")));
        auto* x5 = static_cast<asIScriptObject*>(ex.Ref().CreateScriptObject(mx->GetTypeInfoByName("Sub5")));
        for (int w = 0; w < 6; ++w) {
            px.ExecuteFunction(*fx, 1, false, [&](asIScriptContext& c) {
                c.SetArgObject(0, x1);
                c.SetArgDWord(1, 20);
            });
        }
        for (int m = 0; m < 20; ++m) {
            px.ExecuteFunction(*fx, 1, false, [&](asIScriptContext& c) {
                c.SetArgObject(0, x5);
                c.SetArgDWord(1, 1);
            });
        }
        Require(jx.GetStats().autoDemotions == 0 && jx.GetStats().guardExits == 0,
                "M1/M2 must remain unaffected by AdaptiveAuto guard-miss wiring");
        x1->Release();
        x5->Release();
        px.EnterShutdownMode();
        px.DrainAndRelease();
        const int remx = ex.Shutdown();
        jx.ResetAfterEngineShutdown();
        px.ResetAfterEngineShutdown();
        Require(remx == 0, "M1/M2 guard-miss isolation engine leaked references");
    }

    std::cout << "[stage18_ceiling] TestAdaptiveGuardMissProductionWiring PASS (exits=" << afterRecovery.guardExits
              << " demotos=" << afterRecovery.autoDemotions << ")\n";
}

void TestAdaptiveInlineDependentRecovery() {
    using namespace hl::scripting::jit;
    CeilingHost host;
    ScriptEngine engine;
    ScriptContextPool pool;
    ScriptJitManager jit;
    std::string err;
    Require(engine.Initialize(ScriptEngineConfig{}, err), "f3 init failed");
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::AdaptiveAuto);
    opts.adaptiveGuardMissThreshold = 4;
    opts.adaptiveGuardWindowFrames = 8;
    opts.adaptiveCooldownFrames = 6;
    opts.tier2EntryThreshold = 4;
    opts.tier2BackedgeThreshold = 16;
    Require(jit.Attach(engine.Ref(), opts, err, nullptr), "f3 jit attach failed");
    BudgetConfig bc{500, 5000000ULL, 16, 16};
    Require(pool.Attach(engine.Ref(), host, bc, err), "f3 pool attach failed");
    pool.SetFastJitPolicy(true, true);
    pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);

    const char* kCode = R"(
        int g_side = 0;
        class WBase {
            int val;
            int Inner(int x) { return x + 1; }
        }
        class W1 : WBase { int Inner(int x) override { return val + x + 1; } }
        class W2 : WBase { int Inner(int x) override { return val + x + 2; } }
        class W3 : WBase { int Inner(int x) override { return val + x + 3; } }
        class W4 : WBase { int Inner(int x) override { return val + x + 4; } }
        class W5 : WBase { int Inner(int x) override { return val + x + 5; } }
        int LeafB(int x) { g_side += 1; return x + 2; }
        int MidA(int x) { return LeafB(x) + 3; }
        int OuterChain(int x) { return MidA(x) + 5; }
        int PolyB(WBase@ w) { return w.Inner(7); }
        int PolyCallerA(WBase@ w) { return PolyB(w) + 3; }
        int UnrelatedC(int x) { return x * 3 + 1; }
    )";
    asIScriptModule* mod = engine.Ref().GetModule("f3_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("f3", kCode) >= 0 && mod->Build() >= 0, "f3 build failed");
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "f3 reset globals failed");
    asIScriptFunction* fB = mod->GetFunctionByName("LeafB");
    asIScriptFunction* fA = mod->GetFunctionByName("MidA");
    asIScriptFunction* fOuter = mod->GetFunctionByName("OuterChain");
    asIScriptFunction* fPolyB = mod->GetFunctionByName("PolyB");
    asIScriptFunction* fPolyA = mod->GetFunctionByName("PolyCallerA");
    asIScriptFunction* fC = mod->GetFunctionByName("UnrelatedC");
    auto* w1 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(mod->GetTypeInfoByName("W1")));
    auto* w5 = static_cast<asIScriptObject*>(engine.Ref().CreateScriptObject(mod->GetTypeInfoByName("W5")));

    auto callInt = [&](asIScriptFunction* fn, int arg) -> int {
        int outVal = 0;
        Require(pool.ExecuteFunction(
                        *fn, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(arg)); },
                        [&](asIScriptContext& c) { outVal = static_cast<int>(c.GetReturnDWord()); })
                        .status == ExecutionStatus::Ok,
                "f3 int call failed");
        return outVal;
    };
    auto callObj = [&](asIScriptFunction* fn, asIScriptObject* obj) -> int {
        int outVal = 0;
        Require(pool.ExecuteFunction(
                        *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, obj); },
                        [&](asIScriptContext& c) { outVal = static_cast<int>(c.GetReturnDWord()); })
                        .status == ExecutionStatus::Ok,
                "f3 obj call failed");
        return outVal;
    };
    auto promoteInt = [&](asIScriptFunction* fn, int arg) {
        for (int i = 0; i < 40; ++i) {
            (void)callInt(fn, arg);
            jit.NotifyFrameBoundary();
            if (jit.QueryFunctionJitState(fn).activeTier == 2) {
                return;
            }
        }
        Require(false, "Function failed to promote to Tier 2 within budget");
    };
    auto promoteObj = [&](asIScriptFunction* fn, asIScriptObject* obj) {
        for (int i = 0; i < 40; ++i) {
            (void)callObj(fn, obj);
            jit.NotifyFrameBoundary();
            if (jit.QueryFunctionJitState(fn).activeTier == 2) {
                return;
            }
        }
        Require(false, "Object function failed to promote to Tier 2 within budget");
    };

    promoteInt(fB, 10);
    promoteInt(fA, 10);
    promoteInt(fOuter, 10);
    promoteObj(fPolyB, w1);
    promoteObj(fPolyA, w1);
    promoteInt(fC, 10);

    const auto cInit = jit.QueryFunctionJitState(fC);
    Require(cInit.activeTier == 2, "Unrelated C must be Tier 2");
    Require(callInt(fOuter, 10) == 20, "OuterChain semantic mismatch");
    Require(callObj(fPolyA, w1) == 11, "PolyCallerA semantic mismatch");

    // Multiple transient invalidation -> cooldown -> recovery cycles on Outer -> A -> B
    for (int cycle = 0; cycle < 3; ++cycle) {
        const auto bBefore = jit.QueryFunctionJitState(fB);
        const auto aBefore = jit.QueryFunctionJitState(fA);
        const auto oBefore = jit.QueryFunctionJitState(fOuter);
        Require(bBefore.activeTier == 2 && aBefore.activeTier == 2 && oBefore.activeTier == 2,
                "Chain must start promoted in Tier 2 before cycle demotion");

        ScopedExecObserver obs;
        jit.NotifyAdaptiveFault(fB);
        bool sawInvA = false;
        bool sawInvO = false;
        for (const auto& ev : obs.Events()) {
            if (ev.kind == JitExecEventKind::InlineInvalidation && ev.func == fA) {
                sawInvA = true;
            } else if (ev.kind == JitExecEventKind::InlineInvalidation && ev.func == fOuter) {
                sawInvO = true;
            }
        }
        Require(sawInvA && sawInvO, "Transient demotion of LeafB must emit InlineInvalidation for MidA and OuterChain");

        const auto bDem = jit.QueryFunctionJitState(fB);
        const auto aDem = jit.QueryFunctionJitState(fA);
        const auto oDem = jit.QueryFunctionJitState(fOuter);
        Require(bDem.activeTier == 1 && !bDem.osrFailed && bDem.codeGeneration > bBefore.codeGeneration,
                "LeafB must demote to Tier 1 with osrFailed=false");
        Require(aDem.activeTier == 1 && !aDem.osrFailed && aDem.codeGeneration > aBefore.codeGeneration,
                "MidA must fall back to Tier 1 and stay re-armable after transient LeafB demotion");
        Require(oDem.activeTier == 1 && !oDem.osrFailed && oDem.codeGeneration > oBefore.codeGeneration,
                "OuterChain must fall back to Tier 1 and stay re-armable after transitive LeafB demotion");

        const auto cAfter = jit.QueryFunctionJitState(fC);
        Require(cAfter.activeTier == 2 && cAfter.codeGeneration == cInit.codeGeneration,
                "Unrelated C must remain unaffected in Tier 2");

        jit.ReclaimRetiredCode();
        jit.NotifyFrameBoundary();
        Require(jit.GetStats().retiredCodeBytes == 0, "Retired bytes must reclaim to 0 at safe point");

        // During cooldown, calls remain exact and do not promote
        int* sidePtr = static_cast<int*>(mod->GetAddressOfGlobalVar(mod->GetGlobalVarIndexByName("g_side")));
        const int sideBefore = *sidePtr;
        Require(callInt(fOuter, 10) == 20, "OuterChain during cooldown mismatch");
        Require(*sidePtr == sideBefore + 1, "OuterChain side effect must execute exactly once");
        Require(jit.QueryFunctionJitState(fA).activeTier == 1 && jit.QueryFunctionJitState(fOuter).activeTier == 1,
                "Dependent callers must respect cooldown before re-promoting");

        // Advance past exponential cooldown and confirm full recovery of B, A, and OuterChain
        const int waitFrames = (6 << cycle) + 2;
        for (int f = 0; f < waitFrames; ++f) {
            jit.NotifyFrameBoundary();
        }
        promoteInt(fB, 10);
        promoteInt(fA, 10);
        promoteInt(fOuter, 10);
        const auto bRec = jit.QueryFunctionJitState(fB);
        const auto aRec = jit.QueryFunctionJitState(fA);
        const auto oRec = jit.QueryFunctionJitState(fOuter);
        Require(bRec.activeTier == 2 && bRec.codeGeneration > bDem.codeGeneration, "LeafB failed to recover");
        Require(aRec.activeTier == 2 && aRec.codeGeneration > aDem.codeGeneration, "MidA failed to recover");
        Require(oRec.activeTier == 2 && oRec.codeGeneration > oDem.codeGeneration, "OuterChain failed to recover");
    }

    // Real generated guard-miss recovery on PolyCallerA -> PolyB
    {
        const auto pbBefore = jit.QueryFunctionJitState(fPolyB);
        const auto paBefore = jit.QueryFunctionJitState(fPolyA);
        for (int m = 0; m < 4; ++m) {
            Require(callObj(fPolyB, w5) == 12, "PolyB W5 miss mismatch");
        }
        const auto pbDem = jit.QueryFunctionJitState(fPolyB);
        const auto paDem = jit.QueryFunctionJitState(fPolyA);
        Require(pbDem.activeTier == 1 && !pbDem.osrFailed, "PolyB must demote cleanly on real W5 guard misses");
        Require(paDem.activeTier == 1 && !paDem.osrFailed, "PolyCallerA must fall back cleanly and remain re-armable");
        jit.ReclaimRetiredCode();
        jit.NotifyFrameBoundary();
        for (int f = 0; f < 10; ++f) {
            jit.NotifyFrameBoundary();
        }
        promoteObj(fPolyB, w1);
        promoteObj(fPolyA, w1);
        Require(jit.QueryFunctionJitState(fPolyB).activeTier == 2 &&
                    jit.QueryFunctionJitState(fPolyB).codeGeneration > pbBefore.codeGeneration,
                "PolyB failed real guard-miss recovery");
        Require(jit.QueryFunctionJitState(fPolyA).activeTier == 2 &&
                    jit.QueryFunctionJitState(fPolyA).codeGeneration > paBefore.codeGeneration,
                "PolyCallerA failed real guard-miss recovery");
        Require(callObj(fPolyA, w1) == 11, "PolyCallerA post-recovery mismatch");
    }

    // Failed staging reload must keep Outer/A/B promoted
    {
        asIScriptModule* badMod = engine.Ref().GetModule("f3_bad", asGM_ALWAYS_CREATE);
        badMod->AddScriptSection("bad", "int broken( @@@");
        Require(badMod->Build() < 0, "Bad reload must fail build");
        engine.Ref().DiscardModule("f3_bad");
        Require(jit.QueryFunctionJitState(fOuter).activeTier == 2 && jit.QueryFunctionJitState(fA).activeTier == 2,
                "Failed reload must preserve promoted inline chain");
    }

    // Hard compile failure must never be cleared by transient invalidation
    {
        jit.MarkHardCompileFailedForTest(fA);
        const auto aHardPre = jit.QueryFunctionJitState(fA);
        Require(aHardPre.hardCompileFailed && aHardPre.osrFailed, "Hard compile failure marker must be set");
        jit.NotifyAdaptiveFault(fB);
        const auto aHardPost = jit.QueryFunctionJitState(fA);
        Require(aHardPost.hardCompileFailed && aHardPost.osrFailed,
                "Transient adaptive invalidation must never clear hardCompileFailed/osrFailed");
        jit.ReclaimRetiredCode();
        jit.NotifyFrameBoundary();
    }

    // Verify unload followed by function ID reuse.
    w1->Release();
    w5->Release();
    pool.DiscardModuleBounded("f3_mod");
    jit.ReclaimRetiredCode();
    jit.NotifyFrameBoundary();
    Require(jit.GetStats().retiredCodeBytes == 0, "Module unload must leave 0 retired bytes");

    mod = engine.Ref().GetModule("f3_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("f3_r2", kCode) >= 0 && mod->Build() >= 0, "f3 rebuild failed");
    Require(pool.ResetGlobalVars(*mod, 2, false).status == ExecutionStatus::Ok, "f3 rebuild reset globals failed");
    asIScriptFunction* fB2 = mod->GetFunctionByName("LeafB");
    const auto b2Pre = jit.QueryFunctionJitState(fB2);
    jit.NotifyAdaptiveGuardMiss(fB2, 999u);
    Require(jit.QueryFunctionJitState(fB2).guardMissCount == b2Pre.guardMissCount,
            "Stale generation miss after rebuild must be ignored");
    pool.DiscardModuleBounded("f3_mod");
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    jit.SetSuppressPromotion(true);
    const int rem = engine.Shutdown();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "f3 recovery engine leaked references");

    for (JitMode mode : {JitMode::SafeFast, JitMode::MaxPerf}) {
        CeilingHost mh;
        ScriptEngine me;
        ScriptContextPool mp;
        ScriptJitManager mj;
        std::string merr;
        Require(me.Initialize(ScriptEngineConfig{}, merr), "f3 m init failed");
        Require(mj.Attach(me.Ref(), ScriptJitManager::MakePreset(mode), merr, nullptr), "f3 m jit attach failed");
        Require(mp.Attach(me.Ref(), mh, bc, merr), "f3 m pool attach failed");
        mp.SetFastJitPolicy(true, mode == JitMode::SafeFast);
        asIScriptModule* mm = me.Ref().GetModule("f3_m", asGM_ALWAYS_CREATE);
        Require(mm != nullptr && mm->AddScriptSection("f3m", kCode) >= 0 && mm->Build() >= 0, "f3 m build failed");
        asIScriptFunction* mOuter = mm->GetFunctionByName("OuterChain");
        int res = 0;
        Require(mp.ExecuteFunction(
                      *mOuter, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, 10); },
                      [&](asIScriptContext& c) {
                          res = static_cast<int>(c.GetReturnDWord());
                      }).status == ExecutionStatus::Ok &&
                    res == 20,
                "M1/M2 chain semantics mismatch");
        mp.DiscardModuleBounded("f3_m");
        mp.EnterShutdownMode();
        mp.DrainAndRelease();
        const int mrem = me.Shutdown();
        mj.ResetAfterEngineShutdown();
        mp.ResetAfterEngineShutdown();
        Require(mrem == 0, "M1/M2 chain engine leaked references");
    }

    std::cout << "[stage18_ceiling] TestAdaptiveInlineDependentRecovery PASS\n";
}

struct ObsVars {
    float health = 0.0f;
    Vec3Value origin{};
};

struct ObsVarsWrap {
    int refCount = 1;
    ObsVars* rawPtr = nullptr;
    std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 0;
    int* liveFreePtr = nullptr;
    int* liveSerialPtr = nullptr;
    int cachedSerial = 0;
    std::uint8_t* isLoadingPtr = nullptr;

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
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars write");
            }
            return;
        }
        if (isLoadingPtr != nullptr && *isLoadingPtr != 0) {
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
            (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial)) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars write");
            }
            return;
        }
        if (isLoadingPtr != nullptr && *isLoadingPtr != 0) {
            return;
        }
        rawPtr->origin = v;
    }
};

float ObsPureNoDestroy(float x) noexcept {
    return x + 1.0f;
}

void TestThinGuardedAndSsaObserverRouteContracts() {
    using namespace hl::scripting::jit;
    static const char* kTgSrc = R"as(
class ObsEnt {
    ObsVars@ pev;
    float accum;
    int ammo;
    ObsEnt(ObsVars@ p, int a) {
        @pev = p;
        accum = 0.0f;
        ammo = a;
    }
    void Think() {
        if (pev is null) return;
        Vector o = pev.origin;
        Vector v = o * 0.5f + Vector(1.0f, 2.0f, 3.0f);
        pev.origin = v;
        pev.health = ObsPure(pev.health) + 1.0f;
        if (ammo > 0) {
            accum += v.Length() * 0.01f;
        }
    }
    void ThinkNoCall() {
        if (pev is null) return;
        Vector o = pev.origin;
        Vector v = o * 0.5f + Vector(1.0f, 2.0f, 3.0f);
        pev.origin = v;
        pev.health = pev.health + 1.0f;
        if (ammo > 0) {
            accum += v.Length() * 0.01f;
        }
    }
    bool CheckAttack(float dot, float dist) {
        if (dist > 100.0f || dot < 0.5f) return false;
        return ammo > 0 && pev.health > 0.0f;
    }
    void MutateBeforeDeref() {
        accum += 1.0f;
        pev.health = 7.0f;
    }
}
)as";

    auto runTgContract = [&](JitMode mode, bool allowThin, bool expectThinGuarded) {
        CeilingHost host;
        ScriptEngine engine;
        ScriptContextPool pool;
        ScriptJitManager jit;
        std::string err;
        Require(engine.Initialize(ScriptEngineConfig{}, err), "obs tg init");
        Require(RegisterVectorAndMath(engine.Ref(), err) >= 0, "obs tg vec");
        Require(engine.Ref().RegisterObjectType("ObsVars", 0, asOBJ_REF) >= 0, "obs tg ov");
        Require(engine.Ref().RegisterObjectBehaviour("ObsVars", asBEHAVE_ADDREF, "void f()",
                                                     asMETHOD(ObsVarsWrap, AddRef), asCALL_THISCALL) >= 0,
                "obs tg ar");
        Require(engine.Ref().RegisterObjectBehaviour("ObsVars", asBEHAVE_RELEASE, "void f()",
                                                     asMETHOD(ObsVarsWrap, Release), asCALL_THISCALL) >= 0,
                "obs tg rl");
        Require(engine.Ref().RegisterObjectMethod("ObsVars", "float get_health() const property",
                                                  asMETHOD(ObsVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "obs tg gh");
        Require(engine.Ref().RegisterObjectMethod("ObsVars", "void set_health(float) property",
                                                  asMETHOD(ObsVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "obs tg sh");
        Require(engine.Ref().RegisterObjectMethod("ObsVars", "Vector get_origin() const property",
                                                  asMETHOD(ObsVarsWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "obs tg go");
        Require(engine.Ref().RegisterObjectMethod("ObsVars", "void set_origin(const Vector &in) property",
                                                  asMETHOD(ObsVarsWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "obs tg so");
        Require(engine.Ref().RegisterGlobalFunction("float ObsPure(float)", asFUNCTION(ObsPureNoDestroy),
                                                    asCALL_CDECL) >= 0,
                "obs tg pure");
        BudgetConfig bc{500, 5000000ULL, 16, 16};
        Require(pool.Attach(engine.Ref(), host, bc, err), "obs tg pool");
        JitIntrinsicDescriptors desc;
        FillVec3JitDescriptors(desc.vec3, desc.podCtors);
        FillMathJitDescriptors(desc.mathIntrinsics);
        desc.nativeEffectDecls.push_back({"float ObsPure(float)", NativeEffectFlags::kThinCallSafe |
                                                                      NativeEffectFlags::kNoMemoryWrites |
                                                                      NativeEffectFlags::kNoEntityDestroy});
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
        desc.entVars.fields = {
            {"get_health", EntVarsFieldKind::FloatGet, offsetof(ObsVars, health)},
            {"set_health", EntVarsFieldKind::FloatSet, offsetof(ObsVars, health)},
            {"get_origin", EntVarsFieldKind::VecGet, offsetof(ObsVars, origin)},
            {"set_origin", EntVarsFieldKind::VecSet, offsetof(ObsVars, origin)},
        };
        JitOptions opts = ScriptJitManager::MakePreset(mode);
        opts.enableThinEntry = allowThin;
        opts.entVarsUnchecked = false;
        Require(jit.Attach(engine.Ref(), opts, err, &desc), "obs tg jit");
        pool.SetFastJitPolicy(true, mode != JitMode::MaxPerf);

        asIScriptModule* mod = engine.Ref().GetModule("obs_tg", asGM_ALWAYS_CREATE);
        Require(mod != nullptr && mod->AddScriptSection("obs_tg.as", kTgSrc) >= 0 && mod->Build() >= 0, "obs tg build");
        asITypeInfo* ti = mod->GetTypeInfoByName("ObsEnt");
        auto* fac = ti->GetFactoryByDecl("ObsEnt@ ObsEnt(ObsVars@, int)");
        auto* fnThink = ti->GetMethodByDecl("void Think()", false);
        auto* fnThinkNc = ti->GetMethodByDecl("void ThinkNoCall()", false);
        auto* fnAtk = ti->GetMethodByDecl("bool CheckAttack(float, float)", false);
        auto* fnMut = ti->GetMethodByDecl("void MutateBeforeDeref()", false);
        Require(fac && fnThink && fnThinkNc && fnAtk && fnMut, "obs tg decls");

        auto spawn = [&](ObsVarsWrap* wrap, int ammo) -> asIScriptObject* {
            asIScriptObject* obj = nullptr;
            auto res = pool.ExecuteFunction(
                *fac, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgObject(0, wrap);
                    c.SetArgDWord(1, static_cast<asDWORD>(ammo));
                },
                [&](asIScriptContext& c) {
                    auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                    if (o != nullptr) {
                        o->AddRef();
                    }
                    obj = o;
                });
            Require(res.status == ExecutionStatus::Ok && obj != nullptr, "obs tg spawn");
            return obj;
        };

        std::uint64_t epoch = 1;
        int isFree = 0;
        int serial = 1;
        std::uint8_t isLoading = 0;
        ObsVars raw{};
        raw.health = 25.0f;
        raw.origin = {2.0f, 4.0f, 6.0f};
        auto* w = new ObsVarsWrap();
        w->rawPtr = &raw;
        w->liveEpochPtr = &epoch;
        w->cachedEpoch = 1;
        w->liveFreePtr = &isFree;
        w->liveSerialPtr = &serial;
        w->cachedSerial = 1;
        w->isLoadingPtr = &isLoading;
        asIScriptObject* liveObj = spawn(w, 5);
        asIScriptObject* nullObj = spawn(nullptr, 5);

        for (int i = 0; i < 64; ++i) {
            jit.NotifyFrameBoundary();
            Require(pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1) == ExecutionStatus::Ok, "obs tg warm think");
            Require(pool.ExecuteVoidNoArgFast(*fnThinkNc, liveObj, 1) == ExecutionStatus::Ok, "obs tg warm thinknc");
            FastJitArg args[2] = {FastJitArg::MakeF32(0.8f), FastJitArg::MakeF32(50.0f)};
            FastJitReturn ret{};
            ret.kind = FastJitRetKind::Bool;
            Require(pool.ExecuteFastCall(
                        *fnAtk, liveObj, 1, args, 2, &ret,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, 0.8f);
                            c.SetArgFloat(1, 50.0f);
                        },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); }) == ExecutionStatus::Ok,
                    "obs tg warm atk");
            Require(pool.ExecuteVoidNoArgFast(*fnMut, liveObj, 1) == ExecutionStatus::Ok, "obs tg warm mut");
        }

        const bool expectThinkCall = expectThinGuarded;
        const auto snapThink = jit.QueryFunctionJitState(fnThink);
        const auto snapThinkNc = jit.QueryFunctionJitState(fnThinkNc);
        const auto snapAtk = jit.QueryFunctionJitState(fnAtk);
        Require(snapThink.hasThinGuarded == expectThinkCall,
                ("obs tg hasThinGuarded Think mismatch mode=" + std::to_string(static_cast<int>(mode)) +
                 " got=" + std::to_string(snapThink.hasThinGuarded) + " exp=" + std::to_string(expectThinkCall) +
                 " tier=" + std::to_string(snapThink.activeTier) + " nc=" + std::to_string(snapThinkNc.hasThinGuarded) +
                 " atk=" + std::to_string(snapAtk.hasThinGuarded))
                    .c_str());
        Require(snapThinkNc.hasThinGuarded == expectThinGuarded, "obs tg hasThinGuarded ThinkNoCall mismatch");
        Require(snapAtk.hasThinGuarded == expectThinGuarded, "obs tg hasThinGuarded CheckAttack mismatch");
        if (expectThinGuarded && mode == JitMode::AdaptiveAuto) {
            Require(snapThinkNc.codeGeneration > 0u && snapAtk.codeGeneration > 0u,
                    "obs tg AdaptiveAuto codeGeneration > 0");
        }

        {
            ScopedExecObserver obs;
            const auto stBefore = jit.GetStats();
            Require(pool.ExecuteVoidNoArgFast(*fnThink, liveObj, 1) == ExecutionStatus::Ok, "obs tg hot think");
            Require(pool.ExecuteVoidNoArgFast(*fnThinkNc, liveObj, 1) == ExecutionStatus::Ok, "obs tg hot thinknc");
            FastJitArg args[2] = {FastJitArg::MakeF32(0.8f), FastJitArg::MakeF32(50.0f)};
            FastJitReturn ret{};
            ret.kind = FastJitRetKind::Bool;
            Require(pool.ExecuteFastCall(
                        *fnAtk, liveObj, 1, args, 2, &ret,
                        [&](asIScriptContext& c) {
                            c.SetArgFloat(0, 0.8f);
                            c.SetArgFloat(1, 50.0f);
                        },
                        [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); }) == ExecutionStatus::Ok,
                    "obs tg hot atk");
            const auto stAfter = jit.GetStats();
            std::size_t thinThink = 0;
            std::size_t thinThinkNc = 0;
            std::size_t thinAtk = 0;
            std::size_t t2Any = 0;
            for (const auto& ev : obs.Events()) {
                if (ev.kind == JitExecEventKind::ThinEntry && ev.siteId == 1u) {
                    if (ev.func == fnThink && ev.generation == snapThink.codeGeneration) {
                        ++thinThink;
                    } else if (ev.func == fnThinkNc && ev.generation == snapThinkNc.codeGeneration) {
                        ++thinThinkNc;
                    } else if (ev.func == fnAtk && ev.generation == snapAtk.codeGeneration) {
                        ++thinAtk;
                    }
                } else if (ev.kind == JitExecEventKind::Tier2Entry &&
                           (ev.func == fnThink || ev.func == fnThinkNc || ev.func == fnAtk)) {
                    ++t2Any;
                }
            }
            if (expectThinGuarded) {
                Require((!expectThinkCall || thinThink >= 1u) && (expectThinkCall || thinThink == 0u),
                        "obs tg Think ThinEntry mismatch");
                Require(thinThinkNc >= 1u && thinAtk >= 1u, "obs tg must record ThinEntry siteId=1");
                Require(stAfter.thinEntries >= stBefore.thinEntries + 2u, "obs tg thinEntries counter");
                Require(stAfter.thinMisses == stBefore.thinMisses, "obs tg live path must have 0 misses");
            } else {
                Require(thinThink == 0u && thinThinkNc == 0u && thinAtk == 0u,
                        "obs tg negative control must have 0 ThinEntry");
                Require(t2Any >= 1u || stAfter.thinEntries == stBefore.thinEntries,
                        "obs tg negative control must run non-thin");
            }
        }

        if (expectThinGuarded) {
            ScopedExecObserver obs;
            const auto stBefore = jit.GetStats();
            FastJitArg args[2] = {FastJitArg::MakeF32(0.8f), FastJitArg::MakeF32(50.0f)};
            FastJitReturn ret{};
            ret.kind = FastJitRetKind::Bool;
            const ExecutionStatus atkNull = pool.ExecuteFastCall(
                *fnAtk, nullObj, 1, args, 2, &ret,
                [&](asIScriptContext& c) {
                    c.SetArgFloat(0, 0.8f);
                    c.SetArgFloat(1, 50.0f);
                },
                [&](asIScriptContext& c) { ret.raw = c.GetReturnByte(); });
            Require(atkNull == ExecutionStatus::Exception, "obs tg null CheckAttack must throw");

            float zero = 0.0f;
            std::memcpy(nullObj->GetAddressOfProperty(1), &zero, sizeof(float));
            const ExecutionStatus mutNull = pool.ExecuteVoidNoArgFast(*fnMut, nullObj, 1);
            float mutNullAcc = 0.0f;
            std::memcpy(&mutNullAcc, nullObj->GetAddressOfProperty(1), sizeof(float));
            Require(mutNull == ExecutionStatus::Exception && mutNullAcc == 1.0f,
                    "obs tg MutateBeforeDeref null must run side effect exactly once");

            epoch = 2;
            std::memcpy(liveObj->GetAddressOfProperty(1), &zero, sizeof(float));
            const ExecutionStatus thinkStale = pool.ExecuteVoidNoArgFast(*fnThinkNc, liveObj, 1);
            const ExecutionStatus mutStale = pool.ExecuteVoidNoArgFast(*fnMut, liveObj, 1);
            float mutStaleAcc = 0.0f;
            std::memcpy(&mutStaleAcc, liveObj->GetAddressOfProperty(1), sizeof(float));
            epoch = 1;
            Require(thinkStale == ExecutionStatus::Exception, "obs tg stale ThinkNoCall must throw");
            Require(mutStale == ExecutionStatus::Exception && mutStaleAcc == 1.0f,
                    "obs tg MutateBeforeDeref stale must run side effect exactly once");

            const auto stAfter = jit.GetStats();
            std::size_t tgBails = 0;
            for (const auto& ev : obs.Events()) {
                if (ev.kind == JitExecEventKind::FallbackBail && ev.reason == JitFallbackReason::ThinGuardedBail) {
                    ++tgBails;
                }
            }
            Require(tgBails >= 2u, "obs tg must record ThinGuardedBail events");
            Require(stAfter.thinMisses >= stBefore.thinMisses + 2u, "obs tg thinMisses must increment on bail");
        }

        liveObj->Release();
        nullObj->Release();
        w->Release();
        pool.EnterShutdownMode();
        pool.DrainAndRelease();
        jit.SetSuppressPromotion(true);
        const int rem = engine.Shutdown();
        jit.ResetAfterEngineShutdown();
        pool.ResetAfterEngineShutdown();
        Require(rem == 0, "obs tg ref leak");
    };

    runTgContract(JitMode::MaxPerf, true, true);
    runTgContract(JitMode::AdaptiveAuto, true, true);
    runTgContract(JitMode::MaxPerf, false, false);

    static const char* kSsaSrc = R"as(
int SumIntArray(array<int>@ arr) {
    int s = 0;
    for (uint i = 0; i < arr.length(); ++i) {
        s += arr[i];
    }
    return s;
}
)as";
    auto runSsaContract = [&](bool useSsa) {
        CeilingHost host;
        ScriptEngine engine;
        ScriptContextPool pool;
        ScriptJitManager jit;
        std::string err;
        Require(engine.Initialize(ScriptEngineConfig{}, err), "obs ssa init");
        if (engine.Ref().GetTypeInfoByDecl("array<T>") == nullptr) {
            RegisterScriptArray(&engine.Ref(), true);
        }
        BudgetConfig bc{500, 5000000ULL, 16, 16};
        Require(pool.Attach(engine.Ref(), host, bc, err), "obs ssa pool");
        JitOptions opts = ScriptJitManager::MakePreset(JitMode::MaxPerf);
        opts.useSsaTier2 = useSsa;
        Require(jit.Attach(engine.Ref(), opts, err, nullptr), "obs ssa jit");
        asIScriptModule* mod = engine.Ref().GetModule("obs_ssa", asGM_ALWAYS_CREATE);
        Require(mod != nullptr && mod->AddScriptSection("obs_ssa.as", kSsaSrc) >= 0 && mod->Build() >= 0,
                "obs ssa build");
        auto* fn = mod->GetFunctionByDecl("int SumIntArray(array<int>@)");
        asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
        CScriptArray* ai = CScriptArray::Create(aiTi);
        int expected = 0;
        for (int i = 0; i < 64; ++i) {
            int v = i * 3 - 10;
            ai->InsertLast(&v);
            expected += v;
        }
        for (int w = 0; w < 10; ++w) {
            int got = 0;
            auto res = pool.ExecuteFunction(
                *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
            Require(res.status == ExecutionStatus::Ok && got == expected, "obs ssa warm");
        }
        const auto snap = jit.QueryFunctionJitState(fn);
        const char* envSsa = std::getenv("HL_JIT_USE_SSA_TIER2");
        const bool envForcesSsa = envSsa != nullptr && (envSsa[0] == '1' || envSsa[0] == 'a' || envSsa[0] == 'A');
        const bool expectedSsa = useSsa || envForcesSsa;
        Require(snap.usedSsaTier2 == expectedSsa, "obs ssa usedSsaTier2 mismatch");
        ScopedExecObserver obs;
        int got = 0;
        auto res = pool.ExecuteFunction(
            *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
            [&](asIScriptContext& c) { got = static_cast<int>(c.GetReturnDWord()); });
        Require(res.status == ExecutionStatus::Ok && got == expected, "obs ssa hot");
        std::size_t ssaEntries = 0;
        std::size_t ssaExits = 0;
        for (const auto& ev : obs.Events()) {
            if (ev.func == fn && ev.siteId == 1u && ev.generation == snap.codeGeneration) {
                if (ev.kind == JitExecEventKind::Tier2Entry) {
                    ++ssaEntries;
                } else if (ev.kind == JitExecEventKind::Tier2Exit) {
                    ++ssaExits;
                }
            }
        }
        if (expectedSsa) {
            Require(ssaEntries >= 1u && ssaExits >= 1u, "obs ssa must record Tier2Entry and Tier2Exit siteId=1");
        } else {
            Require(ssaEntries == 0u && ssaExits == 0u, "obs ssa negative control must record 0 siteId=1 events");
        }
        ai->Release();
        pool.EnterShutdownMode();
        pool.DrainAndRelease();
        const int rem = engine.Shutdown();
        jit.ResetAfterEngineShutdown();
        pool.ResetAfterEngineShutdown();
        Require(rem == 0, "obs ssa ref leak");
    };
    runSsaContract(true);
    runSsaContract(false);

    std::cout << "[stage18_ceiling] TestThinGuardedAndSsaObserverRouteContracts PASS\n";
}

#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
void TestPicPgoReceiverFreqOrdering() {
    static const char* kSrc = R"as(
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
    // SafeFast disables poly-inlining so the skewed loop populates JitInlineCacheSlot hit counts.
    CeilingEnv env(JitMode::SafeFast);
    asIScriptEngine* engine = &env.engine.Ref();
    asIScriptModule* mod = engine->GetModule("s18_pgo_order", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("pgo.as", kSrc) >= 0 && mod->Build() >= 0, "pgo build");
    auto* fnPic = mod->GetFunctionByDecl("int RunSkewedPic(array<IRecv@>@, int)");
    asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<IRecv@>");
    CScriptArray* arr = CScriptArray::Create(arrTi);
    auto makeInst = [&](const char* cls) -> asIScriptObject* {
        asITypeInfo* ti = mod->GetTypeInfoByName(cls);
        std::string decl = std::string(cls) + "@ " + cls + "()";
        auto* fac = ti->GetFactoryByDecl(decl.c_str());
        asIScriptObject* obj = nullptr;
        auto res = env.pool.ExecuteFunction(*fac, 1, false, {}, [&](asIScriptContext& c) {
            obj = static_cast<asIScriptObject*>(c.GetReturnObject());
            if (obj != nullptr) {
                obj->AddRef();
            }
        });
        Require(res.status == ExecutionStatus::Ok && obj != nullptr, "pgo inst");
        return obj;
    };
    asIScriptObject* rA = makeInst("RecvA");
    asIScriptObject* rB = makeInst("RecvB");
    asIScriptObject* rC = makeInst("RecvC");
    asITypeInfo* tiA = mod->GetTypeInfoByName("RecvA");
    asITypeInfo* tiB = mod->GetTypeInfoByName("RecvB");
    asITypeInfo* tiC = mod->GetTypeInfoByName("RecvC");
    for (int i = 0; i < 100; ++i) {
        asIScriptObject* pick = (i == 0) ? rA : ((i < 5) ? rB : rC);
        arr->InsertLast(&pick);
    }
    rA->Release();
    rB->Release();
    rC->Release();
    for (int w = 0; w < 24; ++w) {
        env.jit.NotifyFrameBoundary();
        auto rp = env.pool.ExecuteFunction(*fnPic, 1, false, [&](asIScriptContext& c) {
            c.SetArgObject(0, arr);
            c.SetArgDWord(1, 4);
        });
        Require(rp.status == ExecutionStatus::Ok, "pgo run");
    }
    auto* compiler = static_cast<jit::AsmJitCompiler*>(engine->GetJITCompiler());
    Require(compiler != nullptr, "pgo compiler");
    const std::uint32_t fA = compiler->QueryObservedReceiverFreqForTest(fnPic, tiA);
    const std::uint32_t fB = compiler->QueryObservedReceiverFreqForTest(fnPic, tiB);
    const std::uint32_t fC = compiler->QueryObservedReceiverFreqForTest(fnPic, tiC);
    Require(fA > 0u && fB > fA && fC > fB, "expected PIC PGO receiver freq ordering RecvC > RecvB > RecvA > 0");
    arr->Release();
    std::cout << "[stage18_ceiling] TestPicPgoReceiverFreqOrdering PASS (A=" << fA << " B=" << fB << " C=" << fC
              << ")\n";
}
#endif

void QueryExecMappings(std::size_t& outRegions, std::size_t& outBytes) noexcept {
    outRegions = 0;
    outBytes = 0;
#ifdef _WIN32
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    auto* addr = static_cast<const unsigned char*>(si.lpMinimumApplicationAddress);
    auto* maxAddr = static_cast<const unsigned char*>(si.lpMaximumApplicationAddress);
    MEMORY_BASIC_INFORMATION mbi{};
    while (addr < maxAddr && VirtualQuery(addr, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        const DWORD p = mbi.Protect;
        const bool isExec = (mbi.State == MEM_COMMIT) && ((p & PAGE_EXECUTE) || (p & PAGE_EXECUTE_READ) ||
                                                          (p & PAGE_EXECUTE_READWRITE) || (p & PAGE_EXECUTE_WRITECOPY));
        if (isExec && mbi.Type == MEM_PRIVATE) {
            ++outRegions;
            outBytes += mbi.RegionSize;
        }
        addr = static_cast<const unsigned char*>(mbi.BaseAddress) + mbi.RegionSize;
    }
#else
    std::ifstream ifs("/proc/self/maps");
    std::string line;
    while (std::getline(ifs, line)) {
        const auto dash = line.find('-');
        const auto sp1 = line.find(' ');
        if (dash == std::string::npos || sp1 == std::string::npos || sp1 + 4 > line.size()) {
            continue;
        }
        if (line[sp1 + 3] != 'x') {
            continue;
        }
        // Skip file-backed image/shared-library mappings (only anonymous JIT exec pages).
        if (line.find('/') != std::string::npos || line.find('[') != std::string::npos) {
            continue;
        }
        const unsigned long long lo = std::strtoull(line.substr(0, dash).c_str(), nullptr, 16);
        const unsigned long long hi = std::strtoull(line.substr(dash + 1, sp1 - dash - 1).c_str(), nullptr, 16);
        if (hi > lo) {
            ++outRegions;
            outBytes += static_cast<std::size_t>(hi - lo);
        }
    }
#endif
}

void RunMemoryFragmentationSoak() {
    constexpr int kCycles = 500;
    constexpr int kSampleWindow = 50;
    std::size_t baseReg = 0;
    std::size_t baseBytes = 0;
    QueryExecMappings(baseReg, baseBytes);

    CeilingEnv env(JitMode::AdaptiveAuto, 256, 4, 16);
    std::vector<double> cycleNs;
    cycleNs.reserve(kCycles);
    const char* src = R"as(
int SoakKernel(int n) {
    int acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += ((i & 63) * 3) ^ ((i & 31) + 7);
    }
    return acc;
}
)as";
    std::uint64_t prevCompileUs = 0;
    for (int c = 0; c < kCycles; ++c) {
        std::string modName = "soak_" + std::to_string(c);
        asIScriptModule* mod = env.engine.Ref().GetModule(modName.c_str(), asGM_ALWAYS_CREATE);
        Require(mod->AddScriptSection("s.as", src) >= 0 && mod->Build() >= 0, "soak build");
        asIScriptFunction* fn = mod->GetFunctionByDecl("int SoakKernel(int)");
        Require(fn != nullptr, "soak fn");
        for (int w = 0; w < 20; ++w) {
            env.jit.NotifyFrameBoundary();
            (void)env.pool.ExecuteFunction(*fn, static_cast<std::uint64_t>(c + 1), false,
                                           [](asIScriptContext& ctx) { ctx.SetArgDWord(0, 64); });
        }
        const auto t0 = std::chrono::steady_clock::now();
        int got = 0;
        for (int r = 0; r < 100; ++r) {
            (void)env.pool.ExecuteFunction(
                *fn, static_cast<std::uint64_t>(c + 1), false, [](asIScriptContext& ctx) { ctx.SetArgDWord(0, 128); },
                [&](asIScriptContext& ctx) { got = static_cast<int>(ctx.GetReturnDWord()); });
        }
        const auto t1 = std::chrono::steady_clock::now();
        int expectedSoak = 0;
        for (int i = 0; i < 128; ++i) {
            expectedSoak += ((i & 63) * 3) ^ ((i & 31) + 7);
        }
        Require(got == expectedSoak, "soak parity mismatch");
        cycleNs.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / 100.0);
        env.engine.Ref().DiscardModule(modName.c_str());
        env.engine.Ref().GarbageCollect(asGC_FULL_CYCLE);
        for (int f = 0; f < 4; ++f) {
            env.jit.NotifyFrameBoundary();
        }
        prevCompileUs = env.jit.GetStats().compileUs;
    }
    for (int f = 0; f < 8; ++f) {
        env.jit.NotifyFrameBoundary();
    }
    const auto st = env.jit.GetStats();
    std::size_t endReg = 0;
    std::size_t endBytes = 0;
    QueryExecMappings(endReg, endBytes);
    const std::size_t jitDeltaReg = endReg > baseReg ? (endReg - baseReg) : 0;
    const std::size_t jitDeltaBytes = endBytes > baseBytes ? (endBytes - baseBytes) : 0;
    auto windowStats = [&](std::size_t start) {
        std::vector<double> w(cycleNs.begin() + static_cast<std::ptrdiff_t>(start),
                              cycleNs.begin() + static_cast<std::ptrdiff_t>(start + kSampleWindow));
        std::sort(w.begin(), w.end());
        return std::string("p50=") + std::to_string(w[w.size() / 2]) +
               " p95=" + std::to_string(w[(w.size() * 95) / 100]) + " p99=" + std::to_string(w[(w.size() * 99) / 100]);
    };
    std::cout << "{\"cycles\":" << kCycles << ",\"compiled_funcs\":" << st.compiledFunctions
              << ",\"released_funcs\":" << st.releasedFunctions << ",\"retired_funcs\":" << st.retiredFunctions
              << ",\"active_code_bytes\":" << st.activeCodeBytes << ",\"retired_code_bytes\":" << st.retiredCodeBytes
              << ",\"total_code_bytes\":" << st.totalCodeBytes << ",\"compile_us_total\":" << prevCompileUs
              << ",\"compile_us_per_cycle\":" << (static_cast<double>(prevCompileUs) / kCycles)
              << ",\"exec_regions_base\":" << baseReg << ",\"exec_regions_end\":" << endReg
              << ",\"exec_regions_delta\":" << jitDeltaReg << ",\"exec_mapped_bytes_base\":" << baseBytes
              << ",\"exec_mapped_bytes_end\":" << endBytes << ",\"exec_mapped_bytes_delta\":" << jitDeltaBytes
              << ",\"start_window\":\"" << windowStats(0) << "\",\"end_window\":\""
              << windowStats(kCycles - kSampleWindow) << "\"}\n";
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
    if (argc >= 2 && std::strcmp(argv[1], "--mem-soak") == 0) {
        RunMemoryFragmentationSoak();
        return 0;
    }
    TestAdaptiveAutoLifecycleAndCooldown();
    TestAdaptiveGuardMissProductionWiring();
    TestAdaptiveInlineDependentRecovery();
    TestMode3SuspendAfterZeroBookkeepingNative();
    TestPromotedInfiniteLoopIsolated(argv[0]);
    TestWeakHandlesAndDtorOrderParity();
    TestIeeeFloatEdgeCases();
    TestMetamorphicAndUnseenSizes();
    TestThinGuardedAndSsaObserverRouteContracts();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    TestPicPgoReceiverFreqOrdering();
#endif
    std::cout << "[stage18_ceiling] ALL TESTS PASSED\n";
    return 0;
}
