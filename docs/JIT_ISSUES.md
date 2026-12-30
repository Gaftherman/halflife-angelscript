# AsmJit JIT Compatibility and Performance Issues

This document tracks compile-time, runtime, sanitizer, and performance issues for the active clean-room AsmJit JIT backend (`scripting/jit/`, pinned `external/asmjit` at `c5e044a02494a0f01c2399940b7cd50e59880d67`, Zlib) on Half-Life 1 AngelScript (`anjo76/angelscript` 2.39.0 at `4857f0b48a3122967478417c1270ecef1f4fe590`).

## Historical Archived Backend (`archive/hl1-aot-legacy`)

Before Stage 14 retired offline AOT, the project evaluated `angelscript-tools/angelscript-jit` (`angelsea` v0.3.3, pin `680351afa50b01563a85c7d5686e13ec1bc88861`) with local patch `cmake/patches/angelscript-jit-hl1.patch`. That snapshot and its patch remain frozen solely on `archive/hl1-aot-legacy` (`2ae24c82bca76d954e193a180735c3e8909cb336`). Entries `JIT-001` through `JIT-009` below are kept for historical traceability only and do not apply to the active `scripting/jit/` AsmJit backend.

## Summary of Patched Upstream Issues

| ID | Local Commit | Severity | Affected Area | Status |
| --- | --- | --- | --- | --- |
| JIT-001 | `f7fe1f5` | Blocker (UBSan) | `include/angelsea/config.hpp` (`JitConfig::LogTargets`, `fallback_after_instruction`) | Fixed in patch |
| JIT-002 | `2da41ad` | Blocker (UBSan) | `include/angelsea/detail/bytecodeinstruction.hpp`, `mirjit.hpp/.cpp`, `bytecode2c.cpp` | Fixed in patch |
| JIT-003 | `8505a4b` | Performance (`PERF-001`) | `config.hpp`, `runtime.{hpp,cpp}`, `runtimeheader.hpp`, `mirjit.cpp`, `bytecode2c.cpp` | Fixed in patch (`backedge_suspend_poll`) |
| JIT-004 | `8505a4b` | Portability / ABI | `config.hpp`, `bytecode2c.cpp`, `runtime.{hpp,cpp}` (`LINUX_GCC_X86`, MSVC guards) | Fixed in patch |
| JIT-005 | `f7b1a92` | Blocker (AOT `/TC`) | `include/angelsea/detail/bytecode2c.hpp` (`emitted_forward_decls`) | Fixed in patch |
| JIT-006 | `2a846c8` | Safety / Budgeting | `runtime.{hpp,cpp}`, `runtimeheader.hpp`, `mirjit.cpp`, `bytecode2c.cpp` (`asea_set_poll_steps_callback`, non-leaf entry call polling) | Fixed in patch |
| JIT-007 | `b424a9e` | Safety / Performance | `runtime.cpp`, `bytecode2c.cpp` (atomic poll steps callback, `asBC_ALLOC` entry polling, Win32 `cdecl` `sret`) | Fixed in patch |
| JIT-008 | `7e45308` | Performance / Portability | `config.hpp`, `runtimeheader.hpp`, `mirjit.cpp`, `bytecode2c.cpp` (inline `Vector`, math, `entvars_t` intrinsics, branchless `fabsf`) | Fixed in patch |
| JIT-009 | `9cd7d9b` | Performance / Safety | `config.hpp`, `runtimeheader.hpp`, `bytecode2c.{hpp,cpp}` (POD ctor inlining, `Vector` SRA, pure-loop guard hoisting, inline `entvars_t` refcount, `VirtualSp` stack elision, `-Wint-to-pointer-cast` cleanup) | Fixed in patch |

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

## JIT-006: Weighted Suspend Steps and Non-Leaf Function-Entry Call Polling

- **Fix (`2a846c8`):** Follows up on the two remaining `JIT-003` caveats:
  1. Adds `asea_set_poll_steps_callback` (declared via `extern "C"` in `ScriptJitManager.cpp` to avoid pulling private `as_context.h`) so `ScriptContextPool` deducts weighted `budgetSteps` (`256` per loop backedge poll, `64` per non-leaf call-entry poll) instead of counting every callback as `1` step.
  2. Emits entry polling (`entryLabel == 1`) on non-leaf functions (`asBC_Call`/`asBC_CallIntf`/`asBC_CallPtr` callers) so loop-free mutual recursion hits `ExecutionStatus::Timeout` cleanly in Mode 1 (`SafeFast`) on both MIR JIT and AOT targets.
  3. Routes peephole-fused `virtins::FusedCompareJump` branches through `emit_cond_branch` so tight `for`/`while` loops cannot bypass backedge suspend polling.
  4. Transitions `ctx.m_status = asEXECUTION_SUSPENDED` in `asea_poll_suspend` and `asea_poll_suspend_steps` whenever `m_doSuspend` is set (matching `asCContext::Abort()` leaving `m_status == asEXECUTION_ACTIVE`), preventing the VM from re-entering `jitFunction` at `asBC_JitEntry` on suspend/abort.
- **Guard note:** Standalone contexts without an active `ScriptContextPool` (`g_tlsActivePool == nullptr`) return safely without aborting.

## JIT-007: Atomic Poll Steps Callback, `asBC_ALLOC` Entry Polling, and Win32 `cdecl` `sret`

- **Fix (`b424a9e`):**
  1. Replaces the raw `g_poll_steps_cb` function pointer in `src/angelsea/detail/runtime.cpp` with `std::atomic<asea_poll_steps_cb>` (release/acquire ordering) so `ScriptJitManager::DetachBeforeEngineShutdown()` safely clears the callback.
  2. Includes `op == asBC_ALLOC` in `has_script_call` inside `src/angelsea/detail/bytecode2c.cpp` so functions allocating script objects via constructors also emit non-leaf entry polling (`Timeout` preemption on object-allocating recursion).
  3. Enables `ret_ptr` as arg 0 for `AbiMask::WINDOWS_MSVC_X86` when `is_complex_passed_by_value(fn.returnType)` and calling convention is `ICC_CDECL`, `ICC_CDECL_OBJFIRST`, or `ICC_CDECL_OBJLAST` (leaving `thiscall`, `stdcall`, and `LINUX_GCC_X86` unchanged). This raises `monster_human_grunt.aot.{dll,so}` direct AOT coverage from `343` to `508` functions (`0` fallbacks) and unlocks `weapon_crowbar.aot.{dll,so}` (`485` functions verified offline / `483` loaded in live HLDS `c1a3a`).
- **Stack elision (`ScriptJitManager`):** Stage 7 enables `cfg.experimental_stack_elision = true` in `SafeFast` (Mode 1) and `MaxPerf` (Mode 2), verified across Win32, Linux x86, and Linux x64 strict sanitizers (`0` findings).

## JIT-008: Inline `Vector`, Math, and `entvars_t` Intrinsics + Branchless `fabsf`

