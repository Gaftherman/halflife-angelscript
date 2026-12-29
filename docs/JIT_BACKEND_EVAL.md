# JIT and AOT Backend Evaluation (Updated Stage 19A)

## Updated Decision: Retire Offline AOT in Favor of In-Process x86-32 AsmJit JIT

Stages 4 through 12 shipped a dual-backend architecture:
- **x86 (Win32 and Linux i386):** Offline C transpilation (`bytecode2c`) compiled with MSVC `v143` or GCC 13 `-m32` into `.aot.dll` / `.aot.so`.
- **x64 (Linux sanitizer and dev host):** In-process `angelsea` MIR JIT (`mir-jit-x64`).

Why offline AOT existed on x86: `external/angelscript-jit` (`angelsea`) delegates runtime machine code generation to `vendor/mir` (`asea-1` commit `e317b0455fa22dcf4b75b4cb5dc960465041fa34`). MIR targets 64-bit architectures only (`x86_64`, `aarch64`, `ppc64`, `s390x`, `riscv64`) and has no 32-bit x86 backend, so `angelsea` sets `ASEA_NO_MIR=ON` when `sizeof(void*) == 4` and leaves `register_function()` empty without a precompiled `.aot.dll` / `.aot.so`.

Why offline AOT is being retired: forcing modders to run an offline C compiler step (`hl_as_aot_compiler` / `build_mod_aot.py` / `--build-aot`) whenever a `.as` script changes does not match modern JIT scripting expectations. After Stage 13 is published on `exp/angelscript-hl1`, that commit will be frozen on `archive/hl1-aot-legacy` (unmaintained reference), and Stage 14 will implement a **clean-room, in-process x86-32 native JIT** backed by `asmjit/asmjit` (Zlib license) and remove all AOT code from the active branch.

## Reference Analysis: `angelscript_jit_x86` and `sven_jit`

