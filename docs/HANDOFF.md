# Tracking and Handoff

The working checkout and evidence folders are located under `E:\Proyecto Half-Life - Angelscript\` (with the repository at `E:\Proyecto Half-Life - Angelscript\halflife-angelscript`). The documents originally approved in `E:\Proyecto Half-Life - Angelscript\docs` were imported into this checkout to execute Stage 0. Plan, build, and testing details live in [PLAN.md](PLAN.md), [BUILD.md](BUILD.md), and [TESTING.md](TESTING.md).

## Identity and References

| Item | Value |
| --- | --- |
| Fork and destination | [Gaftherman/halflife-angelscript](https://github.com/Gaftherman/halflife-angelscript) |
| Upstream | [ValveSoftware/halflife](https://github.com/ValveSoftware/halflife) |
| Base SHA | `b1b5cf5892918535619b2937bb927e46cb097ba1` |
| Integration branch | `exp/angelscript-hl1` |
| First delivery branch | `feat/hl1-stage0-baseline` |
| Mod and launch option | `half-life-angelscript`, `-game half-life-angelscript` |
| Stage 0 published SHA | `f1e02f68323bd59f976cb51a6e48e593360fec1b` ([CI run 51220822757](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51220822757)) |
| Stage 0 evidence root | `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage0-evidence/publish/RELEASE.md` |
| Read-only reference | `PavoTeam/limitlesspotential-sdk`, `feature/pavoscript-implementation-incomplete`, `ef92acf43a1d942a3091a4945438c097ad7b8da1` |
| Read-only reference | PavoScript, H1-02 (`14c60da5dc89de9f246b871519588ffab4e22a5a`) |

## Roles and Handoff

| Role | Session and deliverable |
| --- | --- |
| Design reviewer | `agy --model gemini-4-neon-high` in an independent chat. Challenges build, ABI, lifecycle, and dispatch decisions with sources, risks, and counterexamples. |
| Implementer | `agy --model gemini-helium-high`. Delivers diffs, SHAs, and items for verification. |
| Independent verifier | A separate chat running `agy --model gemini-helium-high`, given the candidate, commands, environment, and criteria in its own checkout/snapshot and build directories. Executes tests without implementer history and returns logs and diagnostics without editing code. |
| Coordinator | Sets sequence, reviews diffs and evidence, routes failures back to the implementer, and forwards corrected candidates to the verifier. Integrates and publishes within authorized scope. |

Include the base and candidate SHAs, snapshot URL or path, expected tree status, submodules/gitlinks, commands, profiles, fixtures, tools, and [TESTING.md](TESTING.md) criteria in every verifier handoff. On failure, record the exact command, exit code, first symptom, environment, and log. Record which SHA backed every result at closeout.

Open one branch per delivery as agreed for the stage. Preserve shared history and `master`. Keep commits simple, descriptive, and without co-authors. Stage 0 was published to `exp/angelscript-hl1` after verification with push CI confirmed. Subsequent publications are agreed upon during stage closeout reviews.

## Decision Log

| Topic | Status and criteria |
| --- | --- |
| Documentation and source comments | All project-owned `.md` files must be written in English (`README.md` stays upstream English with its license unchanged). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation. |
| Valve profiles | `v142` `/MT` Win32 and Linux x86 `scout` are the upstream references. Local inspection found no `v142` installed; Stage 0 Win32 used `v143` `/MT` with recorded load evidence. Stage 0 `scout` remains unchanged. |
| C++20 scripting profile | Stage 1 targets Windows VS 2022 `v143` `/MT` (`script-win32`), Docker Ubuntu 24.04 amd64 from `cmake/stage1-linux.Dockerfile` with GCC 13 multilib `-m32` and `linux-libc-dev:i386` (`script-linux-x86`), and a separate Linux x64 ASan/LSan/UBSan environment (`script-linux-x64-sanitizers`, `RelWithDebInfo`). Upstream `asbind20` matrix does not cover our Linux x86 profile. |
| AngelScript alignment adaptation | Official AngelScript 2.39.0 (`4857f0b48a3122967478417c1270ecef1f4fe590`) and `asbind20` (`345570625e978efc0fe1a6f1536f9450490708a4`) pins remain immutable. Unadapted x64 candidate `a8ed8e4d454e30a7c0dbf93a2bb83c747a9bb34e` hit real UBSan misaligned `asPWORD` failures in `as_scriptengine.cpp:4217` and `as_scriptfunction.cpp:1222` because packed bytecode/VM `DWORD`-aligned storage holds scalar and pointer representations. Approved adaptation: for all Stage 1 profiles, CMake stages a build-directory `sdk` copy and applies `cmake/patches/angelscript-2.39.0-alignment.patch` (requiring Git), using `memcpy` at unsafe accesses without changing storage layout or calling conventions, keeping the original source tree read-only, recording patch identity, and retaining strict sanitizers and the full upstream suite. |
| Reference conventions | Candidate uses safe default AngelScript references; native ABI test fixtures (`tests/scripting/ScriptSmoke.cpp`, commit `344c21801adbf27557c7bd3eb3374af06783e1df`) use separate `&in` and `&out` parameters. |
| Module loading | Verify the running process mapped the mod's module at the expected path and hash. Link external smokes and CI builds to the effective SHA. |
| Scripting scope | Stage 1 tests the standalone engine and native ABI. Stage 2 integrates it into the server runtime. Stage 3 validates generated entity dispatch. |
| Zombie original call | Pilot proposal: invoke the original once per event and keep its result if the override fails afterwards. Detach callbacks when unloading the module. |
| Stage 4 extensions | Evaluate VPK, packaged modules, client scripting, and templates separately. x64 JIT requires interpreter profiling evidence. x86 AOT, if opened, requires its own ABI and parity checks. |

## Stage Status

| Stage | Execution status | Immediate next item |
| --- | --- | --- |
| 0 | **Finished, published, and verified** | Published at `f1e02f68323bd59f976cb51a6e48e593360fec1b`; CI success [run 51220822757](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51220822757); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage0-evidence/publish/RELEASE.md`. |
| 1 | **In progress** | Official gitlinks already committed (`external/angelscript`, `external/asbind20`). Build-directory alignment patch adaptation approved after unadapted x64 UBSan failures at `a8ed8e4d454e30a7c0dbf93a2bb83c747a9bb34e`. Pending patch file/build and independent verification evidence for the adapted candidate; no claims for unbuilt runs. |
| 2 | Not started | Stage 1 suite and x86 native ABI accepted. |
| 3 | Not started | Runtime lifecycle and contracts accepted. |
| 4 | Not started | Runtime and generated dispatch validated on real hosts. |

