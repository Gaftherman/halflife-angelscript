#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <angelscript.h>

#include "scripting/core/ScriptContextPool.h"
#include "scripting/hl1/ScriptHookRegistry.h"

namespace hl::scripting {

class IGoldSrcHost;
class ScriptDispatchRegistry;
class ScriptEntityRegistry;
class ScriptJitManager;
class EntityFactoryHook;
class ScriptScheduleRegistry;
class ScriptGameRulesRegistry;

enum class ModuleKind { Plugin, Map };

enum class ModuleState { Loading, Active, Unloading, Unloaded };

struct ModuleRecord {
    std::uint64_t id = 0;
    std::string logicalName;
    std::string asModuleName;
    std::string relativePath;
    std::string resolvedPath;
    ModuleKind kind = ModuleKind::Plugin;
    ModuleState state = ModuleState::Loading;
    asIScriptModule* asModule = nullptr;
    std::size_t activeInvocations = 0;
};

class ScriptModuleManager {
public:
    bool Attach(asIScriptEngine& engine, IGoldSrcHost& host, ScriptContextPool& pool, ScriptHookRegistry& registry,
                ScriptDispatchRegistry* dispatchRegistry = nullptr, ScriptEntityRegistry* entityRegistry = nullptr,
                ScriptJitManager* jitManager = nullptr, EntityFactoryHook* entityReplacements = nullptr,
                ScriptScheduleRegistry* schedules = nullptr, ScriptGameRulesRegistry* gameRules = nullptr);

    bool LoadBaseModule(std::string& outError);
    void UnloadBaseModule();
    bool HasBaseModule() const noexcept;

    std::vector<std::string> ReadPluginManifest(const std::string& gameDir) const;

    bool LoadPlugin(const std::string& relativePath, std::string& outError);
    bool ReloadPlugin(const std::string& logicalOrPath, std::string& outError);
    bool UnloadPlugin(const std::string& logicalOrPath, std::string& outError);

    bool LoadMapModule(const std::string& mapName, std::string& outError);
    bool ReloadMapModule(std::string& outError);
    bool UnloadMapModule();

    bool RequestUnloadById(std::uint64_t moduleId);
    void UnloadAll();

    void EnterModuleInvocation(std::uint64_t moduleId) noexcept;
    void ExitModuleInvocation(std::uint64_t moduleId) noexcept;
    void FlushPendingUnloads();
    bool HasPendingUnloads() const noexcept {
        return !m_pendingUnloads.empty();
    }

    bool IsModuleCallable(std::uint64_t moduleId) const noexcept;
    bool IsAnyInvocationActive() const noexcept;
    std::string GetModuleName(std::uint64_t moduleId) const;
    asIScriptModule* GetModuleById(std::uint64_t moduleId) const noexcept;
    std::string GetActiveMapModuleName() const;
    std::size_t GetPluginCount() const noexcept;
    std::vector<std::string> GetLoadedPluginNames() const;

    static bool ResolveSafeScriptPath(const std::string& scriptsRoot, const std::string& requestedPath,
                                      const std::string& currentSection, std::string& outResolvedPath,
                                      std::string& outError);

private:
    bool LoadModuleInternal(const std::string& logicalName, const std::string& relativePath, ModuleKind kind,
                            std::uint64_t replaceModuleId, std::string& outError);

    void FinalizeUnload(std::uint64_t moduleId);
    void RebuildModuleIndex() noexcept;
    ModuleRecord* FindById(std::uint64_t moduleId) noexcept;
    const ModuleRecord* FindById(std::uint64_t moduleId) const noexcept;
    ModuleRecord* FindActive(ModuleKind kind, const std::string& key) noexcept;
    static std::string ExtractLogicalName(const std::string& relativePath);

    asIScriptEngine* m_engine = nullptr;
    IGoldSrcHost* m_host = nullptr;
    ScriptContextPool* m_pool = nullptr;
    ScriptHookRegistry* m_registry = nullptr;
    ScriptDispatchRegistry* m_dispatch = nullptr;
    ScriptEntityRegistry* m_entities = nullptr;
    ScriptJitManager* m_jit = nullptr;
    EntityFactoryHook* m_entityReplacements = nullptr;
    ScriptScheduleRegistry* m_schedules = nullptr;
    ScriptGameRulesRegistry* m_gameRules = nullptr;
    std::uint64_t m_nextModuleId = 1;
    std::string m_currentMapName;
    bool m_baseModuleLoaded = false;
    std::vector<ModuleRecord> m_modules;
    std::unordered_map<std::uint64_t, std::size_t> m_idToIndex;
    mutable std::uint64_t m_lastLookupId = 0;
    mutable std::size_t m_lastLookupIdx = 0;
    std::vector<std::uint64_t> m_pendingUnloads;
};

} // namespace hl::scripting
