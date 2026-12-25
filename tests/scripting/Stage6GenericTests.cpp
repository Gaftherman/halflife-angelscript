#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "as_hooks_gen.h"
#include "scripting/core/HookTable.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMetadata.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptRuntime.h"

namespace hl::scripting::tests::stage6_generic {

bool Require(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[stage6_generic_tests] FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

class TestHost final : public hl::scripting::IGoldSrcHost {
public:
    TestHost(std::string gameDir, std::string genDir, int jitMode)
        : m_gameDir(std::move(gameDir)), m_genDir(std::move(genDir)), m_jitMode(jitMode) {}

    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string& msg) noexcept override {
        try {
            m_lastError = msg;
            std::cerr << "[stage6_generic_tests][host] " << msg << "\n";
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "c1a0";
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
        return m_budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return m_budgetSteps;
    }
    bool IsEdictSlotLive(int idx) const noexcept override {
        return idx > 0 && idx < 64;
    }
    int GetEdictSerial(int idx) const noexcept override {
        return idx + 100;
    }
    std::string GetEntityClassname(int) const override {
        return "monster_human_grunt";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    hl::scripting::Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
    }
    float GetEntityHealth(int) const noexcept override {
        return 60.0f;
    }
    bool SetEntityHealth(int, float) noexcept override {
        return true;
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
    std::string GetGeneratedScriptsDir() const override {
        return m_genDir;
    }
    int GetJitMode() const noexcept override {
        return m_jitMode;
    }

    int m_budgetMs = 15;
    std::uint64_t m_budgetSteps = 250000;
    std::string m_lastError;

private:
    std::string m_gameDir;
    std::string m_genDir;
    int m_jitMode = 0;
};

int DummyOrig(void*, void*, void*, float, int) {
    return 42;
}

bool TestHookTableAndMetadata(const std::string& genDir, const std::string& metaPath) {
    hl::scripting::HookTable::ResetAll();
    int hookCount = 0;
    const auto* descs = hl::scripting::generated::GetHookDescriptors(hookCount);
    if (!Require(descs != nullptr && hookCount >= 20, "expected >= 20 auto-discovered hooks")) {
        return false;
    }
    const int zTd = hl::scripting::generated::FindGeneratedHookId("CZombie::TakeDamage");
    const int gTd = hl::scripting::generated::FindGeneratedHookId("CHGrunt::TakeDamage");
    if (!Require(zTd >= 0 && gTd >= 0 && zTd != gTd, "missing CZombie/CHGrunt hook descriptors")) {
        return false;
    }
    if (!Require(HL_Script_IsHookActive(zTd) == 0, "hook slot should start inactive")) {
        return false;
    }
    HL_Script_SetHookActive(zTd, 1);
    if (!Require(HL_Script_IsHookActive(zTd) == 1 && HL_Script_IsHookActive(gTd) == 0, "hook slot isolation failed")) {
        return false;
    }
    HL_Script_SetHookActive(zTd, 0);

    hl::scripting::ParsedMetadata pm;
    std::string err;
    if (!Require(hl::scripting::ScriptMetadataParser::ParseOne("ReplaceEntity(\"monster_human_grunt\")", pm, err),
                 "ReplaceEntity metadata parse failed")) {
        return false;
    }
    if (!Require(pm.replaceEntityClassnames.size() == 1 && pm.replaceEntityClassnames[0] == "monster_human_grunt",
                 "ReplaceEntity value mismatch")) {
        return false;
    }

    std::ifstream mf(metaPath);
    std::string metaText((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
    if (!Require(metaText.find("\"CHGrunt\"") != std::string::npos &&
                     metaText.find("\"CSquadMonster\"") != std::string::npos,
                 "metadata.json missing CHGrunt or CSquadMonster")) {
        return false;
    }
    (void)genDir;
    return true;
}

bool TestReplaceEntityAndPool(const std::string& genDir, const std::filesystem::path& tmpDir) {
    std::filesystem::create_directories(tmpDir / "scripts" / "plugins");
    {
        std::ofstream cfg(tmpDir / "scripts" / "plugins.cfg");
        cfg << "plugins/stage6_probe.as\n";
    }
    {
        std::ofstream src(tmpDir / "scripts" / "plugins" / "stage6_probe.as");
        src << "[ReplaceEntity(\"monster_human_grunt\")]\n"
               "class ScriptedGrunt : CHGrunt {\n"
               "    int Classify() { return 77; }\n"
               "}\n"
               "[Override(\"CZombie\")]\n"
               "class PooledZombie : CZombie {\n"
               "    [Name(\"stage6_probe::PooledZombie\")]\n"
               "    [Override(\"CZombie::TakeDamage\")]\n"
               "    int TakeDamage(entvars_t@ inf, entvars_t@ atk, float dmg, int bits) {\n"
               "        return CZombie::TakeDamage(inf, atk, dmg, bits);\n"
               "    }\n"
               "}\n"
               "uint TightLoop(uint n) {\n"
               "    uint s = 0;\n"
               "    for (uint i = 0; i < n; ++i) { s = (s + (i & 255)) ^ (i >> 2); }\n"
               "    return s;\n"
               "}\n"
               "void InfiniteLoop() {\n"
               "    while (true) {}\n"
               "}\n";
    }

    TestHost host(tmpDir.string(), genDir, 0);
    hl::scripting::ScriptRuntime rt;
    rt.AttachHost(host);
    const int zSlot = hl::scripting::generated::FindGeneratedHookId("CZombie::TakeDamage");
    rt.GetDispatchRegistry().SetTargetHookSlot("CZombie::TakeDamage", zSlot);

    std::string err;
    if (!Require(rt.EnsureInitialized(err), "runtime init failed")) {
        std::cerr << err << "\n";
        return false;
    }
    if (!Require(host.m_lastError.empty(), "unexpected runtime error during plugin load")) {
        rt.Shutdown();
        return false;
    }
    if (!Require(HL_Script_IsHookActive(zSlot) == 1, "HookTable slot was not activated by commit")) {
        rt.Shutdown();
        return false;
    }
    if (!Require(rt.GetEntityReplacements().HasReplacements() &&
                     rt.GetEntityReplacements().Find("monster_human_grunt") != nullptr,
                 "EntityFactoryHook missing monster_human_grunt replacement")) {
        rt.Shutdown();
        return false;
    }

    const auto selfH = rt.MakeEntityHandle(1);
    int rc = 0;
    for (int i = 0; i < 4; ++i) {
        rc = rt.DispatchZombieTakeDamage(1, -1, -1, 5.0f, 1, DummyOrig, nullptr, nullptr, nullptr);
        if (!Require(rc == 42, "pooled dispatch did not return original result")) {
            rt.Shutdown();
            return false;
        }
    }
    (void)selfH;
    if (!Require(rt.GetDispatchRegistry().GetPooledEntVarsCount() >= 2, "ScriptEntVars pool did not retain objects")) {
        rt.Shutdown();
        return false;
    }

    if (!Require(rt.GetDispatchRegistry().SetEnabled("stage6_probe::PooledZombie", false),
                 "SetEnabled(false) returned false")) {
        rt.Shutdown();
        return false;
    }
    if (!Require(HL_Script_IsHookActive(zSlot) == 0, "SetEnabled(false) did not deactivate HookTable slot")) {
        rt.Shutdown();
        return false;
    }

    const int rem = rt.Shutdown();
    return Require(rem == 0, "remaining refs after shutdown");
}

bool TestJitMode1TimeoutAndSpeed(const std::string& genDir, const std::filesystem::path& tmpDir) {
    if (!hl::scripting::ScriptJitManager::HasNativeJitBackend()) {
        std::cout << "[stage6_generic_tests] native JIT backend absent; skipping live JIT-003 timing check\n";
        return true;
    }

    auto runBench = [&](int mode, std::uint64_t& outUs, hl::scripting::ExecutionStatus& outLoopStatus) -> bool {
        TestHost host(tmpDir.string(), genDir, mode);
        host.m_budgetMs = 20;
        host.m_budgetSteps = 250000;
        hl::scripting::ScriptRuntime rt;
        rt.AttachHost(host);
        std::string err;
        if (!Require(rt.EnsureInitialized(err), "JIT runtime init failed")) {
            return false;
        }
        auto* mod = rt.GetEngine().Ref().GetModule("plugin:plugins/stage6_probe.as", asGM_ONLY_IF_EXISTS);
        if (mod == nullptr) {
            const auto names = rt.GetModuleManager().GetLoadedPluginNames();
            if (!names.empty()) {
                for (asUINT i = 0; i < rt.GetEngine().Ref().GetModuleCount(); ++i) {
                    auto* m = rt.GetEngine().Ref().GetModuleByIndex(i);
                    if (m != nullptr && m->GetFunctionByName("TightLoop") != nullptr) {
                        mod = m;
                        break;
                    }
                }
            }
        }
        if (!Require(mod != nullptr, "could not locate stage6_probe module")) {
            rt.Shutdown();
            return false;
        }
        asIScriptFunction* benchFn = mod->GetFunctionByName("TightLoop");
        asIScriptFunction* infFn = mod->GetFunctionByName("InfiniteLoop");
        if (!Require(benchFn != nullptr && infFn != nullptr, "missing TightLoop/InfiniteLoop")) {
            rt.Shutdown();
            return false;
        }

        // Warmup so JIT compiles TightLoop before measuring.
        for (int w = 0; w < 300; ++w) {
            rt.GetContextPool().ExecuteFunction(*benchFn, 1, false,
                                                [](asIScriptContext& ctx) { ctx.SetArgDWord(0, 100); });
        }

        const auto t0 = std::chrono::steady_clock::now();
        for (int r = 0; r < 50; ++r) {
            auto er = rt.GetContextPool().ExecuteFunction(*benchFn, 1, false,
                                                          [](asIScriptContext& ctx) { ctx.SetArgDWord(0, 5000); });
            if (!Require(er.status == hl::scripting::ExecutionStatus::Ok, "TightLoop execution failed")) {
                rt.Shutdown();
                return false;
            }
        }
        outUs = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());

        if (mode < 2) {
            auto infRes = rt.GetContextPool().ExecuteFunction(*infFn, 1, false);
            outLoopStatus = infRes.status;
        } else {
            outLoopStatus = hl::scripting::ExecutionStatus::Ok;
        }
        const int rem = rt.Shutdown();
        return Require(rem == 0, "JIT runtime remaining refs != 0");
    };

    std::uint64_t mode0Us = 0;
    std::uint64_t mode1Us = 0;
    hl::scripting::ExecutionStatus s0 = hl::scripting::ExecutionStatus::Ok;
    hl::scripting::ExecutionStatus s1 = hl::scripting::ExecutionStatus::Ok;
    if (!runBench(0, mode0Us, s0) || !runBench(1, mode1Us, s1)) {
        return false;
    }
    std::cout << "[stage6_generic_tests] TightLoop mode0=" << mode0Us << "us mode1=" << mode1Us
              << "us timeout_status=" << static_cast<int>(s1) << "\n";
    if (!Require(s1 == hl::scripting::ExecutionStatus::Timeout, "Mode 1 (JIT-003) failed to abort InfiniteLoop")) {
        return false;
    }
    if (!Require(mode1Us < mode0Us, "Mode 1 (JIT-003) was not faster than Mode 0 interpreter")) {
        return false;
    }
    return true;
}

} // namespace hl::scripting::tests::stage6_generic
using namespace hl::scripting::tests::stage6_generic;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage: stage6_generic_tests <generated_scripts_dir> <metadata_json>\n";
        return 2;
    }
    const std::string genDir = argv[1];
    const std::string metaPath = argv[2];
    const auto tmpDir = std::filesystem::temp_directory_path() / "hl_stage6_generic_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    bool ok = TestHookTableAndMetadata(genDir, metaPath) && TestReplaceEntityAndPool(genDir, tmpDir) &&
              TestJitMode1TimeoutAndSpeed(genDir, tmpDir);

    std::filesystem::remove_all(tmpDir, ec);
    if (!ok) {
        return 1;
    }
    std::cout << "[stage6_generic_tests] ALL PASS\n";
    return 0;
}
