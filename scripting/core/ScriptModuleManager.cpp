#include "scripting/core/ScriptModuleManager.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

#include <scriptbuilder/scriptbuilder.h>

#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptBindings.h"
#include "scripting/hl1/ScriptDispatchRegistry.h"
#include "scripting/hl1/ScriptEntityRegistry.h"
#include "scripting/hl1/ScriptGameRulesRegistry.h"
#include "scripting/hl1/ScriptMetadataBinder.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"

namespace hl::scripting {

namespace module_manager_detail {

std::string Trim(const std::string& value) {
    std::size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
        ++start;
    }
    std::size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(start, end - start);
}

std::string NormalizeSlashes(const std::string& path) {
    std::string out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

struct IncludeContext {
    std::string scriptsRoot;
    std::string generatedRoot;
    IGoldSrcHost* host = nullptr;
};

int IncludeCallbackTrampoline(const char* include, const char* from, CScriptBuilder* builder, void* userParam) {
    auto* ctx = static_cast<IncludeContext*>(userParam);
    if (ctx == nullptr || builder == nullptr || include == nullptr) {
        return asERROR;
    }

    if (!ctx->generatedRoot.empty()) {
        const std::string incNorm = NormalizeSlashes(Trim(include));
        if (incNorm == "hl_generated_base.as" || incNorm == "hl_generated_extern.as") {
            return asSUCCESS;
        }
    }

    std::string resolved;
    std::string err;
    if (!ScriptModuleManager::ResolveSafeScriptPath(ctx->scriptsRoot, include, from != nullptr ? from : "", resolved,
                                                    err)) {
        if (ctx->host != nullptr) {
            ctx->host->LogError("[hl_as][include] " + err);
        }
        return asERROR;
    }

    return builder->AddSectionFromFile(resolved.c_str());
}

bool IsWithinRoot(const std::filesystem::path& root, const std::filesystem::path& candidate) {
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
        if (cIt == canonCand.end() || *rIt != *cIt) {
            return false;
        }
    }
    return true;
}

} // namespace module_manager_detail
using namespace module_manager_detail;

bool ScriptModuleManager::Attach(asIScriptEngine& engine, IGoldSrcHost& host, ScriptContextPool& pool,
                                 ScriptHookRegistry& registry, ScriptDispatchRegistry* dispatchRegistry,
                                 ScriptEntityRegistry* entityRegistry, ScriptJitManager* jitManager,
                                 EntityFactoryHook* entityReplacements, ScriptScheduleRegistry* schedules,
                                 ScriptGameRulesRegistry* gameRules) {
    m_engine = &engine;
    m_host = &host;
    m_pool = &pool;
    m_registry = &registry;
    m_dispatch = dispatchRegistry;
    m_entities = entityRegistry;
    m_jit = jitManager;
    m_entityReplacements = entityReplacements;
    m_schedules = schedules;
    m_gameRules = gameRules;
    return true;
}

bool ScriptModuleManager::LoadBaseModule(std::string& outError) {
    outError.clear();
    if (m_baseModuleLoaded) {
        return true;
    }
    if (m_engine == nullptr || m_host == nullptr || m_pool == nullptr) {
        outError = "ScriptModuleManager is not attached";
        return false;
    }
    const std::string generatedDir = m_host->GetGeneratedScriptsDir();
    if (generatedDir.empty()) {
        return true;
    }
    const std::filesystem::path baseAs = std::filesystem::path(generatedDir) / "hl_generated_base.as";
    std::error_code ec;
    if (!std::filesystem::exists(baseAs, ec) || !std::filesystem::is_regular_file(baseAs, ec)) {
        return true;
    }

    CScriptBuilder builder;
    int rc = builder.StartNewModule(m_engine, "__hl_base");
    if (rc < 0) {
        outError = "StartNewModule failed for __hl_base (" + std::to_string(rc) + ")";
        return false;
    }
    asIScriptModule* mod = m_engine->GetModule("__hl_base", asGM_ONLY_IF_EXISTS);
    if (mod == nullptr) {
        outError = "__hl_base module missing after StartNewModule";
        return false;
    }
    mod->SetAccessMask(kAccessUser | kAccessInternal);

    rc = builder.AddSectionFromFile(baseAs.string().c_str());
    if (rc < 0) {
        m_pool->DiscardModuleBounded("__hl_base");
        outError = "AddSectionFromFile failed for hl_generated_base.as (" + std::to_string(rc) + ")";
        return false;
    }
    rc = builder.BuildModule();
    if (rc < 0) {
        m_pool->DiscardModuleBounded("__hl_base");
        outError = "BuildModule failed for __hl_base (" + std::to_string(rc) + ")";
        return false;
    }
    m_baseModuleLoaded = true;
    return true;
}

