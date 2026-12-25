#include "scripting/client/ClientScriptRuntime.h"
#include "scripting/client/IClientHost.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace hl::scripting::tests::client_runtime {

using hl::scripting::client::ClientScriptRuntime;
using hl::scripting::client::IClientHost;

struct DrawnText {
    int x = 0;
    int y = 0;
    std::string text;
};

class MockClientHost final : public IClientHost {
public:
    std::string gameDir;
    std::string mapName;
    float time = 12.5f;
    int width = 1280;
    int height = 720;
    bool enabled = true;
    int jitMode = 1;
    int budgetMs = 15;
    std::uint64_t budgetSteps = 250000;
    std::vector<std::string> logs;
    std::vector<std::string> errors;
    std::vector<DrawnText> drawn;
    int rectCount = 0;

    void LogInfo(const std::string& m) noexcept override {
        try {
            logs.push_back(m);
        } catch (...) {
        }
    }
    void LogWarning(const std::string& m) noexcept override {
        try {
            logs.push_back("WARN:" + m);
        } catch (...) {
        }
    }
    void LogError(const std::string& m) noexcept override {
        try {
            errors.push_back(m);
        } catch (...) {
        }
    }
    std::string GetGameDir() const override {
        return gameDir;
    }
    std::string GetMapName() const override {
        return mapName;
    }
    float GetTime() const noexcept override {
        return time;
    }
    int GetScreenWidth() const noexcept override {
        return width;
    }
    int GetScreenHeight() const noexcept override {
        return height;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return enabled;
    }
    int GetJitMode() const noexcept override {
        return jitMode;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
    }
    float GetCvarFloat(const std::string&) const noexcept override {
        return 1.0f;
    }
    std::string GetCvarString(const std::string& n) const override {
        return n == "hostname" ? "test" : "";
    }
    void ConsolePrint(const std::string& t) noexcept override {
        try {
            logs.push_back(t);
        } catch (...) {
        }
    }
    void PlaySound(const std::string&, float) noexcept override {}
    void DrawString(int x, int y, const std::string& t, int, int, int) noexcept override {
        try {
            drawn.push_back({x, y, t});
        } catch (...) {
        }
    }
    void FillRGBA(int, int, int, int, int, int, int, int) noexcept override {
        ++rectCount;
    }
};

void Check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

void WriteFile(const std::filesystem::path& p, const std::string& content) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out << content;
    out.close();
}

void TestDisabledMode(const std::filesystem::path& dir) {
    MockClientHost host;
    host.gameDir = dir.string();
    host.enabled = false;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "disabled EnsureInitialized returns true");
    Check(!rt.IsInitialized(), "disabled mode must not create VM");
    rt.OnVidInit();
    rt.OnMapChanged("c1a1b");
    rt.OnRedraw(1.0f, 0);
    Check(rt.Shutdown() == 0, "disabled shutdown remaining_refs == 0");
}

