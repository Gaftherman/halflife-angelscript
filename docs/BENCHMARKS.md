# Stage 4 Benchmarks: Interpreter vs SafeFast vs MaxPerf (MIR JIT & x86 AOT)

All measurements below were collected on `codex/hl1-stage4-jit-client-mod` (base `7c5d5cd7fe257aa32e200cac6491d0328b2463c1`, `angelscript-jit-hl1.patch` SHA-256 `95caa354ff15eddd7afc63b043a59e0d3015c1f4b61ef569add3783e5e982e38`).

## Workloads

Located under `tests/scripting/stage4_bench/`:
- `bench_compute.as` (`CmdBenchCompute`): iterative Fibonacci + LCG loop (checksum `BENCH_COMPUTE=1708208132`).
- `bench_arrays.as` (`CmdBenchArrays`): 128-element `array<int>` read/modify loop (checksum `BENCH_ARRAYS=1665648`).
- `bench_native.as` (`CmdBenchNative`): 500× `Server::GetTime()` + `Server::GetMapName()` calls (checksum `BENCH_NATIVE=3000`).

Each row reports 3 independent repetitions of 50 in-process invocations (`avg_us`, `p50_us`, `p99_us`), excluding process startup and script compilation.

## Modes

- **Mode 0 (`interpreter`):** Stock AngelScript 2.39.0 bytecode VM (`hl_as_jit_mode 0`).
- **Mode 1 (`SafeFast`, default):** `register_locals`, `direct_native_call`, `fast_script_return`, `use_builtin_expect`, **with** `asEP_BUILD_WITHOUT_LINE_CUES = 0` and `hack_ignore_suspend = false` (preserves strict `TIMEOUT` / line-callback preemption).
- **Mode 2 (`MaxPerf`, opt-in):** Adds `asEP_BUILD_WITHOUT_LINE_CUES = 1`, `hack_ignore_suspend = true`, `eager = true`, and the `CScriptArray` `array_access` fast path. **Disables step/time preemption inside pure script loops.**

## Results: In-Process Execution (50x Repeat, 3 Reps)

### Win32 MSVC `v143` `/MT` (`aot-x86`, Release)

| Workload | Mode 0 avg (µs) | Mode 1 AOT avg (µs) | Mode 2 AOT avg (µs) | Mode 2 vs Mode 0 |
| --- | ---: | ---: | ---: | ---: |
| `bench_compute` | 539–567 (p50 537–542) | 972–1006 (p50 971–1001) | **15** (p50 14–15) | **~36.6× faster** |
| `bench_arrays` | 2258–2274 (p50 2244–2266) | 3238–3344 (p50 3231–3307) | **119–130** (p50 117–128) | **~18.2× faster** |
| `bench_native` | 608–622 (p50 606–620) | 664–667 (p50 663–666) | **489–496** (p50 486–492) | **~1.25× faster** |

### Linux x86 GCC 13 `-m32` (`aot-x86`, Release, Docker Ubuntu 24.04)

| Workload | Mode 0 avg (µs) | Mode 1 AOT avg (µs) | Mode 2 AOT avg (µs) | Mode 2 vs Mode 0 |
| --- | ---: | ---: | ---: | ---: |
| `bench_compute` | 592–595 (p50 587–589) | 1086–1103 (p50 1049–1062) | **14–15** (p50 14) | **~40.6× faster** |
| `bench_arrays` | 2453–2538 (p50 2440–2525) | 3681–3733 (p50 3610–3716) | **74–130** (p50 68–109) | **~26.3× faster** |
| `bench_native` | 185–199 (p50 175–183) | 1030–1107 (p50 1021–1036) | **52–69** (p50 48–63) | **~3.2× faster** |

### Linux x64 GCC 13 (`mir-jit-x64`, Release, Non-Sanitized, Docker Ubuntu 24.04)