void ScriptModuleManager::UnloadBaseModule() {
    if (!m_baseModuleLoaded) {
        return;
    }
    m_baseModuleLoaded = false;
    if (m_pool != nullptr) {
        m_pool->DiscardModuleBounded("__hl_base");
    } else if (m_engine != nullptr) {
        m_engine->DiscardModule("__hl_base");
    }
}

bool ScriptModuleManager::HasBaseModule() const noexcept {
    return m_baseModuleLoaded;
}

std::vector<std::string> ScriptModuleManager::ReadPluginManifest(const std::string& gameDir) const {
    std::vector<std::string> result;
    const std::filesystem::path manifestPath = std::filesystem::path(gameDir) / "scripts" / "plugins.cfg";
    std::ifstream in(manifestPath);
    if (!in.is_open()) {
        return result;
    }

    std::string line;
    while (std::getline(in, line)) {
        const std::size_t commentPos = line.find('#');
        if (commentPos != std::string::npos) {
            line.erase(commentPos);
        }
        const std::string entry = NormalizeSlashes(Trim(line));
        if (entry.empty()) {
            continue;
        }
        if (std::find(result.begin(), result.end(), entry) == result.end()) {
            result.push_back(entry);
        }
    }
    return result;
}

bool ScriptModuleManager::LoadPlugin(const std::string& relativePath, std::string& outError) {
    outError.clear();
    const std::string normalized = NormalizeSlashes(Trim(relativePath));
    if (normalized.empty()) {
        outError = "Plugin path is empty";
        return false;
    }
    const std::string logical = ExtractLogicalName(normalized);
    if (FindActive(ModuleKind::Plugin, logical) != nullptr) {
        outError = "Plugin already loaded: " + logical;
        return false;
    }
    return LoadModuleInternal(logical, normalized, ModuleKind::Plugin, 0, outError);
}

bool ScriptModuleManager::ReloadPlugin(const std::string& logicalOrPath, std::string& outError) {
    outError.clear();
    const std::string key = NormalizeSlashes(Trim(logicalOrPath));
    ModuleRecord* existing = FindActive(ModuleKind::Plugin, key);
    if (existing == nullptr) {
        existing = FindActive(ModuleKind::Plugin, ExtractLogicalName(key));
    }
    if (existing == nullptr) {
        outError = "Plugin not loaded: " + key;
        return false;
    }
    const std::string logical = existing->logicalName;
    const std::string relPath = existing->relativePath;
    const std::uint64_t replaceId = existing->id;
    return LoadModuleInternal(logical, relPath, ModuleKind::Plugin, replaceId, outError);
}

bool ScriptModuleManager::UnloadPlugin(const std::string& logicalOrPath, std::string& outError) {
    outError.clear();
    const std::string key = NormalizeSlashes(Trim(logicalOrPath));
    ModuleRecord* existing = FindActive(ModuleKind::Plugin, key);
    if (existing == nullptr) {
        existing = FindActive(ModuleKind::Plugin, ExtractLogicalName(key));
    }
    if (existing == nullptr) {
        outError = "Plugin not loaded: " + key;
        return false;
    }
    return RequestUnloadById(existing->id);
}

