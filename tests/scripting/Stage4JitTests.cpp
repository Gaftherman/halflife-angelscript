#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptRuntime.h"

using namespace hl::scripting;

namespace hl::scripting::tests::stage4_jit {

class JitTestHost final : public IGoldSrcHost {
public:
    JitTestHost(std::string gameDir, int jitMode) : m_gameDir(std::move(gameDir)), m_jitMode(jitMode) {}

    int budgetMs = 50;
    std::uint64_t budgetSteps = 100000;
    std::string lastResult;
    int lastScore = 0;

    void LogInfo(const std::string& msg) noexcept override {
        try {
            if (msg.rfind("SCORE=", 0) == 0) {
                lastScore = std::stoi(msg.substr(6));
                lastResult = msg;
            }
        } catch (...) {
        }
    }
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        try {
            std::cerr << "[err] " << msg << "\n";
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "crossfire";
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
        return m_jitMode;
    }

private:
    std::string m_gameDir;
    int m_jitMode = 0;
};

bool Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

std::string WriteFixture(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir / "scripts" / "plugins");
    {
        std::ofstream cfg(dir / "scripts" / "plugins.cfg");
        cfg << "plugins/jit_bench.as\n";
    }
    {
        std::ofstream as(dir / "scripts" / "plugins" / "jit_bench.as");
        as << "int ComputeSum(int n) {\n"
           << "    array<int> data;\n"
           << "    data.resize(64);\n"
           << "    for (int i = 0; i < 64; ++i) data[i] = (i * 7 + 3) % 31;\n"
           << "    int acc = 0;\n"
           << "    for (int r = 0; r < n; ++r) {\n"
           << "        for (int i = 0; i < 64; ++i) acc += data[i] ^ (r & 15);\n"
           << "    }\n"
           << "    return acc;\n"
           << "}\n"
           << "void CmdRun(const string &in cmd, int client) {\n"
           << "    int s = ComputeSum(40);\n"
           << "    Log::Info(\"SCORE=\" + s);\n"
           << "}\n"
           << "void CmdLoop(const string &in cmd, int client) {\n"
           << "    while (true) {}\n"
           << "}\n"
           << "void PluginInit() {\n"
           << "    Commands::Register(\"bench_run\", CommandScope::ServerOnly, @CmdRun);\n"
           << "    Commands::Register(\"bench_loop\", CommandScope::ServerOnly, @CmdLoop);\n"
           << "}\n";
    }
    return dir.string();
}

int RunMode(const std::string& gameDir, int mode, bool testTimeout, std::uint64_t& outUs) {
    JitTestHost host(gameDir, mode);
    host.budgetMs = 30;
    host.budgetSteps = 2000;
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    if (!rt.EnsureInitialized(err)) {
        std::cerr << "EnsureInitialized failed: " << err << "\n";
        return -1;
    }

    if (testTimeout && mode == 1) {
        std::string loopErr;
        const bool ok = rt.ExecuteCommand("bench_loop", CommandScope::ServerOnly, 0, loopErr);
        if (ok || loopErr.find("TIMEOUT") == std::string::npos) {
            std::cerr << "Expected TIMEOUT in mode 1, got ok=" << ok << " err=" << loopErr << "\n";
            rt.Shutdown();
            return -2;
        }
    }

    host.budgetMs = 500;
    host.budgetSteps = 500000;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
        if (!rt.ExecuteCommand("bench_run", CommandScope::ServerOnly, 0, err)) {
            std::cerr << "bench_run failed in mode " << mode << ": " << err << "\n";
            rt.Shutdown();
            return -3;
        }
    }
    outUs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());

    const auto prof = rt.GetContextPool().ComputeInvocationPercentiles();
    std::cout << "[stage4_jit] mode=" << mode << " backend=" << ScriptJitManager::BackendName()
              << " score=" << host.lastScore << " total_us=" << outUs << " inv_p50=" << prof.p50Us
              << " inv_p99=" << prof.p99Us << "\n";

    const int rem = rt.Shutdown();
    if (rem != 0) {
        std::cerr << "Shutdown remaining_refs=" << rem << "\n";
        return -4;
    }
    return host.lastScore;
}

bool TestAotExport(const std::string& gameDir, const std::filesystem::path& tmpDir) {
    JitTestHost host(gameDir, 1);
    ScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    if (!Require(rt.EnsureInitialized(err), "AOT export EnsureInitialized"))
        return false;
    asIScriptModule* mod = nullptr;
    for (const auto& name : rt.GetModuleManager().GetLoadedPluginNames()) {
        if (name == "jit_bench") {
            mod = rt.GetEngine().Ref().GetModuleByIndex(0);
            break;
        }
    }
    if (!Require(mod != nullptr, "AOT export plugin module found"))
        return false;
    const std::string outBase = (tmpDir / "jit_bench_export").string();
    if (!Require(rt.GetJitManager().ExportModuleC(*mod, outBase, err), "AOT ExportModuleC succeeded")) {
        std::cerr << "Export error: " << err << "\n";
        rt.Shutdown();
        return false;
    }
    const bool hasFiles = std::filesystem::exists(outBase + ".c") && std::filesystem::exists(outBase + ".externs") &&
                          std::filesystem::file_size(outBase + ".c") > 0;
    const int rem = rt.Shutdown();
    return Require(hasFiles && rem == 0, "AOT export produced .c and .externs cleanly");
}

} // namespace hl::scripting::tests::stage4_jit
using namespace hl::scripting::tests::stage4_jit;

int main() {
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "hl_stage4_jit_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    const std::string gameDir = WriteFixture(tmpDir);

    std::uint64_t us0 = 0, us1 = 0, us2 = 0;
    const int s0 = RunMode(gameDir, 0, false, us0);
    const int s1 = RunMode(gameDir, 1, true, us1);
    const int s2 = RunMode(gameDir, 2, false, us2);

    bool ok = true;
    ok = Require(s0 > 0, "mode 0 produced positive score") && ok;
    ok = Require(s1 == s0, "mode 1 SafeFast matches interpreter score and preserves TIMEOUT") && ok;
    ok = Require(s2 == s0, "mode 2 MaxPerf matches interpreter score (array_access fast path)") && ok;
    ok = TestAotExport(gameDir, tmpDir) && ok;

    std::filesystem::remove_all(tmpDir, ec);
    if (!ok) {
        return 1;
    }
    std::cout << "[stage4_jit] ALL PASS backend=" << ScriptJitManager::BackendName()
              << " ptr_width=" << (sizeof(void*) * 8) << "\n";
    return 0;
}