- **Fix (`7e45308`):**
  1. Adds `#include <cstdint>` in `include/angelsea/config.hpp` for GCC 13 compatibility and introduces `Vec3Intrinsic`, `MathIntrinsic`, and `EntVarsIntrinsic` configuration descriptors.
  2. Emits UBSan-safe `memcpy` inline sequences in `src/angelsea/detail/bytecode2c.cpp` for `Vector` arithmetic/length/normalize, math calls (`sqrtf`, `sinf`, `cosf`, `atan2f`), and `entvars_t` field getters/setters (Mode 1 keeps inline `epoch`/`free`/`serialnumber`/`isLoading` checks with VM fallback; Mode 2 omits checks for trusted code).
  3. Replaces `fabsf(_mx)` in generated C with a branchless IEEE-754 sign-bit mask (`_bits &= 0x7FFFFFFFu;`), eliminating MSVC `/TC` Win32 AOT `LNK2001: _fabsf` without linking extra CRT stubs.
  4. Registers math externs in `MIR_load_external` only (not `table_symbols`) so AOT builds emit native hardware instructions via CRT/`-lm`.
- **Known minor caveats:** Mode 1 `EntVarsIntrinsic` relies on GoldSrc bumping `serialnumber` on slot reuse/restore rather than checking `slotGeneration`. (The GCC 13 `-Wint-to-pointer-cast` warnings and `EntVarsField` param/return checks were resolved in `JIT-009`.)

## JIT-009: POD Ctor Inlining, `Vector` SRA, Loop Guard Hoisting, Fast Refcount, and `VirtualSp`

- **Fix (`9cd7d9b`):**
  1. **JIT-009a (`PodCtor`):** Inlines `Vector()`, `Vector(x,y,z)`, `EHANDLE()` (`fill_word0=-1`), `Task()`, and `Task(int,float)` matched via `fn->objectType->beh.constructors.Exists(fn->id)` with empty-namespace check and `u`-suffixed `FillInt32` literals. Eliminated all 353 indirect POD constructor calls in `monster_human_grunt.c`.
  2. **JIT-009b (`Vector` SRA):** Promotes non-escaping 12-byte `Vector` locals to stack `asea_vec_<off>` structs with full escape analysis across branch targets, `asBC_LoadVObjR`/`asBC_PshRPtr`, `asBC_COPY 3`, `asBC_PopPtr`/`asBC_PopRPtr`, and scalar-overlap opcodes. Includes `!state.promoted_vec3_locals.empty()` in `emit_error_handlers`.
  3. **JIT-009c (Loop Guard Hoisting):** Hoists `entvars_t` raw pointer and Mode 1 guard checks to pure-loop pre-headers with separate `_hev_rok_<id>` / `_hev_wok_<id>` flags (preserving `isLoading` semantics), without `restrict` (safe when two handles alias the same entity). Explicitly whitelists pure intrinsics, disqualifies `self_offset` (and `self_offset - 1` on 64-bit) on writes/address-taking, treats `asBC_REFCPY` as impure, and resets `_hev_init_<id>` on `asBC_JMPP` jumps into loops.
  4. **JIT-009d (Inline Refcount):** Inlines `EntVarsAddRef`/`EntVarsRelease` using `ev_cfg.refcount_offset` (supporting offset `0`), paired with plain single-thread `int m_refCount` in `ScriptEntVars`.
  5. **JIT-009e (`VirtualSp`):** Buffers stack pushes (`PSF`, `VAR` typed as `var_types::pword`, `PshC4`, `PshV4`, `PshVPtr`) per basic block, consuming them directly inside intrinsics and `asBC_COPY`, with exact cold-path flushing before `emit_array_index`, `asBC_COPY` `err_null`, and non-whitelisted opcodes. Also resolves `IntFloat` `f32` bit-cast via `memcpy`.
  6. **Warning cleanup:** Fixed all 13 GCC `-Wint-to-pointer-cast` sites (`((asea_var*)(asPWORD)value_reg)`), achieving **0** compiler `-W*` warnings across all 6 mod and 4 bench AOT compiles on both Win32 and Linux x86.

## Mode 1 (`SafeFast`) vs Mode 2 (`MaxPerf`) Caveats and Open Issues

### PERF-001 (Resolved in `JIT-003`): Mode 1 (`hack_ignore_suspend = false`) Overhead on Tight Loops

- **Resolution:** `JIT-003` (`8505a4b`) replaced full VM exits on every `asBC_SUSPEND` with periodic backward-branch polling (`asea_poll_suspend` every 256 iterations), bringing Mode 1 (`SafeFast`) to **15×-56×** faster than interpreter Mode 0 across Win32 AOT, Linux x86 AOT, and Linux x64 MIR JIT while preserving `ExecutionStatus::Timeout` preemption. See [BENCHMARKS.md](BENCHMARKS.md).
- **Historical baseline (pre-`JIT-003` Stage 4):** Mode 1 previously bounced back into the AngelScript VM on every `asBC_SUSPEND`, making compute loops slower than the interpreter (`972-1006 us` vs `539-567 us` Win32 AOT; `1086-1103 us` vs `592-595 us` Linux x86 AOT; `825-838 us` vs `338-348 us` Linux x64 MIR JIT).
- **Safety trade-off:** Mode 1 (`SafeFast`, default) stays safe against runaway loops (`TIMEOUT`), while Mode 2 (`MaxPerf`, opt-in) disables line-cue preemption inside pure script loops for trusted code only.
- **Remaining caveats:** `JIT-006` (`2a846c8`) adds non-leaf entry call polling and weighted `budgetSteps` accounting (`256` backedge / `64` call-entry), verified by `stage6b_hgrunt_tests`. Leaf functions without loops still incur no polling overhead.

### Future Upstream Issues to Track

1. **~~`[[gnu::always_inline]]` on MSVC~~ (resolved in `JIT-004`):** Replaced with `ASEA_HOT`/`ASEA_ALWAYS_INLINE` macros guarded for MSVC.
2. **~~Linux x86 (`-m32`) native-call ABI coverage~~ (resolved in `JIT-004`):** Added `AbiMask::LINUX_GCC_X86` (SysV i386 `this` as first stack arg; complex `sret` returns safely fall back).
3. **~~Function-entry suspend poll & step scaling~~ (resolved in `JIT-006`):** Added `asea_set_poll_steps_callback` and non-leaf function-entry call polling in `2a846c8`.
4. **`hack_ignore_context_inspect` / `experimental_spill_on_native_calls`:** When Mode 2 runs scripts whose native bindings inspect call-stack line info or throw script exceptions, verify diagnostic fidelity and frame-variable visibility.
5. **Compiler warnings in `bytecode2c.cpp` and `vendor/mir/mir-interp.c`:** `-Wmissing-field-initializers`, `-Wunused-parameter`, and GCC 4.4 `long double` union ABI notes appear during GCC 13 builds.
6. **Non-deterministic `ExportModuleC` / timestamp hygiene & whole-module manifest hash:** Record input `.as` SHA-256 alongside `.externs` if whole-module AOT invalidation is needed in production tooling.