bool ScriptModuleManager::LoadMapModule(const std::string& mapName, std::string& outError) {
    outError.clear();
    UnloadMapModule();
    m_currentMapName = Trim(mapName);
    if (m_currentMapName.empty() || m_host == nullptr) {
        return true;
    }

    const std::string relPath = "maps/" + m_currentMapName + ".as";
    const std::filesystem::path scriptsRoot = std::filesystem::path(m_host->GetGameDir()) / "scripts";
    std::string resolved;
    std::string pathErr;
    if (!ResolveSafeScriptPath(scriptsRoot.string(), relPath, "", resolved, pathErr)) {
        outError = pathErr;
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(resolved, ec) || !std::filesystem::is_regular_file(resolved, ec)) {
        return true;
    }
    return LoadModuleInternal(m_currentMapName, relPath, ModuleKind::Map, 0, outError);
}

bool ScriptModuleManager::ReloadMapModule(std::string& outError) {
    outError.clear();
    if (m_currentMapName.empty()) {
        outError = "No active map name";
        return false;
    }
    const std::string relPath = "maps/" + m_currentMapName + ".as";
    std::uint64_t replaceId = 0;
    if (ModuleRecord* existing = FindActive(ModuleKind::Map, m_currentMapName)) {
        replaceId = existing->id;
    }
    return LoadModuleInternal(m_currentMapName, relPath, ModuleKind::Map, replaceId, outError);
}

bool ScriptModuleManager::UnloadMapModule() {
    bool unloadedAny = false;
    std::vector<std::uint64_t> ids;
    for (const ModuleRecord& rec : m_modules) {
        if (rec.kind == ModuleKind::Map && (rec.state == ModuleState::Active || rec.state == ModuleState::Loading)) {
            ids.push_back(rec.id);
        }
    }
    for (std::uint64_t id : ids) {
        unloadedAny = RequestUnloadById(id) || unloadedAny;
    }
    return unloadedAny;
}

bool ScriptModuleManager::RequestUnloadById(std::uint64_t moduleId) {
    ModuleRecord* rec = FindById(moduleId);
    if (rec == nullptr || rec->state == ModuleState::Unloaded) {
        return false;
    }
    if (rec->state == ModuleState::Unloading) {
        return true;
    }

    rec->state = ModuleState::Unloading;
    if (m_registry != nullptr) {
        m_registry->RemoveModule(moduleId);
    }
    if (m_dispatch != nullptr) {
        m_dispatch->RemoveModule(moduleId);
    }
    if (m_entities != nullptr) {
        m_entities->RemoveModule(moduleId);
    }
    if (m_entityReplacements != nullptr) {
        m_entityReplacements->RemoveModule(moduleId);
    }
    if (m_schedules != nullptr) {
        m_schedules->RemoveModule(moduleId);
    }
    if (m_gameRules != nullptr) {
        m_gameRules->RemoveModule(moduleId);
    }

    if (rec->activeInvocations > 0 || (m_pool != nullptr && m_pool->GetDepth() > 0) ||
        (m_dispatch != nullptr && m_dispatch->GetDispatchDepth() > 0)) {
        if (std::find(m_pendingUnloads.begin(), m_pendingUnloads.end(), moduleId) == m_pendingUnloads.end()) {
            m_pendingUnloads.push_back(moduleId);
        }
        return true;
    }

    FinalizeUnload(moduleId);
    return true;
}

void ScriptModuleManager::UnloadAll() {
    std::vector<std::uint64_t> ids;
    for (const ModuleRecord& rec : m_modules) {
        if (rec.state != ModuleState::Unloaded) {
            ids.push_back(rec.id);
        }
    }
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
        RequestUnloadById(*it);
    }
    FlushPendingUnloads();
}

void ScriptModuleManager::EnterModuleInvocation(std::uint64_t moduleId) noexcept {
    if (ModuleRecord* rec = FindById(moduleId)) {
        ++rec->activeInvocations;
    }
}

void ScriptModuleManager::ExitModuleInvocation(std::uint64_t moduleId) noexcept {
    if (ModuleRecord* rec = FindById(moduleId)) {
        if (rec->activeInvocations > 0) {
            --rec->activeInvocations;
        }
    }
}

