#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <string>

#include <scriptbuilder/scriptbuilder.h>

#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptBindings.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptRuntime.h"
#ifdef HL_ENABLE_CLIENT_AOT
#include "scripting/client/ClientScriptRuntime.h"
#include "scripting/client/IClientHost.h"
#endif

namespace hl_aot_layout {
typedef unsigned char byte;
typedef float vec3_t[3];
typedef unsigned int string_t;
struct edict_t;
#include "progdefs.h"
} // namespace hl_aot_layout

namespace hl::scripting::aot_tool {

class ExportHost final : public hl::scripting::IGoldSrcHost {
public:
    ExportHost(std::string gameDir, std::string genDir, int jitMode)
        : m_gameDir(std::move(gameDir)), m_genDir(std::move(genDir)), m_jitMode(jitMode) {}

    void LogInfo(const std::string& msg) noexcept override {
        try {
            std::cout << msg << "\n";
        } catch (...) {
        }
    }
    void LogWarning(const std::string& msg) noexcept override {
        try {
            std::cerr << msg << "\n";
        } catch (...) {
        }
    }
    void LogError(const std::string& msg) noexcept override {
        try {
            std::cerr << msg << "\n";
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "c1a1b";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 1024;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return 1000;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 10000000;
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
    hl::scripting::Vec3Value GetEntityOrigin(int) const noexcept override {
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
    std::string GetGeneratedScriptsDir() const override {
        return m_genDir;
    }
    int GetJitMode() const noexcept override {
        return m_jitMode;
    }
    const hl::scripting::EntVarsLayoutDesc* GetEntVarsLayoutDesc() const noexcept override {
        static const hl::scripting::EntVarsLayoutDesc kDesc = []() {
            hl::scripting::EntVarsLayoutDesc d;
            hl::scripting::ScriptEntVars::FillIntrinsicLayout(d);
            using EV = hl_aot_layout::entvars_t;
            using K = hl::scripting::EntVarsIntrinsicKind;
#define HL_ENTVARS_FLOAT(enumName, fieldName) d.fields.push_back({#fieldName, K::Float, offsetof(EV, fieldName)});
#define HL_ENTVARS_INT(enumName, fieldName) d.fields.push_back({#fieldName, K::Int, offsetof(EV, fieldName)});
#define HL_ENTVARS_VEC(enumName, fieldName) d.fields.push_back({#fieldName, K::Vec, offsetof(EV, fieldName)});
#include "scripting/hl1/hl1_progdefs_fields.def"
            d.valid = true;
            return d;
        }();
        return &kDesc;
    }

private:
    std::string m_gameDir;
    std::string m_genDir;
    int m_jitMode = 1;
};

} // namespace hl::scripting::aot_tool
using namespace hl::scripting::aot_tool;

static bool IsAotIncludeUnderRoot(const std::filesystem::path& candidate, const std::filesystem::path& root) {
    std::error_code ec;
    const auto canonRoot = std::filesystem::weakly_canonical(root, ec);
    if (ec) {
        return false;
    }
    const auto canonCand = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return false;
    }
    auto rIt = canonRoot.begin();
    auto cIt = canonCand.begin();
    for (; rIt != canonRoot.end(); ++rIt, ++cIt) {
        if (cIt == canonCand.end() || *cIt != *rIt) {
            return false;
        }
    }
    return cIt != canonCand.end();
}

struct AotIncludeConfig {
    std::string rootDir;
    bool allowServerGenerated = true;
};

static int AotIncludeCallback(const char* include, const char* from, CScriptBuilder* builder, void* userParam) {
    if (include == nullptr || builder == nullptr) {
        return asINVALID_ARG;
    }
    const auto* cfg = static_cast<const AotIncludeConfig*>(userParam);
    const std::string inc(include);
    if (inc.empty() || inc.find('\0') != std::string::npos || inc.find(':') != std::string::npos) {
        return asERROR;
    }
    if ((cfg == nullptr || cfg->allowServerGenerated) &&
        (inc == "hl_generated_base.as" || inc == "hl_generated_extern.as")) {
        return asSUCCESS;
    }
    const std::filesystem::path rel(inc);
    if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) {
        return asERROR;
    }
    for (const auto& part : rel) {
        if (part == "..") {
            return asERROR;
        }
    }
    std::error_code ec;
    std::filesystem::path resolved;
    const bool hasRoot = cfg != nullptr && !cfg->rootDir.empty();
    const std::filesystem::path rootPath = hasRoot ? std::filesystem::path(cfg->rootDir) : std::filesystem::path();
    if (from != nullptr && *from != '\0') {
        const auto fromDir = std::filesystem::path(from).parent_path();
        const bool fromAllowed =
            !hasRoot || cfg->allowServerGenerated || fromDir == rootPath || IsAotIncludeUnderRoot(fromDir, rootPath);
        if (fromAllowed) {
            const auto cand = fromDir / rel;
            if (IsAotIncludeUnderRoot(cand, fromDir) && !std::filesystem::is_symlink(cand, ec) &&
                std::filesystem::is_regular_file(cand, ec)) {
                resolved = cand;
            }
        }
    }
    if (resolved.empty() && hasRoot) {
        const auto cand = rootPath / rel;
        if (IsAotIncludeUnderRoot(cand, rootPath) && !std::filesystem::is_symlink(cand, ec) &&
            std::filesystem::is_regular_file(cand, ec)) {
            resolved = cand;
        }
    }
    if (resolved.empty()) {
        return asERROR;
    }
    return builder->AddSectionFromFile(resolved.string().c_str());
}

#ifdef HL_ENABLE_CLIENT_AOT
class ClientExportHost final : public hl::scripting::client::IClientHost {
public:
    ClientExportHost(std::string gameDir, int jitMode) : m_gameDir(std::move(gameDir)), m_jitMode(jitMode) {}