| Workload | Mode 0 avg (µs) | Mode 1 MIR avg (µs) | Mode 2 MIR avg (µs) | Mode 2 vs Mode 0 |
| --- | ---: | ---: | ---: | ---: |
| `bench_compute` | 338–348 (p50 332–342) | 825–838 (p50 700–706, p99 2399–2582) | **14** (p50 13) | **~24.5× faster** |
| `bench_arrays` | 1662–1813 (p50 1660–1697) | 2806–2859 (p50 2657–2724) | **107–108** (p50 104–109) | **~16.0× faster** |
| `bench_native` | 129–132 (p50 126–127) | 224–226 (p50 157–161) | **23** (p50 22) | **~5.6× faster** |

Note: Linux x64 `stage4_jit_tests` (Release, `mir-jit-x64`, 20× `ComputeSum(40)`): Mode 0 `1278 µs` (p50 `63 µs`), Mode 1 `5404 µs` (p50 `102 µs`, p99 `1558 µs`), Mode 2 `86 µs` (p50 `3 µs`, p99 `12 µs`).

## Real HLDS End-to-End Smokes (Mode 1 AOT)

| Host | Map Flow | AOT Module | `as_profile` | Shutdown |
| --- | --- | --- | --- | --- |
| Win32 `hlds.exe` (Steam build 10210) | `crossfire` | `example_welcome.aot.dll` (`aot_mods=1`, `aot_funcs=2`, `aot_fallbacks=0`) | `frame_n=16`, `frame_avg_us=0`, `inv_n=3`, `inv_p50_us=188`, `inv_max_us=236`, `RSS=59.89 MB` (earlier run) | `remaining_refs=0` |
| Linux x86 `hlds_linux` (Docker) | `crossfire` → `c1a1b` | `example_welcome.aot.so` (`aot_mods=1`, `aot_funcs=2`, `aot_fallbacks=0`) | `frame_n=398`, `frame_p50_us=1`, `frame_p95_us=1`, `frame_p99_us=2`, `frame_max_us=4`, `inv_n=3`, `inv_max_us=1343` | `remaining_refs=0` |

## Key Takeaway

Across **all three platforms** (Win32 AOT, Linux x86 AOT, Linux x64 MIR JIT), Mode 1 (`SafeFast`) consistently ran **slower than the interpreter** on tight loops because `hack_ignore_suspend = false` forces a VM bounce on every `asBC_SUSPEND` line cue to preserve step/time preemption. Mode 2 (`MaxPerf`) removes those line-cue bounces and enables the `CScriptArray` fast path, unlocking **16×–40×** speedups on compute and array workloads. See [PERF-001 in JIT_ISSUES.md](JIT_ISSUES.md) for the recommended loop-backedge polling optimization.

## Raw Evidence Paths

- `halflife-angelscript-stage4-evidence/benchmarks-win32-inprocess.txt`
- `halflife-angelscript-stage4-evidence/builds/server-stage4-linux-x86/benchmarks-linux-x86-inprocess.txt`
- `halflife-angelscript-stage4-evidence/builds/x64-mir-bench/benchmarks-linux-x64-mir.txt`
- `halflife-angelscript-stage4-evidence/hlds-win32-aot-success.log`
- `halflife-angelscript-stage4-evidence/hlds-linux-x86/hlds-linux-x86-aot.log`

## Stage 6A Update: `JIT-003` (`backedge_suspend_poll`) + `JIT-004` (`LINUX_GCC_X86`) + `JIT-005`

With `angelscript-jit-hl1.patch` SHA-256 `5b67214a0812f74fefc3d421817b8d4479f4a13e837800f9afe7f22b9de95967`, Mode 1 (`SafeFast`) keeps compiled traces intact across `asBC_SUSPEND`, direct calls, and `array_access` fast paths while polling `asea_poll_suspend` every 256 backward branches. Runaway loops still abort cleanly with `ExecutionStatus::Timeout` (`stage6_generic_tests`: `timeout_status=5`).