## Stage 14: Clean-Room `AsmJit` Status and AngelScript 2.39.0 Quirks

Stage 14 removed `external/angelscript-jit` (`angelsea`/MIR/fmt), `cmake/patches/angelscript-jit-hl1.patch`, `tools/hl_as_aot_compiler.cpp`, and `tools/build_mod_aot.py` from the active branch. The Stage 13 AOT snapshot remains frozen at `archive/hl1-aot-legacy` (`2ae24c82bca76d954e193a180735c3e8909cb336`). All historical `JIT-001` through `JIT-009` entries above apply only to that archived branch.

### Upstream AngelScript 2.39.0 Quirk: Leading `asBC_SUSPEND` and `declaredAtProgramPos` (`as_bytecode.cpp:1505`)

- **Symptom:** With `asEP_INCLUDE_JIT_INSTRUCTIONS=1`, AngelScript inserts `asBC_JitEntry` at word offset `0` before the leading `asBC_SUSPEND`, `VarDecl`, and `ObjInfo` instructions. `asCByteCode::ExtractLineNumbers` (`as_bytecode.cpp:1505`) walks `curr->prev` past `asBC_VarDecl` and `asBC_ObjInfo`, but does not skip `asBC_JitEntry`. As a result:
  1. A redundant leading `asBC_SUSPEND` remains at function entry (even though `asCContext::PrepareScriptFunction()` already invokes `CallLineCallback()` on entry).
  2. First-line local variables record `declaredAtProgramPos = 2` instead of `0`, so `IsVarInScope(0)` returns `false` during the entry callback at `programPointer = 0`.
- **Mitigation:** `scripting/jit/EmitControlFlow.cpp` skips the redundant leading entry `asBC_SUSPEND` (non-jump-target preceded only by `asBC_JitEntry`/`asBC_Block`/`asBC_LABEL`), and `Mode 1` (`SafeFast`) enforces step/deadline budgets via `EmitBackedgePoll` and `EmitEntryPoll` instead of per-line VM bails. `external/angelscript` and `cmake/patches/angelscript-2.39.0-alignment.patch` remain unmodified.

### `test_feature_jit` Shim Exclusions (6 Test Files + `utils.cpp`)

In `cmake/Stage4Jit.cmake`, `TestFeatureJitShim.h` is scoped strictly to `test_feature_jit` via `$<$<BOOL:$<TARGET_PROPERTY:HL_USE_TFJ_SHIM>>:...>` (leaving baseline `test_feature` 100% unmodified). Six official test files and `utils.cpp` are excluded from the shim while remaining compiled and executed inside `test_feature_jit` using unmodified `asCreateScriptEngine`:

1. `test_addon_debugger.cpp` and `test_debug.cpp`: hit the upstream `asEP_INCLUDE_JIT_INSTRUCTIONS=1` leading `declaredAtProgramPos` / bytecode-offset (`0, 6, 10, 5, 11`) expectations.
2. `test_compiler.cpp`: asserts default `asEP_JIT_INTERFACE_VERSION == 1` when testing v1 `asIJITCompiler`.
3. `test_shared.cpp`, `test_getset.cpp`, and `test_saveload.cpp`: assert hardcoded non-JIT `SaveByteCode` CRC32 checksums that change when `asBC_JitEntry` is emitted.
4. `utils.cpp`: defines the un-macro'd `ValidateByteCode` symbol and never calls `asCreateScriptEngine`.

All remaining official test suites in `test_feature_jit` pass 100% on Win32 x86 (`8.19s`), Linux x86 `-m32` (`4.00s`), and Linux x64 strict ASan/LSan/UBSan (`36.13s`, 0 findings).

### Bugs Caught and Fixed During Stage 14 Bring-Up

1. **`EmitControlFlow.cpp` / `EmitNumeric.cpp` / `EmitStackMemory.cpp`:** Eliminated `xor_` clobbering `EFLAGS` between `cmp`/`ucomiss`/`ucomisd` and `cmovcc`, fixed `asBC_LoadRObjR` and `asBC_VAR`, and loaded 64-bit addresses into registers before storing on x86-64.
2. **`Emitter.cpp` (`BaseRAPass` null `live_in()` UB/crash):** Only bind `m_instLabels[i]` when `inst.isJumpTarget || inst.hasJitEntry`, and skip unreachable dead instructions after `m_lastWasExit`.
3. **`BytecodeHelpers.cpp` (`JitCallBoundFunc`):** Handle `asFUNC_SYSTEM` alongside `asFUNC_SCRIPT` and set `m_needToCleanupArgs = true` for unbound imports, matching `as_context.cpp:3076-3095`.
4. **`BytecodeHelpers.cpp` (`JitCallThiscall1`) & `EmitStackMemory.cpp`:** Store returned pointer in `regs->valueRegister` and wire `TryEmitHl1Intrinsic` into `asBC_Thiscall1` (`CScriptArray::opIndex`).
5. **`EmitHl1Intrinsics.cpp`:** Clamped negative inputs to `0` before `sqrtss` to match `MathSqrt(x)`, routed null `CScriptArray` handles to `JitChkRef` (`TXT_NULL_POINTER_ACCESS`), and added full 64-bit `epoch` + `free` + `serial` + `isLoading` Mode 1 liveness guards for `entvars_t` `FloatGet`/`FloatSet`/`IntGet`/`IntSet` plus SSE2 `Vector::Length`/`Length2D`/`DotProduct`.
6. **`ScriptJitManager.cpp`:** Kept `SetJITCompiler` attached until `ShutDownAndRelease()` completes (required by AngelScript 2.39.0 `CleanFunction` v2 contract) and lowered `SafeFast` `hitsBeforeCompile` from `250` to `8`.

## Stage 15: Tiered SSA/SIMD Optimizer, Fast-Call Bridge, and Root-Cause Fixes

