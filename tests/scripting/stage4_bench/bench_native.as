void CmdBenchNative(const string &in cmd, int client) {
    float acc = 0.0f;
    for (int i = 0; i < 500; ++i) {
        acc += Server::GetTime();
        string m = Server::GetMapName();
        if (m.length() > 0) {
            acc += float(m.length());
        }
    }
    Log::Info("BENCH_NATIVE=" + int(acc));
}

void PluginInit() {
    Commands::Register("bench_native", CommandScope::ServerOnly, @CmdBenchNative);
}
