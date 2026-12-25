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
| Stage 1 published SHA | `e447e3c3f2ceedd66188df91fc97b689a3d76386` ([Stage 0 CI `51289200826`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289200826), [Stage 1 CI `51289201074`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289201074)) |
| Stage 1 evidence root | `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage1-evidence/publish/RELEASE.md` |
| Stage 2 published SHA | `a011f0faf0504cd81b0a990296f956b1597afe58` ([Stage 0 CI `51421643416`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643416), [Stage 1 CI `51421643373`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643373), [Stage 2 CI `51421643554`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643554)) |
| Stage 2 evidence root | `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/publish/RELEASE.md` |
| Stage 3 published SHA | `7c5d5cd7fe257aa32e200cac6491d0328b2463c1` (4/4 workflows, 11/11 CI jobs green; `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage3-evidence/publish/RELEASE.md`) |
| Stage 5 published SHA | `72cf89ad5aa00cf6690bf67b7d0c9447bbabc90d` (5/5 workflows green; `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage5-evidence/publish/RELEASE.md`) |
| Stage 6A published SHA | `c2591e7346fbd6b9098cf9c41564bb67daee8741` (5/5 workflows green: `51648770957`, `51648770887`, `51648770877`, `51648770968`, `51648771000`; `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage6a-evidence/publish/RELEASE.md`) |
| Stage 6B published SHA | `3c6a8426c8d45d9c1356e91b40dd08baf09827ac` (5/5 workflows green: `51675445135`, `51675445057`, `51675445043`, `51675445190`, `51675445153`; `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage6b-evidence/publish/RELEASE.md`) |
| Stage 8 published SHA | `9200fb80c3c6e3323d8ec04df09981288e7305cb` (5/5 workflows green: `51728285139`, `51728285020`, `51728285236`, `51728285110`, `51728285074`; `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage8-evidence/publish/RELEASE.md`) |
| Stage 9 working branch | `codex/hl1-stage9-jit009-fast-dispatch` (verified candidate `ff7fa67a23e0231a397bc60fba9b6704be104a1e`, from `9200fb80c3c6e3323d8ec04df09981288e7305cb`) |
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
| 1 | **Finished, published, and verified** | Published at `e447e3c3f2ceedd66188df91fc97b689a3d76386`; CI success [Stage 0 `51289200826`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289200826), [Stage 1 `51289201074`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289201074); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage1-evidence/publish/RELEASE.md`. |
| 2 | **Finished, published, and verified** | Published at `a011f0faf0504cd81b0a990296f956b1597afe58`; CI success [Stage 0 `51421643416`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643416), [Stage 1 `51421643373`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643373), [Stage 2 `51421643554`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643554); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/publish/RELEASE.md`. |
| 3 | **Finished, published, and verified** | Published at `7c5d5cd7fe257aa32e200cac6491d0328b2463c1`; 4/4 workflows / 11/11 CI jobs green (`51476876988`, `51476876998`, `51476876990`, `51476877158`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage3-evidence/publish/RELEASE.md`. |
| 4 | **Finished, published, and verified** | Published at `6073f533fd6ad59f08d0ea262692aed906af9310`; 5/5 workflows / 14/14 CI jobs green (`51504945232`, `51504945175`, `51504945186`, `51504945241`, `51504945329`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage4-evidence/publish/RELEASE.md`. |
| 5 | **Finished, published, and verified** | Published at `72cf89ad5aa00cf6690bf67b7d0c9447bbabc90d`; 5/5 workflows green; evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage5-evidence/publish/RELEASE.md`. |
| 6A | **Finished, published, and verified** | Published at `c2591e7346fbd6b9098cf9c41564bb67daee8741`; 5/5 workflows green (`51648770957`, `51648770887`, `51648770877`, `51648770968`, `51648771000`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage6a-evidence/publish/RELEASE.md`. |
| 6B | **Finished, published, and verified** | Published at `3c6a8426c8d45d9c1356e91b40dd08baf09827ac`; 5/5 workflows green (`51675445135`, `51675445057`, `51675445043`, `51675445190`, `51675445153`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage6b-evidence/publish/RELEASE.md`. |
| 7 | **Finished, published, and verified** | Published at `1e6fe64dd903f5cdc96052bc923a5ee02755495b`; 5/5 workflows green. |
| 8 | **Finished, published, and verified** | Published at `9200fb80c3c6e3323d8ec04df09981288e7305cb`; 5/5 workflows green (`51728285139`, `51728285020`, `51728285236`, `51728285110`, `51728285074`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage8-evidence/publish/RELEASE.md`. |
| 9 | **Verified (`ff7fa67`), publishing** | Independent `pass1` **PASS** (Stage 0 `104/104`, Win32 `13/13`, Linux x86 `13/13`, Linux x64 sanitizers `16/16`, `0` findings, 6/6 AOT modules 0 warnings `fallbacks=0`, live HLDS `c1a3a` on both hosts). |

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

## Stage 1 Verified Candidate (`2e098d83b5d4585cf06ca73f4f2878243831f4b5`)

The results and hashes below belong exclusively to build commit `2e098d83b5d4585cf06ca73f4f2878243831f4b5` (not automatically attributed to the later documentation commit). Final publish verification and GitHub Actions push CI results for the documentation commit are tracked at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage1-evidence/publish/RELEASE.md`.

- **Already-committed official gitlinks (immutable, require recursive checkout):**
  - `external/angelscript` → [anjo76/angelscript@4857f0b48a3122967478417c1270ecef1f4fe590](https://github.com/anjo76/angelscript/commit/4857f0b48a3122967478417c1270ecef1f4fe590) (AngelScript 2.39.0)
  - `external/asbind20` → [HenryAWE/asbind20@345570625e978efc0fe1a6f1536f9450490708a4](https://github.com/HenryAWE/asbind20/commit/345570625e978efc0fe1a6f1536f9450490708a4) (`2.1.1`)
- **Approved build-time alignment adaptation (`cmake/patches/angelscript-2.39.0-alignment.patch`):**
  - SHA-256: `0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e` (`192,109` bytes, LF, UTF-8 no BOM); Neon High v3 read-only review verdict: **`NO BLOCKERS`** (`alignment-neon-review-v3.ndjson`).
  - Staged into `<build-dir>/external/as-staged/<patch_sha16>-<header_sha16>/sdk` via Git while keeping `external/angelscript` read-only. Uses `memcpy` at unsafe accesses, scopes 8-byte stack alignment in `asCContext::PrepareScriptFunction` to functions with local non-reference stack-allocated objects or 8-byte primitives, gates 8-byte init-list alignment on `size >= 8 && (size & 0x7) == 0` (preserving packed 4-byte alignment for 12-byte value types such as `Vector`), guards empty array/grid init-lists with `length > 0` / `width > 0`, restores upstream save/load CRC32 values, and fixes upstream sanitizer UB in add-ons and test fixtures without changing storage layout, calling conventions, or test assertions.
- **Toolchains & Docker digest:**
  - Windows: VS 2022 `v143` `/MT`, CMake/CTest `3.31.6-msvc6`, `dumpbin` `14.44.35230.0`, Git `2.56.1.windows.2`.
  - Linux Stage 1 image: `cmake/stage1-linux.Dockerfile` (`ubuntu:24.04@sha256:2cdbdced2e493da98397988c0b9d4da21e8d4e4294a9bda51ee17d2df95e246a`), built local image ID `sha256:c49a24bd05a40b916e020f14c4615afc727a386b10c6180c1fe2346f575bd8e1` (`gcc-13`/`g++-13` `13.3.0`, `glibc 2.39`, `cmake 3.28.3`, `ninja 1.11.1`, `git 2.43.0`, `linux-libc-dev:i386`, `libasan8`, `libubsan1`). Stage 0 `scout` remains unchanged.
- **Independent verification (`pass5/STATUS.md` + `pass5-winfix/STATUS.md`, isolated checkout `halflife-angelscript-stage1-verify-pass5`):**
  - `script-win32` (`pass5-winfix`, exit `0`, `status: PASS`, `pe32_x86_ok: true`, `clean_after: true`): `3/3` CTest (`3.99s`), `AS_WIN AS_X86` (no `AS_MAX_PORTABILITY`), `All of the tests passed with success.`, staged `patch_sha256` matched (`header_sha256=9ed885cf6044fbb5e0caa608910a2672f6b93203a346fb6b847d7ae52d27dd7a`). Binaries: `script_smoke.exe` (`1,300,480` B, `fc16fdb17f511de22a2b0bad7988a1fcd0938c02318bb9a0247ad1704bff80c3`), `test_feature.exe` (`3,040,256` B, `951e1ba8bf3aa0abdce6d67f56244c94cdcf57934ff0e1a2be214a44b6b3740f`). *(Initial `pass5` `test_stage1_windows.ps1` exited `1` solely on a harness regex mismatch `'10B magic \(PE32\)'` vs MSVC 14.44 `'10B magic # (PE32)'`; fixed in `pass5-winfix/scripts/test_stage1_windows.ps1:304` and kept `pass5/` frozen.)*
  - `script-linux-x86` (`pass5`, exit `0`): `3/3` CTest (`3.75s`), `AS_LINUX AS_X86` (no `AS_MAX_PORTABILITY`), `All of the tests passed with success.`, ELF32 i386, staged `patch_sha256` matched (`header_sha256=eb36283ef6ae18fa802ab1bfc95ffe72ea72eca0b7d8ec1d100fbe0841354e0b`). Binaries: `script_smoke` (`1,871,196` B, `2830d399a200b49dbfd0fd0fedc34cb194e2490e4c96d9d91504eb034a76340f`), `test_feature` (`4,414,432` B, `bf7b4cf832c4b43e5546c29fdac4b66638d1b489c26dcf80017be5ae769c4122`).
  - `script-linux-x64-sanitizers` (`pass5`, exit `0`): `3/3` CTest (`20.53s`), `AS_64BIT_PTR AS_LINUX AS_X64_GCC` (no `AS_MAX_PORTABILITY`), `All of the tests passed with success.`, ELF64 x86-64 (`libasan.so.8`, `libubsan.so.1`), **0 sanitizer findings** (`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1`, `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`, `LSAN_OPTIONS=detect_leaks=1:exitcode=23`), staged `patch_sha256` matched. Binaries: `script_smoke` (`38,114,728` B, `f4d261e45e27fa22be3f8039c34bf1d1320f0aea95d80eb9a5b75ba44b972435`), `test_feature` (`103,067,896` B, `4bc05369597557d6c787b2220a5ae71be28964089cca1b581ea6fbf482b08845`).
  - Stage 0 server regressions (`pass5`, all exit `0`): Win32 `hl.dll` (`1,177,088` B, `6f90119f3592fa6172009306464ab7e019196d91bb9f8af909c1b668bc409774`, `489` vs `489` exports, `0`-byte diff, `102` `compile_commands.json` entries), Linux Scout `hl.so` (`7,552,445` B, `f7d634f8f13778248c8327ae4e16897b400dba9c284942e9d79168812d44da82`, `501` vs `501` exports, `0`-byte diff, `103` `compile_commands-linux.json` entries), Windows HLDS (PID `23096`) and Steam `hl.exe` (PID `43044`) mapped candidate `hl.dll` on `crossfire`, and Linux HLDS (PID `15`, app 90 `buildid 15961496`) mapped candidate `hl.so` in `/proc/15/maps` on `crossfire`.
- **Prior historical records (retained for traceability):**
  - Unadapted x64 candidate `a8ed8e4d454e30a7c0dbf93a2bb83c747a9bb34e` reproduced UBSan misaligned `asPWORD` failures in `as_scriptengine.cpp:4217` and `as_scriptfunction.cpp:1222`.
  - Safe reference fixtures (`344c21801adbf27557c7bd3eb3374af06783e1df`) switched `ref_roundtrip` and `vec3_ref_roundtrip` in `tests/scripting/ScriptSmoke.cpp` to separate `&in` and `&out` parameters.
  - Evidence root for Stage 1 Pass 5 and closeout: `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage1-evidence/` (`publish/RELEASE.md`, published at `e447e3c3f2ceedd66188df91fc97b689a3d76386`).

## Stage 2 Verified Candidate (`16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6`)

The results and hashes below belong exclusively to build commit `16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6` (reviewed `VERDICT: NO BLOCKERS` by Neon High at `bdaf128afa2ece124556a1a4d3d6e24e6ba9b70c`, plus CRLF blob staging fix in `cmake/Stage1Scripting.cmake`). Final publish verification and push CI across all three workflows are tracked at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/publish/RELEASE.md`.

- **Architecture & defaults:** Opt-in `HL_ENABLE_SCRIPTING=OFF`, `HL_BUILD_RUNTIME_TESTS=OFF`, `hl_as_enable="0"`, C++20 isolated in `hl_script_bridge` (`PRIVATE` link to `hl_script_runtime`) while `hl` compiles `#ifdef HL_ENABLE_SCRIPTING` hooks and `GetNewDLLFunctions`. Portable `hl::scripting` runtime implements `IGoldSrcHost`, 5-invariant `EntityHandle`, `ScriptContextPool` (shared budget, depth cap `8`, `LoadingScope`, `DiscardModuleBounded`, `EnterShutdownMode`), `ScriptHookRegistry` (staged rollback + collision rejection), `ScriptModuleManager`, `ScriptBindings`, and `ScriptRuntime`.
- **Independent `pass2` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/pass2/STATUS.md`, `VERDICT: PASS`):**
  - Identity: detached `16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6`, clean tree, `external/angelscript` `4857f0b48a3122967478417c1270ecef1f4fe590`, `external/asbind20` `345570625e978efc0fe1a6f1536f9450490708a4`, patch SHA-256 `0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`.
  - Stage 0 regressions: Win32 `hl.dll` (`f2cadee9f3bc6bc67d417605a097dd47367f2646ea86fb25e43a00970f5d8569`, `489` named exports, no `GetNewDLLFunctions`) and Linux `scout` `gcc-5` `hl.so` (`0546ffcb4de0f41f2119b091270121b1bd3a83a8d12658ac0d72f45b55a22d30`, `501` symbols, no `GetNewDLLFunctions`).
  - Stage 1 regressions: `script-win32` `3/3` (`10.96s`) and `script-linux-x86` `3/3` (`4.21s`).
  - Stage 2 Win32 (`server-script-win32`): `1/1` CTest (`0.24s`), `hl.dll` PE32 x86 (`509` named exports incl. `GiveFnptrsToDll`, `GetEntityAPI2`, `GetNewDLLFunctions`, SHA-256 `8b1ec55847a8961212d8fe149b7c9ea9a411675fbb7d3b5ca5539364a2c33336`).
  - Stage 2 Linux x86 (`server-script-linux-x86`): `1/1` CTest (`1.59s`), `hl.so` ELF32 i386 (`2675` dynamic symbols, max `GLIBC_2.38 <= 2.39`, incl. `GiveFnptrsToDll`, `GetEntityAPI2`, `GetNewDLLFunctions`, SHA-256 `90bab2d8f5604655b6f562e8d3a2b4eed97000df8e4a2173df77c925a4f7a4be`).
  - Stage 2 Linux x64 strict sanitizers (`runtime-linux-x64-sanitizers`): `4/4` CTest (`23.90s`), **0** ASan/LSan/UBSan findings.
  - Real HLDS `2A–2D`: Win32 (port `27225`, `map_epoch=1 -> 21`, `frame_avg_us=7`, `frame_max_us=147`, `gc_cur=0`, `remaining_refs=0`, loaded DLL SHA matched) and Docker Linux x86 (port `27226`, `map_epoch=2 -> 22`, `frame_avg_us=10`, `frame_max_us=110`, `gc_cur=0`, `remaining_refs=0`, `/proc/<pid>/maps` SHA matched).
- **Prior Stage 2 review notes (retained for traceability):**
  - Independent `pass1` (`bdaf128afa2ece124556a1a4d3d6e24e6ba9b70c`) caught the CMake text-mode CRLF detection bug in `cmake/Stage1Scripting.cmake` when Windows clones use `core.autocrlf=true`; fixed in `16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6` via `HEX` detection and `git show HEAD:<path>`.
  - Initial Neon High review (`neon-stage2-review-v2.ndjson`) identified 6 items (`ServerDeactivate` ordering in `dlls/client.cpp`, `LoadingScope` across rollback, `FNullEnt` in `FindEntityByClassname`, `SyncBudgetFromHost` across entry points, `EnterShutdownMode` for residual GC destructors, and cross-module command collision rejection), all resolved and re-verified `VERDICT: NO BLOCKERS` (`neon-stage2-review-v3.ndjson`).

## Stage 3 Verified Candidate (`29ac61d46db03d8a8e70521cc9f04c6d02bdf865`)

The results and hashes below belong exclusively to build commit `29ac61d46db03d8a8e70521cc9f04c6d02bdf865` (reviewed `VERDICT: NO BLOCKERS` by Neon High pass 2 after resolving all 4 pass 1 blockers and 4 non-blocking notes). Final publish verification and 4-workflow push CI are tracked at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage3-evidence/publish/RELEASE.md`.

- **Pinned Clang 18 toolchains & manifest:**
  - Windows: `.venv-stage3/` (`Python 3.14.10`, `libclang==18.1.1`, `libclang.dll` SHA-256 `b13ec96d9a036d6c6c36dd09e00415ead7acc7fcfd40e721bf33ea86b3490f9d`).
  - Linux Docker image: `hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18` (`sha256:09aceaaeaabd706be342886abf8c89288e705471341ff4f11d2fa2d5d43b8e0b`, `Ubuntu clang version 18.1.3 (1ubuntu1)`, `libclang-18.so.18` SHA-256 `d7c54213dbeb95deb5bfee76cf3e32e425cbaf8ccbd2900345414fb57476458b`).
  - `codegen/pilot_manifest.json` SHA-256: `1b6d29bccb1e4789a662e3a3ec1d6fb8347fd20f34fe4793e943e808fcdb57d6` (`win32_msvc`: `X86ThisCall`, `linux_gcc_x86`: `C`, single engine hook `CZombie::TakeDamage`).
- **Independent `pass1` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage3-evidence/pass1/STATUS.md`, `VERDICT: PASS`):**
  - Identity: detached `29ac61d46db03d8a8e70521cc9f04c6d02bdf865`, clean tree pre & post, submodules pinned (`external/angelscript` `4857f0b4...`, `external/asbind20` `34557062...`), patch SHA-256 `0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`.
  - Stage 0 regressions: Win32 (`489` exports, no `GetNewDLLFunctions`, `39a0c50e...`) & Linux `scout` `gcc-5` (`501` symbols, no `GetNewDLLFunctions`, `e481cefd...`).
  - Stage 1 regressions: `script-win32` `3/3` (`7.59s`) & `script-linux-x86` `3/3` (`3.96s`).
  - Stage 2 regressions: `server-script-win32` `1/1` (`0.21s`, `a7e6cfbc...`) & `server-script-linux-x86` `1/1` (`3.10s`, `599cba42...`).
  - Stage 3 Win32 (`server-stage3-win32`): `2/2` CTest (`61.19s`), PE32 x86, `509` exports, single generated `zombie.cpp` in `hl.vcxproj`, test `hl.dll` `7503b3709e93cf10049a677b685427e1984550adcc30b76bb0e44b6fde835f29`, default-OFF `hl.dll` `3a68ba5b9390901f29d520a793975af1c1905e46cd5ca7bdd7ab3e907ea7b2ba` (omits test commands).
  - Stage 3 Linux x86 (`server-stage3-linux-x86`): `2/2` CTest (`96.40s`), ELF32 `Intel 80386`, 1 `CZombie::TakeDamage(` symbol (`00171ae0`), max `GLIBC_2.38`, test `hl.so` `c98bfd8459838a18b1d2748769c498db0569eb2881040e33a0e4e6e29768bd29`, default-OFF omits test commands.
  - Stage 3 Linux x64 strict sanitizers (`stage3-linux-x64-sanitizers`): `6/6` CTest (`149.85s`), **0** ASan/LSan/UBSan findings.
  - Live HLDS `3A–3D`: Win32 (port `27335`, loaded `hl.dll` SHA matched, `env_explosion` `hp_before=100.00 -> hp_after=66.80 delta=33.20 events_delta=1 override_delta=1 original_delta=1`, `map_epoch=22`, `frame_max_us=52`, `inv_max_us=32`, `gc_cur=0`, `remaining_refs=0`) and Docker Linux x86 (port `27336`, `/proc/<pid>/maps` `hl.so` SHA matched, exact same damage delta and dispatch counters, `map_epoch=22`, `frame_max_us=2`, `inv_max_us=35`, `gc_cur=0`, `remaining_refs=0`).
  - Save/Restore note: Valve save format preserved; `DispatchRestore` invalidates script instances on the effective redirected edict before `Restore`/`Spawn`/`Precache` and keeps class-level override active. Headless `hl.exe` singleplayer probe exited cleanly (`exitcode=0`, `sav_count=0`, no `qconsole.log`; interactive Steam GUI required for `.sav`).
- **Neon High review resolution:**
  - Pass 1 (`review/neon-review.txt`) flagged 4 concrete blockers (unchecked `EntityFactory` param/return types, reentrant teardown UAF in `ScriptEntityRegistry`, unguarded fallback `origFn` reentry after `pop_back` in `ScriptDispatchRegistry`, missing invocation tracking/dedup/flush in `CreateInstance`) plus 4 minor notes (`.gitignore` `__pycache__`/`*.pyc`, `ENT` null guard in `script_bridge.cpp`, `CommitStaging` ownership guard, write-if-changed `analysis_compile_commands.json`). All resolved with targeted tests and confirmed `VERDICT: NO BLOCKERS` in pass 2 (`review/neon-review-pass2.txt`).

## Stage 4 Verified Candidate (`196116c989b5bf0049b3e9a0b45b5514f71f98c4`)

The results and hashes below belong exclusively to build commit `196116c989b5bf0049b3e9a0b45b5514f71f98c4` (Neon High pass 2 `VERDICT: NO BLOCKERS`, `review/neon-review-pass2.txt`).

- **Pinned submodules & patches:** `external/angelscript` `4857f0b48a3122967478417c1270ecef1f4fe590`, `external/asbind20` `345570625e978efc0fe1a6f1536f9450490708a4`, `external/angelscript-jit` `680351afa50b01563a85c7d5686e13ec1bc88861` (`vendor/fmt` `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f`, `vendor/mir` `e317b0455fa22dcf4b75b4cb5dc960465041fa34`). Patches: `angelscript-2.39.0-alignment.patch` (`0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`), `angelscript-jit-hl1.patch` (`95caa354ff15eddd7afc63b043a59e0d3015c1f4b61ef569add3783e5e982e38`).
- **Independent `pass1` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage4-evidence/pass1/STATUS.md`, `VERDICT: PASS`):**
  - Win32 (`server-stage4-win32`, MSVC `19.44.35230.0`): `6/6` CTests (`61.94s`), PE32 x86 exports verified on `hl.dll` (`25000dbf5b3b2d88f79f163b7ecf52bb884581b95aa82c920cd1b9a4faeb3f3f`) and `client.dll` (`e71dc76bf269a37312e86c4173708a4798f4d10555c0c4609288cd4553d71a94`); `bench_compute.aot.dll` (`b30d294f008e4d9ad7fca0fce0d2a04bcdd61c3a1beb166891b84581eb09d3d6`) mode 0/1 parity `BENCH_COMPUTE=1708208132` (`4/4` loaded), tamper `3/4` loaded.
  - Linux x86 (`server-stage4-linux-x86`, Docker GCC `13.3.0` `-m32`): `6/6` CTests (`177.05s`), ELF32 i386, `hl.so` (`cb06ccb235aeaed660e452c3d0d26111f62be2fb5f98974e912af2591e3aa397`, 1 `CZombie::TakeDamage` symbol `0018a9e0 t`), `client.so` (`75e13330b57a56e352f71b2cc8726e54ff647196c0161a59078b1cb17a1283c0`, `NEEDED`: `vgui.so`, `libSDL2-2.0.so.0`); `bench_compute.aot.so` (`a741af1c8e930d50029aa10436398b49ba99b869b9faef0ce2b56735382b44ac`) mode 0/1 parity `BENCH_COMPUTE=1708208132` (`4/4` loaded), tamper `3/4` loaded.
  - Linux x64 sanitizers (`stage4-linux-x64-jit-sanitizers`): `9/9` CTests (`175.46s`), **0** ASan/LSan/UBSan findings (`stage4_jit_tests` mode 0/1/2 parity `score=38336`, `TIMEOUT` preserved in mode 1, `mir-jit-x64`).
- **Pre-`pass1` live host & benchmark records:** Win32 & Docker Linux x86 HLDS loaded `example_welcome.aot.{dll,so}` (`aot_funcs=2`, `remaining_refs=0`), Win32 `boot_camp` verified `!m_bMounted` fix (`No monster_zombie present on map 'boot_camp'`, zero `Host_Error`), and 50x in-process benchmarks are recorded in [BENCHMARKS.md](BENCHMARKS.md). Non-blocking follow-up note from Neon High pass 2: `ClientIncludeCallback` accepts a confined non-existent path under `fromDir` before falling back to `scriptsRoot` (fails closed).

## Stage 5 Verified Candidate (`fa7445e7adc8051cc91a0a2bd89761d9a6403711`)

The results and hashes below belong exclusively to build commit `fa7445e7adc8051cc91a0a2bd89761d9a6403711` (Neon High pass 2 `VERDICT: NO BLOCKERS`, `review/neon-review.txt`).

- **Pinned submodules & patches:** `external/angelscript` `4857f0b48a3122967478417c1270ecef1f4fe590`, `external/asbind20` `345570625e978efc0fe1a6f1536f9450490708a4`, `external/angelscript-jit` `680351afa50b01563a85c7d5686e13ec1bc88861` (`vendor/fmt` `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f`, `vendor/mir` `e317b0455fa22dcf4b75b4cb5dc960465041fa34`). Patches: `angelscript-2.39.0-alignment.patch` (`0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`), `angelscript-jit-hl1.patch` (`95caa354ff15eddd7afc63b043a59e0d3015c1f4b61ef569add3783e5e982e38`).
- **Independent `pass1` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage5-evidence/pass1/STATUS.md`, `VERDICT: PASS`):**
  - Win32 (`server-stage4-win32` Release): `7/7` CTests (`71.54s`), PE32 x86 `hl.dll` (`c425e774738d0ae05912f65bf8fe16927c784ba50507b06a34081b7756056170`), `client.dll` (`cb0b6ee81b8de9dbe2117cdc27cb9f1d5a42681a232ee15f51c9905dbbce65f6`), AOT `bench_compute.aot.dll` (`99d649dd...`, parity `4/4`, tamper `3/4`). Live `hlds.exe` (PID `43236`): `map_epoch=1 -> 23`, `S5_STATUS acts=22 hits=0 time=4.47128 exists=1`, `S5_UNREG ok=1 exists=0`, `remaining_refs=0`.
  - Linux x86 (`server-stage4-linux-x86` Release): `7/7` CTests (`87.17s`), ELF32 i386 `hl.so` (`6ebb7c854a8627ba62fe936c9b526166a2a5a374914f7743469f6a1364313845`, `1` `CZombie::TakeDamage(` symbol, max `GLIBC_2.38`), `client.so` (`74a6fda1b968ec2e6873a504c8e476e7acd518c7f539000989544ef438299212`), standalone AOT `bench_compute_standalone.aot.so` (`2d52191c...`, parity `4/4`, tamper `3/4`). Live Docker `hlds_linux` (PID `74`): `/proc/74/maps` mapped `hl.so`, `map_epoch=1 -> 23`, `S5_STATUS acts=22 hits=0 time=3.37855 exists=1`, `S5_UNREG ok=1 exists=0`, `remaining_refs=0`.
  - Linux x64 sanitizers (`stage4-linux-x64-jit-sanitizers` RelWithDebInfo, `-DHL_BUILD_CODEGEN_TESTS=ON`): `10/10` CTests (`142.17s`), **0** ASan/LSan/UBSan findings.
  - Cross-platform determinism: `hl_generated_base.as` (`33d0662d5d993f7c1b52f643145681988dbc61ce9fb3503b48492c3bb439240c`), `hl_generated_extern.as` (`4e8f27b841f46bccc6f90a9c04debe81b5c274b3acb72f27aabacccd8ca8e0c1`), `field_count=96`.

## Stage 6A Published (`c2591e7346fbd6b9098cf9c41564bb67daee8741`)

- **Scope:** Generic `[[clang::annotate(...)]]` reflection (`public/as_reflect.h`, `tools/as_codegen/`, `codegen/hl1_types.json`), `scripting/core/` + `scripting/hl1/` reorganization, O(1) `HookTable` + immutable sorted override chain, `[ReplaceEntity]` + `CScriptedMonster`, `angelscript-jit` `JIT-003`/`JIT-004`/`JIT-005` (`cmake/patches/angelscript-jit-hl1.patch`, SHA-256 `5b67214a0812f74fefc3d421817b8d4479f4a13e837800f9afe7f22b9de95967`), `.clang-format` + `tools/check_code_hygiene.py`.
- **Published:** 5/5 workflows green (`51648770957`, `51648770887`, `51648770877`, `51648770968`, `51648771000`); evidence at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage6a-evidence/publish/RELEASE.md`.

## Stage 6B Candidate (In Progress)

- **Scope:** Generalized `tools/as_codegen/` (`enums=5` + `codegen/hl1_constants.as`, `is_const` getters, generalized `dispatch_overrides` + `m_cachedChains`), `ScriptScheduleRegistry`, 26-slot cached-vtable `ReplacedEntityVTable`/`CScriptedMonster`, O(1) `ScriptEntityRegistry` edict map, `ScriptAiBindings` (with ABI-safe `&out` parameters for `Task`/`TraceResult`/`SoundInfo`), `JIT-006` (`2a846c8`, patch SHA-256 `2b439a9a780462abef119c1b9f29fcb3d73ec4c7c8348b87a3492049c0f6bd66`), opt-in 1:1 `mod/half-life-angelscript/scripts/entities/monster_human_grunt.as` (21 schedules), `stage6b_hgrunt_tests`, and `AotIncludeCallback` in `tools/hl_as_aot_compiler.cpp`.
- **Fixes noted:** Fixed legacy `bits_COND_SEE_ENEMY` (`1<<1 -> 1<<4`) and `bits_COND_ENEMY_DEAD` (`1<<15 -> 1<<20`) in `ScriptBindings.cpp`, `ResolveMonster` for `FInViewCone` in `dlls/script_bridge.cpp`, and `&out` signatures in `ScriptAiBindings.cpp` to resolve Linux x64 SysV mixed int+float POD return-by-value rejection.

## Stage 8 Verified Candidate (`15f7088129a47a382d61787fce6ff0e778d8642e`)

- **Scope:** Universal `LINK_ENTITY_TO_CLASS` hook in `dlls/util.h` (with denylist for `player`, `worldspawn`, `bodyque`), 8 internal `CScripted*` adapters with `ScriptedEntityCache` and `ResolveCallable`-before-proxy guards, 1:1 HL1 native API (zero `Player::`, `Network::`, or `Engine::` namespaces; `skilldata_t gSkillData`, `CGameRules g_pGameRules`, `PlayerAmmoArray`, balanced `MESSAGE_BEGIN`..`MESSAGE_END` with `hadOpenMsg` auto-abort, O(1) `m_proxyCache`), `JIT-008` (`angelscript-jit` commit `7e4530834c4be24fb4d684e8d955823b02c35bc9`, patch SHA-256 `17287b6ac5f92a481a13c073119c994e615f0e437257c14285c8bc86224a3202`), 1:1 `weapon_glock.as` and `item_healthkit.as`, and `stage8_universal_api_bench`.
- **Independent `pass1` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage8-evidence/pass1/STATUS.md`, `VERDICT: PASS`):**
  - Stage 0 `scout`: `104/104` PASS (`hl.so` `1c24d94c1f02eb8a3077293ff895bf99b3e95f805842b5a2fb357578fdcb28c6`).
  - Win32 `server-stage4-win32`: `12/12` CTest PASS, 4 entity AOT DLLs (`fallbacks=0`, 0 warnings), bench AOT `safefast=26.64ns` (`23.99x` vs VM) / `maxperf=26.86ns` (`23.80x` vs VM, `7.50x` vs C++ virtual), live `hlds.exe` A/B on `c1a3a` exit `0` (`aot_mods=4 aot_funcs=2213 aot_fallbacks=0 remaining_refs=0`).
  - Linux x86 `server-stage4-linux-x86`: `12/12` CTest PASS, 4 entity `.aot.so` (`-O3 -flto -lm`, `fallbacks=0`), bench AOT `safefast=19.94ns` (`36.00x` vs VM) / `maxperf=15.19ns` (`47.24x` vs VM, `5.22x` vs C++ virtual), live Docker `hlds_linux` A/B on `c1a3a` (`aot_mods=4 aot_funcs=2213 aot_fallbacks=0 remaining_refs=0`; pre-existing Valve Docker `steamengine.cpp (3319)` teardown exit `139` on both control and candidate).
  - Codegen determinism: `hl_generated_base.as` (`644e08afad47cd19025255e6bb3ea1ec8763fca5fc541318b4e850611f283a50`) and `hl_generated_extern.as` (`c7aef465901391ccf464058408d1e4e7a8df4523f0f9732b5264967efced70dd`) matched byte-for-byte.
  - Linux x64 `stage4-linux-x64-jit-sanitizers`: `15/15` CTest PASS, `0` ASan/LSan/UBSan findings (`mir-jit-x64`: `safefast=404.12ns`, `maxperf=277.68ns`).
- **Review fixes included in `15f7088`:** `RadiusDamage` null fallback, engine-singleton denylist, `GameRules*` null `dynamic_cast` guards, `MessageBegin` `msgType` / `MSG_ONE` client checks, `hadOpenMsg` nested/unclosed auto-abort, `FindEntity*` stale-handle stop & null/freed guards, `ResolveCallable`-before-proxy ordering in 6 adapters, `RecycleEntVars` pooling in `CScriptedEntity`, `asea_set_poll_steps_callback(nullptr)` on shutdown, `FlushPendingUnloads()` ordering in `FindOrCreateOverrideReceiver`, `NativeWeaponResetEmptySound` load guard, and `unsigned int string_t` in `hl_as_aot_compiler`.

## Stage 9 Verified Candidate (`ff7fa67a23e0231a397bc60fba9b6704be104a1e`)

- **Scope:** `JIT-009a..e` (`angelscript-jit` commit `9cd7d9b6b6429fa7f76c3da824db6851b50e833c`, patch SHA-256 `a9aab735f26a5e4db9de3ae284acf37770e12ece1e09966d30737c2114fc58f6`), single-thread `int m_refCount` + `refCountOffset` in `ScriptEntVars`/`IGoldSrcHost`, cached `SetLineCallback` + `ExecuteVoidNoArgFast` in `ScriptContextPool`, `InvokeVoidFast` + `as_profile entities` in `dlls/script_bridge.cpp`, `tools/build_mod_aot.py`, Linux x86 `-msse2 -mfpmath=sse` in `.github/workflows/hl1-stage4.yml`, and `stage9_jit009_bench`.
- **Audit fixes included in `ff7fa67`:** Resolved all CRITICAL, HIGH, MEDIUM, and LOW findings from the Stage 9 read-only design review (`flush_vsp` before `emit_array_index`, removed `ASEA_RESTRICT` on `_hev_raw_*`, tightened `discover_promoted_vec3_locals` escape tracking, tightened `discover_hoisted_ev_loops` purity/write/64-bit/`asBC_JMPP` checks, exact `VirtualSp` `asBC_COPY` `err_null` flush, `IntFloat` `f32` `memcpy` bit-cast, namespace checks, `u` suffix on `FillInt32`, `!promoted_vec3_locals.empty()` in `emit_error_handlers`, `build_mod_aot.py` safety/quoting/cleanup, `ExecuteVoidNoArgFast` `SetObject` check & removed `noexcept`, removed redundant `SetLineCallback` calls).
- **Independent `pass1` verification (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage9-evidence/pass1/STATUS.md`, `VERDICT: PASS`):**
  - Stage 0 `scout`: `104/104` PASS (`hl.so` `1c24d94c1f02eb8a3077293ff895bf99b3e95f805842b5a2fb357578fdcb28c6`).
  - Win32 `server-stage4-win32`: `13/13` CTest PASS (`69.07s`), 6/6 mod AOT DLLs + 4 bench DLLs (0 warnings, `fallbacks=0`), `stage8` `safefast=12.67ns / maxperf=15.09ns`, `stage9` `safefast=16.03ns / maxperf=13.6ns` (quiet local run `12.84ns / 11.99ns`), live `hlds.exe` `c1a3a` exit `0` (`aot_mods=4 aot_funcs=2213 aot_fallbacks=0 remaining_refs=0`).
  - Linux x86 `server-stage4-linux-x86`: `13/13` CTest PASS (`96.25s`), 6/6 mod `.aot.so` + 4 bench `.aot.so` (`-msse2 -mfpmath=sse`, 0 compiler `-W*` warnings, `fallbacks=0`), `stage8` `safefast=11.05ns / maxperf=18.68ns`, `stage9` `safefast=23.7963ns / maxperf=14.6204ns`, live Docker `hlds_linux` `c1a3a` (`aot_mods=4 aot_funcs=2213 aot_fallbacks=0 remaining_refs=0`, pre-existing `steamengine.cpp (3319)` exit `139`).
  - Codegen determinism: `hl_generated_base.as` (`644e08afad47cd19025255e6bb3ea1ec8763fca5fc541318b4e850611f283a50`) and `hl_generated_extern.as` (`c7aef465901391ccf464058408d1e4e7a8df4523f0f9732b5264967efced70dd`) matched byte-for-byte.
  - Linux x64 `stage4-linux-x64-jit-sanitizers`: `16/16` CTest PASS (`175.11s`), `0` ASan/LSan/UBSan findings (`stage8` `175.06ns / 204.94ns`, `stage9` `194.078ns / 191.715ns`).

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
