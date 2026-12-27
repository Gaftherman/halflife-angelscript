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
| `bench_compute` | 539-567 (p50 537-542) | 972-1006 (p50 971-1001) | **15** (p50 14-15) | **~36.6× faster** |
| `bench_arrays` | 2258-2274 (p50 2244-2266) | 3238-3344 (p50 3231-3307) | **119-130** (p50 117-128) | **~18.2× faster** |
| `bench_native` | 608-622 (p50 606-620) | 664-667 (p50 663-666) | **489-496** (p50 486-492) | **~1.25× faster** |

### Linux x86 GCC 13 `-m32` (`aot-x86`, Release, Docker Ubuntu 24.04)

| Workload | Mode 0 avg (µs) | Mode 1 AOT avg (µs) | Mode 2 AOT avg (µs) | Mode 2 vs Mode 0 |
| --- | ---: | ---: | ---: | ---: |
| `bench_compute` | 592-595 (p50 587-589) | 1086-1103 (p50 1049-1062) | **14-15** (p50 14) | **~40.6× faster** |
| `bench_arrays` | 2453-2538 (p50 2440-2525) | 3681-3733 (p50 3610-3716) | **74-130** (p50 68-109) | **~26.3× faster** |
| `bench_native` | 185-199 (p50 175-183) | 1030-1107 (p50 1021-1036) | **52-69** (p50 48-63) | **~3.2× faster** |

### Linux x64 GCC 13 (`mir-jit-x64`, Release, Non-Sanitized, Docker Ubuntu 24.04)

| Workload | Mode 0 avg (µs) | Mode 1 MIR avg (µs) | Mode 2 MIR avg (µs) | Mode 2 vs Mode 0 |
| --- | ---: | ---: | ---: | ---: |
| `bench_compute` | 338-348 (p50 332-342) | 825-838 (p50 700-706, p99 2399-2582) | **14** (p50 13) | **~24.5× faster** |
| `bench_arrays` | 1662-1813 (p50 1660-1697) | 2806-2859 (p50 2657-2724) | **107-108** (p50 104-109) | **~16.0× faster** |
| `bench_native` | 129-132 (p50 126-127) | 224-226 (p50 157-161) | **23** (p50 22) | **~5.6× faster** |

Note: Linux x64 `stage4_jit_tests` (Release, `mir-jit-x64`, 20× `ComputeSum(40)`): Mode 0 `1278 µs` (p50 `63 µs`), Mode 1 `5404 µs` (p50 `102 µs`, p99 `1558 µs`), Mode 2 `86 µs` (p50 `3 µs`, p99 `12 µs`).

## Real HLDS End-to-End Smokes (Mode 1 AOT)

| Host | Map Flow | AOT Module | `as_profile` | Shutdown |
| --- | --- | --- | --- | --- |
| Win32 `hlds.exe` (Steam build 10210) | `crossfire` | `example_welcome.aot.dll` (`aot_mods=1`, `aot_funcs=2`, `aot_fallbacks=0`) | `frame_n=16`, `frame_avg_us=0`, `inv_n=3`, `inv_p50_us=188`, `inv_max_us=236`, `RSS=59.89 MB` (earlier run) | `remaining_refs=0` |
| Linux x86 `hlds_linux` (Docker) | `crossfire` → `c1a1b` | `example_welcome.aot.so` (`aot_mods=1`, `aot_funcs=2`, `aot_fallbacks=0`) | `frame_n=398`, `frame_p50_us=1`, `frame_p95_us=1`, `frame_p99_us=2`, `frame_max_us=4`, `inv_n=3`, `inv_max_us=1343` | `remaining_refs=0` |

## Key Takeaway

Across **all three platforms** (Win32 AOT, Linux x86 AOT, Linux x64 MIR JIT), Mode 1 (`SafeFast`) consistently ran **slower than the interpreter** on tight loops because `hack_ignore_suspend = false` forces a VM bounce on every `asBC_SUSPEND` line cue to preserve step/time preemption. Mode 2 (`MaxPerf`) removes those line-cue bounces and enables the `CScriptArray` fast path, unlocking **16×-40×** speedups on compute and array workloads. See [PERF-001 in JIT_ISSUES.md](JIT_ISSUES.md) for the recommended loop-backedge polling optimization.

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
| **Win32 AOT** `bench_compute` | 683 | 971-1001 | **15 / 16** | 15 | **45.5×** |
| **Win32 AOT** `bench_arrays` | 2536 | 3231-3307 | **133 / 137** | 129 | **19.1×** |
| **Win32 AOT** `bench_native` | 644 | 663-666 | **504 / 510** | 495 | **1.28×** |
| **Linux x86 AOT** `bench_compute` | 787 | 1049-1062 | **14 / 14** | 18 | **56.2×** |
| **Linux x86 AOT** `bench_arrays` | 2677 | 3610-3716 | **62 / 77** | 65 | **43.2×** |
| **Linux x86 AOT** `bench_native` | 184 | 1021-1036 | **49 / 61** | 48 | **3.76×** |
| **Linux x64 MIR** `bench_compute` | 402 | 700-706 | **14 / 15** | 14 | **28.7×** |
| **Linux x64 MIR** `bench_arrays` | 1779 | 2657-2724 | **122 / 134** | 102 | **14.6×** |
| **Linux x64 MIR** `bench_native` | 132 | 157-161 | **22 / 23** | 29 | **6.0×** |

Note: Linux x64 MIR Mode 1 triggers lazy JIT compilation once at `hits_before_compile=250`, producing a one-time compile spike in `max_us` (`9353-21353 µs`); steady-state `p50`/`p95` match Mode 2 while preserving `TIMEOUT` safety. Linux x64 strict sanitizer `stage6_generic_tests` (`TightLoop`): Mode 0 `45149 µs` vs Mode 1 `156 µs` (**289.4×**, `timeout_status=5`, `0` sanitizer findings).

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
| **Win32 `hlds.exe`** Mode 0 (VM) | 1227 | 0 / - / 23 | - | - / 5 / - | `remaining_refs=0` |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 1015 | 0 / 1 / 3 | 27 | 16 / 4 / 85 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 394 | 0 / 1 / 5 | 27 | 9 / 1 / 40 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |

## Stage 7 Update: `JIT-007`, TLS Fast-Path, `FastEntVarsOps`, and Dual-Plugin `c1a3a`

With `angelscript-jit-hl1.patch` SHA-256 `a6037248b0cfb8dc7ca496634e0e477720d1f6ca630d956f1836ce8d57fa1e95` (`JIT-007` commit `b424a9e`, `experimental_stack_elision = true`), TLS active runtime fast-path (`ScriptContextPool`), and `FastEntVarsOps`:

### Entity-Tick Benchmark: Native C++ vs AngelScript (1000 Entities x 50 Iterations)

Workload (`stage7_weapon_perf_tests --bench`): reads `pev.origin`, `pev.angles`, `pev.health` via `FastEntVarsOps`, computes `Vector` delta and `Length()`, runs a range check + `Engine::TraceLine`, and updates `pev.angles`.

| Platform | C++ Native (ns/tick) | VM Mode 0 (ns/tick) | Mode 1 `SafeFast` (ns/tick) | Mode 2 `MaxPerf` (ns/tick) | M1 vs VM |
| --- | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** (`aot_funcs=475`) | 6.56 | 573.24 (87.4x) | **79.49** (12.1x) | **78.26** (11.9x) | **7.21x** |
| **Linux x86 AOT** (`aot_funcs=475`) | 0.63 | 666.07 (1054.7x) | **68.46** (108.4x) | **68.50** (108.5x) | **9.73x** |
| **Linux x64 MIR** (ASan/UBSan) | 46.11 | 4024.47 (87.3x) | **467.78** (10.1x) | **287.41** (6.23x) | **8.60x** |