void ScriptModuleManager::FlushPendingUnloads() {
    if (m_pendingUnloads.empty()) {
        return;
    }
    if (m_pool != nullptr && m_pool->GetDepth() > 0) {
        return;
    }
    if (m_registry != nullptr && m_registry->GetDispatchDepth() > 0) {
        return;
    }
    if (m_dispatch != nullptr && m_dispatch->GetDispatchDepth() > 0) {
        return;
    }

    std::vector<std::uint64_t> remaining;
    for (std::uint64_t id : m_pendingUnloads) {
        ModuleRecord* rec = FindById(id);
        if (rec == nullptr || rec->state == ModuleState::Unloaded) {
            continue;
        }
        if (rec->activeInvocations > 0) {
            remaining.push_back(id);
            continue;
        }
        FinalizeUnload(id);
    }
    m_pendingUnloads.swap(remaining);
}

bool ScriptModuleManager::IsModuleCallable(std::uint64_t moduleId) const noexcept {
    const ModuleRecord* rec = FindById(moduleId);
    return rec != nullptr && rec->state == ModuleState::Active;
}

bool ScriptModuleManager::IsAnyInvocationActive() const noexcept {
    for (const ModuleRecord& rec : m_modules) {
        if (rec.activeInvocations > 0) {
            return true;
        }
    }
    return false;
}

std::string ScriptModuleManager::GetModuleName(std::uint64_t moduleId) const {
    const ModuleRecord* rec = FindById(moduleId);
    return rec != nullptr ? rec->logicalName : "";
}

asIScriptModule* ScriptModuleManager::GetModuleById(std::uint64_t moduleId) const noexcept {
    const ModuleRecord* rec = FindById(moduleId);
    return rec != nullptr ? rec->asModule : nullptr;
}

std::string ScriptModuleManager::GetActiveMapModuleName() const {
    for (const ModuleRecord& rec : m_modules) {
        if (rec.kind == ModuleKind::Map && rec.state == ModuleState::Active) {
            return rec.logicalName;
        }
    }
    return "";
}

std::size_t ScriptModuleManager::GetPluginCount() const noexcept {
    std::size_t count = 0;
    for (const ModuleRecord& rec : m_modules) {
        if (rec.kind == ModuleKind::Plugin && rec.state == ModuleState::Active) {
            ++count;
        }
    }
    return count;
}

std::vector<std::string> ScriptModuleManager::GetLoadedPluginNames() const {
    std::vector<std::string> names;
    for (const ModuleRecord& rec : m_modules) {
        if (rec.kind == ModuleKind::Plugin && rec.state == ModuleState::Active) {
            names.push_back(rec.logicalName);
        }
    }
    return names;
}

bool ScriptModuleManager::ResolveSafeScriptPath(const std::string& scriptsRoot, const std::string& requestedPath,
                                                const std::string& currentSection, std::string& outResolvedPath,
                                                std::string& outError) {
    outResolvedPath.clear();
    outError.clear();

    const std::string reqNorm = NormalizeSlashes(Trim(requestedPath));
    if (reqNorm.empty()) {
        outError = "Empty script path";
        return false;
    }

    const std::filesystem::path rootPath(scriptsRoot);
    const std::filesystem::path reqPath(reqNorm);
    std::filesystem::path candidate;

    if (reqPath.is_absolute()) {
        candidate = reqPath;
    } else if (!currentSection.empty()) {
        candidate = std::filesystem::path(currentSection).parent_path() / reqPath;
        if (!std::filesystem::exists(candidate)) {
            candidate = rootPath / reqPath;
        }
    } else {
        candidate = rootPath / reqPath;
    }

    if (!IsWithinRoot(rootPath, candidate)) {
        outError = "Script path escapes scripts root: " + reqNorm;
        return false;
    }

    std::error_code ec;
    outResolvedPath = std::filesystem::weakly_canonical(candidate, ec).string();
    if (ec) {
        outError = "Failed to resolve script path: " + reqNorm;
        return false;
    }
    return true;
}

