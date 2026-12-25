void PluginInit() {
    ClientDefs::SetGlobalString("mod_title", "Half-Life AngelScript");
    ClientHooks::Register(ClientHookType::VidInit, OnVidInit);
    ClientHooks::RegisterRedraw(ClientHookType::Redraw, OnRedraw);
    ClientCommands::Register("hl_as_hud_info", OnHudInfo);
    Log::Info("example_hud loaded");
}

void OnVidInit() {
    Log::Info("example_hud vidinit " + ScreenWidth + "x" + ScreenHeight);
}

void OnRedraw(float time, int intermission) {
    if (intermission != 0) {
        return;
    }
    string label = ClientDefs::GetString("map_label", gEngfuncs.pfnGetLevelName());
    int r = ClientDefs::GetInt("hud_r", 255);
    int g = ClientDefs::GetInt("hud_g", 190);
    int b = ClientDefs::GetInt("hud_b", 60);
    FillRGBA(10, 10, 260, 22, 0, 0, 0, 110);
    DrawString(16, 14, ClientDefs::GetString("mod_title") + " | " + label, r, g, b);
}

void OnHudInfo() {
    ConsolePrint("map=" + gEngfuncs.pfnGetLevelName() + " label=" + ClientDefs::GetString("map_label", "default") + "\n");
}
