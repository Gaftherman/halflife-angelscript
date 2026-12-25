#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "scripting/ScriptEngine.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptModuleManager.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptDispatchRegistry.h"
#include "scripting/hl1/ScriptEntVars.h"
#include "scripting/hl1/ScriptEntityRegistry.h"
#include "scripting/hl1/ScriptGameRulesRegistry.h"
#include "scripting/hl1/ScriptHookRegistry.h"
#include "scripting/hl1/ScriptScheduleRegistry.h"

namespace hl::scripting {

class IGoldSrcHost;

class ScriptRuntime {
public:
    ScriptRuntime() = default;
    ~ScriptRuntime() noexcept;

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    bool AttachHost(IGoldSrcHost& host);
    bool EnsureInitialized(std::string& outError);
    int Shutdown() noexcept;

    bool IsInitialized() const noexcept;
    bool IsMapSessionOpen() const noexcept;
    bool IsMapActivated() const noexcept;
    std::uint64_t GetMapEpoch() const noexcept;
    const std::uint64_t* GetMapEpochPtr() const noexcept {
        return &m_mapEpoch;
    }
    int GetLastRemainingRefs() const noexcept;
    std::uint32_t GetLastGcObjects() const noexcept;

    void OnWorldSpawnBegin();
    void OnWorldPrecache(bool fromSpawn);
    void OnWorldSpawnEnd();
    void OnEntitySpawn(int edictIndex);
    void OnEntityFreed(int edictIndex);
    void OnEntitySave(int edictIndex);
    void OnEntityRestoreBegin(int edictIndex);
    void OnEntityRestoreComplete(int edictIndex);
    void OnServerActivate(int edictCount, int clientMax);
    void OnStartFrame();
    bool OnClientConnect(int clientIndex, const char* name, const char* address);
    void OnClientPutInServer(int clientIndex);
    bool OnClientCommand(int clientIndex, const std::string& commandName);
    void OnClientDisconnect(int clientIndex);
    void OnServerDeactivate();

    bool LoadPlugin(const std::string& relativePath, std::string& outError);
    bool ReloadPlugin(const std::string& nameOrPath, std::string& outError);
    bool UnloadPlugin(const std::string& nameOrPath, std::string& outError);
    bool ReloadMapModule(std::string& outError);
    bool UnloadMapModule();
    bool ExecuteCommand(const std::string& commandName, CommandScope callerScope, int clientIndex,
                        std::string& outError);
    std::uint32_t RunGC(std::uint32_t maxPasses = 4);

    bool RegisterScriptHook(HookType type, asIScriptFunction* func);
    bool UnregisterScriptHook(HookType type, asIScriptFunction* func);
    bool RegisterScriptCommand(const std::string& name, CommandScope scope, asIScriptFunction* func);
    bool UnregisterScriptCommand(const std::string& name);

    int CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex, float damage,
                           int bitsDamageType);
    int DispatchZombieTakeDamage(int edictIndex, int inflictorIndex, int attackerIndex, float damage,
                                 int bitsDamageType, ZombieTakeDamageOrigFn origFn, void* selfPtr, void* inflictorPtr,
                                 void* attackerPtr);

    asIScriptObject* CreateEntityInstance(const std::string& classname, EntityHandle handle);
    asIScriptObject* CreateReplacedEntityInstance(const std::string& mapClassname, EntityHandle handle);
    asIScriptObject* GetEntityProxy(EntityHandle handle, bool wantPlayer);
    bool ApplyEntityKeyValue(EntityHandle handle, const std::string& key, const std::string& value,
                             std::string& outError);
    bool ReleaseEntityInstance(EntityHandle handle) noexcept;
    ScriptGlobalVars* GetGlobalVars() noexcept;