bool ScriptModuleManager::LoadModuleInternal(const std::string& logicalName, const std::string& relativePath,
                                             ModuleKind kind, std::uint64_t replaceModuleId, std::string& outError) {
    if (m_engine == nullptr || m_host == nullptr || m_pool == nullptr || m_registry == nullptr) {
        outError = "ScriptModuleManager is not attached";
        return false;
    }

    const std::string scriptsRoot = (std::filesystem::path(m_host->GetGameDir()) / "scripts").string();
    std::string resolvedPath;
    if (!ResolveSafeScriptPath(scriptsRoot, relativePath, "", resolvedPath, outError)) {
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(resolvedPath, ec) || !std::filesystem::is_regular_file(resolvedPath, ec)) {
        outError = "Script file not found: " + relativePath;
        return false;
    }

    const std::uint64_t moduleId = m_nextModuleId++;
    const std::string prefix = (kind == ModuleKind::Plugin) ? "plugin:" : "map:";
    const std::string asModName = prefix + logicalName + "#" + std::to_string(moduleId);

    ModuleRecord rec;
    rec.id = moduleId;
    rec.logicalName = logicalName;
    rec.asModuleName = asModName;
    rec.relativePath = relativePath;
    rec.resolvedPath = resolvedPath;
    rec.kind = kind;
    rec.state = ModuleState::Loading;
    m_modules.push_back(rec);
    m_idToIndex[rec.id] = m_modules.size() - 1;
    m_lastLookupId = rec.id;
    m_lastLookupIdx = m_modules.size() - 1;

    ScriptContextPool::LoadingScope loadingScope(*m_pool);
    m_registry->BeginStaging(moduleId, replaceModuleId);
    if (m_dispatch != nullptr) {
        m_dispatch->BeginStaging(moduleId, replaceModuleId);
    }
    if (m_entities != nullptr) {
        m_entities->BeginStaging(moduleId, replaceModuleId);
    }
    if (m_entityReplacements != nullptr) {
        m_entityReplacements->BeginStaging(moduleId, replaceModuleId);
    }
    if (m_schedules != nullptr) {
        m_schedules->BeginStaging(moduleId, replaceModuleId);
    }
    if (m_gameRules != nullptr) {
        m_gameRules->BeginStaging(moduleId, replaceModuleId);
    }

    auto failAndRollback = [&](const std::string& reason) {
        outError = reason;
        m_registry->AbortStaging(moduleId);
        if (m_dispatch != nullptr) {
            m_dispatch->AbortStaging(moduleId);
        }
        if (m_entities != nullptr) {
            m_entities->AbortStaging(moduleId);
        }
        if (m_entityReplacements != nullptr) {
            m_entityReplacements->AbortStaging(moduleId);
        }
        if (m_schedules != nullptr) {
            m_schedules->AbortStaging(moduleId);
        }
        if (m_gameRules != nullptr) {
            m_gameRules->AbortStaging(moduleId);
        }
        if (ModuleRecord* r = FindById(moduleId)) {
            r->state = ModuleState::Unloading;
            r->asModule = nullptr;
            r->state = ModuleState::Unloaded;
        }
        m_pool->DiscardModuleBounded(asModName);
        if (m_pool->GetDepth() == 0 && !IsAnyInvocationActive()) {
            m_pool->RunBoundedGC(2);
        }
        m_modules.erase(std::remove_if(m_modules.begin(), m_modules.end(),
                                       [](const ModuleRecord& m) { return m.state == ModuleState::Unloaded; }),
                        m_modules.end());
        RebuildModuleIndex();
        return false;
    };

    const std::string generatedDir = m_host->GetGeneratedScriptsDir();
    IncludeContext incCtx;
    incCtx.scriptsRoot = scriptsRoot;
    incCtx.generatedRoot = generatedDir;
    incCtx.host = m_host;

    CScriptBuilder builder;
    builder.SetIncludeCallback(IncludeCallbackTrampoline, &incCtx);

    int rc = builder.StartNewModule(m_engine, asModName.c_str());
    if (rc < 0) {
        return failAndRollback("StartNewModule failed for " + logicalName + " (" + std::to_string(rc) + ")");
    }

    if (asIScriptModule* newMod = m_engine->GetModule(asModName.c_str(), asGM_ONLY_IF_EXISTS)) {
        newMod->SetAccessMask(kAccessUser);
    }

    if (m_baseModuleLoaded && !generatedDir.empty()) {
        const std::filesystem::path externAs = std::filesystem::path(generatedDir) / "hl_generated_extern.as";
        std::error_code extEc;
        if (!std::filesystem::exists(externAs, extEc) || !std::filesystem::is_regular_file(externAs, extEc)) {
            return failAndRollback("Missing hl_generated_extern.as required for __hl_base");
        }
        rc = builder.AddSectionFromFile(externAs.string().c_str());
        if (rc < 0) {
            return failAndRollback("AddSectionFromFile failed for hl_generated_extern.as (" + std::to_string(rc) + ")");
        }
    }

    rc = builder.AddSectionFromFile(resolvedPath.c_str());
    if (rc < 0) {
        return failAndRollback("AddSectionFromFile failed for " + relativePath + " (" + std::to_string(rc) + ")");
    }

    rc = builder.BuildModule();
    if (rc < 0) {
        return failAndRollback("BuildModule failed for " + logicalName + " (" + std::to_string(rc) + ")");
    }

    asIScriptModule* mod = m_engine->GetModule(asModName.c_str(), asGM_ONLY_IF_EXISTS);
    if (mod == nullptr) {
        return failAndRollback("Module missing after build: " + logicalName);
    }
    FindById(moduleId)->asModule = mod;

    std::string metaErr;
    if (!ScriptMetadataBinder::BindModule(moduleId, logicalName, *m_engine, *mod, builder, *m_registry, m_dispatch,
                                          m_entities, metaErr, m_entityReplacements, m_gameRules)) {
        return failAndRollback(metaErr);
    }

    if (m_jit != nullptr && m_jit->IsAttached()) {
        if (m_host != nullptr) {
            m_host->LogInfo("[hl_as][jit] " + logicalName + ": backend=" + ScriptJitManager::BackendName() +
                            " compiled_funcs=" + std::to_string(m_jit->GetStats().compiledFunctions));
        }
    }

    ExecutionResult initGlobals = m_pool->ResetGlobalVars(*mod, moduleId, true);
    if (initGlobals.status != ExecutionStatus::Ok) {
        return failAndRollback("Global init failed for " + logicalName + ": " + initGlobals.diagnostic);
    }

    const char* initFnName = (kind == ModuleKind::Plugin) ? "PluginInit" : "MapInit";
    asIScriptFunction* initFn = mod->GetFunctionByName(initFnName);
    if (initFn != nullptr) {
        if (initFn->GetParamCount() != 0) {
            return failAndRollback(std::string(initFnName) + " must take 0 parameters in " + logicalName);
        }
        ExecutionResult initRes = m_pool->ExecuteFunction(*initFn, moduleId, true);
        if (initRes.status != ExecutionStatus::Ok) {
            return failAndRollback(std::string(initFnName) + " failed for " + logicalName + ": " + initRes.diagnostic);
        }
    }

    if (replaceModuleId != 0) {
        if (m_entities != nullptr) {
            m_entities->CaptureModuleStateForReload(*m_engine, replaceModuleId, moduleId);
        }
        if (m_gameRules != nullptr && m_entities != nullptr) {
            m_gameRules->CaptureStateForReload(*m_engine, *m_entities, replaceModuleId, moduleId);
        }
    }

    m_registry->CommitStaging(moduleId, replaceModuleId);
    if (m_dispatch != nullptr) {
        m_dispatch->CommitStaging(moduleId, replaceModuleId);
    }
    if (m_entities != nullptr) {
        m_entities->CommitStaging(moduleId, replaceModuleId);
    }
    if (m_entityReplacements != nullptr) {
        m_entityReplacements->CommitStaging(moduleId, replaceModuleId);
    }
    if (m_schedules != nullptr) {
        m_schedules->CommitStaging(moduleId, replaceModuleId);
    }
    if (m_gameRules != nullptr) {
        m_gameRules->CommitStaging(moduleId, replaceModuleId);
    }
    if (ModuleRecord* r = FindById(moduleId)) {
        r->state = ModuleState::Active;
    }

    if (replaceModuleId != 0) {
        RequestUnloadById(replaceModuleId);
    }

    return true;
}

