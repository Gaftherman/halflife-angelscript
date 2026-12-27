# Stage 18.8 final corrections and release review

## Assignment for the implementing agent

Continue on `codex/hl1-stage18-8-validation` from local candidate `38adda67568e2af06c200b4c704eb39952905085`. The published Stage 18 control is `f63bac3cd4cddc7ada9c65571127401f9140a167`. Preserve both references. Deliver a verified local candidate. **Do not push, update the experimental branch or start Stage 19.** The owner will decide after reviewing the evidence.

Read [AGENTS.md](../AGENTS.md), its linked rules, [the Stage 18.8 plan](STAGE18.8-AGENT-PLAN.md) and [the Stage 18 verification requirements](STAGE18-AGENT-PLAN.md). This addendum addresses six findings. Keep all existing acceptance checks, M2 and M3, the reversible SDK patch with OFF as default, and the frozen AOT archive. Keep project Markdown in English. Avoid code comments except essential short comments in English.

### 0. Preserve the control and establish the review record

1. Check the branch, remote, recursive pins, working tree and commit ancestry. Include this brief in the working branch before the final freeze. If HEAD has advanced, inspect the delta and preserve all unrelated work. Use isolated builds for the two controls and the candidate.
2. Keep the original evidence intact. Under the sibling directory `halflife-angelscript-stage18-8-evidence`, read the local candidate's `pass1/STATUS.md`, coverage tables, traces, benchmark comparison, reviews and mutation ledger. Store development attempts separately from final results under `<new-sha>/`.
3. For each finding below, record the reproducer, expected behavior, control result, candidate result and evidence path. Use a test-only overlay when a new test must run against the old revision. Save its diff. Distinguish a confirmed defect from an untested risk. Implement steps 1 through 5 before final performance measurements.

## 1. P1 | Count distinct programs

Start in [Stage18DiffFuzzer.cpp](../tests/scripting/Stage18DiffFuzzer.cpp), especially MakeGeneratedCase and the final summary. The old summary prints the requested count as unique_cases. With seed 918801 and 2,000 requests, F7S1 repeats one division program 125 times with 17 float inputs.

1. Keep separate identities for the program, runtime inputs, event sequence and transformation. Define a deterministic structural representation from the typed generator or parsed program. Preserve types, operators, control flow, calls and data dependencies. Normalize incidental names, formatting and source positions. Ignore unused declarations and cosmetic variations. Track literal and input sweeps separately. Never count a renamed copy or a changed seed as a new structure.
2. Expand executable variation across families, including exceptions. Vary where an index or divisor comes from, branch structure, alias paths, receiver behavior and observable writes while preserving the intended oracle. Ensure F3 and F5 subcase labels correspond to exercised differences. Keep invalid scripts, expected runtime exceptions and retries in separate counts.
3. Deduplicate before admitting a case. Compare canonical representations on hash matches. Refill missing cases deterministically with a bounded attempt limit. Fail with the shortfall if exhausted. Persist a manifest with revision, seed, canonical ID, source, inputs, events, family, expected result and intended path. Have the verifier independently recompute cardinality from the saved corpus.

**Acceptance.** Force duplicate sources, identifier changes and changed inputs to prove the counter rejects inflated totals. Replay the fixed corpus first. Preserve all required buckets in the 64-case suite. Use 1,000 valid cases per nightly platform and at least 2,000 distinct valid program structures per Release architecture after freeze. Reuse the same corpus within each OFF/ON and M0 through M3 comparison. Report any corpus shared across architectures. Do not count metamorphic variants toward the base quota.

## 2. P1 | Prove which code ran

The old delta spans warmup, reload and the measured call. It adds compile events, PIC creation, promotions and runtime entries. A positive total can hide a missed path.

1. Declare allowed and required paths before execution for each scenario and mode. Include M0, protected Tier 1, Tier 2, speculative hit and miss, and intentional fallback with a reason. Use explicit preconditions for adaptive cases. Do not infer expectations from the observed tier.
2. Add test-only observations for the actual invocation, target function, generation and site where applicable. Separate compilation, warmup, reload and measured execution. Capture entry, transitions and exit. Keep instrumentation out of shipping binaries and timed measurements. Verify semantic traces independently of tier choice.
3. Require the intended path per case. Check both the original and transformed runs. For F6/F7 in M3, show whether Tier 1, a fallback or Tier 2 is expected and prove the actual outcome. Do not force ineligible functions into Tier 2.

**Acceptance.** Make a disposable control compile the target but bypass the required entry while another function runs optimized code. The test must fail even if the answers match. Repeat with a stale generation and a warmup-only hit. Save expected versus observed paths and aggregate by family, mode and generation. Missing evidence fails a required path.

## 3. P2 | Test M3 recovery through inline dependencies

In [AsmJitCompiler.cpp](../scripting/jit/AsmJitCompiler.cpp), inspect DemoteAdaptiveLocked, InvalidateInlineDependentsLocked, the module invalidation path and the OSR failure check. An invalidated caller can receive a large hot counter and failed=1. [Emitter.cpp](../scripting/jit/Emitter.cpp) skips promotion attempts when that flag is set. Confirm whether this can affect a live, eligible caller before changing production behavior.

