int ArrayWorkload(int rounds) {
    array<int> data;
    data.resize(128);
    for (uint i = 0; i < data.length(); ++i) {
        data[i] = int((i * 13 + 7) % 97);
    }
    int sum = 0;
    for (int r = 0; r < rounds; ++r) {
        for (uint i = 0; i < data.length(); ++i) {
            sum += data[i] ^ (r & 31);
            data[i] = (data[i] + 1) & 127;
        }
    }
    return sum;
}

void CmdBenchArrays(const string &in cmd, int client) {
    int res = ArrayWorkload(200);
    Log::Info("BENCH_ARRAYS=" + res);
}

void PluginInit() {
    Commands::Register("bench_arrays", CommandScope::ServerOnly, @CmdBenchArrays);
}