void ScriptModuleManager::FinalizeUnload(std::uint64_t moduleId) {
    ModuleRecord* rec = FindById(moduleId);
    if (rec == nullptr || rec->state == ModuleState::Unloaded) {
        return;
    }

    const std::string asName = rec->asModuleName;
    rec->state = ModuleState::Unloading;
    if (m_registry != nullptr) {
        m_registry->RemoveModule(moduleId);
    }
    if (m_dispatch != nullptr) {
        m_dispatch->RemoveModule(moduleId);
    }
    if (m_entities != nullptr) {
        m_entities->RemoveModule(moduleId);
    }
    if (m_entityReplacements != nullptr) {
        m_entityReplacements->RemoveModule(moduleId);
    }
    if (m_schedules != nullptr) {
        m_schedules->RemoveModule(moduleId);
    }
    if (m_gameRules != nullptr) {
        m_gameRules->RemoveModule(moduleId);
    }
    rec->asModule = nullptr;
    if (m_pool != nullptr) {
        m_pool->DiscardModuleBounded(asName);
    } else if (m_engine != nullptr) {
        m_engine->DiscardModule(asName.c_str());
    }
    rec->state = ModuleState::Unloaded;

    if (m_pool != nullptr && m_pool->GetDepth() == 0) {
        m_pool->RunBoundedGC(4);
    }

    m_modules.erase(std::remove_if(m_modules.begin(), m_modules.end(),
                                   [](const ModuleRecord& m) { return m.state == ModuleState::Unloaded; }),
                    m_modules.end());
    RebuildModuleIndex();
}

