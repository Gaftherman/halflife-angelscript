# angelscript-jit (angelsea) Compatibility and Performance Issues

This document tracks every compile-time, runtime, sanitizer, and performance issue observed while integrating [`angelscript-tools/angelscript-jit`](https://github.com/angelscript-tools/angelscript-jit) (`angelsea` v0.3.3, pin `680351afa50b01563a85c7d5686e13ec1bc88861`) with Half-Life 1 AngelScript (`anjo76/angelscript` 2.39.0 at `4857f0b48a3122967478417c1270ecef1f4fe590`).

All upstream fixes live strictly on the local branch `fix/hl1-stage6-jit-opt` (branched from `fix/hl1-stage4-compat` at `2da41ad`, never pushed upstream) and are exported to [angelscript-jit-hl1.patch](../cmake/patches/angelscript-jit-hl1.patch) (LF line endings, SHA-256 `5b67214a0812f74fefc3d421817b8d4479f4a13e837800f9afe7f22b9de95967`). `cmake/Stage4Jit.cmake` applies the patch to a staged build-tree copy so `external/angelscript-jit` remains untouched.

## Summary of Patched Upstream Issues

| ID | Local Commit | Severity | Affected Area | Status |
| --- | --- | --- | --- | --- |
| JIT-001 | `f7fe1f5` | Blocker (UBSan) | `include/angelsea/config.hpp` (`JitConfig::LogTargets`, `fallback_after_instruction`) | Fixed in patch |
| JIT-002 | `2da41ad` | Blocker (UBSan) | `include/angelsea/detail/bytecodeinstruction.hpp`, `mirjit.hpp/.cpp`, `bytecode2c.cpp` | Fixed in patch |
| JIT-003 | `8505a4b` | Performance (`PERF-001`) | `config.hpp`, `runtime.{hpp,cpp}`, `runtimeheader.hpp`, `mirjit.cpp`, `bytecode2c.cpp` | Fixed in patch (`backedge_suspend_poll`) |
| JIT-004 | `8505a4b` | Portability / ABI | `config.hpp`, `bytecode2c.cpp`, `runtime.{hpp,cpp}` (`LINUX_GCC_X86`, MSVC guards) | Fixed in patch |
| JIT-005 | `f7b1a92` | Blocker (AOT `/TC`) | `include/angelsea/detail/bytecode2c.hpp` (`emitted_forward_decls`) | Fixed in patch |

## JIT-001: Invalid Enum Values in `JitConfig` Defaults Under UBSan

- **Upstream location:** `include/angelsea/config.hpp` lines 30 (`LogTargets::verbose = asEMsgType(-1)`), 90 (`fallback_after_instruction = asEBCInstr(-1)`), and 105 (`asEBCInstr(255)`).
- **Exact error (Linux x64 GCC 13, `-fsanitize=address,undefined -fno-sanitize-recover=all`):**
  ```text
  external/angelscript-jit/include/angelsea/config.hpp:45:9: runtime error: load of value 4294967295, which is not a valid value for type 'asEBCInstr'
      #0 angelsea::JitConfig::Debug::Debug(angelsea::JitConfig::Debug const&)
      #1 angelsea::JitConfig::JitConfig(angelsea::JitConfig const&)
      #2 angelsea::detail::MirJit::MirJit(angelsea::JitConfig const&, asIScriptEngine&)
  ```
- **Root cause:** `asEBCInstr` has valid range `[0, 255]`, and `asEMsgType` only defines `0, 1, 2`. Storing `-1` in either enum triggers undefined behavior on copy/load under `-fsanitize=enum`.
- **Fix (`f7fe1f5`):** Changed `LogTargets` fields to `int` (source-compatible with `asEMsgType` and matching `log_at()`'s existing `int type = -1` logic) and changed `fallback_after_instruction` to `asBC_MAXBYTECODE` (`201`, a named enumerator that never appears in finalized bytecode) in both `#ifndef ASEA_NO_DEBUG` and `#else` branches.
- **Suggested upstream issue:** Store negative-disabled log severities as `int` and use `asBC_MAXBYTECODE` (or `std::optional<asEBCInstr>`) for `fallback_after_instruction`.

## JIT-002: Misaligned `asPWORD&`/`asQWORD&` Reference Binding in `InsRef`

- **Upstream locations:**
  - `include/angelsea/detail/bytecodeinstruction.hpp:33,35`
  - `src/angelsea/detail/bytecode2c.cpp:303,307`
  - `include/angelsea/detail/mirjit.hpp:83`
  - `src/angelsea/detail/mirjit.cpp:996,1116,1127,1228,1440,1455`
- **Exact error (Linux x64 GCC 13, strict UBSan):**
  ```text
  include/angelsea/detail/bytecodeinstruction.hpp:35:57: runtime error: reference binding to misaligned address 0x517000000404 for type 'asPWORD', which requires 8 byte alignment
      #0 angelsea::detail::InsRef::pword0(unsigned long) const
      #1 angelsea::detail::MirJit::setup_jit_callback(...)
  ```
- **Root cause:** AngelScript bytecode is `DWORD`-aligned (4 bytes). On 64-bit targets, `asBC_PTRARG` / `asBC_QWORDARG` cast `pointer + offset + 1` to `asPWORD*` / `asQWORD*` (8-byte alignment), and returning them by reference triggers UBSan immediately on entry registration.
- **Fix (`2da41ad`):** Changed `InsRef::qword0()` and `InsRef::pword0()` to return by value via `std::memcpy`, added `InsRef::set_pword0()` (using `std::memcpy`) and `InsRef::pword0_slot()` returning `asDWORD*`, and updated `jit_entry_args` to store `asDWORD*` slots restored via `std::memcpy`.
- **Suggested upstream issue:** Avoid returning aligned references to packed bytecode operands in `InsRef`.

## Integration Issues Encountered (Project / Packaging Side)

1. **CRLF vs LF patch application on Windows:** Upstream `angelscript-jit` files check out with CRLF under Windows default Git config while `cmake/patches/angelscript-jit-hl1.patch` is LF. `cmake/Stage4Jit.cmake` passes `git -c core.autocrlf=false apply --ignore-whitespace --whitespace=nowarn` so staging succeeds identically on Windows and Linux.
2. **Large unused vendored test trees during staging:** `vendor/mir/c-tests` alone holds 1,381 files (out of ~1,857 total in `external/angelscript-jit`), which slows bind-mounted Docker `file(COPY)`. `cmake/Stage4Jit.cmake` excludes `vendor/mir/{c-tests,c-benchmarks,mir-tests,adt-tests}` and `vendor/fmt/{test,doc}` while preserving `tests/aot/msvc_shim.h`.
3. **Consumer ODR/layout guard (`HL_ENABLE_JIT`):** Previously, `HL_ENABLE_JIT=1` was `PRIVATE` on `hl_script_runtime` while `ScriptJitManager` guarded `m_jit` with `#ifdef HL_ENABLE_JIT`, causing an 8-byte `sizeof(ScriptRuntime)` mismatch caught by ASan/UBSan in `script_runtime_tests` and `stage3_dispatch_tests`. Fixed by using an opaque `void* m_jitHandle` in `ScriptJitManager` and exporting `HL_ENABLE_JIT=1` / `ASEA_NO_MIR=1` as `PUBLIC`.
4. **Per-function AOT bytecode fingerprinting:** `Jit::LoadAot` validates fingerprints per function rather than all-or-nothing per module. Modifying a single function (`bench_compute_tampered.as`: `200` -> `201` in `CmdBenchCompute`) still loads the 3 unchanged functions (`loaded=3`, `module_funcs=4`) and falls back to the VM only for the modified function. This is safe and expected, though consumers expecting strict whole-module invalidation should additionally hash the `.as` source bundle.

## JIT-003: Backedge Suspend Polling for SafeFast Mode (`PERF-001`)

- **Fix (`8505a4b`):** Added `JitConfig::backedge_suspend_poll` and `asea_poll_suspend(asSVMRegisters*)`. When `backedge_suspend_poll` is enabled in Mode 1 (`SafeFast`), compiled traces stay intact across `asBC_SUSPEND`, direct script calls, direct system calls, and `array_access` fast paths, while backward branches poll `asea_poll_suspend` every 256 iterations with full register spill/reload.

## JIT-004: Linux x86 (`-m32`) Direct Call ABI and MSVC Attribute Guards

- **Fix (`8505a4b`):** Added `AbiMask::LINUX_GCC_X86` (SysV i386: `this` passed as first stack argument with no dummy `EDX`; complex `sret` returns safely fall back to avoid `ret $4` callee-pop mismatch) and replaced bare `[[gnu::hot]]`/`[[gnu::always_inline]]` with `ASEA_HOT`/`ASEA_ALWAYS_INLINE` macros guarded for MSVC.

## JIT-005: Duplicate Module-Wide Typedefs in AOT C Output

- **Fix (`f7b1a92`):** `emit_forward_declaration` previously deduplicated against per-function `FnState::emitted_symbols` while appending to module-wide `forward_declarations`, emitting duplicate `typedef struct { ... } asea_aot_abi<id>;` declarations across functions returning `Vector` or `EHANDLE` (rejected by MSVC `/TC`). Added `ModuleState::emitted_forward_decls` so each module-wide declaration is emitted once.

## Mode 1 (`SafeFast`) vs Mode 2 (`MaxPerf`) Caveats and Open Issues

### PERF-001: Mode 1 (`hack_ignore_suspend = false`) Is Slower Than the Interpreter on Tight Loops

- **Observed behavior (50x in-process loops across all three platforms):**
  - Win32 MSVC x86 AOT: `bench_compute` M0 `539–567 us` vs M1 `972–1006 us` vs M2 `14–15 us` (~36.6×); `bench_arrays` M0 `2258–2274 us` vs M1 `3238–3344 us` vs M2 `119–130 us` (~18.2×); `bench_native` M0 `608–622 us` vs M1 `664–667 us` vs M2 `489–496 us` (~1.25×).
  - Linux x86 GCC 13 `-m32` AOT: `bench_compute` M0 `592–595 us` vs M1 `1086–1103 us` vs M2 `14–15 us` (~40.6×); `bench_arrays` M0 `2453–2538 us` vs M1 `3681–3733 us` vs M2 `74–130 us` (~26.3×); `bench_native` M0 `185–199 us` vs M1 `1030–1107 us` vs M2 `52–69 us` (~3.2×).
  - Linux x64 GCC 13 MIR JIT: `bench_compute` M0 `338–348 us` vs M1 `825–838 us` vs M2 `14 us` (~24.5×); `bench_arrays` M0 `1662–1813 us` vs M1 `2806–2859 us` vs M2 `107–108 us` (~16.0×); `bench_native` M0 `129–132 us` vs M1 `224–226 us` vs M2 `23 us` (~5.6×).
  - See [BENCHMARKS.md](BENCHMARKS.md) for full tables including percentiles and HLDS smokes.
- **Root cause:** Mode 1 keeps `asEP_BUILD_WITHOUT_LINE_CUES = 0` and `hack_ignore_suspend = false` to preserve strict `SetLineCallback` timeout/step enforcement inside `ScriptContextPool`. Every `asBC_SUSPEND` instruction exits compiled code back into the AngelScript VM dispatch loop, turning tight loops into transition-overhead benchmarks.
- **Safety trade-off:**
  - **Mode 1 (`SafeFast`, default):** Safe against runaway/infinite loops (`while (true) {}` aborts with `TIMEOUT`), suitable for untrusted/mod scripts and general gameplay hooks, but incurs line-callback VM bounce overhead on compute-heavy loops.
  - **Mode 2 (`MaxPerf`, opt-in):** Sets `asEP_BUILD_WITHOUT_LINE_CUES = 1`, `hack_ignore_suspend = true`, and enables the `CScriptArray` `array_access` fast path (`eager = true`). Delivers massive speedups (up to ~36x on Win32 x86 AOT compute), **but disables step/time preemption inside pure script loops** (an infinite loop will hang the thread). Use Mode 2 only for trusted scripts and controlled benchmarks.
- **Future upstream/project work:** Implement a lightweight periodic/loop-backedge poll (e.g., decrementing an atomic/context step counter or deadline check only on backward branches instead of exiting to the VM on every line cue) so Mode 1 achieves both timeout safety and near-Mode-2 speed.

### Future Upstream Issues to Track

1. **`[[gnu::always_inline]]` on MSVC:** `src/angelsea/detail/runtime.cpp:41` uses GCC/Clang attribute syntax directly; verify/guard with `__forceinline` under MSVC to stay warning-clean on higher warning levels.
2. **Linux x86 (`-m32`) native-call ABI coverage:** `AbiMask` currently defines `WINDOWS_MSVC_X86` but no `LINUX_GCC_X86`; 32-bit Linux falls back to `GENERIC` / VM helpers for unsupported native calls.
3. **`hack_ignore_context_inspect` / `experimental_spill_on_native_calls`:** When Mode 2 runs scripts whose native bindings inspect call-stack line info or throw script exceptions, verify diagnostic fidelity and frame-variable visibility.
4. **Compiler warnings in `bytecode2c.cpp` and `vendor/mir/mir-interp.c`:** `-Wmissing-field-initializers`, `-Wunused-parameter`, and GCC 4.4 `long double` union ABI notes appear during GCC 13 builds.
5. **Non-deterministic `ExportModuleC` / timestamp hygiene & whole-module manifest hash:** Record input `.as` SHA-256 alongside `.externs` if whole-module AOT invalidation is needed in production tooling.
