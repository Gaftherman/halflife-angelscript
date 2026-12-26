# Stage 18 agent plan | MaxPerf and AdaptiveAuto

## Assignment

Use this document as the implementation brief after the owner authorizes execution. Deliver two independently measurable AsmJit profiles on the server and client. Preserve the interpreter as the semantic reference and SafeFast as the protected baseline. Optimize observed cost per frame and per call. Report remaining gaps to C++ by workload. Treat projected timings as hypotheses.

Start from `aa4d816dbb7cdf6c2b1d6a7f4894c7dc53e0a36c` on `exp/angelscript-hl1`. Proposed working branch: `codex/hl1-stage18-jit-m2-m3-patch`. Carry the planning Markdown edits into the working branch. Preserve unrelated changes, master, the AOT archive, all three gitlinks and the existing alignment patch. Keep weapon and item ports in later stages.

- Coordinator: check the base, assign exclusive file ownership, review changes and evidence, and handle authorized integration.
- Neon High: read-only review of ABI, lifetime, test independence and benchmark fairness before implementation and on the frozen candidate.
- Helium High: implement in small reviewable commits. Develop M2 and M3 concurrently against shared contracts. One owner integrates shared emitter, manager and build files.
- Fresh Helium High verifier: use a separate checkout and build roots, independently selected holdout inputs and the final SHA. Return logs and minimized reproducers. Send fixes back to the implementer.

Read AGENTS.md, .agents/rules, PLAN, BUILD, TESTING, HANDOFF, BENCHMARKS and JIT_ISSUES. Check CodeGraph presence before code discovery. Keep first-party Markdown in English. Avoid source comments except indispensable short English notes. Keep game-specific knowledge in host descriptors. Use the existing ABI, registration checks and project hygiene rules.

## 18.0 - Freeze the measurement and correctness contract

1. Record HEAD, status, recursive gitlinks, patch hashes, toolchains, CPU, architecture, Release flags, process settings and workload revisions. Confirm Stage 17 evidence under the sibling folder `halflife-angelscript-stage17-evidence/pass1/STATUS.md`. Keep original and revised benchmark results in separate series. Run the revised harness against Stage 17 production code as a control, recording any harness-only diff.
2. In Stage17StressBench.cpp and Stage11ClientTests.cpp, use runtime inputs shared across modes. Move string creation, assertions and reporting outside timed intervals while accumulating observable status and outputs. Check generated assembly for constant folding. Measure cold compile, warm execution, entry overhead and end-to-end dispatch separately.
3. Keep two C++ references. Measure the optimized minimum and an equivalent interface. A already has heap objects and virtual calls. For D add indirect calls on separately allocated objects alongside contiguous storage. For C add the same three indirect native operations. B uses the same native tracer. Compare per-object and per-tick results beyond aggregate sums.
4. Start with 11 paired rounds in balanced randomized order, equal warmup and reset state per sample. Include C++ references, M0, M1, M2 and M3 once implemented. Save raw samples, seeds, median, IQR, min/max and paired differences. Repeat in fresh processes. Run identical A/A controls to estimate noise. Freeze acceptable regression margins before examining candidate results. Repeat inconclusive runs and label unresolved differences.
5. Investigate Linux x86 D first. Stage 17 independent M1/M2 took 36.00/65.27 ns versus 28.02 ns for precommit M2. Check actual entry path, tier, build flags, timers, dispatch and code layout. Keep a reproducible regression case if confirmed. Record A-D and stages 7, 8, 9, 11 and 16 separately.
6. Add bounded counters to as_jit_status and as_profile for effective mode, tier, active code bytes, compilation time, thin-entry hits and misses, guard exits, promotions, demotions and calls per frame. Measure telemetry overhead. Aggregate percentiles outside hot paths. Build the differential runner below before enabling new optimizations.

**Exit:** repeatable Stage 17 control, explicit noise policy, expected test inventory and a known-good interpreter trace. Record unavailable metrics as pending.

