#pragma once

#include <bitset>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "scripting/ScriptEngine.h"
#include "scripting/client/ClientDefsStore.h"
#include "scripting/client/ClientMsgReader.h"
#include "scripting/client/IClientHost.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/hl1/IGoldSrcHost.h"

namespace hl::scripting::client {

enum class ClientHookType {
    VidInit = 0,
    MapLoad = 1,
    Redraw = 2,
    Frame = 3,
    Shutdown = 4,
    CalcRefdef = 5,
    CreateMove = 6,
    AddEntity = 7,
    KeyEvent = 8,
    Count = 9
};

enum class HudElementId : int {
#define HL_HUD_ELEM(enumName, memberName) enumName,
#include "scripting/client/hl1_hud_elements.def"
    Count
};

struct ClientHookEntry {
    std::uint64_t moduleId = 0;
    asIScriptFunction* func = nullptr;
#ifdef HL_ENABLE_JIT
    jit::PreparedFastCall prep;
#endif
};

struct ClientCommandEntry {
    std::uint64_t moduleId = 0;
    std::string name;
    asIScriptFunction* func = nullptr;
};

struct ClientNamedHookEntry {
    std::uint64_t moduleId = 0;
    std::string name;
    asIScriptFunction* func = nullptr;
};

struct ReplacedHudEntry {
    std::uint64_t moduleId = 0;
    HudElementId id = HudElementId::Health;
    std::string name;
    asIScriptObject* instance = nullptr;
    asIScriptFunction* fnInit = nullptr;
    asIScriptFunction* fnVidInit = nullptr;
    asIScriptFunction* fnDraw = nullptr;
    asIScriptFunction* fnThink = nullptr;
    asIScriptFunction* fnReset = nullptr;
#ifdef HL_ENABLE_JIT
    jit::PreparedFastCall prepThink;
    jit::PreparedFastCall prepDraw;
#endif
};

struct ClientModuleRecord {
    std::uint64_t id = 0;
    std::string logicalName;
    std::string asModuleName;
    std::string path;
    bool isMapModule = false;
};

class ClientRefParamsProxy {
public:
    ClientRefParamsProxy() = default;
    void AddRef() noexcept {
        ++m_refCount;
    }
    void Release() noexcept {
        if (--m_refCount == 0)
            delete this;
    }
    bool HasUniqueRef() const noexcept {
        return m_refCount == 1;
    }
    void Bind(ClientRefParams* p) noexcept {
        m_ptr = p;
    }
    ClientRefParams* Ptr() const noexcept {
        return m_ptr;
    }

private:
    ~ClientRefParamsProxy() = default;
    int m_refCount = 1;
    ClientRefParams* m_ptr = nullptr;
};

class ClientUserCmdProxy {
public:
    ClientUserCmdProxy() = default;
    void AddRef() noexcept {
        ++m_refCount;
    }
    void Release() noexcept {
        if (--m_refCount == 0)
            delete this;
    }
    bool HasUniqueRef() const noexcept {
        return m_refCount == 1;
    }
    void Bind(ClientUserCmd* p) noexcept {
        m_ptr = p;
    }
    ClientUserCmd* Ptr() const noexcept {
        return m_ptr;
    }

private:
    ~ClientUserCmdProxy() = default;
    int m_refCount = 1;
    ClientUserCmd* m_ptr = nullptr;
};

class ClientEntityProxy {
public:
    ClientEntityProxy() = default;
    void AddRef() noexcept {
        ++m_refCount;
    }
    void Release() noexcept {
        if (--m_refCount == 0)
            delete this;
    }
    bool HasUniqueRef() const noexcept {
        return m_refCount == 1;
    }
    void Bind(ClientEntityView* p) noexcept {
        m_ptr = p;
    }
    ClientEntityView* Ptr() const noexcept {
        return m_ptr;
    }

private:
    ~ClientEntityProxy() = default;
    int m_refCount = 1;
    ClientEntityView* m_ptr = nullptr;
};

class ClientScriptRuntime {
public:
    ClientScriptRuntime();
    ~ClientScriptRuntime() noexcept;

    ClientScriptRuntime(const ClientScriptRuntime&) = delete;
    ClientScriptRuntime& operator=(const ClientScriptRuntime&) = delete;

    void AttachHost(IClientHost& host);
    void SetAutoLoadPlugins(bool enabled) noexcept {
        m_autoLoadPlugins = enabled;
    }
    bool EnsureInitialized(std::string& outError);
    int Shutdown() noexcept;

