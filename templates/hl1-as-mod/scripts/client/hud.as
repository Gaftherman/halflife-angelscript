void PluginInit() {
    ClientHooks::RegisterRedraw(ClientHookType::Redraw, OnRedraw);
}

void OnRedraw(float time, int intermission) {
    if (intermission != 0) {
        return;
    }
    string label = ClientDefs::GetString("map_label", gEngfuncs.pfnGetLevelName());
    DrawString(16, 16, label, 255, 220, 120);
}
