# Build and Deployment

This document defines the build profiles, toolchains, and deployment commands for each stage. Concrete output paths, tool versions, image digests, and executed commands are recorded once verified on each platform. Artifacts live in external or ignored directories and are identified by source SHA, profile, and platform.

## Common Setup

- Start from base SHA `b1b5cf5892918535619b2937bb927e46cb097ba1` for the reference and from a full, immutable SHA for each candidate. Record `git rev-parse HEAD`, tree status, remotes, dependency revisions, build tool, and actual arguments.
- Use recursive checkout (`git clone --recursive` or `git submodule update --init --recursive`) so official gitlinks under `external/` are populated at their pinned commits.
- Keep separate source, build, and deployment directories for implementer and independent verifier. Separate Valve, CMake, and sanitizer builds. Store logs, binaries, and manifests outside the source directory.
- Preserve Valve build paths. When using an alternative profile, record the rationale, compare ABI options, and confirm loading on the corresponding real host. Record the build compiler and the runtime host environment separately.

## Stage 0. Build and Launch Matrix (Finished, Unchanged)

Stage 0 is finished, published, and verified at `f1e02f68323bd59f976cb51a6e48e593360fec1b` ([CI run 51220822757](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51220822757); evidence root: `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage0-evidence/publish/RELEASE.md`). The Stage 0 `scout` toolchain and build paths remain unchanged.

| Path | Platform | Profile | Expected output |
| --- | --- | --- | --- |
| Valve | Win32 | `Release\|Win32`, `v143` and `/MT` (`v142` and MFC absent locally; MSVC 14.44, SDK 10.0.26100.0) | `hl.dll` and `client.dll`, both PE32 x86 |
| Valve | Docker Linux x86 | Steam Runtime `scout` (`sha256:d7212945...`), `gcc-5`/`g++-5` `-m32` | `hl.so` and `client.so`, both ELF32 i386 |
| CMake | Win32 | Preset `win32-release` (VS 2022, `Win32`, `v143`, `/MT`, `dlls/hl.def`) | `build/win32-release/Release/hl.dll` PE32 x86 |
| CMake | Docker Linux x86 (`scout`) | CMake 3.18.4, Ninja 1.8.2, `-S`/`-B` and `cmake/toolchain-linux-x86-scout.cmake` | `hl.so` ELF32 i386 (no `lib` prefix) and `hl.so_map.txt` |
| CMake | Linux x86 (modern CMake >= 3.21) | Preset `linux-x86-release` (`Ninja`, `cmake/toolchain-linux-x86.cmake`) | `build/linux-x86-release/hl.so` ELF32 i386 |
| Analysis | Ninja | Preset `analysis-ninja` (`CMAKE_EXPORT_COMPILE_COMMANDS=ON`) or `-S`/`-B` in `scout` | `compile_commands.json` in the Git-ignored build tree |
| HLDS Linux host | Docker Linux x86 | `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a...`), native volume `hl-as-stage0-hlds-runtime` | Loads HLDS app 90 (`buildid 15961496`) with `+map crossfire` |

The official `scout` image pinned by digest is:

`registry.gitlab.steamos.cloud/steamrt/scout/sdk@sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7`

It includes CMake 3.18.4, Ninja 1.8.2, `gcc-5`, `g++-5`, and EGLIBC 2.15. Because CMake 3.18.4 does not support `CMakePresets.json`, invoke it inside `scout` using explicit `-S`/`-B` and toolchain arguments. In `CMakeLists.txt`, `pm_shared/*.c` files continue compiling as C (matching `hldll.vcxproj` and `linux/Makefile.hldll`), and `dlls/vehicle.cpp` is added only on Linux to mirror `linux/Makefile.hldll`. C++20 is reserved for scripting targets in Stage 1+ without raising the legacy baseline standard globally.

