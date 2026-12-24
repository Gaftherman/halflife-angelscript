void PluginInit() {
    Hooks::Register(HookType::ServerActivate, OnServerActivate);
    Log::Info("template server plugin loaded");
}

void OnServerActivate() {
    Log::Info("template active on " + Server::GetMapName());
}
