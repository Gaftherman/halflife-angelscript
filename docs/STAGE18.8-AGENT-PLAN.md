# Stage 18.8 | JIT correctness and independent verification

## Assignment

Implement and verify the remaining Stage 18 requirements before Stage 19. Start from published Stage 18 at `f63bac3cd4cddc7ada9c65571127401f9140a167` on `exp/angelscript-hl1`. Preserve M2 MaxPerf and M3 AdaptiveAuto. Keep `HL_AS_JIT_OPT_PATCH` OFF by default and reversible. Defer new performance features and gameplay work.

Read [AGENTS.md](../AGENTS.md), its linked rules, [PLAN](PLAN.md), [BUILD](BUILD.md), [TESTING](TESTING.md), [HANDOFF](HANDOFF.md), [JIT_BACKEND_EVAL](JIT_BACKEND_EVAL.md) and [Stage 18](STAGE18-AGENT-PLAN.md). This follow-up retains the original acceptance criteria. Write project Markdown in English. Avoid new code comments unless essential, short and in English.

## 18.8.0 | Establish the control

1. Check Git status, remotes, remote branch SHA and recursive submodule pins. Preserve local work, master, Valve sources and archive/hl1-aot-legacy. Use a clean isolated checkout and a new branch such as `codex/hl1-stage18-8-validation`. If the branch advanced, record the delta, preserve subsequent work and recheck each finding. Never reset the shared checkout.
2. Read the sibling directory `halflife-angelscript-stage18-evidence`, especially pass1/STATUS.md, mutations/LEDGER.md, 18.0-control/noise-policy.md and publish/RELEASE.md. Treat prior runs as historical controls. Keep new logs under sibling `halflife-angelscript-stage18-8-evidence/<sha>/<track>/`. Record commands, compiler, flags, host, seeds, hashes, exit codes and failed attempts.
3. Capture the baseline CTest inventory and reproduce each applicable defect with a focused test before fixing it. Keep a before/after record. If a defect is already fixed, prove that with the same test. Begin the Linux control runs early. Finish steps 1 through 6 below before freezing the candidate.

## 18.8.1 | Make generator coverage observable

- In `tests/scripting/Stage18DiffFuzzer.cpp`, family 7 receives only odd indices because family equals index modulo eight. The even-index condition for out-of-bounds access is unreachable. Select the subcase independently of the family. Schedule both division by zero and out-of-bounds access deterministically in the short suite.
- Add valid boundary controls, including first and last valid indices, empty arrays and first invalid indices after alias resize. Record generated, compiled, executed and rejected counts by family, subcase and mode. Fail the required suite on any missing required bucket. Prove each exceptional case reaches its intended operation.
- Save replayable source, input, event stream, seed, generator revision, effective tier and first divergence. Reduce failures while retaining the failing path and add them to the fixed corpus.

**Exit**. The old generator fails the coverage test. Two runs of the repaired generator with the same seed reproduce the same cases. Both exceptional subcases execute in the 64-case suite.

## 18.8.2 | Measure real outcomes and ownership

- Audit RunOutcome, VerifyParity and the shutdown path. Replace the unconditional remainingRefs assignment with measured ownership. Track live objects, retained handles, weak handles, destructor order and outstanding pool resources at defined lifecycle points. Capture counts before destroying their owners. Distinguish legitimate engine-owned references from leaks. Report missing instrumentation as unavailable and fail required checks.
- Use a controlled retained reference to prove the detector fails. Clean up the probe safely. Verify normal execution, exceptions, timeouts, failed reload, successful reload, unload, engine recreation and shutdown. Never query an object after release.
- Enforce expectException against an independent expected outcome, including category and mapped source position. Verify the interpreter too. Compare per-step writes, receiver identity, callbacks, arrays, globals and returns. Define float rules before each case, including signed zero and NaN. Use logical object IDs across runtimes.

**Exit**. A wrong exception, a missing write with unchanged final sum and a retained handle each fail their own test. The unmodified control passes.