1. **Zero-hardcode descriptors:** Moved `Vec3Value` to `scripting/core/MathTypes.h` and replaced hardcoded type/function tables inside `scripting/jit/` with runtime-provided `JitIntrinsicDescriptors` (`FillVec3JitDescriptors`, `FillMathJitDescriptors`, `EntVarsLayoutDesc`, and `PodCtorEntry`).
2. **Duplicate server math binding unification:** `ScriptRuntime` populated `mathIntrinsics` with `&MathFabs`/`&MathSqrt`/`&MathSin`/`&MathCos`/`&MathAtan2`, while `ScriptAiBindings.cpp` registered separate `Hl*` wrappers. Under Linux GCC and Win32 `/OPT:NOICF`, pointer inequality bypassed `ClassifyMath`, forcing `EmitSysSlow` and blocking loop guard hoisting. Switched `ScriptEntVars.cpp` to `RegisterVectorAndMath` and removed the 6 duplicate `Hl*` wrappers from `ScriptAiBindings.cpp`.
3. **Win32 `/OPT:ICF` crash in `asmjit::BaseRAPass::build_liveness`:** Once `fabsf` matched, bottom-tested `for` loops hoisted `entvars_t` guards via `preHeaderLabel`/`bodyLabel`. Redirecting the backedge straight to `bodyLabel` left `preHeaderLabel` with zero incoming edges (excluded from `pov`, `live_in() == nullptr`) while falling through into `bodyLabel`, crashing `BaseRAPass_recalculateInOut` under Release `/OPT:ICF`. Removed `preHeaderLabel`/`bodyLabel`, added BFS reachability from `jitEntries` so unreachable blocks are never bound, and emitted `EmitHoistedLoopValidation` on all outside loop-entry edges (prologue, fallthrough, outside `JMP`, and outside conditional branches) while keeping backedges validation-free.
4. **Vector SRA lookahead and `ChkNullV` fast path:** Widened `AnalyzeEligibilityAndPlans` Phase 1 lookahead from 10 to 16 and passed through `ChkNullV`/`ChkNullS`/`ChkRefS`/`PopPtr`, unlocking 128-bit XMM `Vector` scalar replacement in `BenchTick`. Added `writtenSlots` marking for `PSF`/`GETREF`/`GETOBJ` in Phase 2 and a `rawReg != 0` fast path for `asBC_ChkNullV` inside hoisted loops.
5. **GC/teardown TLS guard and nested timeout propagation:** Added RAII `TlsPoolGuard` and `b.deadlineInitialized = true` in `RunBoundedGC`, `DiscardModuleBounded`, and `EnsureBudgetForActiveContext` (saving/restoring TLS state in `ReturnRawContext`/`ResetAfterEngineShutdown`) so backedge polls abort infinite loops inside destructors. In `JitCallSysFunc`/`JitCallThiscall1`, called `cb(regs->ctx, 0u)` when `doProcessSuspend` is set (zero clock syscall, zero step deduction in `OnJitPollSteps`), propagating nested `b->timedOut` back to parent frames.
6. **Math intrinsic `/OPT:ICF` hardening:** `ClassifyMath` matches `name`, empty namespace, `funcPtr`, and exact `float`/`double` param and return types.
7. **`stage15_jit_opt_tests`:** Covers `Vector`/NaN/self-alias/math, direct native calls (`cdecl`/`thiscall`/`objfirst`/`objlast`/`RefBase`), exception propagation, OSR loop (`osr_upgrades > 0`), Mode 1 `TIMEOUT`, `ExecuteVoidNoArgFast`, and `TestEntVarsHoistedLoop` (bottom-tested `for` and top-tested `while` loops, stale serial fail-closed, `isLoading` write guard, aliased handles, `hoisted_guards >= 2`).
8. **Design Review hardening:** Fixed `asBC_COPY` null path (`FlushVmState()` + `JitChkRef`), gated 3-dword `asBC_COPY` fast path on `IsContiguousVec3`, tightened Phase 2 hoisted-loop `writtenSlots`/purity to an explicit whitelist (rejecting untraceable `GETREF`/`GETOBJ`, `asBC_COPY`, `EvOpKind::Release`, and unknown writers), removed unimplemented `asBC_JLowZ`/`JLowNZ` from Tier 2 analysis, moved `GetLocalData()` check before context mutation in `FastCallBridge`, added caught-exception unwind loop in `FastCallBridge`, added `funcId` bounds check in `JitCallThiscall1`, removed dead `isPair32` branch and zeroed upper 32 bits of `RetKind::Ref` in `EmitCalls`, added `timedOut` check on `fastRc == 0` in `ExecuteVoidNoArgFast`, and documented the single-threaded engine invariant for `scriptData->jitFunction`.

## Stage 16: Maximum-Ceiling Tier 2 AsmJit, Generalized `FastCallBridge`, and Win64 Bring-Up

1. **Universal Tier 2 opcode coverage and shared direct native calls:** Extracted `scripting/jit/EmitCalls.h` so Tier 1 and Tier 2 share `AnalyzeDirectNativeCall` and `EmitDirectNativeInvokeAndRet`. Expanded `EmitTier2.cpp` to lower `JLowZ`/`JLowNZ`, `JMPP` (with BFS reachability over jump-table entries), `CALL`/`CALLINTF`/`CALLBND`/`CallPtr`, `ALLOC`, `Cast`, `REFCPY`/`RefCpyV`, `SetG4`, `ObjInfo`/`VarDecl`/`LINE`, `STOREOBJ`/`LOADOBJ`, `LdGRdR4`, `OBJTYPE`/`TYPEID`, `FuncPtr`, `LDV`, `SwapPtr`, `NOT`, sub-word ops, 64-bit `double`/`int64`, and `POW*`. Live 6-plugin HLDS `c1a3a` Mode 2 coverage reached `731/733` (`99.73%`) Tier 2 with `fallback_funcs=0`.
2. **Direct JIT-to-JIT calls, small-callee inlining, and 2-way PICs:** Added `EmitDirectJitCallFastBody` (checking `nextLen > csMax`, `doProcessSuspend`, stack headroom, and `retIp == nextIp`), `TryEmitInlinedCall` (private frame with `savedSp`/`savedFp`, `ClrHi`, BFS reachability, and cross-module `m_inlineDependents` invalidation on unload/reload), and 2-way polymorphic inline caches (`JitInlineCacheSlot`, `JitResolvePicIntf`, `JitResolvePicBound`) with `ClearPicRefsLocked` cleanup.
3. **Virtualized `valueRegister`, FMA, `this` caching, and strength reduction:** Added `ClearVReg()` on all memory writers and `MaterializeVReg()` at `PshRPtr`/`RET`, AVX2+FMA `vfmadd231ps` fusion, class `thisReg` caching, and power-of-2 `MULIi` shift reduction.
4. **Root-cause fix for `SetException` under direct native calls:** AngelScript `asCContext::SetException` (`as_context.cpp:5053`) silently returns `asERROR` when `m_callingSystemFunction == 0`. `EmitDirectNativeInvokeAndRet` now saves/sets/clears `ctx->m_callingSystemFunction` around direct native invocations, restoring exception propagation in Mode 2.
5. **Root-cause fix for `SetV1`/`SetV2` with `floatRegs` caching:** In `EmitTier2.cpp`, `asBC_SetV1` and `asBC_SetV2` previously checked only `intRegs`, writing into the stack slot while `CpyVtoR4` read a stale `floatRegs` register. Both handlers now update `floatRegs` via `movd` and `SetV1`/`SetV2`/`NOT` are included in `scalarIntWords` analysis.
6. **Generalized `FastCallBridge` with zero-arg fast path:** Extended `ExecuteFastJitCall` to accept 0..4 typed arguments (`I32`, `U32`, `F32`, non-handle `Ptr` ref, `bool` masked `& 1u`) and `Void`/`I32`/`F32`/`Bool` returns, with a dedicated zero-arg/void fast branch that bypasses `ValidateReturn`/`ValidateArg`/`GetSpaceNeededForArguments()` to keep `as_think_fast` near Stage 15 latency.
7. **Fourth platform (Win64 Release `stage4-win64-jit`):** Added VS 2022 `x64` `/MT` preset in `CMakePresets.json` passing `23/23` CTest including `test_feature`, `test_feature_jit`, and `stage16_entity_jit_tests`.
8. **Design Review Pass 1 hardening (3 P1 + 1 P2):**
   - `FastCallBridge.cpp`: avoided entering `asCContext::ReserveStackSpace` growth loop while `m_currentFunction == nullptr` (and guarded `ctx->m_engine == nullptr`), cleanly falling back to `Prepare`/`Execute` when block 0 is smaller than `needSize + RESERVE_STACK`.
   - `CALLBND` PIC validation (`ContextLayout.h`, `BytecodeHelpers.{h,cpp}`, `AsmJitCompiler.cpp`, `EmitTier2.cpp`): cached `cachedBoundId` in slot 0 and verified live `importedFunctions[impIdx]->boundFunctionId >= 0` and equality on the fast path so unbind/rebind never executes a stale target.
   - `pendingFma` invalidation (`EmitTier2.cpp`): cleared `pendingFma.active` at `asBC_COPY`, `asBC_LoadVObjR`, all non-`Add`/`Mul`/`MulR` `VecOpKind` branches (including `InitXYZ`, `ZeroInit`, `Eq`, `Length`, `Dot`, `Normalize`), and unconditionally after `TryEmitVecOpVStack` inside `asBC_CALLSYS`.
   - `AsmJitCompiler.cpp` (`rollbackPartial`): pruned `scriptFunc` entries from `m_inlineDependents` on failed Tier 2 compiles.
   - Added `TestPicBoundUnbindAndRebind` and `TestFmaInvalidation` in `tests/scripting/Stage16EntityJitTests.cpp`.