## Shared contracts and parallel work

| Mode | Entry and policy | Required observable behavior |
|---|---|---|
| M0 Off | Interpreter | Independent semantic oracle with no JIT entries |
| M1 SafeFast | Existing protected tiering | Preserve budgets, diagnostics and current defaults |
| M2 MaxPerf | Trusted workloads, eager optimization where valid | Preserve defined results, ownership and fallback. Run potentially unbounded probes only in isolated children with an external timeout |
| M3 AdaptiveAuto | Start protected and specialize hot functions | Retain validity checks and cooperative interruption through promotion, fallback and reload |

Start M3 control flow alongside 18.1. Connect each optimization to M3 only after it passes its local proof and differential tests. Keep each optimization independently switchable for attribution in test builds. Use the same production paths for held-out inputs. A failed guard before execution may fall back. After an observable effect, resume at an exact safe point or propagate the original outcome. Never replay effects.

## 18.1 - Thin calls and code lifetime

- Review FastCallBridge, AsmJitCompiler, EmitTier2 and ScriptContextPool. Begin with eligible void methods on validated receivers. Define the exact platform ABI, stack alignment, preserved registers and argument layout. Test Win32, Linux i386 and both x64 targets. Limit a void-only fast entry to operations proved unable to trap, suspend, reenter or require a full context. Use the regular path for unsupported bytecode, exception handlers, nontrivial cleanup, unresolved aliases and active budgets that require instrumentation.
- Validate owner, generation, resolved target, receiver type, module and current state before touching cached code. Cover reused function IDs, engine recreation, virtual dispatch, message scope, shutdown, active calls and rejection of context requests. A global epoch is a conservative first version. Invalidate prepared calls, MRU, PIC, direct targets and inlined dependents before releasing old metadata.
- Publish replacements at safe points. Retain retired code and objects while any frame can still use them. On emit failure keep the last valid protected path. Exercise repeated reload, failed reload and recursive unload. Verify D actually enters the new path and mismatched types fall back exactly once.

## 18.2 - Polymorphic dispatch

Build on the existing four-way PIC. Select up to four legal inline targets by observed frequency and type information. Guard receiver and method identity, track dependencies, cap code growth and retain general dispatch for an unseen fifth type. Check one, two, four and five or more types, alternate ordering, change the dominant type, load a new subtype, then unload and reuse IDs. Verify per-receiver state and call counts. Measure A with the optimization enabled and disabled and report compilation cost and code size.

## 18.3 - Native transitions, aliasing and numeric behavior

- In EmitTier2.cpp reproduce the integer-slot failure before removing the unconditional sync around lines 2024 and 2047. Treat PshVPtr as a hypothesis. Track pointer origin, pointee span, partial overlap, object receiver, out and inout references, globals and unknown escapes. Unknown provenance requires conservative synchronization. Test writes through two aliases, overlapping scalar/vector fields and exception exits. Retain the Stage 7 hit count and check actual values.
- In EmitCalls and JitConfig distinguish absence of entity destruction from absence of exceptions, context observation, callbacks, memory writes and lifetime changes. Require explicit, validated effects for every omitted operation. Preserve the full path for unknown calls. Client accumulation writes state. Forward integer and float returns in registers only until an observer, join, spill, exception or fallback requires materialization.
- Prove min/max operand order, NaN behavior, signed zero and rounding against M0 before using native instructions. Keep field caching local to proven alias-free regions. Exit with per-feature measurements of C and B and negative tests for every optimized precondition.

## 18.4 - Arrays and ownership

Hoist array storage only when identity, lifetime, length and buffer stability hold on every path. Preserve zero-trip behavior and the first failing bounds check. Test resize through aliases, replacement, callback mutation, empty arrays and last-element removal. Invalidate cached fields across writes and unknown calls.

