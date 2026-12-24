#ifdef HL_ENABLE_CLIENT_SCRIPTING

#include <cstdint>
#include <cstring>
#include <string>

#include "scripting/client/ClientScriptRuntime.h"
#include "scripting/client/IClientHost.h"

#include "hud.h"
#include "cl_util.h"
#include "cvardef.h"
#include "client_script_bridge.h"

#ifdef FillRGBA
#undef FillRGBA
#endif
#ifdef PlaySound
#undef PlaySound
#endif

namespace {

cvar_t* g_clAsEnable = nullptr;
cvar_t* g_clAsJitMode = nullptr;
cvar_t* g_clAsBudgetMs = nullptr;
cvar_t* g_clAsBudgetSteps = nullptr;

std::string NormalizeMapName(const char* rawLevel) {
    if (rawLevel == nullptr || rawLevel[0] == '\0') {
        return "";
    }
    std::string s(rawLevel);
    if (s.rfind("maps/", 0) == 0 || s.rfind("maps\\", 0) == 0) {
        s.erase(0, 5);
    }
    const std::size_t dot = s.rfind(".bsp");
    if (dot != std::string::npos && dot + 4 == s.size()) {
        s.erase(dot);
    }
    return s;
}

class GoldSrcClientHost final : public hl::scripting::client::IClientHost {
public:
    void LogInfo(const std::string& message) noexcept override {
        ConsolePrint(message + "\n");
    }

    void LogWarning(const std::string& message) noexcept override {
        ConsolePrint("[WARN] " + message + "\n");
    }

    void LogError(const std::string& message) noexcept override {
        ConsolePrint("[ERR] " + message + "\n");
    }

    std::string GetGameDir() const override {
        const char* dir = gEngfuncs.pfnGetGameDirectory ? gEngfuncs.pfnGetGameDirectory() : nullptr;
        return dir != nullptr ? std::string(dir) : std::string("valve");
    }

    std::string GetMapName() const override {
        const char* lvl = gEngfuncs.pfnGetLevelName ? gEngfuncs.pfnGetLevelName() : nullptr;
        return NormalizeMapName(lvl);
    }

    float GetTime() const noexcept override {
        return gEngfuncs.GetClientTime ? gEngfuncs.GetClientTime() : 0.0f;
    }

    int GetScreenWidth() const noexcept override {
        SCREENINFO scr{};
        scr.iSize = sizeof(SCREENINFO);
        if (gEngfuncs.pfnGetScreenInfo && gEngfuncs.pfnGetScreenInfo(&scr)) {
            return scr.iWidth;
        }
        return 0;
    }

    int GetScreenHeight() const noexcept override {
        SCREENINFO scr{};
        scr.iSize = sizeof(SCREENINFO);
        if (gEngfuncs.pfnGetScreenInfo && gEngfuncs.pfnGetScreenInfo(&scr)) {
            return scr.iHeight;
        }
        return 0;
    }

    bool IsRuntimeEnabled() const noexcept override {
        return g_clAsEnable != nullptr && g_clAsEnable->value >= 0.5f;
    }

    int GetJitMode() const noexcept override {
        return g_clAsJitMode != nullptr ? static_cast<int>(g_clAsJitMode->value) : 1;
    }

    int GetBudgetMs() const noexcept override {
        return g_clAsBudgetMs != nullptr ? static_cast<int>(g_clAsBudgetMs->value) : 5;
    }

    std::uint64_t GetBudgetSteps() const noexcept override {
        if (g_clAsBudgetSteps == nullptr || g_clAsBudgetSteps->value < 1.0f) {
            return 100000;
        }
        return static_cast<std::uint64_t>(g_clAsBudgetSteps->value);
    }

    float GetCvarFloat(const std::string& name) const noexcept override {
        if (gEngfuncs.pfnGetCvarFloat == nullptr || name.empty()) {
            return 0.0f;
        }
        return gEngfuncs.pfnGetCvarFloat(const_cast<char*>(name.c_str()));
    }

    std::string GetCvarString(const std::string& name) const override {
        if (gEngfuncs.pfnGetCvarString == nullptr || name.empty()) {
            return "";
        }
        const char* val = gEngfuncs.pfnGetCvarString(const_cast<char*>(name.c_str()));
        return val != nullptr ? std::string(val) : std::string();
    }

    void ConsolePrint(const std::string& text) noexcept override {
        if (gEngfuncs.pfnConsolePrint != nullptr) {
            gEngfuncs.pfnConsolePrint(text.c_str());
        }
    }

    void PlaySound(const std::string& soundPath, float volume) noexcept override {
        if (gEngfuncs.pfnPlaySoundByName != nullptr && !soundPath.empty()) {
            gEngfuncs.pfnPlaySoundByName(const_cast<char*>(soundPath.c_str()), volume);
        }
    }