1. **Valve Reference on Windows (PowerShell 5.1, paths with spaces)**: `v142` and MFC are unavailable on the local host; the Win32 baseline passed with `v143`, `/MT`, MSVC 14.44, and Windows SDK `10.0.26100.0`. In Developer PowerShell:

   ```powershell
   $repo = "E:\Proyecto Half-Life - Angelscript\halflife-angelscript"
   $sln = Join-Path $repo "projects\vs2019\projects.sln"
   & msbuild $sln /m /p:Configuration=Release /p:Platform=Win32 /p:PlatformToolset=v143 /p:RuntimeLibrary=MultiThreaded
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   On a host with `v142` installed, replace `v143` with `v142`. Confirm `hldll`, `hl_cdll`, `Win32`, and `MultiThreaded` in the output. [Valve projects](https://github.com/ValveSoftware/halflife/tree/b1b5cf5892918535619b2937bb927e46cb097ba1/projects/vs2019)

2. **Valve Reference on Linux `scout`**: On Windows, do not extract the tar onto NTFS and bind-mount it to build the reference, because NTFS drops symlinks (`linux/libSDL2.so`) and executable bits (`gendbg.sh`). Export the tar with `core.autocrlf=false` and extract it inside the container's Linux filesystem with `tar -xf`:

   ```powershell
   $repo = "E:\Proyecto Half-Life - Angelscript\halflife-angelscript"
   $sha = "b1b5cf5892918535619b2937bb927e46cb097ba1"
   $image = "registry.gitlab.steamos.cloud/steamrt/scout/sdk@sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7"
   $tarDir = "E:\hl1-verify\archive"
   $outDir = "E:\hl1-verify\out-valve-scout"
   New-Item -ItemType Directory -Force -Path $tarDir, $outDir | Out-Null
   $tarPath = Join-Path $tarDir "hl1-src.tar"
   & git -C $repo -c core.autocrlf=false archive --format=tar --output=$tarPath $sha
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   & docker run --rm `
     -v "${tarDir}:/archive:ro" `
     -v "${outDir}:/out" `
     $image `
     bash -lc "mkdir -p /work/src && tar -xf /archive/hl1-src.tar -C /work/src && cd /work/src && make -C linux -j4 CREATE_OUTPUT_DIRS=1 hl hl_cdll"
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   The verified build normalized CRLF only inside the ephemeral post-build helper when an earlier archive carried it; run `make -C linux -j4 CREATE_OUTPUT_DIRS=1 hl hl_cdll` from the extracted root. Record the Docker platform and actual ELF format. [Valve Makefile](https://github.com/ValveSoftware/halflife/blob/b1b5cf5892918535619b2937bb927e46cb097ba1/linux/Makefile)

3. **CMake Server on Win32 (VS 2022, `v143`, `/MT`)**: In PowerShell 5.1 with spaced paths:

   ```powershell
   $repo = "E:\Proyecto Half-Life - Angelscript\halflife-angelscript"
   & cmake -S $repo --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   & cmake --build (Join-Path $repo "build\win32-release") --config Release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   Or from inside the repository root:

   ```powershell
   Set-Location -LiteralPath "E:\Proyecto Half-Life - Angelscript\halflife-angelscript"
   & cmake --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   & cmake --build --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   Expected output: `build\win32-release\Release\hl.dll` (exports `GiveFnptrsToDll @1` via `dlls/hl.def` and preserves `.data READ WRITE`). [CMake MSVC runtime](https://cmake.org/cmake/help/latest/prop_tgt/MSVC_RUNTIME_LIBRARY.html)

4. **CMake Server on Linux `scout` (CMake 3.18.4, Ninja, `-m32`)**: `cmake/toolchain-linux-x86-scout.cmake` pins `gcc-5`, `g++-5`, and `-m32` in `CMAKE_*_FLAGS_INIT` for compiler checks, compiling, and linking. Under Docker, either bind-mount a read-only Linux tree with intact symlinks or extract a tar generated via `git -c core.autocrlf=false archive` inside the container. PowerShell 5.1 read-only mount example (adjust `$srcDir` and `$buildDir`):

   ```powershell
   $image = "registry.gitlab.steamos.cloud/steamrt/scout/sdk@sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7"
   $srcDir = "E:\hl1-verify\src-cmake"
   $buildDir = "E:\hl1-verify\build-scout-cmake"
   New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
   & docker run --rm `
     -v "${srcDir}:/src:ro" `
     -v "${buildDir}:/build" `
     $image `
     bash -lc "cmake -S /src -B /build -G Ninja -DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchain-linux-x86-scout.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build /build"
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   When starting from a tar on Windows instead of a Linux tree with preserved symlinks, mount only the tar at `/archive:ro` and run `tar -xf /archive/hl1-src.tar -C /work/src` before invoking `cmake -S /work/src -B /build -G Ninja ...`. On native Linux (or CI `ubuntu-latest`), add `--user "$(id -u):$(id -g)" -e HOME=/tmp` with the same CMake flags. Expected outputs: `hl.so` (no `lib` prefix) and `hl.so_map.txt`.

5. **CMake Server on Linux with Modern CMake (>= 3.21)**:

   ```bash
   cmake --preset linux-x86-release
   cmake --build --preset linux-x86-release
   ```

   Uses `cmake/toolchain-linux-x86.cmake` (`-m32` for checks, compiling, and linking with `gcc`/`g++` or `CC`/`CXX` from the environment). To force `gcc-5`/`g++-5` under modern CMake, pass `-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-x86-scout.cmake`.

6. **Compilation Database (`compile_commands.json`) and `clangd`**: `build/` is ignored by `.gitignore`, and preset `analysis-ninja` uses `Ninja` with `CMAKE_EXPORT_COMPILE_COMMANDS=ON` to emit the real server units (102 on Win32, 103 on Linux with `dlls/vehicle.cpp`). [CMake export compile commands](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html)

   - Windows (inside x86 Developer PowerShell so `cl.exe` targets 32-bit):

     ```powershell
     Set-Location -LiteralPath "E:\Proyecto Half-Life - Angelscript\halflife-angelscript"
     & cmake --preset analysis-ninja
     if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
     ```

     Output file: `build\analysis-ninja\compile_commands.json`. Linking is not required to generate the database.

   - Modern Linux:

     ```bash
     cmake --preset analysis-ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-x86.cmake
     ```

   - Linux `scout` (CMake 3.18.4, no `--preset`):

     ```bash
     cmake -S /src -B /build-analysis -G Ninja \
       -DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchain-linux-x86-scout.cmake \
       -DCMAKE_BUILD_TYPE=Release \
       -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
     ```

   - Checking with `clangd` (without tracking `.clangd` or `compile_commands.json`):

     ```powershell
     & clangd --compile-commands-dir="E:\Proyecto Half-Life - Angelscript\halflife-angelscript\build\analysis-ninja" --check="E:\Proyecto Half-Life - Angelscript\halflife-angelscript\dlls\zombie.cpp"
     ```

     In LSP editors, pass `--compile-commands-dir=<build-dir>` to `clangd` (or create a Git-ignored local `.clangd` pointing to `CompilationDatabase: build/analysis-ninja`). Confirm entries such as `dlls/zombie.cpp` and `pm_shared/pm_shared.c` carry the actual `-I`/`/I`, macros, and options of target `hl`.

7. **Mod Deployment and Launch**: Prepare `<install>/half-life-angelscript` with `liblist.gam` and verified module paths, including the server DLL/SO and reference client where applicable. Use assets from a legitimate Half-Life installation for smoke testing. On Windows, launch HLDS with `"<hlds-path>\hlds.exe" -console -game half-life-angelscript +map crossfire` and Steam with `-game half-life-angelscript`, recording branch, version, PID, and mapped module.

   On Linux, keep `scout` (EGLIBC 2.15) strictly for **building** and use a separate modern runtime to run HLDS app 90 (`buildid 15961496`):

   - `scout` failed to load `engine_i486.so` due to `undefined symbol: clock_gettime`.
   - Ubuntu 24.04 (`glibc 2.39` i386) over a Windows bind-mount failed inside `_stat` on `half-life-angelscript/liblist.gam`.
   - Verified local runtime image: `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32`), providing `Ubuntu GLIBC 2.39-0ubuntu8.13`, `libc6:i386`, `libstdc++6:i386`, and related libraries.

   Copy HLDS app 90 (`buildid 15961496`) into `/native/hlds-linux` inside the native Docker volume `hl-as-stage0-hlds-runtime` (mount the volume at `/native`, not `/native/hlds-linux`), deploy `hl.so` to `/native/hlds-linux/half-life-angelscript/dlls/hl.so`, and run with `--network none`, `LD_LIBRARY_PATH`, and the arguments validated in `baseline/scripts/smoke_linux.ps1` and `smoke_linux.sh`:

   ```powershell
   $runtimeImage = "sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32"
   $soDir = "E:\Proyecto Half-Life - Angelscript\halflife-angelscript-stage0-evidence\candidate\build\linux"
   $smokeHome = "E:\Proyecto Half-Life - Angelscript\halflife-angelscript-stage0-evidence\candidate\hosts\smoke-home"
   & docker run --rm --init --network none `
     --mount "type=volume,source=hl-as-stage0-hlds-runtime,target=/native" `
     --mount "type=bind,source=$soDir,target=/artifact,readonly" `
     --mount "type=bind,source=$smokeHome,target=/smoke-home" `
     $runtimeImage `
     sh -eu -c 'host=/native/hlds-linux; mod="$host/half-life-angelscript"; module="$mod/dlls/hl.so"; cp /artifact/hl.so "$module"; sha256sum /artifact/hl.so "$module"; file "$host/hlds_linux" "$module"; export HOME=/smoke-home; cd "$host"; export LD_LIBRARY_PATH="$host:$host/linux32:$HOME/.steam/sdk32${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; ./hlds_linux -console -nobreakpad -insecure -nomaster -game half-life-angelscript -port 27190 +sv_lan 1 +log on +map crossfire +status'
   ```

   While the process runs inside the container, capture the PID of `hlds_linux`, filter `/native/hlds-linux/half-life-angelscript/dlls/hl.so` in `/proc/<pid>/maps` (inside the container's process namespace), and confirm `Started map "crossfire"` in server output.

8. **GitHub Actions CI**: `.github/workflows/hl1-build.yml` runs on `push` and `pull_request` to `exp/angelscript-hl1`. Job `win32-cmake-release` runs on `windows-2022` with `cmake --preset win32-release` and `cmake --build --preset win32-release`. Job `linux-x86-scout-release` runs on `ubuntu-latest` and invokes `docker run` against the digest-pinned `scout` image (so Actions Node 20 does not execute inside EGLIBC 2.15), using the same `cmake -S /src -B /build -G Ninja ...` commands. Both jobs retain `manifest.txt` (effective SHA), `tools.txt`, `build.log`, format/dependency reports, `hashes.sha256`, and the built binary even on failure when present. When testing a CI binary in HLDS, record the run ID and match the SHA-256 of the downloaded artifact against the deployed module.

## Stage 1. Scripting Engine and CTest Runners (Finished)

Stage 1 is finished, published, and verified at `e447e3c3f2ceedd66188df91fc97b689a3d76386` ([Stage 0 CI `51289200826`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289200826), [Stage 1 CI `51289201074`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51289201074); evidence root: `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage1-evidence/publish/RELEASE.md`). Note that in Stage 2 (`16746d9ccaa75eeef3430410cbc5c9cacbb9ffc6`), `cmake/Stage1Scripting.cmake` was hardened to detect `0d0a` via `file(READ ... HEX)` and restore pure LF blobs with `git -c safe.directory=... -c core.autocrlf=false -c core.eol=lf show HEAD:<path>` when staging fresh Windows checkouts using `core.autocrlf=true`.

- **Official gitlinks and recursive checkout**: `external/angelscript` is an already-committed gitlink to [anjo76/angelscript@4857f0b48a3122967478417c1270ecef1f4fe590](https://github.com/anjo76/angelscript/commit/4857f0b48a3122967478417c1270ecef1f4fe590) (AngelScript 2.39.0) and `external/asbind20` is an already-committed gitlink to [HenryAWE/asbind20@345570625e978efc0fe1a6f1536f9450490708a4](https://github.com/HenryAWE/asbind20/commit/345570625e978efc0fe1a6f1536f9450490708a4). Both pins remain immutable. Use `git clone --recursive` or `git submodule update --init --recursive` when preparing any build or verifier checkout. Build the static AngelScript core once per profile; consumers and addons share consistent headers, flags, and runtime settings. `asbind20` requires C++20 and a compatible AngelScript package; resolve integration against the local pinned targets. [asbind20 CMakeLists.txt](https://github.com/HenryAWE/asbind20/blob/345570625e978efc0fe1a6f1536f9450490708a4/CMakeLists.txt)
- **Build-directory `sdk` staging and approved alignment patch**: For **all** Stage 1 profiles, `cmake/Stage1Scripting.cmake` copies `external/angelscript/sdk` into `<build-dir>/external/as-staged/<patch_sha16>-<header_sha16>/sdk` and applies the explicitly approved `cmake/patches/angelscript-2.39.0-alignment.patch` (SHA-256 `0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`, 192,109 bytes, reviewed `NO BLOCKERS`) using `git -c core.autocrlf=false apply` (with `GIT_CEILING_DIRECTORIES` scoped to the staging parent). **Git is a required build prerequisite** (`find_package(Git REQUIRED)`) so CMake can check and apply the patch. The original `external/angelscript` source tree stays strictly read-only, and `.stage-complete` records patch identity (`patch_sha256` and `header_sha256`). AngelScript's packed bytecode and VM `DWORD`-aligned storage contain scalar and pointer representations (`asPWORD`); the patch uses `memcpy` at unsafe accesses, scopes 8-byte stack alignment in `asCContext::PrepareScriptFunction` to functions with local non-reference stack-allocated objects or 8-byte primitives, gates 8-byte init-list alignment on `size >= 8 && (size & 0x7) == 0` (preserving packed 4-byte alignment for 12-byte value types such as `Vector`), guards empty array/grid init-lists with `length > 0` / `width > 0`, preserves upstream save/load CRC32 values, and fixes upstream sanitizer UB in add-ons and test fixtures without changing storage layout, calling conventions, or test assertions.
- **CMake/CTest requirement and default options**: Scripting profiles require **CMake/CTest 3.26+** and **Git**. Stage 0 `scout` (`CMake 3.18.4`, `gcc-5`/`g++-5`) remains unchanged for the Valve baseline and Stage 0 server builds. Default build options are `HL_BUILD_SERVER=ON`, `HL_BUILD_SCRIPT_TESTS=OFF`, and `HL_SCRIPT_SANITIZERS=OFF`.
- **Stage 1 toolchains and profiles**: Linux Stage 1 containers are built from `cmake/stage1-linux.Dockerfile` (`ubuntu:24.04@sha256:2cdbdced2e493da98397988c0b9d4da21e8d4e4294a9bda51ee17d2df95e246a`), producing verified local image ID `sha256:c49a24bd05a40b916e020f14c4615afc727a386b10c6180c1fe2346f575bd8e1` (`gcc-13` / `g++-13` `13.3.0`, `glibc 2.39`, `cmake 3.28.3`, `ninja 1.11.1`, `git 2.43.0`, `linux-libc-dev:i386`, `libasan8`, `libubsan1`). Windows uses VS 2022 `v143` `/MT` (CMake `3.31.6-msvc6`, MSVC `14.44.35230.0`, Git `2.56.1.windows.2`).

| Profile | Environment / Toolchain | Configuration | Purpose |
| --- | --- | --- | --- |
| `script-win32` | Windows, Visual Studio 2022, `v143`, `/MT`, Git | `Release` | Win32 x86 scripting engine, native ABI, and `test_feature` |
| `script-linux-x86` | Docker Ubuntu 24.04 amd64 (`cmake/stage1-linux.Dockerfile`), GCC 13 multilib (`-m32`), `linux-libc-dev:i386`, Ninja, Git | `Release` | Linux x86 scripting engine, native ABI, and `test_feature` |
| `script-linux-x64-sanitizers` | Separate Docker Linux x64 (`cmake/stage1-linux.Dockerfile`) with ASan, LSan, and UBSan, Ninja, Git | `RelWithDebInfo` | Memory-safety and UB checks across core, addons, and full upstream suite |

- **Early x86 `asbind20` check**: Run an early `asbind20` build on Win32 (`v143 /MT`) and Linux x86 (Docker Ubuntu 24.04 amd64 from `cmake/stage1-linux.Dockerfile`, GCC 13 multilib, `linux-libc-dev:i386`) to validate the C++20 profiles. Keep `gcc-5`/`scout` unchanged for Stage 0. On Linux, compare `readelf -V` and `ldd` between candidate artifacts and the HLDS runtime environment. On Windows, verify architecture, imports, CRT, and calling conventions against the load profile.
- **CTest targets, safe references, and `test_feature` fixtures**: Build and register `script_smoke`, `script_native_abi`, and `test_feature`. The candidate uses safe default AngelScript references, and `script_native_abi` test fixtures (`tests/scripting/ScriptSmoke.cpp`, commit `344c21801adbf27557c7bd3eb3374af06783e1df`) use separate `&in` and `&out` parameters. Copy `sdk/tests/test_feature/bin` from the staged AngelScript tree with its full fixture set and exact filenames (including the non-ASCII filename). Give every `test_feature` execution a fresh, writable `bin` working directory with all fixtures populated. Upstream `test_feature` CMake outputs into `bin` and builds its own core, so integration redirects outputs and reuses the already configured static core. [Official runner](https://github.com/anjo76/angelscript/blob/4857f0b48a3122967478417c1270ecef1f4fe590/sdk/tests/test_feature/projects/cmake/CMakeLists.txt)
- **Sanitizer profile and CTest command**: On `script-linux-x64-sanitizers` (`RelWithDebInfo`, `HL_SCRIPT_SANITIZERS=ON`), instrument core, addons, and executables with `-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer`, enable leak detection (`ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1`, `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`, `LSAN_OPTIONS=exitcode=1`), and exit non-zero on any finding. Record any failing upstream case and its environment. Run suites with `ctest --output-on-failure --no-tests=error` (passing `--test-dir <build-dir>` and `-C Release` or `-C RelWithDebInfo` as required by the generator).

## Stage 2. GoldSrc Runtime Builds and Deployment (Finished)

Stage 2 is finished, published, and verified at `a011f0faf0504cd81b0a990296f956b1597afe58` ([Stage 2 CI `51421643554`](https://github.com/Gaftherman/halflife-angelscript/actions/runs/51421643554); evidence root: `E:/Proyecto Half-Life - Angelscript/halflife-angelscript-stage2-evidence/publish/RELEASE.md`). It keeps root CMake defaults on the stock path: `HL_BUILD_SERVER=ON`, `HL_ENABLE_SCRIPTING=OFF`, `HL_BUILD_SCRIPT_TESTS=OFF`, `HL_BUILD_RUNTIME_TESTS=OFF`, and runtime cvar `hl_as_enable="0"`. Scripting integration is wired via `cmake/Stage2Runtime.cmake` and a C++20 `hl_script_bridge` static library linked `PRIVATE` to `hl_script_runtime`, keeping Valve `dlls/*.cpp` on their original C++ standard while compiling `#ifdef HL_ENABLE_SCRIPTING` hooks and exporting `GetNewDLLFunctions` only when `HL_ENABLE_SCRIPTING=ON`.

| Preset | Environment / Toolchain | Configuration | Key Output / Tests |
| --- | --- | --- | --- |
| `server-script-win32` | Windows, VS 2022 `v143` `/MT`, Git | `Release` | `hl.dll` PE32 x86 (`509` exports, includes `GetNewDLLFunctions`); optional `-DHL_BUILD_RUNTIME_TESTS=ON` runs `script_runtime_tests` |
| `server-script-linux-x86` | Docker Ubuntu 24.04 amd64 (`cmake/stage1-linux.Dockerfile`), GCC 13 multilib `-m32`, `linux-libc-dev:i386`, Ninja, Git | `Release` | `hl.so` ELF32 i386 (max `GLIBC_2.38`, includes `GetNewDLLFunctions`); optional `-DHL_BUILD_RUNTIME_TESTS=ON` runs `script_runtime_tests` |
| `runtime-linux-x64-sanitizers` | Docker Linux x64 (`cmake/stage1-linux.Dockerfile`, `--security-opt seccomp=unconfined`), ASan + LSan + UBSan, Ninja, Git | `RelWithDebInfo` | `4/4` CTest (`script_smoke`, `script_native_abi`, `test_feature`, `script_runtime_tests`), zero sanitizer findings |

- **Server cvars (lazy-evaluated after `GameDLLInit`):** `hl_as_enable` (`"0"` default), `hl_as_trace_lifecycle` (`"0"` default), `hl_as_budget_ms` (`"10"` default), `hl_as_budget_steps` (`"250000"` default).
- **Server-only admin commands (`pfnAddServerCommand`):** `as_status`, `as_cmd <command> [clientIndex]`, `as_plugin_load <relativePath>`, `as_plugin_unload <nameOrPath>`, `as_plugin_reload <nameOrPath>`, `as_map_reload`, `as_map_unload`, `as_gc [passes]`. `ClientCommand` rejects any `as_*` prefix and dispatches only `CommandScope::ClientAllowed` script commands.
- **Script layout and test fixtures:** Persistent plugin manifest lives at `<mod>/scripts/plugins.cfg` and optional per-map scripts at `<mod>/scripts/maps/<map>.as`. Stage 2 acceptance fixtures reside under `tests/scripting/stage2_fixtures/scripts/`.
- **Build and CTest commands:**
  - Win32: `cmake --preset server-script-win32 -B <build-dir> -DHL_BUILD_RUNTIME_TESTS=ON`, `cmake --build <build-dir> --config Release --parallel`, `ctest --test-dir <build-dir> -C Release --output-on-failure --no-tests=error`.
  - Linux x86: `cmake --preset server-script-linux-x86 -B <build-dir> -DHL_BUILD_RUNTIME_TESTS=ON`, `cmake --build <build-dir> --parallel`, `ctest --test-dir <build-dir> --output-on-failure --no-tests=error`.
  - Linux x64 sanitizers: `cmake --preset runtime-linux-x64-sanitizers -B <build-dir>`, `cmake --build <build-dir> --parallel`, `ctest --test-dir <build-dir> --output-on-failure --no-tests=error`.
- **GitHub Actions CI:** `.github/workflows/hl1-stage2.yml` runs `server-script-win32-release`, `server-script-linux-x86-release`, and `runtime-linux-x64-sanitizers` (`--security-opt seccomp=unconfined`) on pushes and pull requests to `exp/angelscript-hl1`, verifying exports, manifests, patch SHA-256, CTest counts, and binary hashes.

## Stage 3. Code Generation and Pilot Dispatch (Finished)

Stage 3 adds `cmake/Stage3Codegen.cmake`, `codegen/pilot_manifest.json`, `tools/hl_codegen.py`, `tools/requirements-stage3.txt`, and `cmake/stage3-linux.Dockerfile`. Default CMake options remain stock/opt-in: `HL_ENABLE_STAGE3_CODEGEN=OFF`, `HL_ENABLE_STAGE3_TEST_COMMANDS=OFF`, and `HL_BUILD_CODEGEN_TESTS=OFF`.

- **Pinned Clang 18 toolchains:**
  - Windows: project-local `.venv-stage3/` (`Python 3.14.10`, `libclang==18.1.1`, `libclang.dll` SHA-256 `b13ec96d9a036d6c6c36dd09e00415ead7acc7fcfd40e721bf33ea86b3490f9d`). Pass `-DHL_STAGE3_PYTHON=<path>` when configuring from an external checkout.
  - Linux Docker image: `cmake/stage3-linux.Dockerfile` (`hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18`, `sha256:09aceaaeaabd706be342886abf8c89288e705471341ff4f11d2fa2d5d43b8e0b`, `Ubuntu clang version 18.1.3 (1ubuntu1)`, `libclang-18.so.18` SHA-256 `d7c54213dbeb95deb5bfee76cf3e32e425cbaf8ccbd2900345414fb57476458b`, `gcc-13 13.3.0`, `Python 3.12.3`).
- **Analysis compilation database:** `cmake/Stage3Codegen.cmake` writes `<build>/generated/analysis_compile_commands.json` (write-if-changed) referencing the **original** `dlls/zombie.cpp` even when target `hl` swaps in `<build>/generated/dlls/zombie.cpp`.
- **Generated outputs (build tree only, never committed):** `generated/dlls/zombie.cpp`, `generated/cpp/stage3_dispatch_gen.{h,cpp}`, `generated/scripts/hl_generated_base.as`, `generated/metadata.json`, and `generated/stage3_codegen.d`. When deploying to HLDS, copy `hl_generated_base.as` alongside `plugins.cfg` into `<mod>/scripts/`. No absolute build paths are baked into `hl.dll` or `hl.so`.

| Preset | Environment / Toolchain | Configuration | Key Output / Tests |
| --- | --- | --- | --- |
| `server-stage3-win32` | Windows, VS 2022 `v143` `/MT`, `libclang==18.1.1` | `Release` | `hl.dll` PE32 x86 (`509` exports, single generated `zombie.cpp` in `hl.vcxproj`); `-DHL_BUILD_CODEGEN_TESTS=ON` runs `stage3_codegen_tests` + `stage3_dispatch_tests` |
| `server-stage3-linux-x86` | Docker `hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18`, GCC 13 `-m32`, `clang-18` `18.1.3` | `Release` | `hl.so` ELF32 i386 (1 `CZombie::TakeDamage` symbol, max `GLIBC_2.38`); `-DHL_BUILD_CODEGEN_TESTS=ON` runs `stage3_codegen_tests` + `stage3_dispatch_tests` |
| `stage3-linux-x64-sanitizers` | Docker `hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18` (`--security-opt seccomp=unconfined`), ASan + LSan + UBSan | `RelWithDebInfo` | `6/6` CTest (`script_smoke`, `script_native_abi`, `test_feature`, `script_runtime_tests`, `stage3_codegen_tests`, `stage3_dispatch_tests`), `0` sanitizer findings |

- **Server commands:** `as_dispatch_status` is always registered when `HL_ENABLE_SCRIPTING=ON`. Acceptance commands `as_stage3_test_zombie` and `as_stage3_gameplay_damage` are registered only when `HL_ENABLE_STAGE3_TEST_COMMANDS=ON` (default `OFF` builds omit both).
- **Build and CTest commands:**
  - Win32: `cmake --preset server-stage3-win32 -B <build-dir> -DHL_BUILD_CODEGEN_TESTS=ON -DHL_ENABLE_STAGE3_TEST_COMMANDS=ON -DHL_STAGE3_PYTHON=<python>`, `cmake --build <build-dir> --config Release --parallel`, `ctest --test-dir <build-dir> -C Release --output-on-failure --no-tests=error`.
  - Linux x86: `cmake --preset server-stage3-linux-x86 -B <build-dir> -DHL_BUILD_CODEGEN_TESTS=ON -DHL_ENABLE_STAGE3_TEST_COMMANDS=ON`, `cmake --build <build-dir> --parallel`, `ctest --test-dir <build-dir> --output-on-failure --no-tests=error`.
  - Linux x64 sanitizers: `cmake --preset stage3-linux-x64-sanitizers -B <build-dir>`, `cmake --build <build-dir> --parallel`, `ctest --test-dir <build-dir> --output-on-failure --no-tests=error`.
- **GitHub Actions CI:** `.github/workflows/hl1-stage3.yml` runs `server-stage3-win32-release`, `server-stage3-linux-x86-release`, and `stage3-linux-x64-sanitizers`, verifying pinned submodules, patch SHA-256, `codegen/hl1_types.json` SHA-256, single `CZombie::TakeDamage` symbol on Linux, exports/architecture, CTest pass counts, and binary hashes.

## Stage 4. `angelscript-jit`, Client Scripting, and Modern Mod Packaging

Stage 4 adds `cmake/Stage4Jit.cmake`, `cmake/Stage4Client.cmake`, `cmake/patches/angelscript-jit-hl1.patch`, `tools/hl_as_aot_compiler.cpp`, `tools/package_mod.py`, `mod/half-life-angelscript/`, and `templates/hl1-as-mod/`. Default root options remain opt-in (`HL_ENABLE_JIT=OFF`, `HL_BUILD_STAGE4_TESTS=OFF`, `HL_BUILD_CLIENT=OFF`, `HL_ENABLE_CLIENT_SCRIPTING=OFF`).

- **Submodules required for Stage 4 (do not initialize `external/angelscript-jit`'s unused `vendor/angelscript` or `tests/vendor/*`):**
  ```bash
  git submodule update --init external/angelscript external/asbind20 external/angelscript-jit
  git -C external/angelscript-jit submodule update --init vendor/fmt vendor/mir
  ```
  Pins: `angelscript-jit` `680351afa50b01563a85c7d5686e13ec1bc88861`, `vendor/fmt` `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f` (`12.1.0`), `vendor/mir` `e317b0455fa22dcf4b75b4cb5dc960465041fa34` (`asea-1`).
- **Stage 4 patch:** `cmake/patches/angelscript-jit-hl1.patch` (LF, SHA-256 `95caa354ff15eddd7afc63b043a59e0d3015c1f4b61ef569add3783e5e982e38`) applied to a staged build-tree copy with `git -c core.autocrlf=false apply --ignore-whitespace --whitespace=nowarn`. See [JIT_ISSUES.md](JIT_ISSUES.md).
- **Presets:**
  - `server-stage4-win32` (VS 2022 `v143` `/MT`, `Release`): builds `hl.dll`, `client.dll`, `hl_as_aot_compiler.exe`, and `6` CTests.
  - `server-stage4-linux-x86` (Docker `hl-as-stage3-toolchain:ubuntu24.04-gcc13-clang18`, GCC 13 `-m32`, `Release`): builds `hl.so`, `client.so` (linked via `-l:vgui.so -l:libSDL2-2.0.so.0`), `hl_as_aot_compiler`, and `6` CTests.
  - `stage4-linux-x64-jit-sanitizers` (Docker x64, `RelWithDebInfo`, strict ASan/LSan/UBSan): builds `mir-jit-x64` backend and runs `9` CTests (`script_smoke`, `script_native_abi`, `test_feature`, `script_runtime_tests`, `stage4_jit_tests`, `stage3_codegen_tests`, `stage3_dispatch_tests`, `client_runtime_tests`, `stage4_template_tests`).
- **AOT compilation commands (exported by `hl_as_aot_compiler`):**
  - Win32 MSVC x86: `cl /TC /O2 /LD /FI<staged-jit>/tests/aot/msvc_shim.h /DASEA_SUPPORT=1 /Fe:<name>.aot.dll <name>.c` (do **not** define `ASEA_ABI_MSVC` on 32-bit x86).
  - Linux x86 GCC 13: `gcc-13 -m32 -shared -O2 -fPIC -fno-strict-aliasing -DASEA_SUPPORT=1 -o <name>.aot.so <name>.c`.
- **Mod packaging, install, verify, and rollback:**
  ```bash
  python tools/package_mod.py --source mod/half-life-angelscript --server-bin <hl.dll|hl.so> --client-bin <client.dll|client.so> --out <archive.zip|archive.tar.gz>
  python tools/package_mod.py --source mod/half-life-angelscript --server-bin <hl.dll|hl.so> --client-bin <client.dll|client.so> --install <mod-dir> --backup <backup-dir> --verify-install
  python tools/package_mod.py --rollback <mod-dir> --backup <backup-dir>
  ```
- **Runtime cvars and commands:**
  - Server: `hl_as_jit_mode` (`0`=interp, `1`=safe+fast default, `2`=max-perf), `as_jit_status`, `as_profile [reset]`.
  - Client: `cl_as_enable` (`0` default), `cl_as_jit_mode` (`1` default), `cl_as_budget_ms` (`5`), `cl_as_budget_steps` (`100000`), `cl_as_status`, `cl_as_reload`, `cl_as_defs`, `cl_as_profile [reset]`.
- **GitHub Actions CI:** `.github/workflows/hl1-stage4.yml` runs `stage4-win32-server-client-aot`, `stage4-linux-x86-server-client-aot`, and `stage4-linux-x64-jit-sanitizers`.

## Stage 5. Codegen v2, `hl_generated_extern.as`, and Unified Metadata

Stage 5 extends `tools/hl_codegen.py` (`schema_version: 2`) to emit `7` deterministic outputs per build: `dlls/zombie.cpp`, `cpp/stage3_dispatch_gen.{h,cpp}`, `cpp/stage5_fields_gen.{h,cpp}`, `scripts/hl_generated_base.as`, and `scripts/hl_generated_extern.as` (plus `metadata.json` and `stage3_codegen.d`).

- **HLDS deployment:** Copy both `hl_generated_base.as` and `hl_generated_extern.as` alongside `plugins.cfg` into `<mod>/scripts/`. `tools/package_mod.py` supports `--generated-scripts <dir>` to stage both files automatically.
- **Additional CTest:** `HL_BUILD_CODEGEN_TESTS=ON` registers `stage5_metadata_api_tests` (linking `hl_script_runtime`), covering metadata parsing, `[Name]` fallback/collision rollback, free-function `[Override]` rejection, `[Priority]` chaining, `AccessMask` enforcement, `private` `CBaseMonster::m_afConditions`, `CZombie::m_flNextFlinch`, `gpGlobals.time`, and MIR JIT Modes `0/1/2`.
- **Client runtime:** `client_runtime_tests` additionally covers `ClientIncludeCallback` fallback from `scripts/client/maps/` to `scripts/client/` and client `[Hook]`/`[Command]` metadata.

## Stage 6A. Generic Clang Reflection, `scripting/core/` + `scripting/hl1/`, and JIT-003/004/005

- **Annotation header:** `public/as_reflect.h` defines `AS_CLASS`, `AS_ENTITY`, `AS_METHOD`, `AS_FIELD`, `AS_ENUM`, `AS_STRUCT`, and `AS_IGNORE`, expanding to empty unless both `__clang__` and `HL_AS_CODEGEN_PARSE` are defined.
- **Game-agnostic generator:** `cmake/AsCodegen.cmake` (included by `cmake/Stage3Codegen.cmake`) runs `tools/as_codegen/cli.py` against `codegen/hl1_types.json` and multi-TU `analysis_compile_commands.json` (`HL_REFLECTED_SOURCES`: `dlls/zombie.cpp`, `dlls/hgrunt.cpp`), emitting `10` classes, `113` fields, `27` virtual hooks, `cpp/as_hooks_gen.{h,cpp}`, O(1) `cpp/stage5_fields_gen.{h,cpp}`, and instrumented build-tree TUs. See [PORTING_TO_OTHER_GAMES.md](PORTING_TO_OTHER_GAMES.md).
- **Updated patch:** `cmake/patches/angelscript-jit-hl1.patch` (SHA-256 `5b67214a0812f74fefc3d421817b8d4479f4a13e837800f9afe7f22b9de95967`) adds `JIT-003`, `JIT-004`, and `JIT-005`.
- **Hygiene and formatting:** `.clang-format` covers first-party C++ only (never Valve sources). Run:
  ```bash
  python tools/check_code_hygiene.py --source-root . --require-clang-format
  ```

## Stage 6B. AI/Engine API, `ScriptScheduleRegistry`, `JIT-006`, and `monster_human_grunt.as`

- **Codegen inputs & AST enums:** `cmake/AsCodegen.cmake` adds `codegen/hl1_constants.as`, `dlls/activity.h`, `dlls/schedule.h`, and `dlls/monsters.h` to `_hl_codegen_deps`. `tools/as_codegen/` emits `5` reflected enums (`Activity`, `SCHEDULE_TYPE`, `SHARED_TASKS`, `MONSTERSTATE`, `USE_TYPE`) merged with GoldSrc `#define` constants into both `hl_generated_base.as` and `hl_generated_extern.as`.
- **Updated JIT patch (`JIT-006`):** `cmake/patches/angelscript-jit-hl1.patch` (SHA-256 `2b439a9a780462abef119c1b9f29fcb3d73ec4c7c8348b87a3492049c0f6bd66`) adds `asea_set_poll_steps_callback` and non-leaf function-entry call polling.
- **Cross-ABI `&out` rule:** Mixed int+float POD structs (`Task`, `TraceResult`, `SoundInfo`) are populated via `&out` parameters in `Engine::TraceLine`, `Engine::TraceHull`, `AI::GetBestSound`, and `__hl_native::Monster_GetCurrentTask` (while `CBaseMonster::GetCurrentTask()` wraps the native `&out` call to return `Task` cleanly) so Linux x64 SysV, Win32, and Linux x86 native conventions and AOT compilation agree without unsupported-layout warnings.
- **Opt-in `monster_human_grunt.as` & AOT path:** Lives at `mod/half-life-angelscript/scripts/entities/monster_human_grunt.as` (commented in `plugins.cfg`). `ScriptModuleManager` loads compiled AOT binaries from `<scriptsRoot>/aot/<logicalName>.aot.{dll,so}` (with `.externs`). Pass `--gen-dir <build>/generated/scripts` to `hl_as_aot_compiler` when compiling scripts that `#include "hl_generated_extern.as"`.
- **Additional CTest:** `cmake/AsCodegen.cmake` registers `stage6b_hgrunt_tests` (Win32/Linux x86 `10/10`, Linux x64 strict sanitizers `13/13`).

## Stage 7. `weapon_crowbar.as`, `CBasePlayer`, `FastEntVarsOps`, and `JIT-007`

- **Reflected sources & classes:** `cmake/AsCodegen.cmake` scans `dlls/zombie.cpp`, `dlls/hgrunt.cpp`, and `dlls/crowbar.cpp` (`tus=3`, `classes=12`, `fields=186`, `hooks=32`). `tools/as_codegen/cli.py` instruments `factory_source` TUs so header-declared `AS_ENTITY` classes (`CCrowbar` in `dlls/weapons.h`) get factory replacement wrappers in `dlls/crowbar.cpp`.
- **Updated JIT patch (`JIT-007`):** `cmake/patches/angelscript-jit-hl1.patch` (SHA-256 `a6037248b0cfb8dc7ca496634e0e477720d1f6ca630d956f1836ce8d57fa1e95`) applies cleanly on top of Stage 6B, enabling `experimental_stack_elision = true` in Modes 1 and 2, atomic poll steps callback, `asBC_ALLOC` entry polling, and Win32 `cdecl` `sret`.
- **Opt-in `weapon_crowbar.as`:** Lives at `mod/half-life-angelscript/scripts/weapons/weapon_crowbar.as` (commented in `plugins.cfg`). Requires `Player::*` public namespace wrappers (`SetAnimation`, `GetGunPosition`, `SetNextAttack`, `SetWeaponVolume`, `AddPunchAngle`) and `hl_generated_extern.as`.
- **Additional CTest & benchmark:** `cmake/AsCodegen.cmake` registers `stage7_weapon_perf_tests` (Win32/Linux x86 `11/11`, Linux x64 strict sanitizers `14/14`). Run `<exe> <gen_scripts_dir> <mod_scripts_dir> --bench [--bench-aot-dir <dir>]` for C++ vs VM/SafeFast/MaxPerf entity-tick benchmarks (use `--dump-bench-script <path>` to export `bench_tick.as` for AOT compilation).

## Stage 8. Universal Entity Replacement, 1:1 HL1 API, and `JIT-008`

- **Universal hook & codegen inputs:** `dlls/util.h` provides the single `#ifdef HL_ENABLE_STAGE3_CODEGEN` `LINK_ENTITY_TO_CLASS` hook routing all entities through `HL_Script_TrySpawnEntity` (with denylist for `player`, `worldspawn`, `bodyque`). `cmake/AsCodegen.cmake` adds `HL_ANALYSIS_ONLY_SOURCES` (`dlls/items.cpp`, `dlls/flyingmonster.cpp`) while keeping `HL_REFLECTED_SOURCES` at `zombie.cpp`, `hgrunt.cpp`, and `crowbar.cpp` (`classes=17`, `fields=201`, `hooks=32`, `tus=3`).
- **Updated JIT patch (`JIT-008`):** `cmake/patches/angelscript-jit-hl1.patch` (SHA-256 `17287b6ac5f92a481a13c073119c994e615f0e437257c14285c8bc86224a3202`, local `angelscript-jit` commit `7e4530834c4be24fb4d684e8d955823b02c35bc9`) adds inline `Vector`, math (branchless `fabsf` mask), and `entvars_t` intrinsics. `tools/hl_as_aot_compiler.cpp` provides `GetEntVarsLayoutDesc()` using `offsetof(entvars_t, ...)` from Valve `engine/progdefs.h` so all HLDS AOT modules emit inline `_ev_raw` accesses.
- **Recommended AOT compile flags (also used in `.github/workflows/hl1-stage4.yml`):**
  - Win32 MSVC x86: `cl /nologo /TC /O2 /Oi /Ot /GL /LD /MT /FI<staged-jit>/tests/aot/msvc_shim.h /DASEA_SUPPORT=1 /Fe:<name>.aot.dll /Fo:<name>.obj <name>.c /link /LTCG`
  - Linux x86 GCC 13: `gcc-13 -m32 -shared -O3 -fno-math-errno -fvisibility=hidden -flto -fPIC -fno-strict-aliasing -DASEA_SUPPORT=1 -o <name>.aot.so <name>.c -lm`
- **Additional CTest & benchmark:** `cmake/AsCodegen.cmake` registers `stage8_universal_api_bench` (Win32/Linux x86 `12/12`, Linux x64 strict sanitizers `15/15`). Set `HL_STAGE8_EXPORT_AOT_DIR=<dir>` to export `stage8_bench_m1.c` / `stage8_bench_m2.c`, compile them, then run with `HL_STAGE8_AOT_DIR=<dir>` to measure real x86 AOT throughput.
- **1:1 opt-in entity scripts:** `mod/half-life-angelscript/scripts/entities/monster_human_grunt.as`, `weapons/weapon_crowbar.as`, `weapons/weapon_glock.as` (`weapon_glock`, `weapon_9mmhandgun`, `ammo_9mmclip`), and `items/item_healthkit.as`.

## Stage 9. `JIT-009`, `tools/build_mod_aot.py`, and Linux x86 SSE2 AOT

- **Updated JIT patch (`JIT-009`):** `cmake/patches/angelscript-jit-hl1.patch` (SHA-256 `a9aab735f26a5e4db9de3ae284acf37770e12ece1e09966d30737c2114fc58f6`, local `angelscript-jit` commit `9cd7d9b6b6429fa7f76c3da824db6851b50e833c`).
- **Automated mod AOT builder:**
  ```bash
  python tools/build_mod_aot.py --game-dir mod/half-life-angelscript --build-dir <build-dir> --out-dir <out-dir> --mode 1
  ```
  Pass `--extra <relpath>` to compile additional scripts beyond `plugins.cfg` (for example `entities/monster_human_grunt.as`, `weapons/weapon_crowbar.as`, `weapons/weapon_glock.as`, `items/item_healthkit.as`). Handles dotted filenames, rejects duplicate stems or `..`/absolute paths, strips inline comments in `plugins.cfg`, passes Win32 `.cmd` paths via environment variables with `DisableDelayedExpansion`, and cleans up temp/unverified outputs in `try/finally`.
- **Recommended Linux x86 AOT compile flags (also updated in `.github/workflows/hl1-stage4.yml`):**
  `gcc-13 -m32 -shared -O3 -msse2 -mfpmath=sse -fno-math-errno -fvisibility=hidden -flto -fPIC -fno-strict-aliasing -DASEA_SUPPORT=1 -o <name>.aot.so <name>.c -lm`
- **Additional CTest & benchmark:** `cmake/AsCodegen.cmake` registers `stage9_jit009_bench` (Win32/Linux x86 `13/13`, Linux x64 strict sanitizers `16/16`). Use `HL_STAGE9_EXPORT_AOT_DIR=<dir>` and `HL_STAGE9_AOT_DIR=<dir>` to measure real x86 AOT throughput (tight loop + `ExecuteVoidNoArgFast` `Think()`).
- **Diagnostics:** `as_profile entities` prints active scripted instances, replaced class count, loaded AOT module/function counts, and AOT fallback count.

## Stage 10. Zero-Hardcode Universal Codegen and Single-Source Tables

- **Single-source `.def` tables (`scripting/hl1/`):** `hl1_progdefs_fields.def` (123/123 `entvars_t` + 29/31 `globalvars_t`), `hl1_skill_fields.def` (85/85 `skilldata_t`), `hl1_usermsgs.def` (37/37 `gmsg*`), and `hl1_virtual_slots.def` (53 virtual slots). Stage 2 (`HL_ENABLE_STAGE3_CODEGEN=OFF`) compiles directly against these tables without requiring Clang 18 or Python.
- **Generated adapters:** `tools/as_codegen/emit_adapters.py` emits deterministic `generated/cpp/scripted_adapters_gen.h` from `codegen/hl1_types.json` (`kGeneratedReplacementDenylist`, 11 `CScripted*` adapters, `SpawnScriptedAdapter`, and `TrySpawnScriptedEntityTrampoline`).
- **Dynamic user messages & QoL metadata:** `ScriptAiBindings.cpp` exposes all 37 `gmsg*` as `const int` plus `REG_USER_MSG` / `GetUserMsgId`. `[SaveField]` marks persistent script entity properties (`int`, `float`, `bool`, `string`, `Vector`) for `CaptureSaveFields` / `RestoreSaveFields`.
- **Additional CTest target:** `cmake/AsCodegen.cmake` registers `stage10_codegen_tests` (Win32/Linux x86 `14/14`, Linux x64 strict sanitizers `17/17`). `tests/codegen/test_codegen.py` enforces exact header parity against `engine/progdefs.h`, `dlls/skill.h`, and `dlls/player.cpp`.

## Stage 11. 1:1 Client Scripting API and `cl_dll` AOT

- **Shared math & client headers:** `scripting/core/ScriptMathBindings.{h,cpp}` is compiled into `Stage2Runtime.cmake` and reused by server and client. Client-only metadata attributes (`[ReplaceHud]`, `[HookMessage]`, `[HookEvent]`) are defined in `scripting/core/ScriptMetadata.{h,cpp}` and rejected on server by `ScriptMetadataBinder.cpp`. Stock `CHud` elements live in `scripting/client/hl1_hud_elements.def` (15 elements), and message parsing lives in `scripting/client/ClientMsgReader.h`.
- **Client AOT compiler & builder:** `hl_as_aot_compiler` links `hl_client_script_runtime` (`HL_ENABLE_CLIENT_AOT=1`) and supports `--client` mode (with `SetAutoLoadPlugins(false)` to avoid cross-module ambiguity with `plugins.json`). Build and verify all 5 client scripts (`example_hud`, `map_c1a1b`, `map_crossfire`, `hud_health_1to1`, `ev_glock_1to1`) with:
  ```bash
  python tools/build_mod_aot.py --client --game-dir mod/half-life-angelscript --build-dir <build-dir> --out-dir <out-dir> --mode 1 --extra hud_health_1to1.as --extra ev_glock_1to1.as
  ```
- **Client diagnostics:** `cl_as_jit_status` prints the attached client JIT backend, mode, and loaded AOT module/function counts.
- **Additional CTest & benchmark:** `cmake/Stage4Client.cmake` registers `stage11_client_tests` (Win32/Linux x86 `15/15`, Linux x64 strict sanitizers `18/18`). Export `stage11_client_m1.c` / `stage11_client_m2.c` using `HL_STAGE11_EXPORT_AOT_DIR=<dir>`, compile without any extra Linux shim (`gcc-13 -m32 -O3 -msse2 -mfpmath=sse -fno-math-errno -fvisibility=hidden -flto -shared -fPIC -fno-strict-aliasing -DASEA_SUPPORT=1 ... -lm`) or on Win32 with `/FI<msvc_shim.h>`, then run with `HL_STAGE11_AOT_DIR=<dir>` to measure AOT throughput.
- **GitHub Actions CI:** `.github/workflows/hl1-stage4.yml` builds and verifies the 5 client AOT modules on Win32 and Linux x86 and uploads `stage11_client_tests` from Linux x64 sanitizers.

## Stage 12. `CGameRules`, Hot-Reload Migration, Showcase Scripts, and Auto-AOT Packaging

- **Single-source `CGameRules` slot table:** `scripting/hl1/hl1_gamerules_slots.def` defines 20 virtual slots shared by `ScriptGameRulesRegistry` (included in `cmake/Stage2Runtime.cmake` so Stage 2 parity builds without Clang 18 or Python) and `CScriptedGameRulesProxy` in `dlls/script_bridge.cpp`.
- **Diagnostics:** `as_status` and `as_profile entities` now include `gamerules=0|1` and `reload_migrated=<count>`.
- **Automated AOT packaging:**
  ```bash
  python tools/package_mod.py --source mod/half-life-angelscript --build-aot --build-dir <build-dir> --aot-mode 1 --out <archive.zip|archive.tar.gz> --install <mod-dir> --backup <backup-dir> --verify-install
  ```
  Pass repeatable `--aot-extra-server <rel>` or `--aot-extra-client <rel>` paths (confined inside `scripts/` or `scripts/client/`). All generated `*.aot.dll`, `*.aot.so`, and `*.externs` files are bundled under `scripts/aot/` and `scripts/client/aot/` and recorded in `install-manifest.json`. Omit `--build-aot` for deterministic packaging without invoking a compiler.
- **Additional CTest & CI:** `cmake/AsCodegen.cmake` registers `stage12_showcase_tests` (Win32/Linux x86 `16/16`, Linux x64 strict sanitizers `19/19`). Set `HL_PACKAGE_TEST_BUILD_DIR=<build-dir>` when running `tests/eval/test_template.py` to exercise `--build-aot` end-to-end. `.github/workflows/hl1-stage4.yml` verifies all 11 server AOT modules on Win32 and Linux x86 and uploads `stage12_showcase_tests` from Linux x64 sanitizers.
- **JIT/AOT evaluation:** See [JIT_BACKEND_EVAL.md](JIT_BACKEND_EVAL.md) for the updated evaluation and Stage 14 clean-room AsmJit x86-32 JIT plan.

## Stage 13. Named C++ Namespaces and 1:1 Client API

- **Hygiene enforcement:** Run `python tools/check_code_hygiene.py --source-root . --require-clang-format`. In addition to comment hygiene and formatting, it now scans `templates/hl1-as-mod/scripts/`, rejects any anonymous C++ `namespace {` block in first-party headers/sources, and rejects legacy client shortcuts (`gHUD_`, `pEfxAPI::`, `pEventAPI::`, `pTriAPI::`, `Client::`, `Hud::`) in `.as` files, `scripting/client/`, and `cl_dll/client_script_bridge.cpp`.
- **1:1 client scripting API:** Client scripts now use `CHud gHUD` (`gHUD.m_scrinfo`, `gHUD.GetSpriteIndex`, `gHUD.GetSprite`, `gHUD.GetSpriteRect`, `gHUD.DrawHudNumber`, etc.), `SCREENINFO` (5 scalar fields: `iSize`, `iWidth`, `iHeight`, `iFlags`, `iCharHeight`), `cl_enginefunc_t gEngfuncs` (`gEngfuncs.pEfxAPI.*`, `gEngfuncs.pEventAPI.*`, `gEngfuncs.pTriAPI.*`, `gEngfuncs.GetClientTime()`, `gEngfuncs.pfnGetLevelName()`, `gEngfuncs.pfnGetScreenInfo(...)`), `ScreenWidth`/`ScreenHeight` global properties, `UnpackRGB`, `ScaleColors` (using `&out` output parameters to keep safe default AngelScript references), `FillRGBA`, `DrawString`, `ConsolePrint`, `PlaySound`, and `hud.h` constants (`RGB_YELLOWISH`, `RGB_REDISH`, `RGB_GREENISH`, `HIDEHUD_*`, `WEAPON_SUIT`, `FADE_TIME`).
- **AOT archive preparation:** Offline AOT remains available during Stage 13 for regression parity; after Stage 13 publishes to `exp/angelscript-hl1`, that commit will be frozen on `archive/hl1-aot-legacy` before Stage 14 introduces the in-process x86-32 AsmJit JIT and deletes AOT from the active branch.


## Stage 14 Build Notes (Unified AsmJit JIT, Zero AOT)

- Submodules required: `external/angelscript` (`4857f0b48a3122967478417c1270ecef1f4fe590`), `external/asbind20` (`345570625e978efc0fe1a6f1536f9450490708a4`), and `external/asmjit` (`c5e044a02494a0f01c2399940b7cd50e59880d67`, Zlib).
- `cmake/Stage4Jit.cmake` builds static `asmjit` (`ASMJIT_STATIC=ON`, `ASMJIT_NO_AARCH64=ON`, `ASMJIT_NO_FOREIGN=ON`, `ASMJIT_NO_UJIT=ON`), `hl_as_jit`, `stage4_jit_tests`, `stage14_jit_tests`, and `test_feature_jit` (with `TestFeatureJitShim.h` isolated via `$<$<BOOL:$<TARGET_PROPERTY:HL_USE_TFJ_SHIM>>:...>`).
- No offline AOT compiler or `.aot.dll` / `.aot.so` build step exists on the active branch. The legacy AOT toolchain is preserved solely on the frozen `archive/hl1-aot-legacy` branch (`2ae24c82bca76d954e193a180735c3e8909cb336`).
- Presets:
  - Win32: `cmake --preset server-stage4-win32 && cmake --build --preset server-stage4-win32 --config Release`
  - Linux x86 (Docker): `cmake --preset server-stage4-linux-x86 && cmake --build --preset server-stage4-linux-x86`
  - Linux x64 sanitizers (Docker `--security-opt seccomp=unconfined`): `cmake --preset stage4-linux-x64-jit-sanitizers && cmake --build --preset stage4-linux-x64-jit-sanitizers`

## Stage 18. Optional Reversible AngelScript 2.39.0 JIT Patch (`HL_AS_JIT_OPT_PATCH`)

Stage 18 adds `option(HL_AS_JIT_OPT_PATCH "Apply optional AngelScript 2.39.0 JIT optimization patch" OFF)` in `cmake/Stage1Scripting.cmake`. The default remains `OFF`. Both `.patch` files are pinned to LF line endings in `.gitattributes` so fresh Windows clones with `core.autocrlf=true` apply them cleanly.

- **Patch stack and SHA-256:**
  - Base alignment patch (always applied): `cmake/patches/angelscript-2.39.0-alignment.patch` (`0349a90ff398f7b6a16f5754ddd5cbe9f7a807d89ab50fa20cc67e45ca2bb00e`).
  - Optional JIT patch (`HL_AS_JIT_OPT_PATCH=ON` only): `cmake/patches/angelscript-2.39.0-jit-opt.patch` (`b8ba38265b2f4aa184706e504cf707b0dd85e7b1f87fcffc07eda7d16710ce14`, 4,673 bytes).
- **Isolated staging directories:** `_hl_stage_root`, `.stage-complete`, and `external/angelscript-*` build directories are keyed on ordered patch SHA-256s, option state, and header SHA-256:
  - `HL_AS_JIT_OPT_PATCH=OFF`: `external/as-staged/3bfcde7d68ac6930-eb36283ef6ae18fa`
  - `HL_AS_JIT_OPT_PATCH=ON`: `external/as-staged/48befdbc4bd306f4-eb36283ef6ae18fa`
- **A/B build and rollback commands (reused build trees verified `OFF -> ON -> OFF`):**
  ```powershell
  cmake --preset server-stage4-win32 -DHL_AS_JIT_OPT_PATCH=ON
  cmake --build --preset server-stage4-win32 --config Release
  ctest --test-dir build/server-stage4-win32 -C Release --output-on-failure --no-tests=error
  # Rollback:
  cmake --preset server-stage4-win32 -DHL_AS_JIT_OPT_PATCH=OFF
  cmake --build --preset server-stage4-win32 --config Release
  ctest --test-dir build/server-stage4-win32 -C Release --output-on-failure --no-tests=error
  ```
- **New CTest targets registered by `cmake/Stage4Jit.cmake`:**
  - `stage18_diff_fuzzer`: deterministic differential fuzzer (`--count <N>`, `--seed <S>`).
  - `stage18_jit_ceiling_tests`: `AdaptiveAuto` Mode 3 lifecycle/cooldown, isolated infinite-loop watchdog, weak handles/dtor order, IEEE float edge cases, metamorphic/unseen sizes, and `--poll-calib`.
- **GitHub Actions CI:** `.github/workflows/hl1-stage4.yml` adds job `stage4-linux-x64-jit-opt-patch-sanitizers` to verify `HL_AS_JIT_OPT_PATCH=ON` under strict ASan/LSan/UBSan alongside the existing `OFF` job.

## Stage 18.8. Validation Hardening Notes

- `cmake/Stage4Jit.cmake` links `weakref/weakref.cpp` into `stage18_diff_fuzzer` and configures its CTest command as `stage18_diff_fuzzer --self-test --timeout-lane --count 64`.
- `JitOptions` exposes configurable `AdaptiveAuto` guard-miss parameters (`adaptiveGuardMissThreshold=16`, `adaptiveGuardWindowFrames=16`, `adaptiveCooldownFrames=60`) and `JitStats` / `FormatStatus()` add `retired_funcs` and `retired_bytes`.
- Headless Linux HLDS runs require `-nomaster` or `+sv_lan 1` (single-variable isolation across Stage 0, Stage 17, Stage 18, and Stage 18.8 proved omitting both triggers Valve's offline `steamengine.cpp (3319)` teardown assertion on all four binaries).
- Full updated CTest inventory verified across all four platforms (`OFF` and `ON`): `23/23` on `server-stage4-win32`, `26/26` on `stage4-win64-jit`, `23/23` on `server-stage4-linux-x86`, and `26/26` on `stage4-linux-x64-jit-sanitizers`.

## Stage 18.8 Final Review. Observer Target Isolation

To keep shipping binaries and timed benchmarks completely free of execution-observer instrumentation, `cmake/Stage4Jit.cmake` splits the observer build into dedicated static libraries:

- **Production targets (`HL_JIT_TEST_OBSERVER=0`):** `hl_as_jit`, `hl_script_runtime`, `hl_client_script_runtime`, `hl_script_bridge`, `hl.dll`/`hl.so`, `client.dll`/`client.so`, `stage17_stress_bench`, `stage18_diff_fuzzer_prod`, and `test_feature_jit`.
- **Observer-only test targets (`HL_JIT_TEST_OBSERVER=1`):** `hl_as_jit_obs` (adds `scripting/jit/JitExecObserver.cpp`), `hl_script_core_obs`, `stage18_diff_fuzzer`, and `stage18_jit_ceiling_tests`.
- **New CTest target:** `stage18_diff_fuzzer_prod_parity` (via `cmake/RunFuzzerProdParity.cmake`) runs `stage18_diff_fuzzer` to generate a verified manifest and trace file, then runs `stage18_diff_fuzzer_prod --compare-traces` to verify observer-vs-production semantic parity.
- **Linker maps:** MSVC (`/MAP`) and GNU ld (`-Wl,-Map=...`) emit `.map` files for `stage18_diff_fuzzer`, `stage18_jit_ceiling_tests`, `stage18_diff_fuzzer_prod`, and `stage17_stress_bench` so zero cross-linking is auditable on every build.
- **Standalone manifest verifier:** `tools/verify_fuzz_manifest.py` independently recomputes structural canonicalization, SHA-256 corpus digests, `eventSeq`, and per-mode `expectedContracts` (`FORBIDDEN`, `ALLOWED`, `REQUIRED`) from exported JSONL manifests.
- **Observer path-evidence CLI:** `stage18_diff_fuzzer` accepts `--path-evidence <jsonl>` to record `{caseIndex, family, subcase, transform, mode, expected, observed}` per invocation, and reports M3 `/bail/demote` counters in `--coverage-report`. Production `stage18_diff_fuzzer_prod` and all shipping/benchmark targets remain built with `HL_JIT_TEST_OBSERVER=0`.
- **Dynamic CTest inventory:** With `stage18_diff_fuzzer_prod_parity` added, the registered inventory grows by `+1` over the historical `23/26/23/26` counts (`24` on `server-stage4-win32`/`server-stage4-linux-x86`, `27` on `stage4-win64-jit`/`stage4-linux-x64-jit-sanitizers`). Always verify all registered tests by name.
