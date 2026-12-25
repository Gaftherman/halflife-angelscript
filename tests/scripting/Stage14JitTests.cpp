#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>

#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptRuntime.h"
#include "scripting/jit/AsmJitCompiler.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::tests::stage14_jit {

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage14_jit][FAIL] " << msg << "\n";
        std::exit(1);
    }
}

class Jit14Host final : public IGoldSrcHost {
public:
    explicit Jit14Host(int mode) : m_mode(mode) {
        m_gameDir = (std::filesystem::temp_directory_path() / "hl_stage14_jit_host").string();
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(m_gameDir) / "scripts", ec);
    }

    int budgetMs = 25;
    std::uint64_t budgetSteps = 200000;

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& m) noexcept override {
        try {
            std::cerr << "[stage14_jit][host_err] " << m << "\n";
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "c1a3a";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 64;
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
        return "";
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
    int GetJitMode() const noexcept override {
        return m_mode;
    }

private:
    std::string m_gameDir;
    int m_mode = 0;
};

asIScriptModule* BuildModule(asIScriptEngine& eng, const char* name, const char* code) {
    asIScriptModule* mod = eng.GetModule(name, asGM_ALWAYS_CREATE);
    Require(mod != nullptr, "create module");
    Require(mod->AddScriptSection(name, code) >= 0, "add section");
    Require(mod->Build() >= 0, "build module");
    return mod;
}

int RunIntFn(asIScriptEngine& eng, asIScriptModule* mod, const char* decl, int arg) {
    asIScriptFunction* fn = mod->GetFunctionByDecl(decl);
    Require(fn != nullptr, std::string("missing fn: ") + decl);
    asIScriptContext* ctx = eng.CreateContext();
    Require(ctx != nullptr, "create ctx");
    Require(ctx->Prepare(fn) >= 0, "prepare");
    Require(ctx->SetArgDWord(0, static_cast<asDWORD>(arg)) >= 0, "set arg");
    const int rc = ctx->Execute();
    Require(rc == asEXECUTION_FINISHED, std::string("exec failed: ") + decl + " rc=" + std::to_string(rc));
    const int ret = static_cast<int>(ctx->GetReturnDWord());
    ctx->Release();
    return ret;
}

float RunFloatFn(asIScriptEngine& eng, asIScriptModule* mod, const char* decl, float a, float b) {
    asIScriptFunction* fn = mod->GetFunctionByDecl(decl);
    Require(fn != nullptr, std::string("missing fn: ") + decl);
    asIScriptContext* ctx = eng.CreateContext();
    Require(ctx->Prepare(fn) >= 0, "prepare");
    Require(ctx->SetArgFloat(0, a) >= 0, "set a");
    Require(ctx->SetArgFloat(1, b) >= 0, "set b");
    const int rc = ctx->Execute();
    Require(rc == asEXECUTION_FINISHED, std::string("exec failed: ") + decl + " rc=" + std::to_string(rc));
    const float ret = ctx->GetReturnFloat();
    ctx->Release();
    return ret;
}

void TestCpuAndBackend() {
    const jit::CpuCapabilities caps = jit::DetectCpuCapabilities();
    Require(caps.hasSse2, "SSE2 baseline required on x86/x64 test host");
    Require(ScriptJitManager::HasNativeJitBackend(), "HasNativeJitBackend must be true");
    const std::string backend = ScriptJitManager::BackendName();
#if defined(__x86_64__) || defined(_M_X64)
    Require(backend == "asmjit-x64", "expected asmjit-x64 backend");
#else
    Require(backend == "asmjit-x86", "expected asmjit-x86 backend");
#endif
    std::cout << "[stage14_jit] backend=" << backend << " isa=" << caps.Summary() << "\n";
}

void TestOpcodeParityAcrossModes() {
    const char* code = R"(
int TestIntOps(int n) {
    int acc = 0;
    for (int i = 1; i <= n; ++i) {
        int a = i * 3 + 7;
        int b = (a ^ (i << 2)) & 255;
        int c = (b > 100) ? (b / 3) : (b % 7);
        acc += (c - (i >> 1));
    }
    return acc;
}
int TestSwitch(int k) {
    switch (k & 7) {
        case 0: return 11;
        case 1: return 22;
        case 2: return 33;
        case 3: return 44;
        case 4: return 55;
        case 5: return 66;
        case 6: return 77;
        default: return 88;
    }
}
float TestFloatOps(float a, float b) {
    float x = a + b;
    float y = a - b;
    float z = (x * y) / (b == 0.0f ? 1.0f : b);
    if (x == y) return 0.0f;
    if (x < y) return -z;
    return z;
}
int TestNanCompare(float a, float b) {
    if (a == b) return 0;
    if (a < b) return -1;
    if (a > b) return 1;
    return 99;
}
int TestDivZero(int x) {
    return 100 / x;
}
)";

    int intOut[3] = {};
    int swOut[3] = {};
    float fltOut[3] = {};
    int nanOut[3] = {};

    for (int mode = 0; mode <= 2; ++mode) {
        asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        Require(eng != nullptr, "create engine");
        RegisterStdString(eng);
        RegisterScriptArray(eng, true);
        ScriptJitManager jit;
        std::string err;
        JitOptions opts = ScriptJitManager::MakePreset(static_cast<JitMode>(mode));
        if (mode >= 1) {
            opts.eager = true;
            opts.hitsBeforeCompile = 0;
        }
        Require(jit.Attach(*eng, opts, err), "attach jit mode=" + std::to_string(mode) + ": " + err);

        asIScriptModule* mod = BuildModule(*eng, "parity", code);
        intOut[mode] = RunIntFn(*eng, mod, "int TestIntOps(int)", 400);
        std::uint32_t s = 0;
        for (int k = 0; k < 16; ++k) {
            s = s * 31u + static_cast<std::uint32_t>(RunIntFn(*eng, mod, "int TestSwitch(int)", k));
        }
        swOut[mode] = static_cast<int>(s);
        fltOut[mode] = RunFloatFn(*eng, mod, "float TestFloatOps(float, float)", 3.5f, 1.25f);

        asIScriptFunction* nanFn = mod->GetFunctionByDecl("int TestNanCompare(float, float)");
        Require(nanFn != nullptr, "nanFn");
        asIScriptContext* ctx = eng->CreateContext();
        ctx->Prepare(nanFn);
        ctx->SetArgFloat(0, std::numeric_limits<float>::quiet_NaN());
        ctx->SetArgFloat(1, 1.0f);
        Require(ctx->Execute() == asEXECUTION_FINISHED, "nan exec");
        nanOut[mode] = static_cast<int>(ctx->GetReturnDWord());

        asIScriptFunction* divFn = mod->GetFunctionByDecl("int TestDivZero(int)");
        ctx->Prepare(divFn);
        ctx->SetArgDWord(0, 0);
        Require(ctx->Execute() == asEXECUTION_EXCEPTION, "div zero must raise script exception");
        ctx->Release();

        if (mode >= 1) {
            const JitStats st = jit.GetStats();
            Require(st.compiledFunctions >= 4, "expected JIT compiled functions >= 4");
        }
        jit.DetachBeforeEngineShutdown();
        eng->ShutDownAndRelease();
        jit.ResetAfterEngineShutdown();
    }

    Require(intOut[1] == intOut[0] && intOut[2] == intOut[0], "int parity mismatch across modes 0/1/2");
    Require(swOut[1] == swOut[0] && swOut[2] == swOut[0], "switch parity mismatch across modes 0/1/2");
    Require(std::fabs(fltOut[1] - fltOut[0]) < 1e-5f && std::fabs(fltOut[2] - fltOut[0]) < 1e-5f,
            "float parity mismatch across modes 0/1/2");
    Require(nanOut[1] == nanOut[0] && nanOut[2] == nanOut[0], "NaN compare parity mismatch across modes 0/1/2");
    std::cout << "[stage14_jit] opcode parity PASS (int=" << intOut[0] << " nan=" << nanOut[0] << ")\n";
}