Elide balanced reference operations only with a proof of non-escape, stable ownership and no observable destruction or weak-reference changes. Test self-assignment, last owner, cycles, weak handles, destructor reentry and resurrection. Compare destruction order and final references with M0. Retain SDK helpers for uncertain cases. Integrate SDK-specific fast paths only after 18.5 validates them.

## 18.5 - Optional reversible SDK patch

Prepare the build switch early so both tracks can run without the patch. In Stage1Scripting.cmake and Stage4Jit.cmake stage the pinned SDK and apply the alignment patch first. Evaluate `HL_AS_JIT_OPT_PATCH` initially OFF, with explicit ON and OFF jobs. Consider a JIT-only default ON after acceptance. Keep JIT-disabled builds compatible. Include the option, SDK identity and ordered patch hashes in staging keys, markers, manifests and dependencies. Rebuild every SDK consumer consistently. Verify clean builds and OFF to ON to OFF in a reused build tree.

Compare each change independently against the same production revision using selectable patch components or isolated build variants. Then test the combined result.

1. Thin-entry metadata: initialize, publish, invalidate and clear the entry and flags in every lifecycle path. Preserve an external lookup or regular dispatch path when disabled. Measure the incremental gain over prepared-call caching.
2. Object references: gcFlag and hasRefCountReachedZero are bit-fields in the pinned SDK. Avoid byte-wide clearing and bit-field offsets. Prefer SDK-owned typed helpers preserving atomic semantics, neighboring flags, weak-reference synchronization and destruction. A count read followed by an unchecked decrement is insufficient. Omit this optimization if equivalence is unproven.
3. Debug mapping: reproduce the JitEntry/SUSPEND line discrepancy. Check breakpoints, line callbacks, exceptions and interruption before altering ExtractLineNumbers. Run the affected debugger cases explicitly with the patch and record any baseline exclusions when disabled. Preserve the upstream assertions.

**Rollback:** disable the JIT patch, rebuild all consumers, verify the staged hashes, replay the regression corpus and confirm the compatible entry path. Document exact commands and output. Accept each component only for repeatable benefit or a demonstrated correctness fix.

## 18.6 - AdaptiveAuto integration

1. Add the explicit enum and protected preset. Audit dlls/script_bridge.cpp GetJitMode (currently clamps to 2), scripting/hl1/ScriptRuntime.cpp and scripting/client/ClientScriptRuntime.cpp (currently map values >= 2 to M2), cl_dll/client_script_bridge.cpp and ScriptJitManager::MakePreset. Check both cvars, initialization timing, existing defaults, invalid input policy and JIT-disabled builds. Verify requested 3 reports effective 3 and starts protected before timing.
2. Record counters per function and module generation. Use heat to choose candidates. Require independent eligibility checks. Keep lifetime guards, shared nested budgets and fallback. Exclude loading, shutdown and unsafe reentry from promotion. Bound compilation work per frame. Start with observation-only telemetry and verify decisions before activating code replacement.
3. On instability, exception, timeout or reload, stop new optimized entries, preserve active frames, invalidate dependents and return to protected execution with cooldown. Distinguish a single guard miss from persistent instability. Verify recovery after compilation failure and reload rollback.
4. Compare M1 and candidate poll periods including 4096, 16384 and 65536 on cheap, expensive and nested loops. Measure deadline overshoot, p95/p99 and maximum interruption latency under the configured time and step budgets. Charge actual work across polling intervals. Bound native work separately. If no candidate meets the agreed budget, retain the protected cadence. Test a hot function that later receives a looping input in an isolated process.
5. Report M3 throughput relative to M2 as 100 times M2 time divided by M3 time for equal work. Treat 99% as a stretch goal per case. Report cold and warm results, promotion spikes and real frame costs alongside throughput.

## 18.7 - Independent verification and release

### A. Differential fuzzing and hardcoding checks