### Steady-State Results (50x Repeat, Release, Stage 6A)

| Platform & Workload | Mode 0 p50 (µs) | Mode 1 Pre-6A p50 (µs) | Mode 1 Stage 6A p50 / p95 (µs) | Mode 2 p50 (µs) | M1 vs M0 |
| --- | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** `bench_compute` | 683 | 971–1001 | **15 / 16** | 15 | **45.5×** |
| **Win32 AOT** `bench_arrays` | 2536 | 3231–3307 | **133 / 137** | 129 | **19.1×** |
| **Win32 AOT** `bench_native` | 644 | 663–666 | **504 / 510** | 495 | **1.28×** |
| **Linux x86 AOT** `bench_compute` | 787 | 1049–1062 | **14 / 14** | 18 | **56.2×** |
| **Linux x86 AOT** `bench_arrays` | 2677 | 3610–3716 | **62 / 77** | 65 | **43.2×** |
| **Linux x86 AOT** `bench_native` | 184 | 1021–1036 | **49 / 61** | 48 | **3.76×** |
| **Linux x64 MIR** `bench_compute` | 402 | 700–706 | **14 / 15** | 14 | **28.7×** |
| **Linux x64 MIR** `bench_arrays` | 1779 | 2657–2724 | **122 / 134** | 102 | **14.6×** |
| **Linux x64 MIR** `bench_native` | 132 | 157–161 | **22 / 23** | 29 | **6.0×** |

Note: Linux x64 MIR Mode 1 triggers lazy JIT compilation once at `hits_before_compile=250`, producing a one-time compile spike in `max_us` (`9353–21353 µs`); steady-state `p50`/`p95` match Mode 2 while preserving `TIMEOUT` safety. Linux x64 strict sanitizer `stage6_generic_tests` (`TightLoop`): Mode 0 `45149 µs` vs Mode 1 `156 µs` (**289.4×**, `timeout_status=5`, `0` sanitizer findings).

## Stage 6B Update: `JIT-006` + Live `c1a3a` `monster_human_grunt.as`

With `angelscript-jit-hl1.patch` SHA-256 `2b439a9a780462abef119c1b9f29fcb3d73ec4c7c8348b87a3492049c0f6bd66` (`JIT-006` weighted step polling + non-leaf call-entry polling), Mode 1 (`SafeFast`) shows zero regression and matches or beats Mode 2 on array and native workloads:

### Steady-State AOT Benchmarks (Release, Stage 6B Pre-Commit)

| Platform & Workload | Mode 1 p50 / p95 (µs) | Mode 2 p50 (µs) |
| --- | ---: | ---: |
| **Win32 AOT** `bench_compute` | **15 / 15** | 14 |
| **Win32 AOT** `bench_arrays` | **122 / 126** | 129 |
| **Win32 AOT** `bench_native` | **497 / 507** | 512 |
| **Linux x86 AOT** `bench_compute` | **14 / 14** | 13 |
| **Linux x86 AOT** `bench_arrays` | **67 / 70** | 69 |
| **Linux x86 AOT** `bench_native` | **48 / 49** | 48 |

### Live HLDS `c1a3a` `as_profile` (`monster_human_grunt.aot.{dll,so}`, `loaded=343/1617`, `fallbacks=0`)

| Host & Mode | `frame_n` | `frame_avg_us` / `p95` / `max` | `inv_n` | `inv_avg_us` / `p50` / `max` | Shutdown |
| --- | ---: | ---: | ---: | ---: | --- |
| **Win32 `hlds.exe`** Mode 0 (VM) | 1227 | 0 / — / 23 | — | — / 5 / — | `remaining_refs=0` |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 1015 | 0 / 1 / 3 | 27 | 16 / 4 / 85 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 394 | 0 / 1 / 5 | 27 | 9 / 1 / 40 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |
