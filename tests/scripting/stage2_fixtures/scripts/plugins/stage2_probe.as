int g_tickCount = 0;

void PluginInit() {
    Hooks::Register(HookType::ServerActivate, @OnActivate);
    Hooks::Register(HookType::StartFrame, @OnFrame);
    Commands::Register("probe_ping", CommandScope::ClientAllowed, @CmdPing);
    Commands::Register("probe_exc", CommandScope::ServerOnly, @CmdExc);
    Commands::Register("probe_timeout", CommandScope::ServerOnly, @CmdTimeout);
    Commands::Register("probe_self_unload", CommandScope::ServerOnly, @CmdSelfUnload);
    Commands::Register("probe_handle", CommandScope::ServerOnly, @CmdHandle);
    Log::Info("[stage2_probe] PluginInit map=" + Server::GetMapName() + " epoch=" + Server::GetMapEpoch());
}

void OnActivate() {
    g_tickCount = 0;
    Log::Info("[stage2_probe] ServerActivate map=" + Server::GetMapName() + " epoch=" + Server::GetMapEpoch());
}

void OnFrame() {
    g_tickCount++;
}

void CmdPing(const string &in cmd, int client) {
    Log::Info("[stage2_probe] ping cmd=" + cmd + " client=" + client + " ticks=" + g_tickCount + " map=" + Server::GetMapName() + " epoch=" + Server::GetMapEpoch());
}

void CmdExc(const string &in cmd, int client) {
    int a = 1;
    int b = 0;
    int c = a / b;
    Log::Info("[stage2_probe] unreachable=" + c);
}

void CmdTimeout(const string &in cmd, int client) {
    int x = 0;
    while (true) {
        x++;
    }
}

void CmdSelfUnload(const string &in cmd, int client) {
    bool ok = Modules::RequestSelfUnload();
    Log::Info("[stage2_probe] self_unload_requested=" + (ok ? "1" : "0"));
}

void CmdHandle(const string &in cmd, int client) {
    EntityHandle h = Server::CreateEntity("info_target");
    if (h.IsEmpty()) {
        Log::Info("[stage2_probe] handle_create=failed");
        return;
    }
    bool before = Server::IsHandleValid(h);
    bool removed = Server::RemoveEntity(h);
    bool after = Server::IsHandleValid(h);
    Log::Info("[stage2_probe] handle_before=" + (before ? "1" : "0") + " removed=" + (removed ? "1" : "0") + " after=" + (after ? "1" : "0"));
}