void TestMapDefsAndReload(const std::filesystem::path& dir, int jitMode) {
    WriteFile(dir / "scripts/client/plugins.json", R"({"plugins":["hud_plugin.as"]})");
    WriteFile(dir / "scripts/client/hud_plugin.as", R"(
void PluginInit() {
    ClientDefs::SetGlobalString("mod_tag", "hl1-as");
    ClientHooks::RegisterRedraw(ClientHookType::Redraw, OnRedraw);
    ClientHooks::RegisterFrame(ClientHookType::Frame, OnFrame);
    ClientCommands::Register("test_ping", OnPing);
}
void OnRedraw(float t, int intermission) {
    string label = ClientDefs::GetString("map_label", "default");
    int accent = ClientDefs::GetInt("hud_accent", 1);
    FillRGBA(8, 8, 120, 24, 0, 0, 0, 128);
    DrawString(12, 12, ClientDefs::GetString("mod_tag") + ":" + label + ":" + accent, 255, 220, 100);
}
void OnFrame(double dt) {
    if (dt < 0.0) {
        ConsolePrint("neg");
    }
}
void OnPing() {
    ConsolePrint("pong:" + ClientDefs::GetString("map_label", "none"));
}
)");
    WriteFile(dir / "scripts/client/maps/c1a1b.as", R"(
void MapInit() {
    ClientDefs::SetString("map_label", "unforeseen");
    ClientDefs::SetInt("hud_accent", 42);
}
)");
    WriteFile(dir / "scripts/client/maps/crossfire.as", R"(
void MapInit() {
    ClientDefs::SetString("map_label", "bunker");
    ClientDefs::SetInt("hud_accent", 99);
}
)");

    MockClientHost host;
    host.gameDir = dir.string();
    host.jitMode = jitMode;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), ("EnsureInitialized mode=" + std::to_string(jitMode) + " " + err).c_str());
    Check(rt.IsInitialized(), "runtime initialized");

    rt.OnMapChanged("c1a1b");
    rt.OnRedraw(1.0f, 0);
    Check(!host.drawn.empty(), "redraw emitted text on c1a1b");
    Check(host.drawn.back().text == "hl1-as:unforeseen:42", "c1a1b defs applied");
    Check(host.rectCount == 1, "FillRGBA called on c1a1b");

    Check(rt.ExecuteCommand("test_ping", err), ("ExecuteCommand failed: " + err).c_str());
    Check(!host.logs.empty() && host.logs.back() == "pong:unforeseen", "client command saw c1a1b def");

    rt.OnMapChanged("crossfire");
    Check(rt.GetDefs().GetString("mod_tag") == "hl1-as", "global def survived map change");
    rt.OnRedraw(2.0f, 0);
    Check(host.drawn.back().text == "hl1-as:bunker:99", "crossfire defs replaced c1a1b defs");

    rt.OnMapChanged("dm_no_script");
    rt.OnRedraw(3.0f, 0);
    Check(host.drawn.back().text == "hl1-as:default:1", "map-scoped defs cleared on map without script");

    rt.OnMapChanged("c1a1b");
    rt.GetDefs().SetString("map_label", "stale");
    rt.OnMapChanged("c1a1b", true);
    rt.OnRedraw(3.5f, 0);
    Check(host.drawn.back().text == "hl1-as:unforeseen:42", "forceReload reset same-map defs");

    rt.OnMapChanged("");
    rt.OnRedraw(3.7f, 0);
    Check(host.drawn.back().text == "hl1-as:default:1", "disconnect cleared map-scoped defs");

    rt.OnMapChanged("../../evil");
    Check(rt.GetCurrentMap().empty(), "traversal map name rejected");

    Check(rt.ReloadAll(err), ("ReloadAll failed: " + err).c_str());
    rt.OnMapChanged("c1a1b");
    rt.OnRedraw(4.0f, 0);
    Check(host.drawn.back().text == "hl1-as:unforeseen:42", "reload restored plugin and map script");

    const int refs = rt.Shutdown();
    Check(refs == 0, "remaining_refs == 0 after client shutdown");
}

void TestTimeoutRecovery(const std::filesystem::path& dir) {
    WriteFile(dir / "scripts/client/plugins.json", R"({"plugins":["spin.as"]})");
    WriteFile(dir / "scripts/client/spin.as", R"(
void PluginInit() {
    ClientCommands::Register("spin", OnSpin);
    ClientCommands::Register("ok", OnOk);
}
void OnSpin() {
    uint64 acc = 0;
    while (true) { acc++; }
}
void OnOk() {
    ConsolePrint("recovered");
}
)");

    MockClientHost host;
    host.gameDir = dir.string();
    host.jitMode = 1;
    host.budgetSteps = 50000;
    host.budgetMs = 50;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), "timeout test init");
    Check(!rt.ExecuteCommand("spin", err), "infinite loop must abort in SafeFast mode");
    Check(rt.ExecuteCommand("ok", err), ("recovery command must succeed: " + err).c_str());
    Check(!host.logs.empty() && host.logs.back() == "recovered", "recovery log present");
    Check(rt.Shutdown() == 0, "remaining_refs == 0 after timeout recovery");
}

