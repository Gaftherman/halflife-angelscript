int Fib(int n) {
    if (n <= 1) return n;
    int a = 0;
    int b = 1;
    for (int i = 2; i <= n; ++i) {
        int c = a + b;
        a = b;
        b = c;
    }
    return b;
}

int ComputeWorkload(int rounds) {
    int acc = 0;
    for (int r = 0; r < rounds; ++r) {
        acc += Fib(24) ^ (r * 31);
        for (int k = 0; k < 64; ++k) {
            acc = ((acc * 1103515245) + 12345) & 0x7fffffff;
        }
    }
    return acc;
}

void CmdBenchCompute(const string &in cmd, int client) {
    int res = ComputeWorkload(200);
    Log::Info("BENCH_COMPUTE=" + res);
}

void PluginInit() {
    Commands::Register("bench_compute", CommandScope::ServerOnly, @CmdBenchCompute);
}
