# JIT and AOT Backend Evaluation (Stage 12)

## Summary Recommendation

Retain the shipped dual-backend architecture for Half-Life 1 AngelScript:
- **x86 (Win32 and Linux i386):** Ahead-of-time C transpilation (`bytecode2c`) compiled with MSVC `v143` (`/O2 /Oi /Ot /GL /LD /MT /LTCG`) or GCC 13 (`-m32 -O3 -msse2 -mfpmath=sse -flto -shared -fPIC`).
- **x64 (Linux sanitizer and dev host):** In-process `angelsea` MIR JIT (`mir-jit-x64`).

Replacing either backend with Cranelift or LLVM ORC JIT is not justified for GoldSrc modding due to toolchain footprint, `/MT` CRT constraints, SteamRT compatibility, compile latency, and the already achieved near-C++ steady-state performance on x86 AOT.

## Measured Baselines

All measurements below come from verified independent pass logs in this repository:

| Workload | Platform / Backend | VM (interp) | Mode 1 (SafeFast) | Mode 2 (MaxPerf) | Speedup vs VM | Reference C++ |
| --- | --- | --- | --- | --- | --- | --- |
| `stage9_jit009_bench` (Stage 10 Pass 1) | Win32 `aot-x86` | `779.29ns` | `12.27ns` | `19.41ns` | `63.51x` (M1) / `40.15x` (M2) | `cpp_inlined=1.98ns`, `cpp_virtual_hl1=5.04ns` |
| `stage9_jit009_bench` (Stage 10 Pass 1) | Linux x86 `aot-x86` | `939.086ns` | `11.274ns` | `9.7135ns` | `83.30x` (M1) / `96.68x` (M2) | `cpp_inlined=1.51ns`, `cpp_virtual_hl1=7.55ns` |
| `stage9_jit009_bench` (Stage 10 Pass 1) | Linux x64 `mir-jit-x64` (ASan/UBSan) | `4699.31ns` | `190.779ns` | `189.766ns` | `24.63x` (M1) / `24.76x` (M2) | `cpp_inlined=6.51ns`, `cpp_virtual_hl1=63.51ns` |
| `stage11_client_tests` (Stage 11 Pass 2) | Win32 `aot-x86` | `11376.1ns` | `759.8ns` | `408.1ns` | `14.97x` (M1) / `27.88x` (M2) | Client 1:1 HUD/event path |
| `stage11_client_tests` (Stage 11 Pass 2) | Linux x86 `aot-x86` | `14935.9ns` | `590.826ns` | `236.945ns` | `25.28x` (M1) / `63.04x` (M2) | Client 1:1 HUD/event path |
| `stage11_client_tests` (Stage 11 Pass 2) | Linux x64 `mir-jit-x64` (ASan/UBSan) | `71174.7ns` | `10393.9ns` | `10410.8ns` | `6.85x` (M1) / `6.84x` (M2) | Client 1:1 HUD/event path |

In live HLDS on `c1a3a` (Stage 10 Pass 1, 4 entity mods with `2,213` AOT functions and `0` fallbacks):
- Win32 `hlds.exe`: `frame_avg_us=1`, `frame_p95_us=2`, `frame_max_us=19`.
- Linux x86 `hlds_linux`: `frame_avg_us=1`, `frame_p95_us=2`, `frame_max_us=4`.

## Backend Comparison

| Criterion | Shipped C AOT (x86) | Shipped MIR JIT (x64) | Cranelift (`cranelift-jit`) | LLVM ORC JIT |
| --- | --- | --- | --- | --- |
| Target x86 32-bit support | Mature (MSVC + GCC `-m32`) | x64 only (no 32-bit backend in `asea-1`) | Partial/experimental i686, primary focus x64/AArch64 | Mature, heavy setup |
| Win32 `/MT` static CRT | Native via `cl /MT` | N/A on x86 | Rust toolchain + staticlib ABI bridge | Large static libs, slow link |
| x86 `__thiscall` and `sret` | Handled by host C compiler | N/A on x86 | Requires manual ABI shims | Supported, complex IR lowering |
| Added dependency footprint | Zero runtime deps (compiler used offline) | Small C library (`vendor/mir`) | Rust compiler + Cargo + ~10-20 MB binary | Hundreds of MB headers/libs, +40-100 MB binary |
| Steady-state throughput | Best (`9.7ns`-`12.3ns`, `1.29x` of C++ virtual) | Fast for dev/sanitizers | Good (typically 1.1x-1.4x slower than LLVM `-O3`) | Equivalent to C AOT `-O3` |
| Compile latency | Offline (seconds via `package_mod.py --build-aot`) | Milliseconds in-process | Tens of ms in-process | Hundreds of ms to seconds in-process |
| Sanitizer hygiene | Verified 0 ASan/LSan/UBSan in C + VM path | Verified 0 ASan/LSan/UBSan (`18/18` CTest) | External FFI complicates LSan/MSan | Complex sanitizer runtime alignment |
| Reproducible SteamRT build | Unchanged (`gcc-5` `scout` untouched) | Separate x64 Docker profile | Requires Rust cross-target packaging | Requires custom LLVM 32-bit build |

## Decision and Future Trigger

1. **Keep C AOT for production x86 servers and clients.** Generated `.aot.dll` / `.aot.so` artifacts achieve `15x`-`97x` speedups over the AngelScript VM with `0` compiler warnings, `0` fallbacks, deterministic packaging via `tools/package_mod.py --build-aot`, and zero extra runtime memory overhead in `hlds` or `client`.
2. **Keep MIR JIT for Linux x64 testing and sanitizer runs.** It compiles scripts instantaneously in-process and runs cleanly under strict ASan, LSan, and UBSan.
3. **Re-evaluate Cranelift only if** a future stage requires sub-50ms in-process native JIT on 64-bit GoldSrc replacements (such as Xash3D-FWGS x64) where invoking an external C compiler is not practical. Even then, keep `angelsea`'s IR frontend and swap only the codegen target.
