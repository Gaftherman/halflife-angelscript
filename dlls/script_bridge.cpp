#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "script_bridge.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "scripting/runtime/IGoldSrcHost.h"
#include "scripting/runtime/ScriptRuntime.h"

namespace {

cvar_t g_cvarAsEnable = { const_cast<char*>("hl_as_enable"), const_cast<char*>("0"), FCVAR_SERVER };
cvar_t g_cvarAsTraceLifecycle = { const_cast<char*>("hl_as_trace_lifecycle"), const_cast<char*>("0"), FCVAR_SERVER };
cvar_t g_cvarAsBudgetMs = { const_cast<char*>("hl_as_budget_ms"), const_cast<char*>("10"), FCVAR_SERVER };
cvar_t g_cvarAsBudgetSteps = { const_cast<char*>("hl_as_budget_steps"), const_cast<char*>("250000"), FCVAR_SERVER };

bool g_cvarsRegistered = false;
bool g_firstFrameTraced = false;

bool ShouldTrace() {
    return g_cvarsRegistered && g_cvarAsTraceLifecycle.value != 0.0f;
}

void ServerPrintLine(const std::string& line) noexcept {
    if (g_engfuncs.pfnServerPrint == nullptr) {
        return;
    }
    if (!line.empty() && line.back() == '\n') {
        g_engfuncs.pfnServerPrint(line.c_str());
    } else {
        std::string withNl = line + "\n";
        g_engfuncs.pfnServerPrint(withNl.c_str());
    }
}

void TraceLog(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    buf[sizeof(buf) - 1] = '\0';
    if (g_engfuncs.pfnServerPrint != nullptr) {
        g_engfuncs.pfnServerPrint(buf);
    }
}

class GoldSrcHost final : public hl::scripting::IGoldSrcHost {
public:
    void LogInfo(const std::string& message) noexcept override {
        try { ServerPrintLine(message); } catch (...) {}
    }

    void LogWarning(const std::string& message) noexcept override {
        try { ServerPrintLine(message); } catch (...) {}
    }

    void LogError(const std::string& message) noexcept override {
        try { ServerPrintLine(message); } catch (...) {}
    }

    std::string GetGameDir() const override {
        if (g_engfuncs.pfnGetGameDir == nullptr) {
            return "valve";
        }
        char buf[512] = {};
        g_engfuncs.pfnGetGameDir(buf);
        buf[sizeof(buf) - 1] = '\0';
        return buf[0] != '\0' ? std::string(buf) : std::string("valve");
    }

    std::string GetMapName() const override {
        if (gpGlobals == nullptr || gpGlobals->mapname == 0) {
            return "";
        }
        const char* s = STRING(gpGlobals->mapname);
        return s != nullptr ? std::string(s) : std::string();
    }

    float GetTime() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->time : 0.0f;
    }

    int GetMaxEntities() const noexcept override {
        return gpGlobals != nullptr ? gpGlobals->maxEntities : 0;
    }

    bool IsRuntimeEnabled() const noexcept override {
        return g_cvarsRegistered && g_cvarAsEnable.value != 0.0f;
    }

    int GetBudgetMs() const noexcept override {
        const int ms = static_cast<int>(g_cvarAsBudgetMs.value);
        return ms >= 1 ? ms : 1;
    }

    std::uint64_t GetBudgetSteps() const noexcept override {
        const double steps = static_cast<double>(g_cvarAsBudgetSteps.value);
        return steps >= 100.0 ? static_cast<std::uint64_t>(steps) : 100u;
    }

    bool IsEdictSlotLive(int index) const noexcept override {
        if (index < 0 || index >= GetMaxEntities() || g_engfuncs.pfnPEntityOfEntIndex == nullptr) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr && !ent->free;
    }

    int GetEdictSerial(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr ? ent->serialnumber : 0;
    }

    std::string GetEntityClassname(int index) const override {
        if (!IsEdictSlotLive(index)) {
            return "";
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr || ent->v.classname == 0) {
            return "";
        }
        const char* s = STRING(ent->v.classname);
        return s != nullptr ? std::string(s) : std::string();
    }