    void LogInfo(const std::string& msg) noexcept override {
        try {
            std::cout << msg << "\n";
        } catch (...) {
        }
    }
    void LogWarning(const std::string& msg) noexcept override {
        try {
            std::cerr << msg << "\n";
        } catch (...) {
        }
    }
    void LogError(const std::string& msg) noexcept override {
        try {
            std::cerr << msg << "\n";
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return m_gameDir;
    }
    std::string GetMapName() const override {
        return "c1a1b";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetScreenWidth() const noexcept override {
        return 1280;
    }
    int GetScreenHeight() const noexcept override {
        return 720;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetJitMode() const noexcept override {
        return m_jitMode;
    }
    int GetBudgetMs() const noexcept override {
        return 1000;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return 10000000;
    }
    float GetCvarFloat(const std::string&) const noexcept override {
        return 0.0f;
    }
    std::string GetCvarString(const std::string&) const override {
        return "";
    }
    void ConsolePrint(const std::string&) noexcept override {}
    void PlaySound(const std::string&, float) noexcept override {}
    void DrawString(int, int, const std::string&, int, int, int) noexcept override {}
    void FillRGBA(int, int, int, int, int, int, int, int) noexcept override {}

private:
    std::string m_gameDir;
    int m_jitMode = 1;
};

static int RunClientAot(const std::string& scriptPath, const std::string& outBase, const std::string& verifyLoadBase,
                        const std::string& runCmd, const std::string& gameDir, int jitMode, int repeatCount,
                        bool expectReject) {
    ClientExportHost host(gameDir, jitMode);
    hl::scripting::client::ClientScriptRuntime rt;
    rt.AttachHost(host);
    rt.SetAutoLoadPlugins(false);

    std::string err;
    if (!rt.EnsureInitialized(err)) {
        std::cerr << "Failed to initialize client runtime: " << err << "\n";
        return 1;
    }

    AotIncludeConfig incCfg{(std::filesystem::path(gameDir) / "scripts" / "client").string(), false};
    CScriptBuilder builder;
    builder.SetIncludeCallback(AotIncludeCallback, &incCfg);
    if (builder.StartNewModule(&rt.GetEngine().Ref(), "client_aot_export") < 0) {
        std::cerr << "StartNewModule failed\n";
        rt.Shutdown();
        return 1;
    }
    if (builder.AddSectionFromFile(scriptPath.c_str()) < 0) {
        std::cerr << "Failed to add client script: " << scriptPath << "\n";
        rt.GetContextPool().DiscardModuleBounded("client_aot_export");
        rt.Shutdown();
        return 1;
    }
    if (builder.BuildModule() < 0) {
        std::cerr << "BuildModule failed\n";
        rt.GetContextPool().DiscardModuleBounded("client_aot_export");
        rt.Shutdown();
        return 1;
    }

    asIScriptModule* mod = rt.GetEngine().Ref().GetModule("client_aot_export", asGM_ONLY_IF_EXISTS);
    if (mod == nullptr) {
        std::cerr << "Client module missing after build\n";
        rt.Shutdown();
        return 1;
    }

    int exitCode = 0;
    if (!outBase.empty()) {
        const auto parent = std::filesystem::path(outBase).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        if (!rt.GetJitManager().ExportModuleC(*mod, outBase, err)) {
            std::cerr << "Client export failed: " << err << "\n";
            exitCode = 1;
        } else {
            std::cout << "[hl_as_aot_compiler][client] exported " << outBase << ".c and " << outBase
                      << ".externs (mode=" << jitMode << " backend=" << hl::scripting::ScriptJitManager::BackendName()
                      << ")\n";
        }
    }

    if (exitCode == 0 && !verifyLoadBase.empty()) {
        std::string diag;
        const std::size_t loaded = rt.GetJitManager().TryLoadAot(*mod, verifyLoadBase, diag);
        std::size_t moduleFuncs = static_cast<std::size_t>(mod->GetFunctionCount());
        for (asUINT ti = 0; ti < mod->GetObjectTypeCount(); ++ti) {
            if (asITypeInfo* objType = mod->GetObjectTypeByIndex(ti)) {
                moduleFuncs += static_cast<std::size_t>(objType->GetMethodCount());
            }
        }
        const auto& stats = rt.GetJitManager().GetStats();
        std::cout << "[hl_as_aot_compiler][client] verify-load loaded=" << loaded << " module_funcs=" << moduleFuncs
                  << " fallbacks=" << stats.aotFallbacks << " diag=" << diag << "\n";
        if (expectReject) {
            if (loaded >= moduleFuncs && stats.aotFallbacks == 0) {
                std::cerr << "Expected client AOT rejection/fallback\n";
                exitCode = 1;
            }
        } else if (jitMode > 0 && loaded == 0) {
            std::cerr << "Expected client AOT functions loaded > 0\n";
            exitCode = 1;
        }
        if (exitCode == 0 && !runCmd.empty()) {
            const auto gr = rt.GetContextPool().ResetGlobalVars(*mod, 1, true);
            if (gr.status != hl::scripting::ExecutionStatus::Ok) {
                std::cerr << "ResetGlobalVars failed: " << gr.diagnostic << "\n";
                exitCode = 1;
            } else if (asIScriptFunction* fn = mod->GetFunctionByName(runCmd.c_str())) {
                const auto t0 = std::chrono::steady_clock::now();
                for (int rep = 0; rep < repeatCount; ++rep) {
                    const auto er = rt.GetContextPool().ExecuteFunction(*fn, 1, false);
                    if (er.status != hl::scripting::ExecutionStatus::Ok) {
                        std::cerr << "Client function execution failed: " << er.diagnostic << "\n";
                        exitCode = 1;
                        break;
                    }
                }
                const auto totalUs = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0)
                        .count());
                if (exitCode == 0 && repeatCount > 1) {
                    std::cout << "[hl_as_aot_compiler][client] bench"
                              << " backend=" << hl::scripting::ScriptJitManager::BackendName() << " mode=" << jitMode
                              << " repeat=" << repeatCount << " total_us=" << totalUs
                              << " avg_us=" << (totalUs / static_cast<std::uint64_t>(repeatCount)) << "\n";
                }
            } else {
                std::cerr << "Client function not found: " << runCmd << "\n";
                exitCode = 1;
            }
        }
    }

    rt.GetContextPool().DiscardModuleBounded("client_aot_export");
    const int rem = rt.Shutdown();
    if (rem != 0) {
        std::cerr << "Client shutdown remaining_refs=" << rem << "\n";
        return 1;
    }
    return exitCode;
}
#endif

int main(int argc, char** argv) {
    std::string scriptPath;
    std::string outBase;
    std::string verifyLoadBase;
    std::string runCmd;
    std::string gameDir;
    std::string genDir;
    int jitMode = 1;
    int repeatCount = 1;
    bool expectReject = false;
    bool clientMode = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--script" && i + 1 < argc)
            scriptPath = argv[++i];
        else if (arg == "--out-base" && i + 1 < argc)
            outBase = argv[++i];
        else if (arg == "--verify-load" && i + 1 < argc)
            verifyLoadBase = argv[++i];
        else if (arg == "--expect-reject")
            expectReject = true;
        else if (arg == "--client")
            clientMode = true;
        else if (arg == "--run-cmd" && i + 1 < argc)
            runCmd = argv[++i];
        else if (arg == "--repeat" && i + 1 < argc)
            repeatCount = std::stoi(argv[++i]);
        else if (arg == "--game-dir" && i + 1 < argc)
            gameDir = argv[++i];
        else if (arg == "--gen-dir" && i + 1 < argc)
            genDir = argv[++i];
        else if (arg == "--mode" && i + 1 < argc)
            jitMode = std::stoi(argv[++i]);
        else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            return 2;
        }
    }
    if (repeatCount < 1)
        repeatCount = 1;