Build a deterministic, typed AngelScript program generator and stateful runtime driver under tests. Generate valid scripts with bounded loops, defined arithmetic and controlled native stubs. Keep deliberately invalid scripts and exceptional cases in separate lanes with explicit expected outcomes. Use deterministic clocks for semantic budget tests and wall clocks for latency tests.

1. Generate a case once. Run identical source, host inputs and event sequences on fresh M0, M1, M2 and M3 instances with patch OFF and ON. Include the unmodified Stage 17 M0 control for shared SDK changes. Run trusted finite cases on all profiles. For timeout cases require bounded execution in M1 and M3. Keep an independent process watchdog, resource limits and crash capture. Treat a harness kill as a failure of a protected-mode timeout test.
2. Cover zero, one and many iterations, branch joins, aliasing, nulls, boundary indices, float edge values, multiple receiver types, native writes, GC, object destruction and repeated calls. Generate event sequences spanning warmup, promotion, receiver changes, failed and successful reload, unload, engine recreation and shutdown. Include valid generated programs that deliberately fail optimization eligibility.
3. Compare return values, object fields, array contents, global writes, callback order, exception category and source location, handle validity, destruction and final ownership. Match discrete results exactly. Set floating-point rules by operation before execution, including signed zero and NaN classification. Compare logical identities across engines. Check per-step traces so equal final sums cannot hide divergent execution.
4. Apply semantics-preserving transformations such as identifier renaming, unrelated declaration insertion, equivalent control flow and reordering independent pure operations. Normalize source positions for transformed cases. For changed inputs recompute the oracle. Vary sizes around familiar values, including 499/500/501 and 999/1000/1001, unseen sizes and irregular type distributions. Verify each intended fast path actually ran using counters. Reject silent interpreter-only passes.
5. Inspect production diffs for branches keyed to fixture names, source hashes, literal test counts, benchmark identities or expected answers. Require a semantic justification and a negative counterexample for each specialization. Allow legitimate host registration in the host layer. Check that renaming equivalent eligible functions preserves both results and eligibility. Run unseen workloads after freezing the SHA and keep generator seeds out of production code.
6. Save failures by candidate SHA, generator revision, seed, full source, event sequence, platform, options, effective tier, input, expected/actual trace and first divergence. Reduce the program and sequence while preserving the failing path. Add a deterministic regression, verify it fails on the affected revision and passes on the fix. Replay the corpus before adding fresh cases.

Proposed starting budgets: 64 valid generated cases per PR profile plus the fixed corpus, 1,000 per nightly platform and 2,000 fresh holdout cases per Release architecture for candidate verification. Batch compatible cases to control startup costs. Count distinct valid programs separately from profile executions, rejected inputs and retries. Calibrate at 18.0 and record any adjustments before candidate freeze. Require zero unexplained differences, crashes, hangs or sanitizer findings. Publish coverage by feature, guard direction and transition. Sanitizers instrument the host and SDK. Verify emitted machine code with differential traces, explicit guards and lifecycle tests.

### B. Mutation testing

Mutate one production decision at a time in a disposable checkout or build copy. Keep tests, oracle, fixtures and expected results fixed. First prove the same target passes unmutated. Confirm the mutant built, the intended change was present and the test reached it. Link each mutant to the smallest detecting test and its failure signature.

| Mutation family | Example change | Expected detection |
|---|---|---|
| Mode selection | Route 3 to M2 | Effective mode, protected-loop recovery and transition checks |
| Lifetime | Skip generation validation or retain an obsolete PIC entry | Reload with reused function IDs and changed receiver |
| Dispatch | Select the wrong inline target or skip the fifth-type fallback | Per-receiver state and call order |
| Native effects | Skip an alias reload or an exception check | Overlapping writes and exception trace |
| Numeric lowering | Exchange min/max operands | Signed zero and NaN cases |
| Arrays | Keep stale length after an alias write | Resize and first bounds failure |
| References | Omit a required retain or drop a release | Weak handle, destructor order and final live counts |
| Budgets | Skip a poll or reset nested budget | Deterministic step exhaustion and recovery |
| Side effects | Replay a native update on fallback | Exact callback and write counts |
| Fixture dependence | Return a constant on a familiar input shape | Held-out input and renamed equivalent program |