## 18.8.3 | Expand differential and metamorphic testing

1. Generate each case once. Replay identical inputs in fresh M0, M1, M2 and M3 runtimes with patch OFF and ON. Compare serialized traces across builds directly. Include Stage 17 M0 at `aa4d816dbb7cdf6c2b1d6a7f4894c7dc53e0a36c` for shared SDK behavior. Isolate any known unsafe or intentionally corrected reference case and document its independent oracle.
2. Replace the current every-eighth-case M2-only transformation schedule. Cover each applicable family and mode with renaming, unrelated declarations, equivalent branches and independent pure-operation reorderings. Map transformed source positions. Recompute the oracle for changed inputs.
3. Record per-case counter deltas or test-only event traces for the exact function and generation. Distinguish compilation from actual execution. Require the intended optimized path, guard hit, guard miss or fallback. Include deliberately ineligible cases. Keep instrumentation outside timed runs and shipping binaries.
4. Use bounded programs for all modes. Test protected-mode deadlines in M1 and M3 with deterministic budgets and an external watchdog. A watchdog kill fails the test. Run fixed regressions first, then 64 valid cases per PR profile, 1,000 per nightly platform and 2,000 distinct fresh valid programs per Release architecture after freeze. Report unique programs separately from transformations, replays and retries.

**Exit**. Publish a family-by-mode coverage table with path evidence. No unexplained mismatch, hang, crash or missing required path may pass.

## 18.8.4 | Connect M3 to actual guard failures

- Trace real speculative checks in `scripting/jit/EmitCalls.cpp`, `EmitTier2.cpp`, `AsmJitCompiler.cpp` and `scripting/core/ScriptJitManager.cpp`. At the baseline, NotifyAdaptiveGuardMiss has a forwarding method but no observed production caller. Identify which misses imply unstable speculation. Exclude normal cold lookup and unrelated fallback.
- Add an integration test that promotes a real function, changes receiver types and crosses the configured instability threshold through generated code. Direct calls to the notification API may supplement this test. They cannot establish production wiring.
- Attribute each miss once to the correct live function and generation. Define the observation window, reset on stability and verify cooldown. Check a single miss, threshold minus one, threshold, repeated instability and recovery. Preserve active frames and exact side effects. Avoid lock recursion and stale code pointers. Invalidate dependent PIC and thin entries before reuse. Keep the successful fast path cheap.
- Test exception, timeout, failed compilation, failed reload, function ID reuse, unload during execution and shutdown. Verify unrelated functions and M1/M2 remain unaffected. Extend `tests/scripting/Stage18JitCeilingTests.cpp`.

**Exit**. A real workload demonstrates promotion, isolated miss without demotion, persistent misses with safe Tier 1 fallback, cooldown and recovery. Disabling the production notification makes the regression fail.

## 18.8.5 | Detect fixture-specific behavior

Inspect production changes for decisions keyed to names, fixture paths, source hashes, test sizes or expected answers. Require a semantic explanation and a counterexample for each specialization. Vary receiver distributions, aliases, call order, argument values, unseen sizes and boundaries around 499/500/501 and 999/1000/1001. Confirm equivalent renamed programs preserve results and eligibility. Add a disposable constant-answer mutant and a name-dependent mutant. Both must be detected. Keep fresh verification seeds outside production code. Report the tested scope without claiming universal immunity.

## 18.8.6 | Resolve or isolate Linux HLDS exit 139

1. Pin the Docker image, engine files, launch flags, filesystem, ports, map sequence and shutdown procedure. Record loaded module paths, SHA-256 and actual process exit codes. Compare stock, Stage 17, published Stage 18 and the candidate under matching conditions. Use the common stock workload first, then scripted workloads where supported.
2. Repeat each relevant configuration at least three times. Reproduce the original crossfire startup, RCON settings, changelevel to c1a3a and quit. Exercise M1/M2/M3 with the six plugins, weapon_glock reload, rejected reload and recovery. Capture ServerDeactivate, GameShutdown, final ownership, stderr and a crash backtrace when available. A pre-shutdown status snapshot cannot certify final cleanup.
3. If candidate-specific, isolate and fix the regression. If controls reproduce it, compare crash sites and run the candidate in a working Linux environment through complete shutdown. Keep the Docker failure visible. Never mask exit 139, disable assertions or count a failed run as successful.