Note: Linux x64 numbers were collected on the strict ASan/LSan/UBSan `RelWithDebInfo` build (`0` findings); Win32 and Linux x86 used Release `/O2`/`-O2` with real compiled AOT binaries (`bench_tick_m{1,2}.aot.{dll,so}`).

### Stage 4 Steady-State AOT Benchmarks Under `JIT-007` + TLS Fast-Path (50x Repeat, p50 us)

| Platform & Workload | Mode 0 (VM) | Mode 1 Stage 6B | Mode 1 Stage 7 | Mode 2 Stage 7 | M1 vs S6B |
| --- | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** `bench_compute` | 671 | 15 | **21** | **14** | 0.71x |
| **Win32 AOT** `bench_arrays` | 2538 | 122 | **139** | **106** | 0.88x |
| **Win32 AOT** `bench_native` | 148 | 497 | **16** | **12** | **31.1x faster** |
| **Linux x86 AOT** `bench_compute` | 739 | 14 | **16** | **14** | 0.88x |
| **Linux x86 AOT** `bench_arrays` | 2710 | 67 | **79** | **61** | 0.85x |
| **Linux x86 AOT** `bench_native` | 160 | 48 | **28** | **27** | **1.71x faster** |

### Live HLDS `changelevel c1a3a` Dual-Plugin `as_profile` (`monster_human_grunt` + `weapon_crowbar`, `aot_mods=2 aot_funcs=991 aot_fallbacks=0`)

| Host & Mode | `frame_n` | `frame_avg_us` / `p50` / `p95` / `max` | `inv_n` | `inv_avg_us` / `p50` / `max` | Shutdown |
| --- | ---: | ---: | ---: | ---: | --- |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 592 | 2 / 1 / 2 / 300 | 30 | 22 / 5 / 408 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 385 | 0 / 1 / 1 / 24 | 30 | 24 / 3 / 470 | `exceptions=0 timeouts=0 gc_cur=0 remaining_refs=0` |

## Stage 8 Update: `JIT-008` Inline `Vector`, Math, and `entvars_t` Intrinsics

With `angelscript-jit-hl1.patch` SHA-256 `17287b6ac5f92a481a13c073119c994e615f0e437257c14285c8bc86224a3202` (`angelscript-jit` commit `7e4530834c4be24fb4d684e8d955823b02c35bc9`), verified independently on `15f7088129a47a382d61787fce6ff0e778d8642e`:

### `stage8_universal_api_bench` (C++ vs VM vs `JIT-008` SafeFast/MaxPerf)

Workload: tight entity-tick loop reading `pev.origin`, `pev.velocity`, `pev.angles`, computing `orig + vel * 0.01f`, `vel.Length()`, and `fabsf(ang.y)`, and writing `pev.origin` and `pev.yaw_speed` (no `TraceLine` call).