    if (scriptPath.empty() || (outBase.empty() && verifyLoadBase.empty())) {
        std::cerr << "Usage: hl_as_aot_compiler [--client] --script <file.as> (--out-base <base> | --verify-load "
                     "<base> [--expect-reject] [--run-cmd <name>]) [--game-dir <dir>] [--gen-dir <dir>] [--mode "
                     "0|1|2]\n";
        return 2;
    }

    if (gameDir.empty()) {
        gameDir = std::filesystem::path(scriptPath).parent_path().string();
    }
    if (jitMode < 0)
        jitMode = 0;
    if (jitMode > 2)
        jitMode = 2;

    if (clientMode) {
#ifdef HL_ENABLE_CLIENT_AOT
        return RunClientAot(scriptPath, outBase, verifyLoadBase, runCmd, gameDir, jitMode, repeatCount, expectReject);
#else
        std::cerr << "This build of hl_as_aot_compiler was compiled without HL_ENABLE_CLIENT_AOT\n";
        return 2;
#endif
    }

    ExportHost host(gameDir, genDir, jitMode);
    hl::scripting::ScriptRuntime rt;
    rt.AttachHost(host);

    std::string err;
    if (!rt.EnsureInitialized(err)) {
        std::cerr << "Failed to initialize runtime: " << err << "\n";
        return 1;
    }