    std::string GetEntityTargetname(int index) const override {
        if (!IsEdictSlotLive(index)) {
            return "";
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr || ent->v.targetname == 0) {
            return "";
        }
        const char* s = STRING(ent->v.targetname);
        return s != nullptr ? std::string(s) : std::string();
    }

    hl::scripting::Vec3Value GetEntityOrigin(int index) const noexcept override {
        hl::scripting::Vec3Value out{};
        if (!IsEdictSlotLive(index)) {
            return out;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent != nullptr) {
            out.x = ent->v.origin.x;
            out.y = ent->v.origin.y;
            out.z = ent->v.origin.z;
        }
        return out;
    }

    float GetEntityHealth(int index) const noexcept override {
        if (!IsEdictSlotLive(index)) {
            return 0.0f;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        return ent != nullptr ? ent->v.health : 0.0f;
    }

    bool SetEntityHealth(int index, float health) noexcept override {
        if (!IsEdictSlotLive(index)) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr) {
            return false;
        }
        ent->v.health = health;
        return true;
    }

    int CreateNamedEntity(const std::string& classname) override {
        if (classname.empty() || g_engfuncs.pfnAllocString == nullptr || g_engfuncs.pfnCreateNamedEntity == nullptr) {
            return -1;
        }
        const int isz = g_engfuncs.pfnAllocString(classname.c_str());
        edict_t* ent = g_engfuncs.pfnCreateNamedEntity(isz);
        if (ent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
            return -1;
        }
        return g_engfuncs.pfnIndexOfEdict(ent);
    }

    bool RemoveEntity(int index) noexcept override {
        if (index <= 0 || !IsEdictSlotLive(index) || g_engfuncs.pfnRemoveEntity == nullptr) {
            return false;
        }
        edict_t* ent = g_engfuncs.pfnPEntityOfEntIndex(index);
        if (ent == nullptr) {
            return false;
        }
        g_engfuncs.pfnRemoveEntity(ent);
        return true;
    }

    int FindEntityByClassname(int startIndex, const std::string& classname) const override {
        if (classname.empty() || g_engfuncs.pfnFindEntityByString == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
            return -1;
        }
        edict_t* startEnt = nullptr;
        if (startIndex >= 0 && g_engfuncs.pfnPEntityOfEntIndex != nullptr) {
            startEnt = g_engfuncs.pfnPEntityOfEntIndex(startIndex);
        }
        edict_t* found = g_engfuncs.pfnFindEntityByString(startEnt, "classname", classname.c_str());
        if (FNullEnt(found) || found->free) {
            return -1;
        }
        return g_engfuncs.pfnIndexOfEdict(found);
    }

    void ClientPrint(int clientIndex, const std::string& message) noexcept override {
        if (clientIndex <= 0 || g_engfuncs.pfnPEntityOfEntIndex == nullptr || g_engfuncs.pfnClientPrintf == nullptr) {
            return;
        }
        edict_t* client = g_engfuncs.pfnPEntityOfEntIndex(clientIndex);
        if (client != nullptr && !client->free) {
            g_engfuncs.pfnClientPrintf(client, print_console, message.c_str());
        }
    }
};

GoldSrcHost g_host;
hl::scripting::ScriptRuntime g_runtime;

void EnsureRuntimeInitFromCommand() {
    std::string err;
    if (!g_runtime.EnsureInitialized(err) && !err.empty()) {
        ServerPrintLine("[hl_as] init error: " + err);
    }
}

void Cmd_AsStatus() {
    ServerPrintLine(g_runtime.FormatStatus());
}

void Cmd_AsCmd() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr) {
        return;
    }
    const int argc = g_engfuncs.pfnCmd_Argc();
    if (argc < 2) {
        ServerPrintLine("[hl_as] usage: as_cmd <command> [clientIndex]");
        return;
    }
    const char* name = g_engfuncs.pfnCmd_Argv(1);
    const int clientIndex = argc >= 3 ? std::atoi(g_engfuncs.pfnCmd_Argv(2)) : 0;
    EnsureRuntimeInitFromCommand();
    std::string err;
    if (!g_runtime.ExecuteCommand(name != nullptr ? name : "", hl::scripting::CommandScope::ServerOnly, clientIndex, err)) {
        ServerPrintLine("[hl_as] as_cmd failed: " + err);
    }
}