    EntityHandle MakeEntityHandle(int edictIndex) const noexcept;
    int ResolveEntityHandle(const EntityHandle& handle) const noexcept;
    bool IsHandleValid(const EntityHandle& handle) const noexcept;
    bool IsHandleFastMetaValid(const EntityHandle& handle) const noexcept {
        return m_host != nullptr && !handle.IsEmpty() && handle.edictIndex >= 0 &&
               static_cast<std::size_t>(handle.edictIndex) < m_slotGenerations.size() &&
               handle.GetMapEpoch() == m_mapEpoch &&
               handle.slotGeneration == m_slotGenerations[static_cast<std::size_t>(handle.edictIndex)];
    }
    const IGoldSrcHost::FastEntVarsOps* GetFastEntVarsOps() const noexcept {
        return m_fastEntVarsOps;
    }

    std::string FormatStatus() const;
    std::string FormatDispatchStatus() const;
    std::string FormatJitStatus() const;
    std::string FormatProfileReport() const;
    void ResetProfileSamples() noexcept;

    IGoldSrcHost& GetHost() noexcept;
    const IGoldSrcHost& GetHost() const noexcept;
    ScriptEngine& GetEngine() noexcept;
    ScriptContextPool& GetContextPool() noexcept;
    ScriptHookRegistry& GetHookRegistry() noexcept;
    ScriptModuleManager& GetModuleManager() noexcept;
    ScriptDispatchRegistry& GetDispatchRegistry() noexcept;
    ScriptEntityRegistry& GetEntityRegistry() noexcept;
    EntityFactoryHook& GetEntityReplacements() noexcept;
    ScriptScheduleRegistry& GetScheduleRegistry() noexcept;
    ScriptGameRulesRegistry& GetGameRulesRegistry() noexcept;
    ScriptJitManager& GetJitManager() noexcept;
    const ScriptContextPool& GetContextPool() const noexcept;
    const ScriptHookRegistry& GetHookRegistry() const noexcept;
    const ScriptModuleManager& GetModuleManager() const noexcept;
    const ScriptDispatchRegistry& GetDispatchRegistry() const noexcept;
    const ScriptEntityRegistry& GetEntityRegistry() const noexcept;
    const EntityFactoryHook& GetEntityReplacements() const noexcept;
    const ScriptScheduleRegistry& GetScheduleRegistry() const noexcept;
    const ScriptGameRulesRegistry& GetGameRulesRegistry() const noexcept;
    const ScriptJitManager& GetJitManager() const noexcept;

private:
    static void EngineMessageSink(const ScriptMessage& msg, void* userData) noexcept;
    static int RegistrarCallback(asIScriptEngine& engine, void* userData, std::string& outError) noexcept;

    void LoadPluginsFromManifest();
    void CleanupMapSessionIfOpen(const char* reason);
    void EnsureSlotGenerationsSized(int minCount);
    std::uint32_t GetSlotGeneration(int edictIndex) const noexcept;
    void DispatchSimpleHooks(HookType type);
    void DispatchEntityHooks(HookType type, int edictIndex);
    void DispatchClientHooks(HookType type, int clientIndex);
    void SyncBudgetFromHost() noexcept;

    IGoldSrcHost* m_host = nullptr;
    const IGoldSrcHost::FastEntVarsOps* m_fastEntVarsOps = nullptr;
    ScriptEngine m_engine;
    ScriptContextPool m_pool;
    ScriptHookRegistry m_hooks;
    ScriptDispatchRegistry m_dispatch;
    ScriptEntityRegistry m_entities;
    EntityFactoryHook m_entityReplacements;
    ScriptScheduleRegistry m_schedules;
    ScriptGameRulesRegistry m_gameRules;
    ScriptGlobalVars m_globalVars;
    ScriptJitManager m_jit;
    ScriptModuleManager m_modules;

    std::vector<std::uint32_t> m_slotGenerations;
    std::uint64_t m_mapEpoch = 0;
    bool m_initialized = false;
    bool m_pluginsLoaded = false;
    bool m_mapSessionOpen = false;
    bool m_mapActivated = false;
    int m_lastRemainingRefs = 0;
    std::uint32_t m_lastGcObjects = 0;
};

} // namespace hl::scripting