    AotIncludeConfig srvIncCfg{genDir, true};
    CScriptBuilder builder;
    if (!genDir.empty()) {
        builder.SetIncludeCallback(AotIncludeCallback, &srvIncCfg);
    }
    if (builder.StartNewModule(&rt.GetEngine().Ref(), "aot_export") < 0) {
        std::cerr << "StartNewModule failed\n";
        rt.Shutdown();
        return 1;
    }
    if (asIScriptModule* aotMod = rt.GetEngine().Ref().GetModule("aot_export", asGM_ONLY_IF_EXISTS)) {
        aotMod->SetAccessMask(hl::scripting::kAccessUser);
    }
    if (!genDir.empty() && rt.GetModuleManager().HasBaseModule()) {
        const std::filesystem::path externAs = std::filesystem::path(genDir) / "hl_generated_extern.as";
        if (std::filesystem::exists(externAs)) {
            if (builder.AddSectionFromFile(externAs.string().c_str()) < 0) {
                std::cerr << "Failed to add hl_generated_extern.as\n";
                rt.GetContextPool().DiscardModuleBounded("aot_export");
                rt.Shutdown();
                return 1;
            }
        }
    }
    if (builder.AddSectionFromFile(scriptPath.c_str()) < 0) {
        std::cerr << "Failed to add script: " << scriptPath << "\n";
        rt.GetContextPool().DiscardModuleBounded("aot_export");
        rt.Shutdown();
        return 1;
    }
    if (builder.BuildModule() < 0) {
        std::cerr << "BuildModule failed\n";
        rt.GetContextPool().DiscardModuleBounded("aot_export");
        rt.Shutdown();
        return 1;
    }

    asIScriptModule* mod = rt.GetEngine().Ref().GetModule("aot_export", asGM_ONLY_IF_EXISTS);
    if (mod == nullptr) {
        std::cerr << "Module missing after build\n";
        rt.Shutdown();
        return 1;
    }