    void OnVidInit();
    void OnMapChanged(const std::string& mapName, bool forceReload = false);
    void OnHudThink();
    void OnHudReset();
    void OnRedraw(float time, int intermission);
    void OnFrame(double time);
    void OnCalcRefdef(ClientRefParams& params);
    void OnCreateMove(float frametime, ClientUserCmd& cmd, int active);
    int OnAddEntity(int type, ClientEntityView& ent, const std::string& modelName);
    int OnKeyEvent(int down, int keynum, const std::string& binding);
    int DispatchUserMessage(const std::string& name, const void* buf, int size);
    bool DispatchEvent(const std::string& name, const ClientEventArgs& args);
    bool HasEventHandler(const std::string& name) const noexcept;
    bool IsHudElementReplaced(HudElementId id) const noexcept;

    bool ReloadAll(std::string& outError);
    bool ExecuteCommand(const std::string& name, std::string& outError);

    bool RegisterHook(ClientHookType type, asIScriptFunction* func);
    bool RegisterCommand(const std::string& name, asIScriptFunction* func);
    bool RegisterMessageHook(const std::string& name, asIScriptFunction* func);
    bool RegisterEventHook(const std::string& name, asIScriptFunction* func);

    bool NotifyTriBegin() noexcept;
    bool NotifyTriEnd() noexcept;
    void NotifyPushPmStates() noexcept {
        ++m_pmStatesDepth;
    }
    bool NotifyPopPmStates() noexcept;

    bool IsInitialized() const noexcept;
    const std::string& GetCurrentMap() const noexcept;
    int GetLastRemainingRefs() const noexcept;

    ClientMsgReader& GetMsgReader() noexcept {
        return m_msgReader;
    }
    ClientDefsStore& GetDefs() noexcept;
    const ClientDefsStore& GetDefs() const noexcept;
    IClientHost& GetHost() noexcept;
    const IClientHost& GetHost() const noexcept;
    ScriptEngine& GetEngine() noexcept {
        return m_engine;
    }
    ScriptContextPool& GetContextPool() noexcept {
        return m_pool;
    }
    const ScriptContextPool& GetContextPool() const noexcept;
    ScriptJitManager& GetJitManager() noexcept;

    std::string FormatStatus() const;
    std::string FormatJitStatus() const;
    std::string FormatProfileReport() const;
    void ResetProfileSamples() noexcept;

    static bool ParseHudElementId(const std::string& name, HudElementId& outId) noexcept;

private:
    class HostAdapter;
    struct GuardScope;
    struct DispatchDepthGuard;

    void FlushDeferredRemovals() noexcept;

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
    void DispatchHudElementsVidInit();
    void DispatchHudElementsThink();
    void DispatchHudElementsReset();
    void DispatchHudElementsDraw(float time);
    void CleanupOpenGuards() noexcept;
    void SyncBudgetFromHost() noexcept;

    IClientHost* m_host = nullptr;
    std::unique_ptr<HostAdapter> m_hostAdapter;
    ScriptEngine m_engine;
    ScriptContextPool m_pool;
    ScriptJitManager m_jit;
    ClientDefsStore m_defs;
    ClientMsgReader m_msgReader;

    std::vector<ClientModuleRecord> m_modules;
    std::vector<std::vector<ClientHookEntry>> m_hooks;
    std::vector<ClientCommandEntry> m_commands;
    std::vector<ClientNamedHookEntry> m_msgHooks;
    std::vector<ClientNamedHookEntry> m_eventHooks;
    std::vector<ReplacedHudEntry> m_replacedHud;
    std::bitset<64> m_replacedHudMask;
    std::size_t m_dispatchDepth = 0;
    bool m_compactPending = false;
    std::vector<asIScriptFunction*> m_deferredFuncReleases;
    std::vector<asIScriptObject*> m_deferredObjReleases;

    ClientRefParamsProxy* m_refParamsProxy = nullptr;
    ClientUserCmdProxy* m_userCmdProxy = nullptr;
    ClientEntityProxy* m_entityProxy = nullptr;

    int m_triInBegin = 0;
    int m_triFloor = 0;
    int m_pmStatesDepth = 0;
    int m_pmFloor = 0;

    std::uint64_t m_nextModuleId = 1;
    std::string m_currentMap;
    bool m_initialized = false;
    bool m_autoLoadPlugins = true;
    bool m_pluginsLoaded = false;
    int m_lastRemainingRefs = 0;
};

} // namespace hl::scripting::client