1. Extend [Stage18JitCeilingTests.cpp](../tests/scripting/Stage18JitCeilingTests.cpp). Prove A actually inlines B and both are eligible. Trigger B's demotion through real generated guard misses. Confirm A's old optimized entry is invalidated, active frames finish exactly once and unrelated C remains stable.
2. After cooldown, drive stable calls beyond the configured promotion threshold. Record generation, slot state, eligibility, actual tier, retired bytes and side effects for A and B separately. Repeat across window boundaries, multiple cycles, a nested caller and a failed reload. Include successful unload and function ID reuse as negative controls.
3. If a transient invalidation permanently blocks an eligible caller, separate it from hard compilation failure and module removal. Re-arm only live, safe generations. Preserve cooldown, budgets, PIC and thin-entry invalidation and deferred reclamation. Never clear every failure flag globally. If the suspected path cannot occur, provide a focused test and the invariant that prevents it.

**Acceptance.** Show safe recovery for eligible callers, no stale entry after unload, bounded retired memory after safe points and unchanged M1/M2 semantics. Document any intentional restriction and its performance impact. Leave unresolved behavior open.

## 4. P2 | Reject incomplete trace comparisons

Treat an explicit `--compare-traces` request as mandatory even when zero lines load. Check open, read, parse, expected identity, sequence, count and final stream state. Reject missing, empty, whitespace-only, truncated, malformed, duplicated, reordered or extra records. Reject the wrong corpus, schema or mode. Keep build metadata separate from semantic equality so OFF and ON can match. Check export completion before comparing.

**Acceptance.** Register negative tests for every failure above plus a valid matching pair. Require a nonzero exit and useful first mismatch diagnostic on invalid comparisons. Keep the compatible Stage 17 M0 control separate and state exactly which cases it covered.

## 5. P2 | Reconcile execution counts

Count actual case executions once at a shared boundary. Split base runs, transformed M0 runs, transformed JIT runs, comparisons, warmups, rejects and retries. Identify what is serialized in each trace file. Reconcile counters against independent event records in all-mode and filtered runs.

**Acceptance.** Under the old schedule, 2,000 base cases across four modes give 8,000 executions. The 32 transformations add 32 M0 and 96 JIT executions, yielding 8,128 measured executions. The previous summary reported 8,096. Treat this as a regression example only. Derive totals from the actual schedule, including smaller counts. A base-only trace can still contain 8,000 records. Verify transformed results separately.

## 6. P2 | Recheck performance under comparable Windows load

Rebuild published Stage 18 and the new candidate with the same toolchain, settings, patch state and hardware. Use 38adda6 as an additional diagnostic control if needed. The prior Win32 OFF ray benchmark showed M3 throughput of 82.8% and 77.4% of M2 with wide variation. That observation alone cannot establish the cause.

1. Run Win32 and Win64 Release OFF/ON. Alternate baseline and candidate in randomized balanced pairs under the same load, with identical inputs, warmup, timing boundaries and checksum checks. Run 11 paired rounds, A/A controls and a fresh-process repeat. Keep raw order, samples, hardware, power settings, flags and binary hashes. Repeat Linux x86 Release as a separate control.
2. Apply the frozen Stage 18 noise policy from `18.0-control/noise-policy.md`. Report paired deltas and IQR in consistent units, absolute ns, M2/C++ time and M3/M2 throughput. Cover stress A through D and the existing tracked workloads. Separate host noise, patch effects and changes to the JIT. Exclude sanitizer timings.
3. Investigate repeatable regressions, especially Win32 OFF rays and ON client frames. If controls remain too noisy to decide, repeat under stable conditions or record BLOCKED. Do not infer Windows performance from Linux or discard unfavorable runs.

**Acceptance.** Provide raw samples, a per-workload decision and an explanation for each material difference. Resolve material regressions before release review.

## 7. Freeze, independently verify and stop

1. Add focused regressions to CTest and keep the short suite suitable for CI. Update English documentation and correct stale generator versions, counts and historical claims without overwriting original logs. Run the repository hygiene checks and diff checks. Obtain read-only review of both the correction diff and the integrated candidate. Record actual reviewers and unresolved issues.
2. Freeze the full commit including docs. Generate fresh holdout seeds after freeze. Repeat the six tracks in [18.8.8](STAGE18.8-AGENT-PLAN.md#1888--independent-verification-and-delivery) from clean checkouts. Compare test inventories by name. Include Release OFF/ON, Stage 0, live Win32 and Linux HLDS, client parity, generated files, strict Linux x64 ASan/LSan/UBSan and same-tree OFF to ON to OFF rollback. Keep the Linux offline workaround and verify GameShutdown, remaining_refs=0 and exit 0.
3. Have the independent verifier rerun the mutation matrix on disposable copies of the frozen SHA. Include prior critical operators, M14 to M16, patch-only and all four ABI cases. Add negative controls for duplicate acceptance, missing execution evidence and empty traces. Require a passing control, confirmed reachability, repeatable detection and a saved diff. Record equivalent, uncovered and inconclusive cases separately. Require every applicable critical mutant to be detected.
4. If any tracked file changes, freeze a new SHA and repeat final verification. Keep all SHA-specific results outside Git. Report unavailable mandatory evidence as BLOCKED. Never transfer a PASS across revisions.

### Return to the owner

Deliver a local branch, exact SHA, review diff, rollback procedure and external STATUS.md. Include a row for each of the six findings and each verification track with PASS, FAIL or BLOCKED, reproduction command, control result, candidate result and artifact path. Attach corpus cardinality, path coverage, trace failures, replay reconciliation, recovery history, paired benchmarks and the mutation ledger.

Only recommend publication when every required check passes on the same candidate. Keep remote publication and remote CI explicitly pending owner authorization. End here.