void TestTimeoutPreemptionAndRecovery() {
    Jit14Host host(1);
    host.budgetMs = 50;
    host.budgetSteps = 5000;
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Require(rt.EnsureInitialized(err), "runtime init: " + err);

    asIScriptEngine& eng = rt.GetEngine().Ref();
    const char* code = R"(
int SpinLoop() {
    int i = 0;
    while (true) {
        i = i + 1;
    }
    return i;
}
int MutualA(int n) {
    if (n <= 0) return 0;
    return MutualB(n - 1) + 1;
}
int MutualB(int n) {
    return MutualA(n + 1) + 1;
}
int Healthy(int x) {
    return x * 2 + 3;
}
)";
    asIScriptModule* mod = BuildModule(eng, "timeout_mod", code);

    for (int w = 0; w < 300; ++w) {
        auto* hfn = mod->GetFunctionByDecl("int Healthy(int)");
        Require(hfn != nullptr, "Healthy missing");
        int out = 0;
        const ExecutionResult r = rt.GetContextPool().ExecuteFunction(
            *hfn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 7); },
            [&out](asIScriptContext& c) { out = static_cast<int>(c.GetReturnDWord()); });
        Require(r.status == ExecutionStatus::Ok && out == 17, "Healthy warmup failed");
    }

    auto* spinFn = mod->GetFunctionByDecl("int SpinLoop()");
    const ExecutionResult spinRes = rt.GetContextPool().ExecuteFunction(*spinFn, 1, false);
    Require(spinRes.status == ExecutionStatus::Timeout, "SpinLoop must timeout in Mode 1 SafeFast");

    auto* mutFn = mod->GetFunctionByDecl("int MutualA(int)");
    const ExecutionResult mutRes =
        rt.GetContextPool().ExecuteFunction(*mutFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 100); });
    Require(mutRes.status == ExecutionStatus::Timeout || mutRes.status == ExecutionStatus::Exception,
            "Mutual recursion must abort or timeout cleanly");

    auto* healthyFn = mod->GetFunctionByDecl("int Healthy(int)");
    int recovered = 0;
    const ExecutionResult recRes = rt.GetContextPool().ExecuteFunction(
        *healthyFn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); },
        [&recovered](asIScriptContext& c) { recovered = static_cast<int>(c.GetReturnDWord()); });
    Require(recRes.status == ExecutionStatus::Ok && recovered == 43, "Recovery after timeout failed");

    const JitStats st = rt.GetJitManager().GetStats();
    Require(st.compiledFunctions > 0, "Expected Mode 1 JIT compiled functions > 0");
    Require(rt.Shutdown() == 0, "timeout runtime shutdown refs=0");
    std::cout << "[stage14_jit] timeout preemption & recovery PASS (compiled_funcs=" << st.compiledFunctions << ")\n";
}

