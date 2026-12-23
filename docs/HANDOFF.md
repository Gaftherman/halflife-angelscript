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
| Stage 2 candidate SHA (`pass2`) | `16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6` (`E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/pass2/STATUS.md`) |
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
| 2 | **Candidate verified (`16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6`), pending publish & CI** | Neon High review (`NO BLOCKERS`) + independent `pass2` passed all 3 Stage 2 profiles (`4/4` strict x64 sanitizers, `0` findings), Win32 & Linux x86 HLDS `2A–2D` (20 transitions each), and Stage 0/1 regressions. Final publish verification and push CI tracked at `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/publish/RELEASE.md`. |
| 3 | Not started | Stage 2 publication and CI accepted. |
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