Early environment checks confirmed fork `master` points at the base SHA and GitHub Actions is enabled. The fork was cloned, `upstream` added, and local branches created from the base. On Windows, 16 Valve `.dsp` files showed as modified immediately after cloning; each matched its blob byte-for-byte, so line-ending normalization was excluded in `.git/info/attributes` of both checkouts without changing tracked files or attributes. Half-Life in Steam, Docker in Linux x86_64 mode, and the requested `agy` models were confirmed locally.

## Stage 0 Valve Reference (`b1b5cf5892918535619b2937bb927e46cb097ba1`)

The verifier worked on `b1b5cf5892918535619b2937bb927e46cb097ba1` in `halflife-angelscript-stage0-verify`. Evidence is stored at `E:\Proyecto Half-Life - Angelscript\halflife-angelscript-stage0-evidence\baseline`.

- **Win32.** VS 2022 17.14, MSVC 14.44.35207 (`v143`), SDK 10.0.26100.0, and `/MT` (no `v142` or ATL/MFC on host). `hl.dll` (`1,202,176` B, SHA-256 `29448c16be960c1abe406de1e30360afece47228cc928781cf50a98473e33f20`, `KERNEL32.dll`, `489` exports) and `client.dll` (`819,200` B, SHA-256 `9cdcce4a330dcf9620aab754746008c112df9508e8633060b734b8820ff3a6e8`, `640` exports). Smokes PASS on HLDS (PID `19336`, `crossfire` CRC `1997150937`, marker `STAGE0_MAP_LOADED_639335834808244232`) and Steam `hl.exe` (PID `30292`, both DLLs mapped and verified).
- **Linux.** Built in `scout` (`sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7`, gcc/g++ 5.4.1) by extracting a `git archive` inside the container (`make -C linux -j4 CREATE_OUTPUT_DIRS=1 hl hl_cdll`; CRLF normalized only in the ephemeral post-build helper). `hl.so` (`7,611,382` B, SHA-256 `77f728eaa982890cf0d0c57c7a52c7b176de8a3b8d6edfe15160cde8b2e4d773`, `NEEDED: libgcc_s.so.1, libc.so.6`, max `GLIBC_2.4` / `GCC_3.0`) and `client.so` (`4,303,315` B, SHA-256 `913466e2b08925c9abb5c21df1c05953cbc51deb2fc7b9cbc28172359dbb1323`). HLDS app 90 (`buildid 15961496`) smoke PASS in `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32`, `Ubuntu GLIBC 2.39-0ubuntu8.13`) on native volume `hl-as-stage0-hlds-runtime`: PID `18`, `/native/hlds-linux/half-life-angelscript/dlls/hl.so` mapped with matching SHA-256, marker `STAGE0_MAP_LOADED_1797989405_7`, and `Started map "crossfire" (CRC "1997150937")` (`baseline/logs/hlds-linux-valve-proof.log`).