    int exitCode = 0;
    if (!outBase.empty()) {
        const auto parent = std::filesystem::path(outBase).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        if (!rt.GetJitManager().ExportModuleC(*mod, outBase, err)) {
            std::cerr << "Export failed: " << err << "\n";
            exitCode = 1;
        } else {
            std::cout << "[hl_as_aot_compiler] exported " << outBase << ".c and " << outBase
                      << ".externs (mode=" << jitMode << " backend=" << hl::scripting::ScriptJitManager::BackendName()
                      << ")\n";
        }
    }

    if (exitCode == 0 && !verifyLoadBase.empty()) {
        std::string diag;
        const std::size_t loaded = rt.GetJitManager().TryLoadAot(*mod, verifyLoadBase, diag);
        std::size_t moduleFuncs = static_cast<std::size_t>(mod->GetFunctionCount());
        const asUINT typeCount = mod->GetObjectTypeCount();
        for (asUINT ti = 0; ti < typeCount; ++ti) {
            if (asITypeInfo* objType = mod->GetObjectTypeByIndex(ti)) {
                moduleFuncs += static_cast<std::size_t>(objType->GetMethodCount());
            }
        }
        const auto& stats = rt.GetJitManager().GetStats();
        std::cout << "[hl_as_aot_compiler] verify-load loaded=" << loaded << " module_funcs=" << moduleFuncs
                  << " fallbacks=" << stats.aotFallbacks << " diag=" << diag << "\n";
        if (expectReject) {
            if (loaded >= moduleFuncs && stats.aotFallbacks == 0) {
                std::cerr << "Expected AOT rejection/fallback on modified script\n";
                exitCode = 1;
            }
        } else if (jitMode > 0 && loaded == 0) {
            std::cerr << "Expected AOT functions loaded > 0\n";
            exitCode = 1;
        }

        if (exitCode == 0 && !runCmd.empty()) {
            const auto gr = rt.GetContextPool().ResetGlobalVars(*mod, 1, true);
            if (gr.status != hl::scripting::ExecutionStatus::Ok) {
                std::cerr << "ResetGlobalVars failed: " << gr.diagnostic << "\n";
                exitCode = 1;
            } else {
                asIScriptFunction* fn = mod->GetFunctionByName(runCmd.c_str());
                if (fn == nullptr) {
                    std::cerr << "Function not found in module: " << runCmd << "\n";
                    exitCode = 1;
                } else {
                    const asUINT argcCount = fn->GetParamCount();
                    std::string cmdArg = runCmd;
                    const auto t0 = std::chrono::steady_clock::now();
                    for (int rep = 0; rep < repeatCount; ++rep) {
                        const auto er = rt.GetContextPool().ExecuteFunction(
                            *fn, 1, false, [argcCount, &cmdArg](asIScriptContext& ctx) {
                                if (argcCount >= 1) {
                                    ctx.SetArgObject(0, &cmdArg);
                                }
                                if (argcCount >= 2) {
                                    ctx.SetArgDWord(1, 0);
                                }
                            });
                        if (er.status != hl::scripting::ExecutionStatus::Ok) {
                            std::cerr << "Function execution failed: " << er.diagnostic << "\n";
                            exitCode = 1;
                            break;
                        }
                    }
                    const auto totalUs = static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0)
                            .count());
                    if (exitCode == 0 && repeatCount > 1) {
                        const auto prof = rt.GetContextPool().ComputeInvocationPercentiles();
                        std::cout << "[hl_as_aot_compiler] bench"
                                  << " backend=" << hl::scripting::ScriptJitManager::BackendName()
                                  << " mode=" << jitMode << " repeat=" << repeatCount << " total_us=" << totalUs
                                  << " avg_us=" << (totalUs / static_cast<std::uint64_t>(repeatCount))
                                  << " p50_us=" << prof.p50Us << " p95_us=" << prof.p95Us << " p99_us=" << prof.p99Us
                                  << " max_us=" << prof.maxUs << "\n";
                    }
                }
            }
        }
    }

    rt.GetContextPool().DiscardModuleBounded("aot_export");
    const int rem = rt.Shutdown();
    if (rem != 0) {
        std::cerr << "Shutdown remaining_refs=" << rem << "\n";
        return 1;
    }
    return exitCode;
}