void ScriptModuleManager::RebuildModuleIndex() noexcept {
    m_idToIndex.clear();
    m_lastLookupId = 0;
    m_lastLookupIdx = 0;
    for (std::size_t i = 0; i < m_modules.size(); ++i) {
        m_idToIndex[m_modules[i].id] = i;
    }
}

ModuleRecord* ScriptModuleManager::FindById(std::uint64_t moduleId) noexcept {
    if (moduleId == 0) {
        return nullptr;
    }
    if (m_lastLookupId == moduleId && m_lastLookupIdx < m_modules.size() && m_modules[m_lastLookupIdx].id == moduleId) {
        return &m_modules[m_lastLookupIdx];
    }
    auto it = m_idToIndex.find(moduleId);
    if (it != m_idToIndex.end() && it->second < m_modules.size() && m_modules[it->second].id == moduleId) {
        m_lastLookupId = moduleId;
        m_lastLookupIdx = it->second;
        return &m_modules[it->second];
    }
    return nullptr;
}

const ModuleRecord* ScriptModuleManager::FindById(std::uint64_t moduleId) const noexcept {
    if (moduleId == 0) {
        return nullptr;
    }
    if (m_lastLookupId == moduleId && m_lastLookupIdx < m_modules.size() && m_modules[m_lastLookupIdx].id == moduleId) {
        return &m_modules[m_lastLookupIdx];
    }
    auto it = m_idToIndex.find(moduleId);
    if (it != m_idToIndex.end() && it->second < m_modules.size() && m_modules[it->second].id == moduleId) {
        m_lastLookupId = moduleId;
        m_lastLookupIdx = it->second;
        return &m_modules[it->second];
    }
    return nullptr;
}

ModuleRecord* ScriptModuleManager::FindActive(ModuleKind kind, const std::string& key) noexcept {
    for (ModuleRecord& rec : m_modules) {
        if (rec.kind != kind || rec.state != ModuleState::Active) {
            continue;
        }
        if (rec.logicalName == key || rec.relativePath == key) {
            return &rec;
        }
    }
    return nullptr;
}

std::string ScriptModuleManager::ExtractLogicalName(const std::string& relativePath) {
    const std::filesystem::path p(relativePath);
    return p.stem().string();
}

} // namespace hl::scripting