    void DrawString(int x, int y, const std::string& text, int r, int g, int b) noexcept override {
        if (gEngfuncs.pfnDrawString != nullptr && !text.empty()) {
            gEngfuncs.pfnDrawString(x, y, text.c_str(), r, g, b);
        }
    }

    void FillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) noexcept override {
        if (gEngfuncs.pfnFillRGBA != nullptr) {
            gEngfuncs.pfnFillRGBA(x, y, w, h, r, g, b, a);
        }
    }
};

GoldSrcClientHost g_clientHost;
hl::scripting::client::ClientScriptRuntime g_clientRuntime;
bool g_cvarsRegistered = false;

void CmdClAsStatus() {
    g_clientHost.ConsolePrint(g_clientRuntime.FormatStatus() + "\n");
}

void CmdClAsReload() {
    std::string err;
    if (!g_clientRuntime.ReloadAll(err)) {
        g_clientHost.LogError("[cl_as] reload failed: " + err);
    } else {
        g_clientHost.LogInfo("[cl_as] reload completed");
    }
}

void CmdClAsProfile() {
    if (gEngfuncs.Cmd_Argc && gEngfuncs.Cmd_Argc() >= 2 && gEngfuncs.Cmd_Argv) {
        const char* arg = gEngfuncs.Cmd_Argv(1);
        if (arg != nullptr && std::strcmp(arg, "reset") == 0) {
            g_clientRuntime.ResetProfileSamples();
            g_clientHost.ConsolePrint("[cl_as] profile samples reset\n");
            return;
        }
    }
    g_clientHost.ConsolePrint(g_clientRuntime.FormatProfileReport() + "\n");
}

void CmdClAsDefs() {
    g_clientHost.ConsolePrint(g_clientRuntime.GetDefs().FormatSummary() + "\n");
}

void CmdClAsCmd() {
    if (gEngfuncs.Cmd_Argc == nullptr || gEngfuncs.Cmd_Argv == nullptr || gEngfuncs.Cmd_Argc() < 2) {
        g_clientHost.ConsolePrint("[cl_as] usage: cl_as_cmd <command>\n");
        return;
    }
    const char* name = gEngfuncs.Cmd_Argv(1);
    if (name == nullptr || name[0] == '\0') {
        g_clientHost.ConsolePrint("[cl_as] usage: cl_as_cmd <command>\n");
        return;
    }
    std::string err;
    if (!g_clientRuntime.ExecuteCommand(name, err)) {
        g_clientHost.LogError("[cl_as] cmd failed: " + err);
    }
}

} // namespace

void HL_ClientScript_Initialize() {
    g_clientRuntime.AttachHost(g_clientHost);
    if (!g_cvarsRegistered && gEngfuncs.pfnRegisterVariable != nullptr) {
        g_cvarsRegistered = true;
        g_clAsEnable = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_enable"), const_cast<char*>("0"), 0);
        g_clAsJitMode = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_jit_mode"), const_cast<char*>("1"), 0);
        g_clAsBudgetMs = gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_budget_ms"), const_cast<char*>("5"), 0);
        g_clAsBudgetSteps =
            gEngfuncs.pfnRegisterVariable(const_cast<char*>("cl_as_budget_steps"), const_cast<char*>("100000"), 0);
        if (gEngfuncs.pfnAddCommand != nullptr) {
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_status"), CmdClAsStatus);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_reload"), CmdClAsReload);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_profile"), CmdClAsProfile);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_defs"), CmdClAsDefs);
            gEngfuncs.pfnAddCommand(const_cast<char*>("cl_as_cmd"), CmdClAsCmd);
        }
    }
}

void HL_ClientScript_HudInit() {
    std::string err;
    if (!g_clientRuntime.EnsureInitialized(err) && !err.empty()) {
        g_clientHost.LogError("[cl_as] HudInit failed: " + err);
    }
}

void HL_ClientScript_VidInit() {
    g_clientRuntime.OnVidInit();
    g_clientRuntime.OnMapChanged(g_clientHost.GetMapName(), true);
}

void HL_ClientScript_Redraw(float time, int intermission) {
    g_clientRuntime.OnRedraw(time, intermission);
}

void HL_ClientScript_Frame(double time) {
    const std::string map = g_clientHost.GetMapName();
    if (g_clientHost.IsRuntimeEnabled() && !g_clientRuntime.IsInitialized()) {
        std::string err;
        if (!g_clientRuntime.EnsureInitialized(err) && !err.empty()) {
            g_clientHost.LogError("[cl_as] Frame init failed: " + err);
        }
    }
    if (g_clientRuntime.IsInitialized() && map != g_clientRuntime.GetCurrentMap()) {
        g_clientRuntime.OnMapChanged(map);
    }
    g_clientRuntime.OnFrame(time);
}

void HL_ClientScript_Shutdown() {
    g_clientRuntime.Shutdown();
}

#endif