## Stage 17: Deep Tier 2 AsmJit Optimization and Anti-Cheat Stress Suite

1. **Speculative `CALLINTF` devirtualization and inlining:** Extended `AnalyzeInlineCallee`, `EmitInlinedBody`, `TryEmitInlinedCall`, and `EmitCallIntfPic` in `scripting/jit/EmitTier2.cpp` to inline both `asFUNC_VIRTUAL` and `asFUNC_SCRIPT` virtual targets (`vfTableIdx >= 0`) with POD value locals (such as `Vector`), `depth == 0` `entvars_t@` handle params with inline refcount `asBC_FREE` (restoring `refCount = 1` before calling `JitReleaseObject` so `Release()` decrements `1 -> 0` without leaking), mini `simStack` receiver tracking, deferred `asBC_ChkNullV` validation, non-throwing `PSF->PSF` `asBC_COPY`, `outerSavedFp`/`outerSavedSp` throw recovery for `depth > 0`, and `depth == 0`-only `ReloadAllRegsFromFrame()`. Loaded `expectedType` into GP register `gExpected` before `cmp r64, r64` for x86-64 encoding safety.
2. **In-Tier2 `REFCPY`/`RefCpyV` and 4-way polymorphic inline caches:** Added `JitReleaseObject`, `JitExecRefCpy`, and `JitExecRefCpyV` (with `*d != s` self-assignment UAF guard) in `scripting/jit/BytecodeHelpers.{h,cpp}` and lowered `asBC_REFCPY`, `asBC_RefCpyV`, and inline `entvars_t@` `asBC_FREE` directly in Tier 2, removing the VM bailouts that previously blocked `EmitCallIntfPic` inlining. Upgraded `JitInlineCacheSlot` (`RecordPicEntry` and `ClearPicRefsLocked`) from 2-way to `kPicWays = 4`.
3. **Prepared fast-call bridge with virtual resolution and loop-free fast path:** Added `PreparedFastCall`, `ResolveSystemFunctionAddress`, `HasOnlyTrivialPodObjectVars`, and `IsLeafPureBytecode` in `scripting/jit/FastCallBridge.{h,cpp}` plus a 1-entry MRU cache in `ScriptContextPool` (`ExecuteVoidNoArgFast` passing `obj` to resolve `asFUNC_VIRTUAL` descriptors via `obj->objType->virtualFunctionTable`, invalidated on lifecycle transitions). Added a `FrameGuard`-free fast path in `ExecutePreparedFastCall` when `isLeafPure && isLoopFree && m_activeBudget == nullptr`.
4. **Pure `NoEntityDestroy` LICM and selective native sync/reload:** Added `pureNoEntityDestroyFuncs` (`JitConfig.h`, `ScriptJitManager.{h,cpp}`, populated with `UTIL_TraceLine` and `UTIL_TraceHull` in `scripting/hl1/ScriptRuntime.cpp`), resolved via `jit::ResolveSystemFunctionAddress` so `scripting/core/` avoids internal AngelScript headers. Preserved hoisted `entvars_t` guards across `pureNoEntityDestroyFuncs` calls using full `asCTypeInfo::GetSize()` spans, treated `asOBJ_POD` `$beh0` default ctors as pure, and switched `TryEmitDirectNativeVStack` to selective `floatRegs`/`vecRegs` sync/reload with exact `EscapedRange` and a shared `nativeExit` full-sync label (keeping `intRegs` synced/reloaded after isolating a `stage7_weapon_perf_tests --bench` regression).
5. **Anti-cheat stress suite and sanitizer fixes:** Added `tests/scripting/Stage17StressBench.cpp` (`stage17_stress_bench`) covering speculative subclass guard misses, cross-module inline reload invalidation, selective native sync aliasing, `PreparedFastCall` leaf/non-leaf/stale-fn safety, and Stress A-D benchmarks with `HL_S17_NOINLINE` C++ baselines and checksum parity. Fixed `uint32_t` wrapping arithmetic in `Stage17StressBench.cpp` (Linux x64 UBSan) and avoided dereferencing freed `leafFn` after `DiscardModule` (Linux x64 ASan). Updated `tests/scripting/Stage11ClientTests.cpp` to use `ExecuteVoidNoArgFast` with `HL_S11_NOINLINE BenchTickCpp()`.
6. **Design Review Pass 1 hardening (5 P1 + 1 P2):**
   - `FastCallBridge.cpp` (`IsLeafPureBytecode`): converted to a strict pure-opcode full-bytecode whitelist (excluding `asBC_INCi*`/`DECi*`, `asBC_DIVf`/`DIVd`, and `asBC_JMPP`) so `outLoopFree` stays exact without early return.
   - `FastCallBridge.cpp` (`HasOnlyTrivialPodObjectVars`): rejects `asOBJ_INIT`/`asOBJ_UNINIT` entries in `objVariableInfo` (while permitting loop block scopes) and requires `beh.destruct == 0 && beh.release == 0` on `asOBJ_POD` locals.
   - `EmitTier2.cpp` (`IsPureNoEntityDestroy`): removed the blanket `asOBJ_POD` `$beh0` bypass and required global-namespace `beh.constructors.Exists(id)` matching `config.podCtors` (or explicit `config.pureNoEntityDestroyFuncs`).
   - `ScriptContextPool.cpp` & `FastCallBridge.{h,cpp}`: guarded `ExecutePreparedFastCall`/`ExecuteFastCall` with `m_rejectContextRequests`, validated `engine->scriptFunctions[resolvedFuncId] == rawTarget` before dereferencing `scriptData`, cleared MRU cache in `DetachCallbacks()`, and added a discarded-module `EngineError` regression test in `Stage17StressBench.cpp`.
   - `BytecodeHelpers.cpp` (`JitExecRefCpy`/`JitExecRefCpyV`): switched to safe addref-store-release ordering with post-`addref` `asEXECUTION_ACTIVE` check.