void Cmd_AsPluginLoad() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_load <relativePath>");
        return;
    }
    const char* path = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.LoadPlugin(path != nullptr ? path : "", err)) {
        ServerPrintLine(std::string("[hl_as] loaded plugin: ") + (path != nullptr ? path : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_load failed: " + err);
    }
}

void Cmd_AsPluginUnload() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_unload <nameOrPath>");
        return;
    }
    const char* key = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.UnloadPlugin(key != nullptr ? key : "", err)) {
        ServerPrintLine(std::string("[hl_as] unloaded plugin: ") + (key != nullptr ? key : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_unload failed: " + err);
    }
}

void Cmd_AsPluginReload() {
    if (g_engfuncs.pfnCmd_Argc == nullptr || g_engfuncs.pfnCmd_Argv == nullptr || g_engfuncs.pfnCmd_Argc() < 2) {
        ServerPrintLine("[hl_as] usage: as_plugin_reload <nameOrPath>");
        return;
    }
    const char* key = g_engfuncs.pfnCmd_Argv(1);
    std::string err;
    if (g_runtime.ReloadPlugin(key != nullptr ? key : "", err)) {
        ServerPrintLine(std::string("[hl_as] reloaded plugin: ") + (key != nullptr ? key : ""));
    } else {
        ServerPrintLine("[hl_as] as_plugin_reload failed: " + err);
    }
}

void Cmd_AsMapReload() {
    std::string err;
    if (g_runtime.ReloadMapModule(err)) {
        ServerPrintLine("[hl_as] reloaded map module");
    } else {
        ServerPrintLine("[hl_as] as_map_reload failed: " + err);
    }
}

void Cmd_AsMapUnload() {
    if (g_runtime.UnloadMapModule()) {
        ServerPrintLine("[hl_as] unloaded map module");
    } else {
        ServerPrintLine("[hl_as] no active map module to unload");
    }
}

void Cmd_AsGc() {
    std::uint32_t passes = 4;
    if (g_engfuncs.pfnCmd_Argc != nullptr && g_engfuncs.pfnCmd_Argv != nullptr && g_engfuncs.pfnCmd_Argc() >= 2) {
        const int parsed = std::atoi(g_engfuncs.pfnCmd_Argv(1));
        if (parsed >= 1) {
            passes = static_cast<std::uint32_t>(parsed);
        }
    }
    const std::uint32_t remaining = g_runtime.RunGC(passes);
    TraceLog("[hl_as] gc passes=%u remaining=%u\n", passes, remaining);
}

}

void HL_Script_GiveFnptrsToDll() {
    g_runtime.AttachHost(g_host);
}

void HL_Script_GetEntityAPI2() {
}

void HL_Script_GetNewDLLFunctions() {
}

void HL_Script_GameDLLInit() {
    g_runtime.AttachHost(g_host);
    if (!g_cvarsRegistered) {
        CVAR_REGISTER(&g_cvarAsEnable);
        CVAR_REGISTER(&g_cvarAsTraceLifecycle);
        CVAR_REGISTER(&g_cvarAsBudgetMs);
        CVAR_REGISTER(&g_cvarAsBudgetSteps);
        g_cvarsRegistered = true;
    }

    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_status"), Cmd_AsStatus);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_cmd"), Cmd_AsCmd);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_load"), Cmd_AsPluginLoad);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_unload"), Cmd_AsPluginUnload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_plugin_reload"), Cmd_AsPluginReload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_map_reload"), Cmd_AsMapReload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_map_unload"), Cmd_AsMapUnload);
    g_engfuncs.pfnAddServerCommand(const_cast<char*>("as_gc"), Cmd_AsGc);

    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] GameDLLInit enabled=%d budget_ms=%.0f budget_steps=%.0f\n",
            g_cvarAsEnable.value != 0.0f ? 1 : 0,
            g_cvarAsBudgetMs.value,
            g_cvarAsBudgetSteps.value);
    }
}

void HL_Script_OnWorldSpawnBegin() {
    g_firstFrameTraced = false;
    g_runtime.OnWorldSpawnBegin();
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldSpawnBegin map=%s map_epoch=%llu enabled=%d vm=%s\n",
            g_host.GetMapName().c_str(),
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()),
            g_host.IsRuntimeEnabled() ? 1 : 0,
            g_runtime.IsInitialized() ? "ready" : "none");
    }
}

