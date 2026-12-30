# Stage 19A | Find the practical performance limit of the AngelScript JIT

## Assignment and boundaries

The lead agent chooses the workflow. A single agent may run the full plan. Use the [Stage 19 handoff](HANDOFF.md#stage-19-session-handoff) to resume in a fresh context when useful. Earlier plans supply technical checks only.

This is an implementation plan. Start only when assigned. Optimize M2 MaxPerf and M3 AdaptiveAuto for real server and client workloads, then prove where further work stops paying off. The owner permits deep changes to the JIT and reversible AngelScript internals when experiments justify them. No particular backend, IR or third tier is mandatory.

Use published Stage 18.8 at `34bb111fb04e2bd0733556ddfc8a8e4ec9255257` as the immutable control. Keep M0 as the interpreter oracle, M1 as the protected baseline and the optional SDK optimization patch OFF by default. Keep the alignment fix. Preserve the AOT archive, master, Valve reference sources, dependency pins, engine ABI, public script API and legacy builds. Keep game knowledge in host adapters. Do not start the [weapon port](STAGE19B-AGENT-PLAN.md) during 19A.

Read [AGENTS.md](../AGENTS.md) and its rules, [PLAN](PLAN.md), [BUILD](BUILD.md), [TESTING](TESTING.md), [HANDOFF](HANDOFF.md), [backend history](JIT_BACKEND_EVAL.md), [known issues](JIT_ISSUES.md), [benchmarks](BENCHMARKS.md) and [the final 18.8 review](STAGE18.8-FINAL-REVIEW.md). Preserve the existing verification requirements. Proposed branch names, experiments and file locations below are guidance. Keep a decision record when evidence changes the implementation order.

## 19A.0 | Reproduce the baseline

1. Verify the remote, local edits, branch ancestry and recursive submodule pins. Preserve any work since the control. Use isolated worktrees for 34bb111 and the working branch, suggested name `codex/hl1-stage19a-jit`. Carry the approved plan files into the working branch. Never reset the shared checkout.
2. Read the sibling folder `halflife-angelscript-stage18-8-evidence/34bb111fb04e2bd0733556ddfc8a8e4ec9255257/`, especially pass1/STATUS.md, publish/RELEASE.md, bench/aggregate_summary.json, fuzz and mutations/LEDGER.md. Locate the runners under the evidence root's scripts folder. Identify missing tools before comparing revisions. Preserve previous artifacts.
3. Record OS, CPU, affinity, power policy, compiler and linker versions, flags, SDK and patch hashes, image digests, actual loaded binaries and test inventory. Rebuild the control with the candidate toolchain. Avoid source line-ending and build-path differences. Keep cold compilation, warm execution and steady-state runs separate.
4. Review the real control flow from bytecode through analysis, Tier 1 emission, OSR, Tier 2, prepared calls and VM exits. For each path document inputs, observable state, eligibility, failure behavior, invalidation, owner and release point. Capture representative bytecode, emitted instructions, code bytes and a call profile.

### Starting observations

These are historical M2 elapsed-time ratios to equivalent C++ with the optional patch OFF. A smaller ratio is better. Re-measure before making decisions.

| Workload | Win32 | Linux x86 | Win64 | First question |
|---|---:|---:|---:|---|
| A, mixed entities | 4.99 | 4.11 | 11.47 | Which call sites, spills or guards explain the platform gap? |
| B, ray and box | 1.19 | 1.20 | 1.23 | How much useful arithmetic remains after call overhead? |
| C, client frame | 5.63 | 2.38 | 3.00 | What runs once per frame and once per event? |
| D, 500 Think objects | 12.47 | 14.75 | 10.23 | What does entering a trivial method cost? |

In Win32 D, 12.796 ns against 1.026 ns adds about 5.9 microseconds for 500 calls. This does not predict a frame-rate gain. Rank opportunities by measured frame cost and tail latency. Treat ratios as diagnostics, never as release targets.

## 19A.1 | Freeze the measurement protocol

- Record a hypothesis before each experiment. Name the affected workloads, independent reference, expected mechanism, minimum useful improvement, tolerable regression, memory and compilation budgets, sampling plan and rollback switch. Preserve raw samples and negative findings. Never choose thresholds after seeing results.
- Capture representative server windows on Win32 and Linux x86 using the six-plugin baseline, map c1a3a, mixed receivers, Think, Glock, crowbar, combat and reload. Profile real client prediction and HUD separately. Use matching commands, seeds, state, duration and invocation counts. Measure p50/p95/p99 per frame and per invocation, calls per frame, startup, compilation, pause time, memory, live and retired code. Separate engine overhead from script work.
- Compare each experiment with both 34bb111 and the best accepted intermediate revision. Vary one feature at a time, then test interactions. Use production binaries for timing. Use a separate instrumented run to attribute costs and confirm equivalent results. Include C++ equivalent and minimal references, M0 through M3, small and large inputs, cold starts and long stable runs.
- Retain the Stage 18 noise policy. Use 11 randomized paired AB/BA rounds, three A/A pairs and an independent fresh-process repeat per Release profile. Record absolute medians, paired percent changes, IQR in percentage points, M2/C++ time and M3/M2 throughput. For elapsed time use 100 times (candidate minus control) divided by control. A gain must exceed max(2%, twice the paired IQR) in the faster direction and repeat. Investigate regressions exceeding max(5%, three times the paired IQR). Preserve tighter workload budgets and handle near-zero controls in absolute units.
- Estimate uncertainty on paired differences, for example a prespecified 95% paired bootstrap interval. A noisy result that still permits a material gain or loss is inconclusive. Stabilize the host, increase independent repetitions or split the workload. Do not average away a platform regression or rank sanitizer timings.

**Deliverable:** reproducible control results, the measurement policy, a ranked cost table with samples and an experiment ledger. Freeze the workload list before tuning. Reserve unseen programs and traces for verification.

## 19A.2 to 19A.8 | Engineering experiments

Use the order below as a starting point. Profile first. For each track reproduce the cost, implement the smallest discriminating prototype, inspect generated code, compare results, then retain, revise or revert. Document a measured reason when skipping a track. Avoid production branches keyed to fixture names, literal sizes, expected results, source hashes or benchmark identities.

### 19A.2 | Reduce the cost of C++ and script calls

1. Trace ExecuteVoidNoArgFast and ExecutePreparedFastCall in scripting/core/ScriptContextPool.cpp through scripting/jit/FastCallBridge.cpp. Measure lookup, preparation, epoch checks, receiver checks, argument handling, call and return separately. Compare a no-op, scalar update, native callback and nested script call.
2. Test prepared entries, guarded direct calls and typed thin entries. Try batching only for calls proven safe to group. Include batch size one. Preserve ordering, caller identity, per-call exceptions, budgets, reentry, message state and destruction. Stop at a change of generation or ownership. Resume at the first unexecuted operation without replaying writes.
3. Test receiver replacement, invalid handles, module unload and reload during a batch, nested calls, timeouts and partial failure. Reject a proposal that amortizes a check across a boundary where its invariant can change.

### 19A.3 | Reduce costly interpreter exits

1. Rank exits by opcode, site, frequency and measured cost in live traces. Fuzzer counts establish coverage only. Start with unsigned-to-float conversion if material. Compare `asBC_uTOf` with M0 bit patterns around 0, 2^24, 2^31, UINT32_MAX, rounding ties and random values. Respect the CPU feature floor and floating environment.
2. Evaluate list initialization separately for AllocMem, SetListSize, PshListElmnt and SetListType. Prove object lifetime, aliasing, partial initialization cleanup, allocation failure, exceptions and GC order before removing a VM exit. Preserve a correct slow path for unsupported shapes.
3. Keep EmitTier2.cpp, BytecodeHelpers.h, analysis and the independent path oracle consistent. Add enabled and disabled controls. Require the VM exit when applicable and forbid it only where the new lowering is proven eligible. Preserve coverage of every old mutant or replace an obsolete one with a documented equivalent test.

### 19A.4 | Improve dispatch and inlining

Measure EmitCallIntfPic and TryEmitArrayHandleIdiom with mono-, poly- and megamorphic receivers, nulls, shuffled types and changing hot sets. Compare guarded specialization, PIC ordering and cost-based inlining. Include nested and cross-module callers. Bound expansion and measure instruction-cache pressure. Invalidate dependent code, PICs, thin entries and prepared calls transitively. Test ID reuse, failed reload, active frames and repeated demotion and recovery.

### 19A.5 | Improve machine code and ABI use

Compare emitted assembly on Win32, Win64, Linux x86 and Linux x64. Count spills, redundant moves, save/restore pairs, branches and stack traffic. Use hardware counters where available and mark unavailable counters. Test shorter live ranges, cold block placement and register assignment. Preserve stack alignment, calling conventions, callee-saved registers, return values and host visibility. Check vector tails, unaligned data, overlap, signed zero, NaN, infinity and scalar fallback. Do not introduce unsupported ISA requirements or global fast-math.

### 19A.6 | Optimize ownership and memory effects

Extend alias, escape and range analysis only with a conservative unknown case. Model writes through native calls, ref parameters, overlapping arrays, resizing, shared globals, weak handles, destructors and observable refcounts. Check self-assignment, final release, traps and first failing index. Keep effects in source order. Require counterexamples for each eliminated check, reload, AddRef or Release.

### 19A.7 | Evaluate architectural redesign

Compare the best incremental emitter against a bounded prototype on a measured bottleneck. Options include a typed IR with SSA, explicit control and effect edges, constant propagation, common subexpression and dead-code elimination, loop motion, scalar replacement, SIMD, a separate hot tier or a different backend. Choose only options that address demonstrated limits. Record rejected alternatives and why.

Prove joins, stack maps, object lifetime, bytecode resume points, poll placement and exception state before expanding coverage. Compare compile cost, peak memory, executable bytes and time to recover compilation overhead. Keep the existing backend selectable and test rollback. Stage SDK adaptations as separate reviewed patches against pinned sources. Verify layout, ABI, binding registration and OFF to ON to OFF restoration. Never edit a dependency checkout in place.

### 19A.8 | Tune AdaptiveAuto

Measure promotion latency, time in each tier, guard misses, repeated tier changes, compilation per frame and retired memory. Use 16 misses, 16 frames and 60 frames of cooldown as the control. Tune only from representative training traces. Validate against unseen traces. Distinguish transient invalidation from permanent unload and compilation failure. Recheck OuterChain, MidA and LeafB recovery and unrelated functions. Include protected execution, timeouts, slow frames and repeated map transitions.

## 19A.9 | Decide whether the practical limit is demonstrated

1. Re-profile the integrated winner. Estimate the maximum frame gain for each remaining cost from observed frequency and removable time. Avoid double counting overlapping calls. Compare the estimate to the frozen useful threshold for that host and workload.
2. For each material opportunity provide a measured improvement, a conclusive negative experiment or a demonstrated correctness, resource or compatibility limit. A backlog item with a plausible material gain and no experiment remains open. A rejected redesign needs its comparison against the best simpler implementation.
3. Repeat with fresh inputs and a clean process. Close only when no unresolved material opportunity remains in the measured scope, uncertainty is low enough to support that decision, performance budgets hold and the integrated candidate passes the shared checks below. No fixed speed ratio or elapsed development time establishes the limit.
4. State the scope of the conclusion. Record scenarios that require all 14 weapons as follow-up measurements in 19B. Deliver the experiment ledger, before/after profiles, assembly samples, remaining costs and rollback instructions. Capture the accepted SHA before beginning 19B.

## Shared verification and delivery for 19A and 19B

Apply this section to each stage separately. Retain [Stage 18](STAGE18-AGENT-PLAN.md), [18.8](STAGE18.8-AGENT-PLAN.md) and [final corrections](STAGE18.8-FINAL-REVIEW.md) as regression references. The paths below refer to the repository root. Record commands and resolved build directories from CMakePresets.json.

| Track | Required evidence |
|---|---|
| 0 | Clean pins and diff, hygiene, patch hashes, observability separation, no fixture-specific production decisions |
| 1 | Stage 0 scout, exports, architecture, dependencies and comparable binary controls |
| 2 | server-stage4-win32 Release, full CTest, live Win32 HLDS, real client, holdouts and paired timings |
| 3 | stage4-win64-jit Release, full CTest, holdouts and paired timings |
| 4 | server-stage4-linux-x86 Release, full CTest, generated parity, holdouts, paired timings and Linux HLDS |
| 5 | stage4-linux-x64-jit-sanitizers, strict ASan/LSan/UBSan, full CTest and same-tree SDK OFF to ON to OFF rollback |
| 5b | Stage 17 M0 compatibility control on shared cases, retained 18.8 corpus and independent interpreter checks for new paths |

### Test and evidence protocol

- Configure each supported profile with explicit `HL_AS_JIT_OPT_PATCH=OFF` and `ON` in isolated directories, except the rollback test. Follow BUILD.md for toolchain setup. Use the matching build preset or build the actual configured directory. Run `ctest --test-dir <dir> -N` then `ctest --test-dir <dir> --output-on-failure --no-tests=error`, adding `-C Release` for multi-config Release. Reconcile names, exclusions and executed tests. Never accept a historical total in place of the actual inventory.
- Run stage17_stress_bench with stress A through D and the historical Stage 7, 8, 9, 11 and 16 workloads across all Release profiles. Keep the 18.8 paired runners and raw inputs reproducible. Repeat Win32 HLDS M1/M2/M3 and three Linux runs per mode with the documented offline setup. Verify mapped paths and hashes, successful and rejected reload, recovery, GameShutdown, exit 0 and zero remaining references. Include client events and 20 map transitions.
- Run stage18_diff_fuzzer self-tests, protected timeout lane, fixed corpus, 64 distinct PR cases, 1,000 nightly cases per platform and 2,000 fresh distinct structures per Release architecture after freeze. Replay identical inputs across patch states, M0 through M3 and observer versus production. Run `python tools/verify_fuzz_manifest.py <manifest> --expected-count 2000`. Normalize only approved semantic differences. Recompute input and event digests. Save original and metamorphic evidence with expected versus observed function, generation, site, opcode, fallback reason and demotion. Verify each required executed site, including multiple sites, plus forbidden paths. Preserve reduced reproducers.
- Extend the 18.8 mutation ledger M01 through M27 including M04b and M26b. Add mutants for each new invariant. Use a passing control and one mutation per disposable copy. Record patch, build, reachability, detecting test and repeatable signature. Distinguish equivalent, invalid, uncovered, flaky, timeout and infrastructure cases. Require all applicable critical mutants detected across the four ABIs and patch-only cases. Never load mutants into a game or ship them.
- Keep the observer out of production and timed binaries. Verify maps and symbols. Require semantic parity, no unexplained crashes, leaks, stale entries or sanitizer findings. Keep diagnostic build results separate from Release performance.

### Reproduction templates

Resolve executable paths from the configured build and run from the documented working directory. Replace each angle-bracket placeholder. Use a separate artifact directory per SHA, platform and patch state. Reuse one seed across matched builds. These are commands for the future verifier, not results.

```text
cmake --preset <preset> -B <dir> -DHL_AS_JIT_OPT_PATCH=<OFF-or-ON>
cmake --build <dir> --config Release
ctest --test-dir <dir> -C Release -N
ctest --test-dir <dir> -C Release --output-on-failure --no-tests=error
stage18_diff_fuzzer --self-test --timeout-lane --count 64
stage18_diff_fuzzer --count 2000 --seed <seed> --export-manifest <manifest> --export-traces <traces> --path-evidence <paths> --coverage-report <coverage>
python tools/verify_fuzz_manifest.py <manifest> --expected-count 2000
stage18_diff_fuzzer_prod --count 2000 --seed <seed> --compare-traces <traces> --no-fast-path-check
stage17_stress_bench --bench --rounds 3 --seed <seed> --aa-check --json <sample>
```

Use the Release template on Release profiles. Follow BUILD.md for the Linux sanitizer configuration. The last command produces one sample for the outer paired runner. Reproduce the historical runner inputs with stage7_weapon_perf_tests --bench, stage8_universal_api_bench, stage9_jit009_bench, stage11_client_tests and stage16_entity_jit_tests --bench. Verify that each supported target actually emitted timing data. In 19B, configure the additional weapon switch explicitly and keep the native reference pack independent.

### Freeze and publication

1. Update the English plan, handoff, build, testing, benchmark and issue documents as applicable. Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` and Git diff checks. Review the changed files and integrated diff in a read-only pass. Record the review method, tools, findings and unavailable checks. Resolve blockers before acceptance.
2. Freeze code and documentation together. Verify the exact SHA in a clean recursive checkout with new build directories, fresh seeds and isolated mutation copies. Store artifacts outside Git under sibling `halflife-angelscript-stage19a-evidence/<sha>/` or `halflife-angelscript-stage19b-evidence/<sha>/`. Preserve failures. Any tracked change requires a new freeze and final verification.
3. Deliver STATUS.md with PASS, FAIL or BLOCKED per criterion, commands, raw logs, binary hashes, limitations, reproduction and rollback. Missing mandatory evidence blocks acceptance. Keep acceptance distinct from remote publication. The 18.8 publication authorization applied only to that stage.
4. Publish only within explicit Stage 19 authorization. The coordinator checks the remote tip and ancestry, fast-forwards only the accepted revision to exp/angelscript-hl1, verifies the remote SHA and monitors the five existing workflows and any new required jobs to success. Never force-push. Record URLs and results in external publish/RELEASE.md. Otherwise report local acceptance and publication pending. Restore the previous verified binaries, scripts and configuration as a matched set if rollback is necessary.


## Approved Stage 19A Execution Addendum (Three-Reference Protocol)

Execution is authorized on `codex/hl1-stage19a-jit` with the following binding additions:

1. **Three independent references:**
   - **Reference A:** Stage 18.8 published commit `34bb111fb04e2bd0733556ddfc8a8e4ec9255257` (isolated read-only worktree).
   - **Reference B:** Safety, memory, and ABI-hardened baseline after independently reproducing or proving each of BUG-1 through BUG-9 (without assuming prior diagnoses are correct).
   - **Reference C:** Final Stage 19A optimized candidate.
2. **Hardware-aware profiling:** Pair Release timings (11 randomized `AB`/`BA` rounds, 3 A/A pairs, fresh-process repeat, 95% paired bootstrap CIs) with diagnostic-only disassembly inspection (spills, register pressure, code bytes, branch counts, STLF patterns) and separate P-core and E-core measurements on hybrid CPUs (`i7-12700KF`). Hardware PMU counters are marked unavailable when not exposed by the host/container.
3. **Additional frozen workload:** Add `tests/scripting/Stage19GameplayBench.cpp` (`stage19_gameplay_bench`) and nanosecond profiling summaries in `ScriptContextPool` before tuning to cover real HL1 heterogeneous dispatch, entity/vector/trace calls, and client HUD/event paths alongside Stress A through D and historical suites.
4. **Two-phase architecture:** First harden and optimize the incremental AsmJit backend and host-script boundary (including dual `JitRuntime` tier pools, noting `kUseMultiplePools` only separates allocation granularities, not JIT tiers), then build a progressive, reversible typed SSA IR prototype under `scripting/jit/ir/` gated by `useSsaTier2` with verifier, CFG, SSA, scalar/memory/loop/IPA passes, and deopt/OSR maps. Every optimization opportunity must end in a retained win, conclusive negative experiment, or demonstrated correctness/ABI/resource limit.
5. **Safety and oracle discipline:** Never use C++ undefined behavior in the interpreter as an oracle for out-of-range conversions. Any epoch split must invalidate cached entries on every code replacement or retirement, including OSR promotions.
6. **Extended fuzzing and mutation:** Expand differential fuzzing, metamorphic testing, `eventSeqDigest`/contract checks, and critical mutants for every new optimization family. Keep `HL_AS_JIT_OPT_PATCH=OFF` by default. Stop before remote publication and before starting Stage 19B.

## Stage 19A Execution Mapping (Pre-Docs Tip `60ac37d`)

| Planned Step | Ledger ID(s) | Status |
| --- | --- | --- |
| `19A.0` Baseline | `BASE-A` (`34bb111`) | Complete |
| `19A.1` Hardening & protocol | `REF-B` (`1e7c50f`, `BUG-1..BUG-10`) | Accepted |
| `19A.2` Call/bridge flattening | `EXP-19A.2b` | Accepted |
| `19A.3` Exits, LICM, codegen | `EXP-19A.3ab`, `EXP-19A.3c`, `EXP-19A.3d` | Accepted |
| `19A.4` Dispatch, inline, adaptive | `EXP-19A.4` | Accepted |
| `19A.5` Thin ABI, 4-way cache | `EXP-19A.5` | Accepted |
| `19A.6` Progressive SSA IR | `EXP-19A.6c` (`useSsaTier2=false` default) | Accepted (opt-in) |
| `19A.7` `thin_guarded`, IPCP, PGO | `EXP-19A.7` (`BUG-13`, `BUG-14`) | Accepted |
| `19A.8` SSA AVX2/unroll, `thin_array`, audit | `EXP-19A.8a` (`01e1583`), `EXP-19A.8b`/`8c` (`60ac37d`) | Accepted (`HL_AS_JIT_OPT_PATCH=OFF`) |
| `19A.9` Freeze, fuzz, mutations, benches | `exp_19a9/`, `fuzz/` (`2000` + `L0..L9`), `LEDGER_19A.md` (`46/49`) | Superseded by Reference D (`1ea3215`) |
| `19A.10` Reference D verification (`1ea3215`) | `exp_19a10/` (`120/120` CTest, `58/58` mutations, `39` suites, `500`-cycle soaks, live HLDS/client) | Superseded by Reference E (`fd58968`); 5 log discrepancies reconciled in `19A.11` |
| `19A.11` Reference E closure (`fd58968`) | `exp_19a11/`, `BUG-16` fix (`FastCacheSlot` stale-epoch reclaim), build-graph rollback (`win64`/`lx86`/`lx64-asan`), `240/240` CTest (`OFF`/`ON`), Thin Array sweep, `24/24` quiet paired suites (`0` JIT regressions), historical suites + pinned Win64 Stage 16 diag, Win32 HLDS `4/4` + Win32 client `3/3` + `lx86` HLDS `9/9` + warm `M0` (`wl_checksum_50=1720367319`, 20 map transitions), `60/60 (100.00%)` mutations (`M01..M55`), fresh-seed `20261911` fuzz + manifests, observer isolation | **Complete locally** |
| `19A.12` Reference F final acceptance (`d1d2f18`) | `exp_19a12/`, `BUG-17` STLF exact-width arg copy + `pshufd` spill fix (`ProfileRings` out-of-line rejected), `ClientScriptRuntime::FormatJitStatus()` server parity, `L9`/`L9_x64` v2 schemas + hardened `verify_cross_platform_fuzz.py` (`34` negative controls, exact `8,000`-record path/trace sets, full `CheckPathContract` parity, unmodified Ref F `OVERALL=PASS`, exit `0`), `240/240` CTest, `3/3` rollbacks (byte-identical Linux), observer isolation, `62/62 (100.00%)` mutations (`49/49` Win + `13/13` clean Git-checkout Linux with auto-derived `d1d2f18` + SHA-256 provenance), Stage 16 Win64 `-35.29%/-35.60%` vs Ref E and `-14.03%..-16.43%` vs Ref A, Win32 `-6.03%/-5.86%`, `lx86 -4.76%/-5.54%`, Win32 real client `4/4 PASS` (`>= 1,000` frames, Glock/HUD/reload/M0 parity), Win32 HLDS `4/4` + `lx86` HLDS `10/10` (`wl_checksum_50=1720367319`), `--require-clang-format` PASS; production C++ SHA `d1d2f18` separated from intermediate `0b1e35c` and final local tools/docs commit | **Closed locally; stopped before remote push and Stage 19B** |