| Platform | C++ Inlined (ns) | C++ Virtual HL1 (ns) | VM Mode 0 (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M1 vs VM | M2 vs VM | M2 vs C++ Virtual |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** (`/O2 /GL /LTCG`) | 1.83 | 3.58 | 639.34 | **26.64** | **26.86** | **23.99x** | **23.80x** | 7.50x |
| **Linux x86 AOT** (`-m32 -O3 -flto -lm`) | 1.26 | 2.91 | 717.64 | **19.94** | **15.19** | **36.00x** | **47.24x** | 5.22x |
| **Linux x64 MIR** (ASan/UBSan) | 3.39 | 17.92 | 3206.31 | **404.12** | **277.68** | **7.93x** | **11.55x** | 15.50x |

Note: Linux x86 AOT uses `-O3 -fno-math-errno -fvisibility=hidden -flto -lm`; Win32 AOT uses `/O2 /Oi /Ot /GL /MT /link /LTCG` (inline `fabsf` mask eliminated `_fabsf` linkage). On Win32, Mode 1 and Mode 2 are within noise (~26.6 ns vs ~26.9 ns) due to shared call/context overhead in the benchmark harness. AOT still runs 5.22x to 7.50x slower than a native C++ virtual call on this microbenchmark, while cutting latency by 24x to 47x compared to the AngelScript VM. Linux x64 numbers were measured under strict ASan/LSan/UBSan instrumentation.

### Live HLDS `changelevel c1a3a` Quad-Plugin `as_profile` (`aot_mods=4 aot_funcs=2213 aot_fallbacks=0`)

Active modules: `monster_human_grunt` (`572`), `weapon_crowbar` (`548` live / `550` offline), `weapon_glock` (`551`), and `item_healthkit` (`542`).

| Host & Mode | `frame_n` | `frame_avg_us` / `p50` / `p95` / `p99` / `max` | `inv_n` | `inv_avg_us` / `max` | Shutdown |
| --- | ---: | ---: | ---: | ---: | --- |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 741 | 0 / 0 / 1 / 1 / 10 | 40 | 39 / 479 | `exceptions=0 timeouts=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 688 | 0 / 1 / 1 / 2 / 28 | 40 | 100 / 1941 | `exceptions=0 timeouts=0 remaining_refs=0` |

## Stage 9 Update: `JIT-009a..e`, `ExecuteVoidNoArgFast`, and Linux x86 SSE2 AOT

With `angelscript-jit-hl1.patch` SHA-256 `a9aab735f26a5e4db9de3ae284acf37770e12ece1e09966d30737c2114fc58f6` (`angelscript-jit` commit `9cd7d9b6b6429fa7f76c3da824db6851b50e833c`), verified independently on `ff7fa67a23e0231a397bc60fba9b6704be104a1e` (`pass1`):

- **Optimizations added (`JIT-009a..e`):** POD constructor inlining (`Vector`, `EHANDLE`, `Task`), non-escaping 12-byte `Vector` scalar replacement of aggregates (SRA), pure-loop pre-header `entvars_t` and Mode 1 guard hoisting (separate read/write `isLoading` flags, no `restrict` aliasing UB), inline non-atomic `entvars_t` refcount (`offsetof == 0`), and `VirtualSp` basic-block stack elision.
- **Linux x86 AOT flags:** Added `-msse2 -mfpmath=sse` in `tools/build_mod_aot.py` and `.github/workflows/hl1-stage4.yml` (with 0 GCC `-W*` warnings across all 6 mod `.aot.so` and 4 bench `.aot.so` compiles).
- **Dispatch fast path:** Cached `SetLineCallback` on pooled context creation and added `ExecuteVoidNoArgFast` + `as_profile entities`.

### `stage8_universal_api_bench` Re-Run Under `JIT-009`

| Platform | C++ Inlined (ns) | C++ Virtual HL1 (ns) | VM Mode 0 (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M1 vs VM | M2 vs VM | M2 vs C++ Virtual |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** (`/O2 /GL /LTCG`) | 1.73 | 3.89 | 677.29 | **12.67** | **15.09** | **53.46x** | **44.88x** | 3.88x |
| **Linux x86 AOT** (`-m32 -O3 -msse2 -mfpmath=sse -flto -lm`) | 1.29 | 2.97 | 902.92 | **11.05** | **18.68** | **81.71x** | **48.33x** | 6.29x |
| **Linux x64 MIR** (ASan/UBSan) | 3.53 | 19.46 | 3972.18 | **175.06** | **204.94** | **22.69x** | **19.38x** | 10.53x |

Compared to Stage 8 (`26.64ns / 26.86ns` Win32, `19.94ns / 15.19ns` Linux x86, `404.12ns / 277.68ns` Linux x64 MIR), `JIT-009` improved Mode 1 `SafeFast` by **2.10x** on Win32, **1.80x** on Linux x86, and **2.31x** on Linux x64 MIR.

### `stage9_jit009_bench` (Tight Loop + `ExecuteVoidNoArgFast` `Think()`)

| Platform | C++ Inlined (ns) | C++ Virtual HL1 (ns) | VM Mode 0 (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M1 vs VM | M2 vs VM | M2 vs C++ Virtual | C++ `Think()` (ns) | AS `Think()` Fast (ns) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Win32 AOT** (`pass1`, concurrent host load) | 1.72 | 3.21 | 649.08 | **16.03** | **13.60** | **40.49x** | **47.73x** | 4.24x | 0.434 | 127.19 |
| **Win32 AOT** (quiet local run) | 1.69 | 4.11 | 579.68 | **12.84** | **11.99** | **45.15x** | **48.35x** | 2.92x | 0.420 | 109.44 |
| **Linux x86 AOT** (`-msse2 -mfpmath=sse`) | 1.32 | 2.98 | 748.55 | **23.80** | **14.62** | **31.46x** | **51.20x** | 4.91x | 0.433 | 139.86 |
| **Linux x64 MIR** (ASan/UBSan) | 3.55 | 38.63 | 4411.95 | **194.08** | **191.72** | **22.73x** | **23.01x** | 4.96x | 2.735 | 943.84 |

Note: Linux x64 MIR numbers were measured under strict ASan/LSan/UBSan instrumentation.

### Live HLDS `changelevel c1a3a` Quad-Plugin `as_profile` (Stage 9)

Active modules: `monster_human_grunt` (`572`), `weapon_crowbar` (`548` live / `550` offline), `weapon_glock` (`551`), and `item_healthkit` (`542`), `replaced_classes=6 aot_mods=4 aot_funcs=2213 aot_fallbacks=0`.

| Host & Mode | `frame_n` | `frame_avg_us` / `p50` / `p95` / `p99` / `max` | `inv_n` | `inv_avg_us` / `p50` / `p95` / `max` | Shutdown |
| --- | ---: | ---: | ---: | ---: | --- |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 732 | 0 / 1 / 1 / 1 / 15 | 30 | 51 / 4 / 224 / 534 | `exceptions=0 timeouts=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 713 | 1 / 1 / 2 / 2 / 41 | 30 | 79 / 4 / 522 / 797 | `exceptions=0 timeouts=0 remaining_refs=0` |

## Stage 13 Update: Named Namespaces and True 1:1 Client API (`gHUD` / `gEngfuncs`)

Verified independently on `fbd1877cc301654df108cb544788ba83b8925acc` (`pass1`, `VERDICT: PASS`):

### `stage11_client_tests` Before vs After (Stage 11 Pass 2 vs Stage 13 Pass 1)

| Platform & Backend | Stage 11 VM (ns) | Stage 13 VM (ns) | Stage 11 M1 `SafeFast` (ns) | Stage 13 M1 `SafeFast` (ns) | Stage 11 M2 `MaxPerf` (ns) | Stage 13 M2 `MaxPerf` (ns) | Stage 13 Speedup (M1 / M2) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Win32 `aot-x86`** | 11376.1 | **9948.8** | 759.8 | **645.65** | 408.1 | **397** | **15.41x / 25.06x** |
| **Linux x86 `aot-x86`** | 14935.9 | **12939.7** | 590.826 | **568.309** | 236.945 | **229.255** | **22.77x / 56.44x** |
| **Linux x64 `mir-jit-x64`** (ASan/UBSan) | 71174.7 | **54983** | 10393.9 | **8151.42** | 10410.8 | **8243.9** | **6.75x / 6.67x** |

Replacing flattened underscore shortcuts (`gHUD_*`, `p*API::`, `Client::`, `Hud::`) with true 1:1 `asOBJ_REF | asOBJ_NOCOUNT` singletons (`CHud gHUD`, `cl_enginefunc_t gEngfuncs`) and converting all 32 anonymous C++ namespaces to named namespaces showed zero regression across all three platforms.

### Live HLDS `changelevel c1a3a` Quad-Plugin `as_profile` (Stage 13)

| Host & Mode | `frame_n` | `frame_avg_us` / `p50` / `p95` / `p99` / `max` | `inv_n` | `inv_avg_us` / `p50` / `p95` / `max` | Shutdown |
| --- | ---: | ---: | ---: | ---: | --- |
| **Win32 `hlds.exe`** Mode 1 (AOT) | 727 | 0 / 0 / 1 / 1 / 9 | 26 | 37 / 3 / 103 / 509 | `exceptions=0 timeouts=0 remaining_refs=0` |
| **Linux x86 `hlds_linux`** Mode 1 (AOT) | 703 | 1 / 1 / 2 / 3 / 4 | 26 | 70 / 1 / 505 / 623 | `exceptions=0 timeouts=0 remaining_refs=0` |


## Stage 14 Update: Unified Clean-Room AsmJit JIT (`asmjit-x86` / `asmjit-x64`)

Stage 14 removes `external/angelscript-jit`, `cmake/patches/angelscript-jit-hl1.patch`, `tools/hl_as_aot_compiler.cpp`, and `tools/build_mod_aot.py` from the active branch (frozen on `archive/hl1-aot-legacy` at `2ae24c82bca76d954e193a180735c3e8909cb336`), replacing them with a clean-room `asIJITCompilerV2` backend under `scripting/jit/` powered by pinned `asmjit/asmjit` (`c5e044a02494a0f01c2399940b7cd50e59880d67`, Zlib).

### `stage4_jit_tests` (20x `ComputeSum(40)` + `CScriptArray::opIndex` + `MathSqrt`)

| Platform & Backend | Mode 0 VM (`total_us` / `inv_p50`) | Mode 1 SafeFast (`total_us` incl. compile / `inv_p50`) | Mode 2 MaxPerf (`total_us` / `inv_p50` / `inv_p99`) | Speedup vs VM |
| --- | ---: | ---: | ---: | ---: |
| **Win32 `asmjit-x86`** (`/MT` Release) | `2,347` / `110` | `1,372` / **`7`** (`TIMEOUT` at `steps=2001`) | **`145`** / **`6`** / **`7`** | **`15.71x` M1 p50 / `16.19x` M2 total (`18.33x` p50)** |
| **Linux x86 `asmjit-x86`** (`-m32` Release) | `2,805` / `116` | `1,638` / **`7`** (`TIMEOUT` at `steps=2001`) | **`123`** / **`5`** / **`7`** | **`16.57x` M1 p50 / `22.80x` M2 total (`23.20x` p50)** |
| **Linux x64 `asmjit-x64`** (ASan/LSan/UBSan) | `13,119` / `635` | `8,446` / **`16`** (`TIMEOUT` at `steps=2001`) | **`236`** / **`8`** / **`22`** | **`39.69x` M1 p50 / `55.59x` M2 total (`79.38x` p50)** |

### Entity & Client Benchmarks (`stage7`, `stage8`, `stage9`, `stage11`)

Note: In Stage 14, `stage7`/`stage8`/`stage9` invoke the timed loop function only 1-2 times, so Mode 1 lazy compilation (`hitsBeforeCompile=8`) remains in the VM during those single-call loops (`compiled_funcs=0` printed prior to execution). `Vector` value-returning operators (`opAdd`/`opSub`/`opMul`/`opNeg`/`Normalize`), `VecGet`/`VecSet`, and POD constructors still route through `JitCallSysFunc`.

| Suite | Platform | C++ Ref | Mode 0 VM | Mode 1 SafeFast | Mode 2 MaxPerf | M2 vs VM |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `stage7_weapon_perf_tests --bench` | Win32 `asmjit-x86` | `6.36 ns` | `548.82 ns` | `513.78 ns` | `450.87 ns` | `1.22x` |
| `stage7_weapon_perf_tests --bench` | Linux x86 `asmjit-x86` | `0.62 ns` | `747.59 ns` | `546.91 ns` | `499.80 ns` | `1.50x` |
| `stage8_universal_api_bench` | Win32 `asmjit-x86` | `2.15` / `3.33 ns` | `590.61 ns` | `592.73 ns` | `423.81 ns` | `1.39x` |
| `stage8_universal_api_bench` | Linux x86 `asmjit-x86` | `1.23` / `3.58 ns` | `715.29 ns` | `737.20 ns` | `478.73 ns` | `1.49x` |
| `stage9_jit009_bench` | Win32 `asmjit-x86` | `1.65` / `3.08 ns` | `587.96 ns` | `624.35 ns` | `424.27 ns` | `1.39x` |
| `stage9_jit009_bench` | Linux x86 `asmjit-x86` | `1.29` / `3.00 ns` | `720.86 ns` | `752.36 ns` | `486.03 ns` | `1.48x` |
| `stage11_client_tests` | Win32 `asmjit-x86` | client HUD/event | `9,834.8 ns` | `6,144.8 ns` (`1.60x`) | `5,476.4 ns` | **`1.80x`** |
| `stage11_client_tests` | Linux x86 `asmjit-x86` | client HUD/event | `12,563.0 ns` | `8,077.7 ns` (`1.56x`) | `7,328.2 ns` | **`1.71x`** |

`stage9_jit009_bench` fast `Think()` (`ExecuteVoidNoArgFast`): Win32 `110.25 ns` (vs C++ `0.42 ns`), Linux x86 `123.33 ns` (vs C++ `0.63 ns`).

## Stage 15 Update: Tiered Tier 2 Optimizer, Vector SRA, Hoisted Guards, and Fast-Call Bridge

All numbers below come directly from the Stage 15 pre-commit verification runs (Win32 Release `/MT` with default `/OPT:ICF`, Linux x86-32 Release GCC 13 `-m32`, Linux x64 `RelWithDebInfo` with strict ASan/LSan/UBSan and `0` findings). Note that on Linux x64, `cpp_inlined` and `cpp_virtual_hl1` are sanitizer-instrumented while JIT-emitted machine code is not, so x64 ratios vs C++ are not directly comparable to uninstrumented x86 Release builds.

### Server & Client Benchmarks (Stage 15 vs Stage 14)

| Suite | Platform | C++ Inlined / Virtual (ns) | Mode 0 VM (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M1 / M2 vs VM |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `stage8_universal_api_bench` | **Win32 `asmjit-x86`** | `1.71 / 3.21` | `596.71` | **`5.91`** | **`3.67`** | **`101.05x / 162.59x`** (`1.15x` vs C++ virt) |
| `stage8_universal_api_bench` | **Linux x86 `asmjit-x86`** | `1.27 / 2.91` | `715.72` | **`5.97`** | **`3.67`** | **`119.92x / 195.11x`** (`1.26x` vs C++ virt) |
| `stage8_universal_api_bench` | **Linux x64 `asmjit-x64`** (ASan/UBSan) | `3.92 / 17.30` | `3226.23` | **`5.19`** | **`3.89`** | **`621.67x / 830.40x`** |
| `stage9_jit009_bench` | **Win32 `asmjit-x86`** | `1.75 / 3.14` | `599.49` | **`6.46`** | **`3.80`** | **`92.80x / 157.76x`** (`1.21x` vs C++ virt) |
| `stage9_jit009_bench` | **Linux x86 `asmjit-x86`** | `1.24 / 2.91` | `717.30` | **`7.17`** | **`3.69`** | **`100.10x / 194.34x`** (`1.27x` vs C++ virt) |
| `stage9_jit009_bench` | **Linux x64 `asmjit-x64`** (ASan/UBSan) | `4.18 / 36.87` | `3131.41` | **`16.25`** | **`3.93`** | **`192.72x / 797.73x`** |
| `stage11_client_tests` | **Win32 `asmjit-x86`** | client HUD/event | `10043.6` | **`359.3`** | **`245.1`** | **`27.95x / 40.98x`** |
| `stage11_client_tests` | **Linux x86 `asmjit-x86`** | client HUD/event | `12692.0` | **`369.36`** | **`267.72`** | **`34.36x / 47.41x`** |
| `stage11_client_tests` | **Linux x64 `asmjit-x64`** (ASan/UBSan) | client HUD/event | `202132.0` | **`3034.22`** | **`2426.84`** | **`66.62x / 83.29x`** |
| `stage7_weapon_perf_tests --bench` | **Win32 `asmjit-x86`** | `6.50` | `573.56` | `232.69` | `196.41` | `2.47x / 2.92x` |
| `stage7_weapon_perf_tests --bench` | **Linux x86 `asmjit-x86`** | `1.17` | `652.49` | `272.75` | `241.54` | `2.39x / 2.70x` |
| `stage7_weapon_perf_tests --bench` | **Linux x64 `asmjit-x64`** (ASan/UBSan) | `22.45` | `3422.62` | `1372.38` | `1416.97` | `2.49x / 2.42x` |

### `stage4_jit_tests` (20x `ComputeSum(40)` + `CScriptArray::opIndex` + `MathSqrt`)

| Platform & Backend | Mode 0 VM (`total_us` / `inv_p50`) | Mode 1 `SafeFast` (`total_us` / `inv_p50` / `inv_p99`) | Mode 2 `MaxPerf` (`total_us` / `inv_p50` / `inv_p99`) |
| --- | ---: | ---: | ---: |
| **Win32 `asmjit-x86`** | `4,103 / 200` | `604 / 14 / 91` | `152 / 7 / 8` |
| **Linux x86 `asmjit-x86`** | `2,650 / 127` | `265 / 6 / 29` | `128 / 4 / 12` |
| **Linux x64 `asmjit-x64`** (ASan/UBSan) | `15,334 / 727` | `1,199 / 10 / 227` | `211 / 8 / 19` |

### Fast-Call Bridge (`ExecuteVoidNoArgFast` `Think()`) & Tier 2 Telemetry

- `stage9_jit009_bench` `as_think_fast`: **Win32 `22.30 ns`** (down from `110.25 ns`), **Linux x86 `19.04 ns`** (down from `123.33 ns`), **Linux x64 ASan `80.03 ns`**.
- `stage9_jit009_bench` JIT counters: Mode 1 `osr_upgrades=1`, `hoisted_guards=1`, `fallback_funcs=0`; Mode 2 `compiled_funcs=599`, `tier2_funcs=14`, `direct_native=507`, `hoisted_guards=3`, `fast_entries=50295`, `fallback_funcs=0`.
- `stage15_jit_opt_tests` `ev_hoist`: `hoisted_guards=4`, `tier2=3` in both Mode 1 and Mode 2 across all 3 platforms.

## Stage 16 Update: Maximum-Ceiling Tier 2 AsmJit + Win64 4th Platform

All benchmark numbers below were measured serially on an idle host after the `FastCallBridge` zero-arg fast path and `SetV1`/`SetV2` `floatRegs` fix (Win32 Release `/MT`, Win64 Release `/MT`, Linux x86-32 Release GCC 13 `-m32`).

### Idle Server & Client Benchmarks (Stage 16)

| Suite | Platform | C++ Inlined / Virtual (ns) | Mode 0 VM (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M1 / M2 vs VM |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `stage7_weapon_perf_tests --bench` | **Win64 `asmjit-x64`** | `0.77` | `376.36` | **`36.31`** | **`34.73`** | **`10.36x / 10.84x`** (down from `187-230 ns`) |
| `stage7_weapon_perf_tests --bench` | **Win32 `asmjit-x86`** | `6.58` | `550.02` | **`42.02`** | **`45.92`** | **`13.09x / 11.98x`** (down from `196.41 ns`) |
| `stage7_weapon_perf_tests --bench` | **Linux x86 `asmjit-x86`** | `0.62` | `645.74` | **`51.55`** | **`43.52`** | **`12.53x / 14.84x`** (down from `241.54 ns`) |
| `stage8_universal_api_bench` | **Win64 `asmjit-x64`** | `0.54 / 2.00` | `361.16` | **`4.26`** | **`3.92`** | **`84.78x / 92.25x`** (`1.96x` vs C++ virt) |
| `stage8_universal_api_bench` | **Win32 `asmjit-x86`** | `1.65 / 3.31` | `574.86` | **`6.22`** | **`3.88`** | **`92.35x / 148.16x`** (`1.17x` vs C++ virt) |
| `stage8_universal_api_bench` | **Linux x86 `asmjit-x86`** | `1.23 / 2.82` | `697.20` | **`7.08`** | **`3.54`** | **`98.54x / 196.87x`** (`1.25x` vs C++ virt) |
| `stage9_jit009_bench` | **Win64 `asmjit-x64`** | `0.62 / 2.00` | `350.15` | **`4.52`** | **`3.84`** | **`77.47x / 91.18x`** (`1.92x` vs C++ virt) |
| `stage9_jit009_bench` | **Win32 `asmjit-x86`** | `1.64 / 3.08` | `574.39` | **`6.27`** | **`3.78`** | **`91.61x / 151.96x`** (`1.23x` vs C++ virt) |
| `stage9_jit009_bench` | **Linux x86 `asmjit-x86`** | `1.27 / 3.00` | `699.49` | **`7.72`** | **`3.56`** | **`90.66x / 196.41x`** (`1.19x` vs C++ virt) |
| `stage11_client_tests` | **Win64 `asmjit-x64`** | client HUD/event | `6853.35` | **`258.05`** | **`226.80`** | **`26.56x / 30.22x`** |
| `stage11_client_tests` | **Win32 `asmjit-x86`** | client HUD/event | `9464.45` | **`352.15`** | **`312.20`** | **`26.88x / 30.32x`** |
| `stage11_client_tests` | **Linux x86 `asmjit-x86`** | client HUD/event | `12402.40` | **`448.17`** | **`351.82`** | **`27.67x / 35.25x`** |
| `stage16_entity_jit_tests --bench` | **Win64 `asmjit-x64`** | `n/a / 1.77` | `315.48` | **`79.58`** | **`62.85`** | **`3.96x / 5.02x`** (`tier2=8 pic_sites=1`) |
| `stage16_entity_jit_tests --bench` | **Win32 `asmjit-x86`** | `n/a / 2.51` | `473.50` | **`95.88`** | **`57.42`** | **`4.94x / 8.25x`** (`tier2=8 pic_sites=1`) |
| `stage16_entity_jit_tests --bench` | **Linux x86 `asmjit-x86`** | `n/a / 0.82` | `562.38` | **`93.00`** | **`58.45`** | **`6.05x / 9.62x`** (`tier2=8 pic_sites=1`) |

### Fast-Call Bridge (`as_think_fast`), Tier 2 Coverage, and Live Win32 HLDS `c1a3a`

- `stage9_jit009_bench` `as_think_fast`: **Win64 `19.73 ns`**, **Win32 `28.12 ns`**, **Linux x86 `24.81 ns`**.
- `stage9_jit009_bench` Mode 2 counters (all 3 platforms): `compiled_funcs=599`, `tier2_funcs=599`, `fallback_funcs=0`, `direct_native=643`, `direct_jit_calls=17`, `pic_sites=512`, `hoisted_guards=3`, `fast_entries=50295`.
- Live Win32 `hlds.exe` `c1a3a` (6 plugins, `as_plugin_reload weapon_glock` PASS, `remaining_refs=0`, exit `0`):
  - Mode 1 (`SafeFast`): `compiled_funcs=21 tier1_funcs=18 tier2_funcs=3 osr_upgrades=3 fallback_funcs=0 intrinsics=141 direct_native=30`, `frame_avg_us=0`, `inv_avg_us=31`, `inv_p50_us=3`, `inv_max_us=255`.
  - Mode 2 (`MaxPerf`): `compiled_funcs=733 tier1_funcs=2 tier2_funcs=731 (99.73%) fallback_funcs=0 intrinsics=213 direct_native=1041 direct_jit_calls=22 pic_sites=658 fast_entries=4`, `frame_avg_us=0`, `inv_avg_us=6`, `inv_p50_us=1`, `inv_p95_us=14`, `inv_max_us=65`.

## Stage 17 Update: Deep Tier 2 Optimization and Anti-Cheat Stress Suite

All Release benchmark numbers below come from Stage 17 pre-commit runs (Win32 Release `/MT`, Win64 Release `/MT`, Linux x86-32 Release GCC 13 `-m32`), with Win32 and Win64 `stage17_stress_bench --bench` re-measured after the final UBSan/ASan test fix. Every stress case verifies checksum parity against a `HL_S17_NOINLINE` C++ baseline. Linux x64 sanitizer runs instrument C++ baselines with ASan/UBSan while emitted JIT machine code is uninstrumented, so x64 ratios vs C++ are not directly comparable to Release x86/x64 builds.

### Anti-Cheat Stress Suite (`stage17_stress_bench --bench`)

| Case | Platform | C++ Baseline (ns) | Mode 0 VM (ns) | Mode 1 `SafeFast` (ns) | Mode 2 `MaxPerf` (ns) | M2 / C++ |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| `stressA_het_ent` | Win32 `asmjit-x86` | `2.32` | `167.33` | `72.91` | `63.25` | `27.32x` |
| `stressA_het_ent` | Win64 `asmjit-x64` | `1.63` | `179.26` | `54.93` | `53.63` | `32.94x` |
| `stressA_het_ent` | Linux x86 `asmjit-x86` | `3.19` | `193.22` | `82.41` | `72.68` | `22.78x` |
| `stressB_ray_aabb` | Win32 `asmjit-x86` | `41.28` | `219.98` | `52.85` | `50.37` | `1.22x` |
| `stressB_ray_aabb` | Win64 `asmjit-x64` | `33.52` | `193.11` | `43.22` | `42.10` | `1.26x` |
| `stressB_ray_aabb` | Linux x86 `asmjit-x86` | `66.83` | `308.94` | `83.62` | `83.16` | `1.24x` |
| `stressC_client_frame` | Win32 `asmjit-x86` | `1.65` | `170.40` | `62.75` | `35.50` | `21.52x` |
| `stressC_client_frame` | Win64 `asmjit-x64` | `1.65` | `160.35` | `47.25` | `24.85` | `15.06x` |
| `stressC_client_frame` | Linux x86 `asmjit-x86` | `2.22` | `232.49` | `65.74` | `34.25` | `15.43x` |
| `stressD_think_500` | Win32 `asmjit-x86` | `1.03` | `124.55` | `50.70` | `45.76` | `44.60x` |
| `stressD_think_500` | Win64 `asmjit-x64` | `1.02` | `126.48` | `32.11` | `32.76` | `31.99x` |
| `stressD_think_500` | Linux x86 `asmjit-x86` | `1.07` | `150.40` | `28.58` | `28.02` | `26.19x` |

Linux x64 strict ASan/LSan/UBSan (`stage17_stress_bench --bench`, `0` findings): `stressA` `cpp=8.69ns vm=5084.5ns m1=1234.71ns m2=280.06ns`; `stressB` `cpp=539.35ns vm=4912.13ns m1=557.27ns m2=556.74ns`; `stressC` `cpp=1.66ns vm=3100.4ns m1=669.04ns m2=165.43ns`; `stressD` `cpp=3.72ns vm=2772.39ns m1=275.60ns m2=276.77ns`.

### Existing Suites After Stage 17 (`stage16`, `stage7`, `stage8`, `stage9`, `stage11`)

- **`stage16_entity_jit_tests --bench` (`tier2=8 inlined=3 pic_sites=2`):**
  - Win32: `cpp_virtual=2.508ns vm=475.687ns m1=23.547ns (20.20x) m2=23.096ns (20.60x)` (down from Stage 16 `94.19 / 54.68 ns`).
  - Win64: `cpp_virtual=1.737ns vm=304.116ns m1=28.369ns (10.72x) m2=25.905ns (11.74x)` (down from Stage 16 `74.27 / 52.78 ns`).
  - Linux x86: `cpp_virtual=0.938ns vm=572.893ns m1=46.806ns (12.24x) m2=46.654ns (12.28x)` (down from Stage 16 `96.07 / 54.10 ns`).
- **`stage7_weapon_perf_tests --bench` (`hits=50000`):** Win32 `cpp=6.496ns vm=557.934ns m1=40.686ns m2=41.144ns`; Linux x86 `cpp=0.617ns vm=653.67ns m1=45.81ns m2=43.13ns`.
- **`stage8_universal_api_bench`:** Win32 `m1=5.99ns (107.53x) m2=3.54ns (181.96x, 1.13x vs cpp_virt)`; Linux x86 `m1=5.79ns (122.61x) m2=3.54ns (200.68x, 1.25x vs cpp_virt)`.
- **`stage9_jit009_bench`:** Win32 `m1=5.87ns (103.84x) m2=3.79ns (160.83x, 0.91x vs cpp_virt) as_think_fast=12.604ns`; Linux x86 `m1=6.736ns (102.93x) m2=3.727ns (186.06x, 1.27x vs cpp_virt) as_think_fast=13.574ns`.
- **`stage11_client_tests` (`fast_entries=2051 M1 / 4101 M2`):** Win32 `m1=239.95ns (42.99x) m2=203.6ns (50.67x)`; Win64 `m1=156.05ns (42.04x) m2=127.8ns (51.33x)`; Linux x86 `m1=268.39ns (47.35x) m2=214.16ns (59.34x)`.

### Live Win32 `hlds.exe` `c1a3a` (6 Plugins + `as_plugin_reload weapon_glock`)

- **Mode 1 (`SafeFast`):** `plugins=6 modules=7 hooks=3 remaining_refs=0 exceptions=0 timeouts=0 gc_cur=0`, `compiled_funcs=21 tier1_funcs=18 tier2_funcs=3 osr_upgrades=3 fallback_funcs=0 intrinsics=141 direct_native=31`, `frame_avg_us=1 frame_p50_us=1 frame_p95_us=2 frame_p99_us=2 frame_max_us=134 inv_avg_us=32 inv_p50_us=3 inv_max_us=296`, exit `0`.
- **Mode 2 (`MaxPerf`):** `plugins=6 modules=7 hooks=3 remaining_refs=0 exceptions=0 timeouts=0 gc_cur=0`, pre-reload `compiled_funcs=733 tier1_funcs=2 tier2_funcs=731 (99.73%) fallback_funcs=0 intrinsics=214 direct_native=1044 direct_jit_calls=22 pic_sites=852 inlined_callees=4 fast_entries=4`, post-reload `compiled_funcs=762 tier1_funcs=2 tier2_funcs=760 (99.74%) fallback_funcs=0 intrinsics=222 direct_native=1115 direct_jit_calls=24 pic_sites=925 inlined_callees=4 fast_entries=4`, `frame_avg_us=0 frame_p50_us=1 frame_p95_us=2 frame_p99_us=2 frame_max_us=5 inv_avg_us=6 inv_p50_us=1 inv_p95_us=14 inv_p99_us=48 inv_max_us=62`, exit `0`.

## Stage 18 Update: `MaxPerf` (M2), `AdaptiveAuto` (M3), and Optional Patch A/B

All measurements below were collected on commit `39feaa1` using the revised `stage17_stress_bench --bench --rounds 11 --aa-check` harness (11 paired randomized rounds, shared runtime inputs, checksum parity across `cpp_min`, `cpp_equiv`, `M0`, `M1`, `M2`, and `M3`). Stage 17 results above remain preserved as a separate series. Raw JSON files and logs reside in `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage18-evidence/18.6-adaptive/`.

### 11-Round Paired Release Benchmarks (`HL_AS_JIT_OPT_PATCH=OFF`)

| Platform | Case | `cpp_min` (ns) | `cpp_equiv` (ns) | `M0` VM (ns) | `M1` SafeFast (ns) | `M2` MaxPerf (ns, IQR) | `M3` AdaptiveAuto (ns, IQR) | `100 * M2 / M3` | `M2 / cpp_equiv` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **Win32** | `stressA_het_ent` | `2.114` | `2.270` | `170.369` | `78.052` | **`11.285`** (`0.217`) | **`12.473`** (`0.554`) | `90.48%` | `4.97x` (down from `27.32x`) |
| **Win32** | `stressB_ray_aabb` | n/a | `41.250` | `236.850` | `53.030` | **`48.140`** (`2.150`) | **`51.450`** (`3.320`) | `93.57%` | `1.17x` |
| **Win32** | `stressC_client_frame` | `1.700` | `3.600` | `175.200` | `63.050` | **`17.150`** (`0.625`) | **`17.150`** (`0.350`) | **`100.00%`** | `4.76x` (down from `21.52x`) |
| **Win32** | `stressD_think_500` | `0.628` | `1.024` | `87.862` | `29.506` | **`13.042`** (`0.322`) | **`13.008`** (`0.517`) | **`100.26%`** | `12.74x` (down from `44.60x`) |
| **Linux x86-32** | `stressA_het_ent` | `2.611` | `2.638` | `178.339` | `81.208` | **`11.000`** (`0.149`) | **`11.157`** (`0.148`) | **`98.59%`** | `4.17x` (down from `22.78x`) |
| **Linux x86-32** | `stressB_ray_aabb` | n/a | `66.038` | `333.182` | `83.176` | **`79.969`** (`7.513`) | **`83.569`** (`4.436`) | `95.69%` | `1.21x` |
| **Linux x86-32** | `stressC_client_frame` | `2.142` | `7.187` | `235.466` | `60.498` | **`17.750`** (`0.132`) | **`17.798`** (`1.069`) | **`99.73%`** | `2.47x` (down from `15.43x`) |
| **Linux x86-32** | `stressD_think_500` | `0.959` | `0.929` | `133.927` | `24.906` | **`14.627`** (`0.615`) | **`15.012`** (`1.076`) | **`97.43%`** | `15.75x` (down from `26.19x`) |
| **Win64** | `stressA_het_ent` | `1.228` | `1.767` | `177.455` | `54.740` | **`20.043`** (`0.310`) | **`20.092`** (`0.409`) | **`99.76%`** | `11.34x` (down from `32.94x`) |
| **Win64** | `stressB_ray_aabb` | n/a | `34.110` | `208.130` | `42.830` | **`41.980`** (`0.360`) | **`42.610`** (`0.665`) | **`98.52%`** | `1.23x` |
| **Win64** | `stressC_client_frame` | `1.650` | `3.100` | `153.700` | `44.550` | **`10.200`** (`0.475`) | **`10.650`** (`0.375`) | `95.77%` | `3.29x` (down from `15.06x`) |
| **Win64** | `stressD_think_500` | `0.684` | `0.820` | `101.366` | `19.622` | **`8.186`** (`0.161`) | **`8.388`** (`0.235`) | **`97.59%`** | `9.98x` (down from `31.99x`) |

### 11-Round Paired Release Benchmarks (`HL_AS_JIT_OPT_PATCH=ON`)

| Platform | Case | `M2` MaxPerf (ns, IQR) | `M3` AdaptiveAuto (ns, IQR) | `100 * M2 / M3` | `aa_m2b` delta (ns) |
| --- | --- | ---: | ---: | ---: | ---: |
| **Win32** | `stressA_het_ent` | `11.310` (`0.530`) | `11.695` (`0.327`) | `96.71%` | n/a |
| **Win32** | `stressB_ray_aabb` | `49.400` (`3.875`) | `53.170` (`3.610`) | `92.91%` | n/a |
| **Win32** | `stressC_client_frame` | `16.950` (`0.625`) | `16.950` (`0.100`) | **`100.00%`** | n/a |
| **Win32** | `stressD_think_500` | `13.226` (`0.116`) | `13.318` (`0.886`) | **`99.31%`** | `+0.004` (`OFF`: `-0.002`) |
| **Linux x86-32** | `stressA_het_ent` | `11.017` (`0.660`) | `11.318` (`0.745`) | **`97.33%`** | n/a |
| **Linux x86-32** | `stressB_ray_aabb` | `78.939` (`1.190`) | `81.704` (`1.375`) | `96.62%` | n/a |
| **Linux x86-32** | `stressC_client_frame` | `17.489` (`0.278`) | `17.427` (`0.065`) | **`100.35%`** | n/a |
| **Linux x86-32** | `stressD_think_500` | `13.988` (`0.543`) | `13.973` (`0.238`) | **`100.11%`** | `+0.001` (`OFF`: `-0.059`) |
| **Win64** | `stressA_het_ent` | `20.266` (`0.278`) | `20.275` (`0.319`) | **`99.96%`** | n/a |
| **Win64** | `stressB_ray_aabb` | `41.050` (`0.195`) | `41.830` (`0.645`) | **`98.14%`** | n/a |
| **Win64** | `stressC_client_frame` | `9.400` (`0.775`) | `10.200` (`0.450`) | `92.16%` | n/a |
| **Win64** | `stressD_think_500` | `8.182` (`0.197`) | `8.424` (`0.304`) | **`97.13%`** | `+0.264` (`OFF`: `+0.202`) |

Counters confirmed effective fast paths on all three platforms: `stressA` `inlined=8 hoisted=1 intr=9 pic=0 m3_promo=5`; `stressB` `m3_promo=1 m3_t2=1 m3_fb=0`; `stressC` `m3_thin=22044 thin=22064 miss=0 m3_promo=1 m3_t2=1`; `stressD` `m3_thin=549980 thin=550064 miss=0`.

### `AdaptiveAuto` Poll Calibration (`stage18_jit_ceiling_tests --poll-calib`)

| Stride | Win32 500k (us) | Win32 Stop (ms) | Win32 Steps | Linux x86-32 500k (us) | Linux x86-32 Stop (ms) | Linux x86-32 Steps |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `256` | `301` | `5.153` | `188417` | `306` | `3.100` | `250113` |
| **`4096`** | **`262`** | **`5.315`** | **`196609`** | **`263`** | **`3.104`** | **`253953`** |
| `16384` | `256` | `7.095` | `262145` | `255` | `3.128` | `262145` |
| `65536` | `262` | `7.204` | `262145` | `259` | `3.215` | `262145` |

`4096` cuts 500k cheap-loop overhead by 13.0% on Win32 and 14.1% on Linux x86-32 relative to `256` while keeping interruption latency near `256`.

### Stage 18.5 `HL_AS_JIT_OPT_PATCH` Verdict

The patch remains opt-in (`OFF` default). It delivers a lock-free `jitThinFunction` read and fixes the upstream AngelScript 2.39.0 `asBC_REFCPY`/`asBC_RefCpyV` self-assignment UAF, with modest throughput deltas on synthetic microbenchmarks (`0.5%` to `8%`, overlapping IQR noise on some cases). See `halflife-angelscript-stage18-evidence/18.5-patch/SUMMARY.md`.

## Stage 18.8 Note: Guard-Miss Fast-Path Overhead and Pending Paired Comparison

- In `scripting/jit/EmitTier2.cpp`, `notifyAdaptiveGuardMiss` is placed solely inside the cold `typeMissFallback` block after every arm `cmp`/`je` check in both poly-inline and mono-inline `EmitCallIntfPic`, adding zero instructions to the speculative hit fast path (recorded in `halflife-angelscript-stage18-8-evidence/working/req2-hit-path-proof.txt`).
- Full 11-round paired randomized benchmarks plus fresh-process repeat comparing the frozen Stage 18.8 candidate against published Stage 18 (`f63bac3cd4cddc7ada9c65571127401f9140a167`) are executed by the independent Helium High verifier on the frozen SHA and stored in `halflife-angelscript-stage18-8-evidence/<sha>/pass1/`.

## Stage 18.8 Final Review: Alternating Paired Release Benchmarks (`f63bac3` vs Candidate)

Pre-freeze alternating paired runs (`bench_alternating_paired.py`: 11 balanced randomized `AB`/`BA` pairs, `inner_rounds=3`, fresh A/A controls, idle CPU, frozen noise margin `max(5.0%, 3.0 * IQR)`) stored under `halflife-angelscript-stage18-8-evidence/working-final-review/benchmarks/`. Windows host: `12th Gen Intel(R) Core(TM) i7-12700KF`, power plan `Balanced (381b4222-f694-41f0-9685-ff5bb260df2e)`. Linux x86-32: GCC 13.3 `-m32` Release inside `hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18`.

| Run | `stressA` M2 / M3 (paired %, M3/M2) | `stressB` M2 / M3 (paired %, M3/M2) | `stressC` M2 / M3 (paired %, M3/M2) | `stressD` M2 / M3 (paired %, M3/M2) | JIT Verdict |
| --- | --- | --- | --- | --- | --- |
| `win32_off` | `-1.64%` / `-0.75%` (`98.3%`) | `-3.47%` / `+0.50%` (`94.7%`) | `+0.29%` / `+0.59%` (`103.0%`) | `+0.14%` / `+2.19%` (`96.2%`) | All `WITHIN_NOISE` |
| `win32_off_repeat` | `-1.39%` / `-2.45%` (`99.6%`) | `-2.19%` / `-1.34%` (`94.5%`) | `-0.29%` / `-0.29%` (`100.6%`) | `-0.93%` / `+0.96%` (`93.3%`) | All `WITHIN_NOISE` |
| `win32_on` | `-1.05%` / `-0.35%` (`99.2%`) | `-2.83%` / `-1.78%` (`95.0%`) | `-1.14%` / `+0.30%` (`100.0%`) | `-0.73%` / `-0.26%` (`100.4%`) | All `WITHIN_NOISE` |
| `win32_on_repeat` | `+1.85%` / `-0.47%` (`102.1%`) | `-1.39%` / `-1.50%` (`96.3%`) | `-0.87%` / `-0.29%` (`98.8%`) | `+1.62%` / `+0.58%` (`100.3%`) | All `WITHIN_NOISE` |
| `win64_off` | `-0.86%` / `+0.09%` (`100.5%`) | `-0.45%` / `-1.04%` (`98.1%`) | `-9.05%` / `-9.63%` (`100.5%`) | `-2.61%` / `-1.97%` (`98.3%`) | All `WITHIN_NOISE` / `IMPROVEMENT` |
| `win64_off_repeat` | `+0.14%` / `-1.04%` (`100.6%`) | `-0.40%` / `-1.29%` (`98.8%`) | `-7.34%` / `-8.33%` (`98.0%`) | `-2.38%` / `-2.90%` (`100.0%`) | All `WITHIN_NOISE` / `IMPROVEMENT` |
| `win64_on` | `+0.32%` / `+0.04%` (`99.5%`) | `+0.91%` / `-0.43%` (`99.3%`) | `+7.21%` / `+8.13%` (`100.4%`) | `+4.32%` / `+3.71%` (`96.5%`) | All `WITHIN_NOISE` (see note) |
| `win64_on_repeat` | `-0.37%` / `+1.19%` (`98.9%`) | `+0.39%` / `-0.57%` (`99.6%`) | `+8.37%` / `+5.63%` (`98.2%`) | `+4.86%` / `+4.27%` (`97.7%`) | All `WITHIN_NOISE` (see note) |
| `linux_x86_off` | `+1.15%` / `+0.66%` (`98.5%`) | `-0.57%` / `+1.03%` (`96.2%`) | `+0.07%` / `+0.76%` (`97.5%`) | `+0.54%` / `-1.63%` (`97.7%`) | All `WITHIN_NOISE` |
| `linux_x86_on` | `+1.03%` / `+1.15%` (`100.1%`) | `-0.47%` / `+0.98%` (`96.5%`) | `+1.27%` / `+0.21%` (`99.8%`) | `-0.60%` / `+0.30%` (`98.8%`) | All `WITHIN_NOISE` |

- **F6 resolution (`win32_off` `stressB_ray_aabb` and `win32_on` `stressC_client_frame`):** Prior `82.8%`/`77.4%` readings were transient host load. Under idle alternating paired runs, `win32_off` `stressB` `M3/M2` is `94.7%`/`94.5%` (vs `f63bac3` `96.7%`/`94.6%`, `WITHIN_NOISE`) and `win32_on` `stressC` `M3/M2` is `100.0%`/`98.8%` (vs `f63bac3` `101.2%`/`99.7%`, `WITHIN_NOISE`).
- **Non-JIT `win64_on` layout shift note:** In `win64_on` and `win64_on_repeat`, pure AngelScript VM `stressA_het_ent | m0` shifted `+12.17%`/`+13.17%` (`162.06` -> `184.78ns`) and pure C++ `stressD_think_500 | cpp_equiv` showed a quantized 1-cycle flip (`0.840` <-> `1.048ns`) that flipped in the opposite direction on `win32_on` and `win64_off` (`-19.69%` to `-20.04%`). Verified zero content diff in staged AngelScript sources (`git diff --no-index --ignore-cr-at-eol` exit `0`, identical patch SHA-256 `b8ba3826...`). Base clone checked out `angelscript.h` with CRLF (`76939` bytes) vs candidate LF (`74894` bytes), shifting the embedded staging hash directory string and MSVC binary layout. All JIT `M1`/`M2`/`M3` rows remain `WITHIN_NOISE`.

## Stage 18.8 F6 Closure: Historical Paired Benchmarks (`f63bac3` vs Candidate)

Paired alternating runs (`halflife-angelscript-stage18-8-evidence/scripts/bench_historical_paired.py`: 11 balanced randomized `AB`/`BA` pairs, 3 A/A pairs per config, idle CPU, frozen noise margin `max(5.0%, 3.0 * paired_delta_iqr_pct)`, C++/VM/JIT separated) covering all five historical targets with zero platform exclusions: `stage7_weapon_perf_tests --bench`, `stage8_universal_api_bench`, `stage9_jit009_bench`, `stage11_client_tests`, and `stage16_entity_jit_tests --bench`. Raw logs and JSON summaries stored under `halflife-angelscript-stage18-8-evidence/working-f2-f6/historical_benchmarks/`.

| Run (seed) | `stage7` `jit_maxperf` | `stage8` `as_jit_maxperf` | `stage9` `as_jit_maxperf` / `as_think_fast` | `stage11` `as_jit_maxperf` | `stage16` `mode2` | JIT Regressions |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `win32_off` (`188061`) | `+1.55%` | `+0.00%` | `+4.49%` / `-1.26%` | `-0.96%` | `-0.28%` | `0` |
| `win32_off_repeat` (`188062`) | `+0.50%` | `+0.00%` | `+3.08%` / `-0.29%` | `+1.45%` | `+2.85%` | `0` |
| `win32_on` (`188063`) | `+3.71%` | `+0.00%` | `+2.22%` / `+0.84%` | `+0.44%` | `+0.90%` | `0` |
| `win32_on_repeat` (`188064`) | `-0.44%` | `+1.14%` | `+3.38%` / `+3.12%` | `-0.23%` | `-0.95%` | `0` |
| `win64_off` (`188065`) | `-1.15%` | `-1.62%` | `+0.54%` / `-4.42%` | `-1.01%` | `+0.33%` | `0` |
| `win64_on` (`188066`) | `+0.44%` | `+3.06%` | `+0.28%` / `-5.14%` | `+0.37%` | `+0.00%` | `0` |
| `lx86_off` (`188067`) | `-1.13%` | `+1.93%` | `-0.05%` / `-0.32%` | `+5.07%` | `-2.06%` | `0` |
| `lx86_on` (`188068`) | `-1.13%` | `-2.21%` | `+0.00%` / `-2.25%` | `-0.07%` | `-0.85%` | `0` |

- Across all 8 runs (`6` Release configs + `2` Win32 fresh-process repeats), **0 material JIT regressions** occurred (`stage9.as_think_fast` on `win64_on` improved `-5.14%`).
- On `win64_on`, pure AngelScript VM `stage16.vm` shifted `+9.37%` (`300.98` -> `327.57ns`, margin `6.52%`), whereas on `win64_off` `stage16.vm` improved `-3.87%` (`307.60` -> `297.04ns`) and `stage11.as_vm` improved `-5.55%` (`6750.30` -> `6367.35ns`), consistent with the CRLF/LF staging-path MSVC layout shift noted above.