## Stage 18: `MaxPerf` (M2), `AdaptiveAuto` (M3), and Optional SDK Patch Findings

1. **Upstream AngelScript 2.39.0 `asBC_REFCPY` / `asBC_RefCpyV` self-assignment UAF (`as_context.cpp:3328-3331, 4642-4646`):**
   - Upstream releases `prev` before calling `AddRef(s)` without checking `prev != s`. Self-assignment `@a = a;` at `refCount == 1` triggers heap-use-after-free in pure interpreter Mode 0.
   - Fixed in optional `cmake/patches/angelscript-2.39.0-jit-opt.patch` (`if (prev != s)` with AddRef-before-Release, preserving the alignment patch's `asLoadPtr(d)`) and verified by `RunSelfAssignRc1` under Linux x64 ASan/LSan/UBSan.
2. **Upstream `as_bytecode.cpp:1474-1600` (`ExtractLineNumbers` / `ExtractObjectVariableInfo`):**
   - Inspected under Stage 18.5: both functions already advance `pos += curr->size` for `asBC_JitEntry`. Only the leading `c == 0` check at `:1505` does not skip `asBC_JitEntry` (producing a benign extra initial `asBC_SUSPEND`). Left unpatched to minimize diff surface.
3. **Omitted inline `asCScriptObject` refcount bit-field helper:**
   - `gcFlag` and `hasRefCountReachedZero` are `asBYTE:1` bit-fields in AngelScript 2.39.0. Raw byte-wide clearing or `offsetof` violates weak-ref and atomic destruction invariants, so this helper was omitted in favor of `TryEmitArrayHandleIdiom` and safe SDK helpers.
4. **Bugs caught and resolved during Stage 18 bring-up:**
   - **Skipped `asBC_JitEntry` labels in `TryEmitArrayHandleIdiom` (18.4):** Skipped entries left `instLabels` unbound, failing `cc.finalize()` with `Error::kInvalidState (3)`. Fixed by binding skipped `instLabels[sk]` advancing `programPointer`.
   - **`FlushVmState()` in `array::opIndex` throw paths (18.4):** Replaced with `FlushVmStateForThrow()` so `vStack` is preserved during compilation.
   - **Deferred OSR hot-counter reset (18.6):** `HandleTier2Osr` returning `0u` when capped at 2 promotions/frame without resetting `slot->hotCounter` caused mutex thrashing on every loop iteration (905 ns on Stress A). Fixed by resetting `slot->hotCounter = tier2BackedgeThreshold`.
   - **Stale MRU epoch check in `ExecuteVoidNoArgFast` (18.6):** Added unconditional `jit::IsPreparedCallEpochStale(m_lastVoidFastPrepared)` and bumped `m_codeEpoch` inside `LazyCompileTrampoline` when Tier 1 installs, enabling clean thin-entry promotion and invalidation on Stress C/D.
   - **Uninitialized `ctx` in `EmitDirectNativeInvokeAndRet` under `AdaptiveAuto` (18.6):** When `enableZeroBookkeepingNative=true` combined with `backedgeSuspendPoll=true && !ignoreSuspend` (Mode 3 only), `ctx` was skipped at lines 295-300 even though the suspend check at lines 441-449 read `ctx->m_doSuspend`. Fixed by including `checkSuspend` in the `ctx` load guard and gating `EmitTier2.cpp`'s `nativeExit` block on `bool* outUsedExitLabel`.
   - **Missing `.gitattributes` LF rule for `angelscript-2.39.0-jit-opt.patch` (18.7a):** Caught by the fresh Windows disposable clone during mutation testing; added `cmake/patches/angelscript-2.39.0-jit-opt.patch text eol=lf`.
5. **Remaining C++ boundary gaps (synthetic vs HLDS transfer):**
   - Synthetic microbenchmarks now sit at `1.17x-1.23x` (`stressB_ray_aabb`), `2.47x-4.76x` (`stressC_client_frame`), `4.17x-11.34x` (`stressA_het_ent`), and `9.98x-15.75x` (`stressD_think_500`) relative to `cpp_equiv` (down sharply from Stage 17's `15x-45x`). Remaining delta in `stressD` is dominated by C++-to-script call boundary validation (`m_codeEpoch`, `objType`, `m_depth`, `m_scriptMsgOpen`). On real HLDS `c1a3a`, script dispatch represents microseconds per frame (`frame_p50_us=1`).

## Stage 18.8: Three Real JIT Defects Caught and Production `AdaptiveAuto` Guard-Miss Wiring

1. **`asBC_fTOi` / `asBC_iTOf` float-bits-stored-as-int register caching bug (`scripting/jit/EmitTier2.cpp`):**
   - Caught by the upgraded `stage18_diff_fuzzer` (`vec_float_s0_3`, mode 1: `ref=89424`, `got=1202628608` = IEEE bits of `89424.0f`).
   - Root cause: `asBC_fTOi` called `StoreIntVal` while `floatRegs` cached the slot, and `asBC_iTOf` called `StoreFloatVal` while `intRegs` cached the slot.
   - Fix: tainted `fTOi`/`fTOu`/`iTOf`/`uTOf` in local promotion analysis, used `StoreAny32` in `asBC_fTOi`, and added `StoreAny32FromXmm` for `asBC_iTOf`.
2. **`JitArrayOutOfBounds` exception string mismatch (`scripting/jit/BytecodeHelpers.cpp:540`):**
   - Caught by `stage18_diff_fuzzer` (`exc_oob_s0_7`, mode 2: `ref=IndexOutOfBounds`, `got=Other`).
   - Root cause: `JitArrayOutOfBounds` emitted `TXT_OUT_OF_BOUNDS` (`"Out of range"`), whereas `CScriptArray::At` (`scriptarray.cpp:959`) emits `"Index out of bounds"`.
   - Fix: updated `JitArrayOutOfBounds` to emit `"Index out of bounds"`, matching `CScriptArray::At` across all modes.
3. **Missing array list-initializer bail-to-VM opcodes (`scripting/jit/EmitTier2.cpp`):**
   - Found while tightening per-function M3 promotion assertions for `SwitchToHoistedLoop` and `BoolBranchToHoistedLoop` in `stage17_stress_bench`.
   - Root cause: `asBC_AllocMem`, `asBC_SetListSize`, `asBC_PshListElmnt`, and `asBC_SetListType` were omitted from `IsSupportedTier2Opcode` and the rare-opcode bail-to-VM block, silently blocking Tier 2 promotion and loop hoisting (`hoisted_guards=0`) for functions containing `{...}` array initializers.
   - Fix: added all four opcodes to `IsSupportedTier2Opcode` and the existing `FlushVmState()` + bail-to-VM case (VM executes the initializer once and re-enters Tier 2 at the subsequent `asBC_JitEntry`). Verified: both `BoolBranchToHoistedLoop` and `SwitchToHoistedLoop` promote and hoist (`hoisted_guards` increases), and `TestPolyInlineFiveTypesAndInterface` rose from `inlined=30 pic=5` to `inlined=42 pic=7`.
4. **Production `AdaptiveAuto` guard-miss wiring (`scripting/jit/AsmJitCompiler.{h,cpp}`, `EmitTier2.{h,cpp}`, `JitConfig.h`, `ScriptJitManager.{h,cpp}`):**
   - Split `nullFallback` vs `typeMissFallback` in both poly-inline and mono-inline `EmitCallIntfPic` blocks so `notifyAdaptiveGuardMiss` runs strictly on cold non-null type misses in `AdaptiveAuto` mode (zero instructions added to the speculative hit fast path).
   - Added generation-pinned window-resetting `NotifyAdaptiveGuardMiss(func, generation)` with configurable `16/16/60` defaults (`adaptiveGuardMissThreshold`, `adaptiveGuardWindowFrames`, `adaptiveCooldownFrames`), inline-dependent invalidation on demotion, and safe-point retired-code reclamation (`ReclaimRetiredLocked` when `asGetActiveContext() == nullptr`).
   - Added `&& rinst.opcode != asBC_JMPP` in `EmitTier2.cpp` reachability BFS so switch jump-table entries are not treated as fall-through code.
5. **Neon High Pass 1 hardening (`scripting/jit/AsmJitCompiler.{h,cpp}`, `EmitTier2.cpp`):**
   - `InvalidateInlineDependentsLocked` and `InvalidateInlineModuleDependentsLocked` now reset `m_adaptiveState[caller]` (`promoted = false`, `guardMissCount = 0`, `++codeGeneration`) when retiring a Tier 2 caller, preventing stale retired-frame misses from double-demoting or resetting `osrSlot->failed`.
   - `CompiledEntry::ownedPicSlots` tracks per-compile `JitInlineCacheSlot*` allocations and frees them inside `ReleaseEntryLocked` after safe-point reclamation (removing them from `m_picSlotsByFunc[func]` first to prevent double-free in `CleanFunction`).
   - Added explicit defensive pointer-slot tainting in `EmitTier2.cpp` for `asBC_AllocMem`, `asBC_SetListSize`, `asBC_PshListElmnt`, and `asBC_SetListType`.
6. **Final Review F3 fix: transient adaptive invalidation vs hard compile failure (`scripting/jit/AsmJitCompiler.{h,cpp}`, `ScriptJitManager.{h,cpp}`):**
   - On `38adda6`, `DemoteAdaptiveLocked` called `InvalidateInlineDependentsLocked`, which set `osrSlot->failed = 1` and `hotCounter = INT_MAX / 2` on live, eligible callers (`MidA`, `OuterChain`), permanently preventing re-promotion after cooldown (`recover_A_delta=2 recover_O_delta=0 recover_B_delta=0`).
   - Fix: split `InlineInvalidationKind::PermanentUnload` from `InlineInvalidationKind::TransientAdaptive`, record `Tier1OsrSlot::resetThreshold` and `Tier1OsrSlot::hardCompileFailed`, and re-arm only live eligible callers when `kind == TransientAdaptive && !hardCompileFailed`. Hard compilation failures (`HandleTier2Osr` failure) and permanent module unloads continue to keep `failed = 1`. Verified by `TestAdaptiveInlineDependentRecovery` (3 cycles `OuterChain -> MidA -> LeafB`, real `W5` guard-miss recovery `PolyCallerA -> PolyB`, unrelated `UnrelatedC`, safe-point reclaim `0`, failed reload preservation, unload + ID reuse, M1/M2 parity, and test-only `MarkHardCompileFailedForTest`).
7. **F2 observer site-ID accuracy fix (`scripting/jit/EmitTier2.cpp`):**
   - `TryEmitArrayHandleIdiom` previously passed the arm loop index `w` instead of `idiom.callIntfIdx` (`asBC_CALLINTF`) when emitting `SpeculativeHit`, and emitted no `FallbackBail` on `coldFallback`. Fixed to pass `idiom.callIntfIdx` with `asBC_CALLINTF` and emit `FallbackBail` (`startIdx`, `SpeculativeGuardColdBail`) in `coldFallback`.
   - Verified `F2S0` (`asBC_uTOf`, opcode `103`) and `F7S0` shape `1` (`asBC_AllocMem`, opcode `189`) rare-opcode bail-to-VM attribution and legitimate `AdaptiveAuto` exception demotions (`NotifyAdaptiveFault` on `exc_oob_s0_7` and `F7S0`/`F7S1`) with zero unexpected bails or demotions.

## Stage 19A: Hardening and Bug Closure (BUG-1 to BUG-14)

Verified between `Reference A` (`34bb111`), `Reference B` (`1e7c50f`), and pre-docs tip `60ac37d`:

1. **BUG-1 (CRITICAL UAF, confirmed):** `m_tier1ByFunc` retained a freed Tier 1 pointer after non-`adaptiveAuto` OSR + inline invalidation; fixed by erasing matching `m_tier1ByFunc` entries on retirement.
2. **BUG-2 (CRITICAL ABI, confirmed):** `ttQuestion` (`?&in`/`?&out`) occupies `AS_PTR_SIZE + 1` stack words; rejected in `ClassifyParamType` (`EmitCalls.cpp`).
3. **BUG-3 (REFUTED):** Linux x86-32 call-stack alignment is already `ESP % 16 == 0` at calls; regression test retained.
4. **BUG-4 (HIGH, confirmed):** `osrTargetJitArg == 0` caused an OSR spin-lock trap; fixed by setting `hotCounter = INT_MAX/2` and `failed = 1` without `hardCompileFailed`.
5. **BUG-5 (HIGH, confirmed):** `JitResolvePicBound` bypassed `IsDirectJitEligible`; gated on `IsDirectJitEligible(target)`.
6. **BUG-6 (HIGH, confirmed):** `asBC_LDV` lacked address-taken and `taintedWords`/`writtenSlots` tracking in `BytecodeAnalysis.cpp` and `EmitTier2.cpp`.
7. **BUG-7 (HIGH, confirmed):** `vecBlockedWords` and large-POD `LoadVObjR` (`byteOff >= 12`) slot-reuse tainting added in `EmitTier2.cpp`.
8. **BUG-8 (MEDIUM, confirmed):** `TryEmitArrayHandleIdiom` split `typeMissFallback` to invoke `notifyAdaptiveGuardMiss`.
9. **BUG-9 (LOW, partial):** Null-guarded `oti->GetName()` in `asBC_REFCPY` and dropped heap `std::string` allocations.
10. **BUG-10 (CRITICAL miscompile, new):** Scalar register pinning omitted `CMPi`/`CMPu`/`CMPf`/`MODf`/`RDR1..2`/`WRTV1..2`/`CmpPtr`/`POW*`, letting reused float/uint slots read stale bits.
11. **BUG-11 (CRITICAL miscompile, new):** Tier 2 `asBC_COPY` fallback reloaded pinned registers without calling `SyncAllRegsToFrame()` first.
12. **BUG-12 (MEDIUM parity, new):** `INT_MIN / -1` and `INT_MIN % -1` wrapped instead of throwing `TXT_DIVIDE_OVERFLOW`; fixed via `JitDivOverflow` across Tier 1, Tier 2, and `EmitInlinedBody`.
13. **BUG-13 (HIGH miscompile, new):** `EmitInlinedBody` skipped free-function parameter-0 reload and zero-initialized it; fixed using `maxParamSlot` and `kv.first > 0`.
14. **BUG-14 (CRITICAL ABI, new):** Thin emitters invoked `cc.invoke` before materializing argument registers; fixed by materializing all args into `std::vector<asmjit::Reg>` beforehand.
15. **BUG-15 (HIGH exception-state parity, new, fixed in Reference D `1ea3215`):** In `scripting/jit/EmitTier2.cpp` (`case asBC_PshVPtr:` fused `PshVPtr + ADDSi* + RDSPtr`), `coldNull` invoked `JitChkRef` before subtracting `kPtrBytes` from `spPtr` and writing the null handle slot, so null-pointer exceptions thrown inside `try { auto foo = f.Bar; } catch {}` reported an un-updated `stackPointer` across Tier 1 to Tier 2 OSR (failing `test_feature_jit` at `test_exception.cpp:323`). Fixed by emitting `MaterializeVReg(); FlushVStack();` before `AddColdStub`, capturing `addSiIp`, subtracting `kPtrBytes`, zeroing `SpSlot(0, kPtrBytes)`, syncing frame registers and `kRegStackPointer`/`kRegStackFramePointer`, and invoking `JitChkRef(regsPtr, addSiIp)`. Verified by `TestBug15_FusedPshVPtrAddSiNullThrowStackPointer` (SafeFast, AdaptiveAuto, MaxPerf), mutant `M54_bug15_pshvptr_addsi_throw_sp` (killed on Win64 and `lx64-asan`), and 4/4 `test_feature_jit` PASS.
16. **Build fix (`dlls/script_bridge.cpp:2266`, fixed in Reference D `1ea3215`):** `Cmd_AsProfile` referenced undeclared `arg` instead of `sub` on the `as_profile ns` branch; fixed and verified across Win32 `hl.dll` and `lx86` `hl.so` clean builds.
17. **Mutation test gaps closed in Reference D (`1ea3215`):** Prior Linux survivors `M28` (`m_tier1ByFunc`), `M30` (`JitResolvePicBound`), and `M45` (`FastCacheSlot` `objType` key) are deterministically killed on `lx64-asan` via `enablePolyInline=true` invalidation (`TestBug1`), `QueryBoundPicSlotsForTest` (`stage19_observer_tests`), and Pigeonhole Principle 24x17 virtual override loop (`fastHits=264` vs `408`). Combined multi-ABI mutation score reached **`58/58 (100.00%)`** (`Windows 46/46`, `Linux 12/12`, `M04` equivalent).
18. **Additional Stage 19A findings:** Replaced direct-mapped `FastCacheSlot` (Win64 ASLR pointer collisions between `Grunt`/`Weapon`/`Rocket` causing `87-634ns` variance) with 4-way set-associative SplitMix64 cache; kept `INT64_MIN` negation out of the interpreter oracle due to upstream UB at `as_context.cpp:4203`; fixed timeout-test `INT32_MAX` overflow in `Stage19HardeningTests.cpp` using bounded inputs (`(i & 15) - 7` and `ScalarLoopTimeoutSafe`).
19. **BUG-16 (HIGH E-core `m3` regression, fixed in Reference E `fd58968`):** `ScriptContextPool::ExecuteFastCall` and `ExecuteVoidNoArgFast` only checked `way.func == nullptr || !way.prepared.valid` on cache miss insertion, leaving dead stale-epoch Tier 1 slots in `set[0]` after Tier 1 to Tier 2 OSR promotion bumped `m_codeEpoch`, shadowing live Tier 2 `thinVoidFn` entries in `set[1]` (`+1.5 ns` P-core, `+9 to +18 ns` Gracemont E-core). Fixed by reclaiming entries with `compilerOwner != np.compilerOwner || codeEpoch != np.codeEpoch` in both caches, adding observer-only `CountStaleFastCacheEntriesForTest()`, `TestBug16_FastCacheStaleEpochReclaim()`, and mutant `M55_bug16_fastcache_stale_epoch_reclaim` (killed on both Win64 and `lx64-asan`). Combined multi-ABI mutation score on `fd58968`: **`60/60 (100.00%)`** (`Windows 47/47`, `Linux 13/13`, `M04` equivalent).
20. **BUG-17 / PERF-19A12 (x86-64 `inl_argq` STLF stall and `movhlps` false-dependency spills, fixed in Reference F `d1d2f18`):** Commit `8bd289e` introduced blind 8-byte coalescing (`kPtrBytes == 8 && w + 2 <= argWords`) in `EmitInlinedBody`, issuing an 8-byte `qword` load across two adjacent 4-byte `dword` parameter stores (e.g., `EvalHelper(1, 2)`), causing a `+8.2..+9.2 ns` P-core / `+18..+20 ns` E-core STLF stall on Win64 Stage 16. Note: `s19a-builds/refB-win64-off` had also been overwritten by a post-Ref-C build; true `1e7c50f` matched `Ref A`. Additionally, partial-dest RMW `movhlps(dst, src)` and `shufps(vy, src, 0x55)` forced bogus `movdqa` loop-backedge spills. Fixed by exact signature-typed arg copy widths in `EmitInlinedBody` (`EmitTier2.cpp`) and write-only SSE2 `pshufd` (`EmitTier2.cpp`, `EmitHl1Intrinsics.cpp`). Verified with `movhlps=0`, `BenchLoop` mode1 `movdqa` `24 -> 10`, Stage 16 Win64 `-35.29%/-35.60%` vs Ref E and `-14.03%..-16.43%` vs Ref A, Win32 `-6.03%/-5.86%`, `lx86 -4.76%/-5.54%`, and mutants `M56`/`M57`. Combined multi-ABI mutation score on `d1d2f18`: **`62/62 (100.00%)`** (`Windows 49/49`, `Linux 13/13`, `M04` equivalent).