## Stage 0 CMake Candidate (`5658f288a357bab2f82b00868d4aca33c33cfbd4`)

The results and hashes below belong exclusively to build commit `5658f288a357bab2f82b00868d4aca33c33cfbd4` (not attributed to the later published documentation SHA). Evidence is stored at `E:\Proyecto Half-Life - Angelscript\halflife-angelscript-stage0-evidence\candidate`.

- **Win32 CMake (`win32-release`).** MSVC `19.44.35230.0`, CMake `3.31.6-msvc6`, SDK `10.0.26100.0`, `/MT`. `hl.dll` (`1,177,088` B, SHA-256 `8433862a212f11630b707b2e0c8da122ce7d31559f5e56b32fdc5c34011fbfa3`, PE32 x86, `KERNEL32.dll`, `489` functions / `489` names, `windows-exports-diff.txt` = `0` bytes vs Valve). Ninja database: `102` entries (`logs/compile_commands.json`). Smokes PASS on HLDS (PID `12592`, `Loading map "crossfire"`, marker `STAGE0_MAP_LOADED_639335841190428086`) and Steam `hl.exe` (PID `36884`, Valve `client.dll` `9cdcce4a330dcf9620aab754746008c112df9508e8633060b734b8820ff3a6e8` + CMake `hl.dll` `8433862a...`, same marker).
- **Linux CMake (`scout`).** ELF32 i386, `hl.so` (`7,552,445` B, SHA-256 `f7d634f8f13778248c8327ae4e16897b400dba9c284942e9d79168812d44da82`, `SONAME: hl.so`, `NEEDED: libstdc++.so.6, libm.so.6, libgcc_s.so.1, libc.so.6`, max `GLIBC_2.4` / `GLIBCXX_3.4` / `CXXABI_1.3.8` / `GCC_3.0`, `501` export lines, `linux-exports-diff.txt` = `0` bytes vs Valve). Ninja database: `103` entries (`logs/compile_commands-linux.json`, includes `dlls/vehicle.cpp`). HLDS app 90 (`buildid 15961496`) smoke PASS on the same Ubuntu 24.04 runtime and native volume `hl-as-stage0-hlds-runtime`: PID `15`, `/native/hlds-linux/half-life-angelscript/dlls/hl.so` mapped with matching SHA-256, marker `STAGE0_MAP_LOADED_1797989430_7`, and `Started map "crossfire" (CRC "1997150937")` (`candidate/logs/hlds-linux-cmake-proof.log`).
- **Discarded Linux HLDS profiles.** Earlier failures were kept in `baseline/logs/hlds-linux-scout-failed.log` (`clock_gettime` in `scout`) and from Windows bind-mount attempts (`_stat` on `liblist.gam`, recorded in `STATUS.md`/`manifest.json` before switching to the native volume; see [BUILD.md](BUILD.md)).
- **Stage 0 closeout.** Stage 0 subsequently finished, published, and passed CI at `f1e02f68323bd59f976cb51a6e48e593360fec1b` ([actions run 51220822757](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51220822757)). Final release record and evidence live at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage0-evidence/publish/RELEASE.md`.

## Stage 1 Checkpoint (In Progress)

This checkpoint remains **in progress** until the adapted Stage 1 candidate is built and independent verification evidence exists. Do not make pass claims for the not-yet-built adapted candidate; passing x86 evidence is recorded only where verified.

- **Already-committed official gitlinks (immutable, require recursive checkout):**
  - `external/angelscript` → [anjo76/angelscript@4857f0b48a3122967478417c1270ecef1f4fe590](https://github.com/anjo76/angelscript/commit/4857f0b48a3122967478417c1270ecef1f4fe590) (AngelScript 2.39.0)
  - `external/asbind20` → [HenryAWE/asbind20@345570625e978efc0fe1a6f1536f9450490708a4](https://github.com/HenryAWE/asbind20/commit/345570625e978efc0fe1a6f1536f9450490708a4)
- **Approved build-time alignment adaptation:**
  - For all Stage 1 profiles, `cmake/Stage1Scripting.cmake` stages a build-directory `sdk` copy under `<build-dir>/external/as-staged/<patch_sha16>-<header_sha16>/sdk`, applies `cmake/patches/angelscript-2.39.0-alignment.patch` using Git (`find_package(Git REQUIRED)`), keeps `external/angelscript` read-only, records `patch_sha256` and `header_sha256` in `.stage-complete`, and retains strict sanitizer instrumentation plus the full upstream `test_feature` suite.
  - Reason: AngelScript's packed bytecode and VM `DWORD`-aligned storage store scalar and pointer representations (`asPWORD`); the patch uses `memcpy` at unsafe accesses without changing layout or calling conventions.
- **Prior unadapted x64 UBSan evidence (`a8ed8e4d454e30a7c0dbf93a2bb83c747a9bb34e`):**
  - The unadapted x64 sanitizer run reproduced real UBSan misaligned `asPWORD` failures in `as_scriptengine.cpp:4217` and `as_scriptfunction.cpp:1222`.
- **Safe reference fixtures (`344c21801adbf27557c7bd3eb3374af06783e1df`):**
  - The candidate uses safe default AngelScript references; `tests/scripting/ScriptSmoke.cpp` uses separate `&in` and `&out` parameters in `ref_roundtrip` and `vec3_ref_roundtrip`.
- **Toolchains and prerequisites:** Windows VS 2022 `v143` `/MT` + Git; Docker Ubuntu 24.04 amd64 built from `cmake/stage1-linux.Dockerfile` (`ubuntu:24.04@sha256:2cdbdced2e493da98397988c0b9d4da21e8d4e4294a9bda51ee17d2df95e246a`) with GCC 13 multilib, `linux-libc-dev:i386` (i386 asm header dependency), and Git for Linux x86; separate Linux x64 ASan/LSan/UBSan environment. Stage 0 `scout` remains unchanged.
- **CMake/CTest and options:** CMake/CTest 3.26+ and Git for scripting profiles. Default build options: `HL_BUILD_SERVER=ON`, `HL_BUILD_SCRIPT_TESTS=OFF`, `HL_SCRIPT_SANITIZERS=OFF`.
- **Target profiles:** `script-win32` (Release, VS `v143`), `script-linux-x86` (Ninja, GCC x86, Release), `script-linux-x64-sanitizers` (`RelWithDebInfo`).
- **CTest verification contract:** `ctest --output-on-failure --no-tests=error` covering `script_smoke`, `script_native_abi`, and `test_feature`, with `test_feature` running in a fresh, writable `bin` working directory containing the full fixture set from the staged `sdk/tests/test_feature/bin`.
- **Pending:** Landing `cmake/patches/angelscript-2.39.0-alignment.patch`, building the adapted candidate across all three profiles, and collecting independent verifier runs (`1A–1C`) with logs, patch identity, and binary hashes. No passing x86 record is claimed for the adapted candidate before verification.

## Candidate Record Template

Fill out for every attempt retained as evidence, including blocked attempts.

| Field | Value to record |
| --- | --- |
| Identity | Stage, UTC date, branch, and base, candidate, verified, and remote SHAs |
| Build | Created/modified files, directories, presets, and actual commands per platform |
| Environment | Toolchains, Docker digests, SDK, Steam/HLDS versions or branches, and map used |
| Binaries | Artifact link, format, architecture, relevant exports, dependencies, SHA-256, and mapped module |
| Tests | Protocol IDs, results, platform matrix, per-run logs, and CTest output if applicable |
| CI | Run URL, event type, effective SHA, status, and artifacts |
| Status | Accepted, blocked, or pending, with exact step, diagnosis, owner, and next review |
| Decisions | Approved change, rationale, rejected alternatives, evidence, and impact on later stages |

## Final Delivery Checklist

1. Per stage, check every acceptance criterion against the same candidate SHA and mark test status clearly (pending, blocked, or verified). Review the diff and protected files.
2. For Stage 0, deliver branch URL, base and candidate commits, remote SHA, changed files, commands, DLL/SO format and SHA-256, per-platform logs, CI result, and concrete Steam launch steps (recorded at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage0-evidence/publish/RELEASE.md`).
3. For each subsequent stage, record dependency pins and new decisions. Carry forward the regression matrix that must keep passing, including HLDS loading and stock mode.
4. For final delivery, include the Game/Mod candidate, licenses, verifiable artifacts, install and rollback steps, scripting and diagnostic guide, CI and test results, and Stage 4 decisions. Verify all links point to the final SHA, instructions reproduce the build, and every stage status is understandable without this chat.