void TestDeferredEnableAndSecurity(const std::filesystem::path& dir) {
    WriteFile(dir / "outside.as", "void Evil() {}");
    WriteFile(dir / "scripts/client/plugins.json", R"({"plugins":["sec.as"]})");
    WriteFile(dir / "scripts/client/sec.as", R"(
bool g_badHookRejected = false;
void BadSimple() {}
void PluginInit() {
    g_badHookRejected = !ClientHooks::Register(ClientHookType::Redraw, BadSimple);
    ClientCommands::Register("check_sec", OnCheck);
}
void OnCheck() {
    ConsolePrint(g_badHookRejected ? "sec_ok" : "sec_fail");
}
)");
    WriteFile(dir / "scripts/client/maps/c1a1b.as", R"(
void MapInit() {
    ClientDefs::SetString("map_label", "deferred_ok");
}
)");
    WriteFile(dir / "scripts/client/maps/bad_inc.as", "#include \"../../outside.as\"\nvoid MapInit() {}\n");

    MockClientHost host;
    host.gameDir = dir.string();
    host.enabled = false;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    rt.OnMapChanged("c1a1b");
    Check(!rt.IsInitialized(), "disabled OnMapChanged does not init VM");
    Check(rt.GetCurrentMap().empty(), "disabled OnMapChanged does not latch map name");

    host.enabled = true;
    rt.OnMapChanged("c1a1b");
    Check(rt.IsInitialized(), "deferred enable initialized VM");
    Check(rt.GetDefs().GetString("map_label") == "deferred_ok", "deferred enable loaded map script");
    Check(rt.ExecuteCommand("check_sec", err), ("check_sec failed: " + err).c_str());
    Check(!host.logs.empty() && host.logs.back() == "sec_ok", "mismatched hook signature rejected");

    rt.OnMapChanged("bad_inc");
    Check(!host.errors.empty(), "escaped #include reported error");
    Check(rt.Shutdown() == 0, "remaining_refs == 0 after security test");
}

void TestIncludeFallbackAndMetadata(const std::filesystem::path& dir) {
    WriteFile(dir / "scripts/client/shared_helper.as", "int SharedValue() { return 321; }\n");
    WriteFile(dir / "scripts/client/plugins.json", R"({"plugins":["meta_plugin.as"]})");
    WriteFile(dir / "scripts/client/meta_plugin.as", "[Hook(\"MapLoad\")]\n"
                                                     "void OnMetaMapLoad() { ConsolePrint(\"meta_map_load\"); }\n"
                                                     "[Command(\"meta_ping\")]\n"
                                                     "void OnMetaPing() { ConsolePrint(\"meta_ping_ok\"); }\n");
    WriteFile(dir / "scripts/client/maps/c1a0.as", "#include \"shared_helper.as\"\n"
                                                   "void MapInit() { ConsolePrint(\"inc_val=\" + SharedValue()); }\n");

    MockClientHost host;
    host.gameDir = dir.string();
    host.jitMode = 0;
    ClientScriptRuntime rt;
    rt.AttachHost(host);
    std::string err;
    Check(rt.EnsureInitialized(err), ("metadata client init failed: " + err).c_str());
    rt.OnMapChanged("c1a0");
    bool sawInclude = false;
    bool sawHook = false;
    for (const auto& l : host.logs) {
        if (l == "inc_val=321")
            sawInclude = true;
        if (l == "meta_map_load")
            sawHook = true;
    }
    Check(sawInclude, "ClientIncludeCallback fell back from maps/ to scripts/client/");
    Check(sawHook, "client [Hook(\"MapLoad\")] fired");
    Check(rt.ExecuteCommand("meta_ping", err), ("client [Command] failed: " + err).c_str());
    Check(!host.logs.empty() && host.logs.back() == "meta_ping_ok", "client [Command] ran");
    Check(rt.Shutdown() == 0, "remaining_refs == 0 after metadata test");
}

} // namespace hl::scripting::tests::client_runtime
using namespace hl::scripting::tests::client_runtime;

int main() {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "hl_client_runtime_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    TestDisabledMode(tmp / "disabled");
    TestMapDefsAndReload(tmp / "interp", 0);
    TestMapDefsAndReload(tmp / "safefast", 1);
    TestMapDefsAndReload(tmp / "maxperf", 2);
    TestTimeoutRecovery(tmp / "timeout");
    TestDeferredEnableAndSecurity(tmp / "security");
    TestIncludeFallbackAndMetadata(tmp / "meta_fallback");

    std::filesystem::remove_all(tmp, ec);
    std::cout << "[PASS] client_runtime_tests\n";
    return 0;
}