We reviewed both [DrAbcOfficial/angelscript_jit_x86](https://github.com/DrAbcOfficial/angelscript_jit_x86) and [DrAbcOfficial/sven_jit](https://github.com/DrAbcOfficial/sven_jit):

1. **License boundary (blocker against code reuse):** Both repositories are licensed under **GNU GPL-3.0**, which is incompatible with the Valve Half-Life 1 SDK license in `README.md`. No code may be copied from or linked to either repository. Our Stage 14 implementation will be written clean-room on top of official `asmjit/asmjit` (**Zlib** license, static `/MT` and `-m32` compatible).
2. **Validated empirical architecture:** `sven_jit` demonstrates that static `AsmJit` works reliably inside 32-bit GoldSrc dedicated servers on both Windows and Linux with runtime CPU feature detection (SSE2 baseline, optional AVX2 without silent fallback).
3. **Key improvements for our Stage 14 clean-room engine:**
   - Target **AngelScript 2.39.0** directly via `asIJITCompilerV2` (avoiding `angelscript_jit_x86`'s pinned 2.36.1 private offsets).
   - No binary signature scans or inline hooks (`sven_jit`'s `line_callback_patch.cpp`), because we own `ScriptContextPool` and already support cooperative backedge and non-leaf entry polling.
   - Standard x86 JIT optimizations implemented clean-room: hot-local caching in GPR/XMM registers (flushed only across C++ boundaries), `CMP + Jcc` fusion, `valueRegister` forwarding, SSE2 scalar/packed float emission, direct C++ system calls (`__cdecl`/`__thiscall`/`__stdcall`), and safe C helper fallbacks for rare opcodes.
   - HL1-specific machine-code intrinsics: `Vector` scalar replacement in XMM registers, inline `entvars_t` access (hoisted safety guards in Mode 1 `SafeFast`, unchecked in Mode 2 `MaxPerf`), inline `array<T>::opIndex`, inline POD constructors, and direct C++ to JIT fast dispatch bypassing `Prepare`/`Execute` overhead.

## Historical Baselines (Stages 10 to 12, Pre-Retirement AOT and MIR JIT)

Measurements retained from independent pass logs before Stage 14 replaces AOT:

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

| Criterion | Stage 14: Clean-Room `AsmJit` (x86-32) | Legacy C AOT (retiring) | `libtcc` (TinyCC) | Cranelift | LLVM ORC JIT |
| --- | --- | --- | --- | --- | --- |
| Compile model | In-process RAM (ms) | Offline C compiler (rejected) | In-process RAM (ms) | In-process RAM (tens of ms) | In-process RAM (hundreds of ms) |
| x86 32-bit support | Native (Win32 + Linux `-m32`) | Mature | Yes | Partial/experimental i686 | Mature, heavy setup |
| License compatibility | **Zlib** (static `/MT` safe) | N/A | LGPL-2.1 (restricts `/MT`) | Apache-2.0 | Apache-2.0 w/ LLVM exc. |
| Binary footprint | ~300 KB | 0 runtime bytes | ~300 KB | ~10-20 MB + Rust toolchain | +40-100 MB |
| Steady-state throughput | Target 30x-80x vs VM (SSE2) | 15x-97x vs VM | 8x-20x vs VM (x87, weak RA) | High | Highest (`-O3`) |
| Win32 `/MT` + SteamRT | Native static lib | Native | Requires patches + DLL | Rust FFI bridge | Heavy static libs |

## Stage 14 Transition Plan

1. Freeze the verified Stage 13 published SHA onto `archive/hl1-aot-legacy` (read-only archive branch).
2. Add pinned `asmjit/asmjit` (Zlib) under `external/asmjit` (`ASMJIT_STATIC=TRUE`, `ASMJIT_NO_FOREIGN=TRUE`, `ASMJIT_NO_UJIT=TRUE`).
3. Build clean-room `scripting/jit/` implementing `asIJITCompilerV2` for Win32 x86 and Linux i386 with SSE2 baseline, optional AVX2, HL1 intrinsics, cooperative polling, and fast dispatch.
4. Delete all AOT artifacts from the active branch (`tools/hl_as_aot_compiler.cpp`, `tools/build_mod_aot.py`, `--build-aot`, `TryLoadAot`/`ExportModuleC`, `scripts/aot/`, and CI AOT steps) once Stage 14 passes the official `test_feature` suite and benchmarks on Win32, Linux x86, and Linux x64 sanitizers.


## Stage 14 Implemented Architecture (Unified `asmjit/asmjit` Backend)

Stage 14 executed the transition plan above on `codex/hl1-stage14-asmjit-x86-remove-aot`:
- **Archive branch:** `archive/hl1-aot-legacy` frozen at `2ae24c82bca76d954e193a180735c3e8909cb336`.
- **Pinned dependency:** `external/asmjit` (`asmjit/asmjit` at `c5e044a02494a0f01c2399940b7cd50e59880d67`, Zlib license, static `/MT` and `-m32` / `-m64`).
- **Removed:** `external/angelscript-jit`, `cmake/patches/angelscript-jit-hl1.patch`, `tools/hl_as_aot_compiler.cpp`, `tools/build_mod_aot.py`, and all AOT CMake/CI/packaging steps.
- **Unified backend:** Clean-room `hl::scripting::jit` under `scripting/jit/` (`asIJITCompilerV2`) running identically across Win32 x86, Linux x86 `-m32`, and Linux x64 strict ASan/LSan/UBSan with runtime CPU detection (`CpuInfo::host()`, SSE2 mandatory baseline, AVX2/FMA detected).
- **Verified results:** See [BENCHMARKS.md](BENCHMARKS.md) and [JIT_ISSUES.md](JIT_ISSUES.md).

## Stage 19A Update: Progressive SSA IR and Final Backend Disposition

Stage 19A evaluated both incremental AsmJit optimizations and an opt-in progressive Typed SSA IR (`scripting/jit/ir/`):
- **Production default:** Incremental Tier 1 + Tier 2 AsmJit with `thin`, `thin_typed`, `thin_guarded`, and `thin_array` fast entries (`useSsaTier2=false`, `HL_AS_JIT_OPT_PATCH=OFF`).
- **Opt-in progressive SSA IR (`HL_JIT_USE_SSA_TIER2=1|auto`):** Adds dominators, strict verifier, GVN, LICM, canonical IV BCE, AVX2/SSE2 integer reductions, bit-exact `addss` unrolling, and 4x scalar unrolling with hoisted magic-multiply constants. Low-noise A/B scored `96/96 WITHIN_NOISE` vs legacy Tier 2, with automatic fallback on unsupported functions.
- **Architectural dispositions (`experiments/arch_audit_19a8b.md`):** Disposed with evidence: call-graph IPA/IPCP (beyond `EmitInlinedBody` `inlConstInt32`/`seedConstInt32`), speculative value cloning, generic non-`Vector` POD SROA, per-BB edge PGO counters, general Tier 3 IR/LLVM backend, and expanding `HL_AS_JIT_OPT_PATCH`. Only narrow single-shot Tier 2 -> Tier 2+ promotion reusing `RetireEntryLocked`/`m_codeEpoch`/`ssaAutoProfitable` was flagged `PROTOTYPE`.