Run a small deterministic critical set in PRs, expanded operators nightly and the full applicable set on the frozen candidate. Include patch-only mutants in ON builds and at least one architecture-specific case per supported ABI. Keep mutated binaries outside HLDS, release artifacts and shared build caches.

Report killed, survived, uncovered, invalid build, confirmed equivalent, timeout and infrastructure error separately. Count a kill only for a repeatable, attributable failure with a passing control. Review hangs and flaky results separately. Compute score as killed divided by all valid non-equivalent mutants, including uncovered and unresolved valid mutants in the denominator. Report an empty denominator as missing coverage. Require detection of all applicable critical mutants. Review every survivor, add a discriminating case or document independent proof of equivalence. Avoid a single aggregate percentage as a substitute for critical coverage.

### C. Build, host and evidence matrix

Register the proposed stage18_jit_ceiling_tests and deterministic fuzz replay through cmake/Stage4Jit.cmake. Keep longer campaigns and mutation jobs separate. Use CMakePresets.json, the documented environment and .github/workflows/hl1-stage4.yml. For each profile configure with the named preset and explicit patch option, build its matching preset and run CTest in the actual build directory with --output-on-failure --no-tests=error and Release configuration where applicable. Save the test inventory before execution and compare required names, executed tests and exclusions. The proposed 22/25 counts depend on how the new cases are registered.

| Track | Required evidence |
|---|---|
| 0 | Clean pinned dependencies, diff and hygiene, no fixture shortcuts, generated artifacts excluded, patch hashes |
| 1 | Stage 0 scout control, architecture, exports and comparable stripped artifacts |
| 2 | server-stage4-win32 Release, client and server tests, benchmarks, live Win32 HLDS and client mode confirmation |
| 3 | stage4-win64-jit Release, complete CTest and paired benchmarks |
| 4 | server-stage4-linux-x86 Release, benchmarks, three generated artifacts compared with Win32, live Linux HLDS |
| 5 | stage4-linux-x64-jit-sanitizers, strict ASan/LSan/UBSan, full tests, corpus and lifecycle stress. Exclude sanitizer timings from Release rankings |

On both x86 HLDS hosts run c1a3a with the six Stage 17 plugins in M1/M2/M3. Verify mapped DLL/SO path and SHA-256, effective modes, weapon_glock reload, failed reload recovery, entity validity, bounded context counts, shutdown and remaining_refs=0. Record repeated matched workload windows, frame p50/p95/p99, invocation counts, memory and code size. Verify client mode and event parity separately on the client. Use the existing Glock as a control. Keep test-only probes out of shipping builds.

### D. Delivery checklist

- Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` and git diff checks. Document setup and rollback in BUILD, test recipes in TESTING, raw comparisons in BENCHMARKS, limitations in JIT_ISSUES and exact review/verification references in HANDOFF. Preserve historical measurements.
- Require a paired improvement exceeding control noise on the target workload and review each material regression against the predeclared margins. Disable or revise unproven changes. Report which improvements transfer to HLDS and which remain synthetic.
- Obtain Neon High review with all blockers resolved. Freeze the candidate including documentation. Have the independent verifier repeat all six tracks, holdouts, patch rollback and mutation gates against the exact SHA. Preserve failed runs. Any fix produces a new candidate and fresh final evidence.
- Store logs outside Git under halflife-angelscript-stage18-evidence, including pass reports, raw measurements, corpus manifest, minimized cases, mutant ledger, build flags, binaries and hashes. The coordinator verifies the authorized remote, fast-forwards only after local acceptance and checks all five existing workflows plus new required jobs on the published SHA. Record results and limitations in publish/RELEASE.md. Keep missing host evidence or unresolved failures open.
