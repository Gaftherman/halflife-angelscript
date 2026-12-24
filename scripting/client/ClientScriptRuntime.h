#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "scripting/ScriptEngine.h"
#include "scripting/client/ClientDefsStore.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting::client {

class IClientHost;

enum class ClientHookType { VidInit = 0, MapLoad = 1, Redraw = 2, Frame = 3, Shutdown = 4 };

struct ClientHookEntry {
    std::uint64_t moduleId = 0;
    asIScriptFunction* func = nullptr;
};

struct ClientCommandEntry {
    std::uint64_t moduleId = 0;
    std::string name;
    asIScriptFunction* func = nullptr;
};

struct ClientModuleRecord {
    std::uint64_t id = 0;
    std::string logicalName;
    std::string asModuleName;
    std::string path;
    bool isMapModule = false;
};

class ClientScriptRuntime {
public:
    ClientScriptRuntime();
    ~ClientScriptRuntime() noexcept;

    ClientScriptRuntime(const ClientScriptRuntime&) = delete;
    ClientScriptRuntime& operator=(const ClientScriptRuntime&) = delete;

    void AttachHost(IClientHost& host);
    bool EnsureInitialized(std::string& outError);
    int Shutdown() noexcept;

    void OnVidInit();
    void OnMapChanged(const std::string& mapName, bool forceReload = false);
    void OnRedraw(float time, int intermission);
    void OnFrame(double time);
    bool ReloadAll(std::string& outError);
    bool ExecuteCommand(const std::string& name, std::string& outError);

    bool RegisterHook(ClientHookType type, asIScriptFunction* func);
    bool RegisterCommand(const std::string& name, asIScriptFunction* func);

    bool IsInitialized() const noexcept;
    const std::string& GetCurrentMap() const noexcept;
    int GetLastRemainingRefs() const noexcept;

    ClientDefsStore& GetDefs() noexcept;
    const ClientDefsStore& GetDefs() const noexcept;
    IClientHost& GetHost() noexcept;
    const IClientHost& GetHost() const noexcept;
    ScriptJitManager& GetJitManager() noexcept;
    const ScriptContextPool& GetContextPool() const noexcept;

    std::string FormatStatus() const;
    std::string FormatProfileReport() const;
    void ResetProfileSamples() noexcept;

private:
    class HostAdapter;

    static void EngineMessageSink(const ScriptMessage& msg, void* userData) noexcept;
    static int RegistrarCallback(asIScriptEngine& engine, void* userData, std::string& outError) noexcept;

    void LoadPersistentPlugins();
    bool LoadMapScript(const std::string& mapName, std::string& outError);
    void UnloadMapScript();
    bool LoadScriptFile(const std::string& logicalName, const std::string& absPath, bool isMapModule,
                        std::string& outError);
    void RemoveHooksAndCommandsForModule(std::uint64_t moduleId) noexcept;
    void DispatchSimpleHook(ClientHookType type);
    void DispatchRedrawHook(float time, int intermission);
    void DispatchFrameHook(double time);
    void SyncBudgetFromHost() noexcept;

    IClientHost* m_host = nullptr;
    std::unique_ptr<HostAdapter> m_hostAdapter;
    ScriptEngine m_engine;
    ScriptContextPool m_pool;
    ScriptJitManager m_jit;
    ClientDefsStore m_defs;

    std::vector<ClientModuleRecord> m_modules;
    std::vector<std::vector<ClientHookEntry>> m_hooks;
    std::vector<ClientCommandEntry> m_commands;

    std::uint64_t m_nextModuleId = 1;
    std::string m_currentMap;
    bool m_initialized = false;
    bool m_pluginsLoaded = false;
    int m_lastRemainingRefs = 0;
};

} // namespace hl::scripting::client