**Exit**. Require a clean candidate shutdown with measured ownership. A matching external failure may be documented separately with control evidence and a clean alternate host run. Otherwise leave Linux shutdown open.

## 18.8.7 | Freeze and run mutation tests

- Prepare the runner and validate it before freeze. Incorporate review fixes and English documentation before recording the immutable candidate SHA. The old 13/13 result covers Win32 at `ad7ee3e`. Recreate the applicable operators from the ledger and Stage 18 section 18.7.B. Preserve any unavailable original details as limitations.
- Run one mutation at a time in disposable copies of the frozen candidate. Include all applicable critical operators, the new negative controls, patch-only cases with ON and at least one ABI-specific operator for each supported ABI. Keep test sources and the oracle fixed. Never deploy mutants to HLDS or release caches.
- For each mutant save the base SHA, patch, build log, control pass, reachability proof, smallest detecting test, repeat failure and signature. Separate killed, survived, uncovered, invalid build, equivalent, timeout and infrastructure error. Count all valid non-equivalent mutants in the denominator. Require independent evidence for exclusions. A compile failure cannot count as a kill.

**Exit**. Every applicable critical mutant is detected. Investigate every survivor. An unresolved critical outcome blocks acceptance. Any candidate change restarts final verification on the new SHA.

## 18.8.8 | Independent verification and delivery

Run the six tracks from [Stage 18 section 18.7.C](STAGE18-AGENT-PLAN.md) in clean checkouts of the same frozen SHA. Retain the original review roles where available. Record the actual reviewers and any unavailable independent checks.

| Track | Evidence required |
|---|---|
| 0 | Clean diff checks, dependency pins, patch hashes, source hygiene and specialization review |
| 1 | Stage 0 scout, binary architecture, exports and comparable stripped artifacts |
| 2 | server-stage4-win32 Release, full OFF/ON CTest, holdouts, benchmarks, live server and separate client parity |
| 3 | stage4-win64-jit Release, full OFF/ON CTest, holdouts and benchmarks |
| 4 | server-stage4-linux-x86 Release, full OFF/ON CTest, holdouts, benchmarks, generated artifact parity and Linux shutdown controls |
| 5 | stage4-linux-x64-jit-sanitizers, complete OFF and ON CTest, strict ASan/LSan/UBSan, lifecycle corpus and same-tree OFF to ON to OFF rollback |

Compare required test names with executed tests. Explain all exclusions and count changes. Run CTest with `--output-on-failure --no-tests=error` and the correct configuration. Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` and Git diff checks. Keep short replay and critical mutation checks in PR coverage. Schedule larger campaigns separately.

Compare against published Stage 18 on the same hardware with the frozen noise policy, 11 randomized paired rounds, A/A controls and a fresh process repeat. Report medians, IQR, M2 time divided by equivalent C++ time, M3 throughput relative to M2, frame p50/p95/p99, code size and memory. Separate patch effects and sanitizer results. Resolve material regressions before acceptance.

Update BUILD, TESTING, BENCHMARKS, JIT_ISSUES, PLAN and HANDOFF as applicable before freeze. Preserve historical results. Store final SHA-specific reports outside Git to avoid changing the verified candidate. Include a reproduction command and artifact path for each finding in STATUS.md.

## Handoff decision

Return PASS, BLOCKED or FAIL for each requirement with the exact SHA, evidence, limitations and rollback procedure. Missing mandatory evidence remains open. Only the authorized coordinator may publish after acceptance. Check the remote SHA and all required CI jobs after publication and record them in publish/RELEASE.md. Otherwise deliver the verified local branch with publication marked pending. Stop at Stage 18.8 and leave Stage 19 for a separate decision.
