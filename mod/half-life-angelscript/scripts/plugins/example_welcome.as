int g_mapActivations = 0;

void PluginInit() {
    Hooks::Register(HookType::ServerActivate, OnServerActivate);
    Log::Info("example_welcome loaded");
}

void OnServerActivate() {
    g_mapActivations++;
    Log::Info("example_welcome active on " + Server::GetMapName() + " (#" + g_mapActivations + ")");
}