void TestHotReloadMemoryRelease() {
    asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(eng != nullptr, "create engine");
    ScriptJitManager jit;
    std::string err;
    JitOptions opts = ScriptJitManager::MakePreset(JitMode::SafeFast);
    opts.eager = true;
    opts.hitsBeforeCompile = 0;
    Require(jit.Attach(*eng, opts, err), "attach jit: " + err);

    const char* code = R"(
int HotFn(int x) {
    int s = 0;
    for (int i = 0; i < x; ++i) s += i;
    return s;
}
)";
    for (int cycle = 0; cycle < 20; ++cycle) {
        asIScriptModule* mod = BuildModule(*eng, "reload_mod", code);
        Require(RunIntFn(*eng, mod, "int HotFn(int)", 50) == 1225, "hot reload result");
        eng->DiscardModule("reload_mod");
        eng->GarbageCollect();
    }

    const JitStats st = jit.GetStats();
    Require(st.compiledFunctions == 20, "expected 20 compiled functions");
    Require(st.releasedFunctions == 20, "expected 20 released functions");
    Require(st.activeCodeBytes == 0, "expected activeCodeBytes == 0 after unload");

    jit.DetachBeforeEngineShutdown();
    eng->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    std::cout << "[stage14_jit] hot-reload release PASS (compiled=" << st.compiledFunctions
              << " released=" << st.releasedFunctions << ")\n";
}

} // namespace hl::scripting::tests::stage14_jit

int main() {
    std::cout << std::unitbuf;
    using namespace hl::scripting::tests::stage14_jit;
    TestCpuAndBackend();
    TestOpcodeParityAcrossModes();
    TestTimeoutPreemptionAndRecovery();
    TestHotReloadMemoryRelease();
    std::cout << "[stage14_jit] ALL PASS\n";
    return 0;
}