void HL_Script_OnWorldPrecache(bool fromSpawn) {
    g_runtime.OnWorldPrecache(fromSpawn);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldPrecache from_spawn=%d map=%s map_epoch=%llu\n",
            fromSpawn ? 1 : 0,
            g_host.GetMapName().c_str(),
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

void HL_Script_OnWorldSpawnEnd() {
    g_runtime.OnWorldSpawnEnd();
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] WorldSpawnEnd map_epoch=%llu\n",
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
}

void HL_Script_OnEntitySpawn(edict_t* pent) {
    if (pent == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    g_runtime.OnEntitySpawn(g_engfuncs.pfnIndexOfEdict(pent));
}

void HL_Script_OnServerActivate(edict_t* pEdictList, int edictCount, int clientMax) {
    (void)pEdictList;
    g_runtime.OnServerActivate(edictCount, clientMax);
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ServerActivate map=%s map_epoch=%llu edicts=%d clients=%d vm=%s\n",
            g_host.GetMapName().c_str(),
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()),
            edictCount,
            clientMax,
            g_runtime.IsInitialized() ? "ready" : "none");
    }
}

void HL_Script_OnStartFrame() {
    if (!g_firstFrameTraced) {
        g_firstFrameTraced = true;
        if (ShouldTrace()) {
            TraceLog("[hl_as][trace] StartFrame(first) map_epoch=%llu time=%.3f\n",
                static_cast<unsigned long long>(g_runtime.GetMapEpoch()),
                g_host.GetTime());
        }
    }
    g_runtime.OnStartFrame();
}

bool HL_Script_OnClientConnect(edict_t* pEntity, const char* pszName, const char* pszAddress) {
    const int idx = (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
        ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientConnect index=%d name=%s map_epoch=%llu\n",
            idx,
            pszName != nullptr ? pszName : "",
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    return g_runtime.OnClientConnect(idx, pszName, pszAddress);
}

void HL_Script_OnClientPutInServer(edict_t* pEntity) {
    const int idx = (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
        ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientPutInServer index=%d map_epoch=%llu\n",
            idx,
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnClientPutInServer(idx);
}

bool HL_Script_OnClientCommand(edict_t* pEntity) {
    if (g_engfuncs.pfnCmd_Argv == nullptr) {
        return false;
    }
    const char* rawCmd = g_engfuncs.pfnCmd_Argv(0);
    if (rawCmd == nullptr || rawCmd[0] == '\0') {
        return false;
    }
    if (std::strncmp(rawCmd, "as_", 3) == 0) {
        return false;
    }
    const int idx = (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
        ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    return g_runtime.OnClientCommand(idx, rawCmd);
}

void HL_Script_OnClientDisconnect(edict_t* pEntity) {
    const int idx = (pEntity != nullptr && g_engfuncs.pfnIndexOfEdict != nullptr)
        ? g_engfuncs.pfnIndexOfEdict(pEntity) : -1;
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ClientDisconnect index=%d map_epoch=%llu\n",
            idx,
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnClientDisconnect(idx);
}

void HL_Script_OnServerDeactivate() {
    if (ShouldTrace()) {
        TraceLog("[hl_as][trace] ServerDeactivate map_epoch=%llu\n",
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()));
    }
    g_runtime.OnServerDeactivate();
}

void HL_Script_OnFreeEntPrivateData(edict_t* pEnt) {
    if (pEnt == nullptr || g_engfuncs.pfnIndexOfEdict == nullptr) {
        return;
    }
    g_runtime.OnEntityFreed(g_engfuncs.pfnIndexOfEdict(pEnt));
}

void HL_Script_OnGameShutdown() {
    const int remainingRefs = g_runtime.Shutdown();
    if (ShouldTrace() || remainingRefs != 0) {
        TraceLog("[hl_as][trace] GameShutdown map_epoch=%llu remaining_refs=%d\n",
            static_cast<unsigned long long>(g_runtime.GetMapEpoch()),
            remainingRefs);
    }
}
