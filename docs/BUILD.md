# Compilación y despliegue

Este documento describe los perfiles y comandos previstos. Las rutas concretas de salida, versiones de herramientas, digests y comandos ejecutados se completan después de verificarlos en cada plataforma. Los artefactos viven en directorios externos o ignorados y se identifican por SHA de código, perfil y plataforma.

## Preparación común

- Partir del SHA base `b1b5cf5892918535619b2937bb927e46cb097ba1` para la referencia y de un SHA completo e inmutable para cada candidato. Registrar `git rev-parse HEAD`, estado del árbol, remotos, revisión de dependencias, herramienta de build y argumentos reales.
- Mantener directorios de fuente, build y despliegue distintos para implementador y verificador. Preparar rutas diferentes para Valve, CMake y los perfiles con sanitizadores. Guardar logs, binarios y manifiestos fuera del directorio de fuentes.
- Mantener las rutas de Valve. Para un perfil alternativo, conservar la justificación, comparar opciones de ABI y confirmar la carga en el host real correspondiente. El compilador que genere el binario y el entorno que lo cargue se registran por separado.

## Etapa 0. Matriz de build y arranque

| Ruta | Plataforma | Perfil | Salida esperada |
| --- | --- | --- | --- |
| Valve | Win32 | `Release\|Win32`, v143 y `/MT` (v142 y MFC ausentes localmente; MSVC 14.44, SDK 10.0.26100.0) | `hl.dll` y `client.dll`, ambos PE32 x86 |
| Valve | Docker Linux x86 | Steam Runtime scout (`sha256:d7212945...`), `gcc-5`/`g++-5` `-m32` | `hl.so` y `client.so`, ambos ELF32 i386 |
| CMake | Win32 | Preset `win32-release` (VS 2022, `Win32`, `v143`, `/MT`, `dlls/hl.def`) | `build/win32-release/Release/hl.dll` PE32 x86 |
| CMake | Docker Linux x86 (scout) | CMake 3.18.4, Ninja 1.8.2, `-S`/`-B` y `cmake/toolchain-linux-x86-scout.cmake` | `hl.so` ELF32 i386 (sin prefijo `lib`) y `hl.so_map.txt` |
| CMake | Linux x86 (CMake moderno >= 3.21) | Preset `linux-x86-release` (`Ninja`, `cmake/toolchain-linux-x86.cmake`) | `build/linux-x86-release/hl.so` ELF32 i386 |
| Análisis | Ninja | Preset `analysis-ninja` (`CMAKE_EXPORT_COMPILE_COMMANDS=ON`) o `-S`/`-B` en scout | `compile_commands.json` en el árbol de build ignorado por Git |
| Host HLDS Linux | Docker Linux x86 | `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a...`), volumen nativo `hl-as-stage0-hlds-runtime` | Carga HLDS app 90 (`buildid 15961496`) con `+map crossfire` |

La imagen oficial scout fijada por digest es:

`registry.gitlab.steamos.cloud/steamrt/scout/sdk@sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7`

Incluye CMake 3.18.4, Ninja 1.8.2, `gcc-5`, `g++-5` y EGLIBC 2.15. Como CMake 3.18.4 no soporta `CMakePresets.json`, dentro de scout se invoca siempre con `-S`/`-B` y el toolchain explícito. En `CMakeLists.txt`, los archivos `pm_shared/*.c` siguen compilándose como C (igual que `hldll.vcxproj` y `linux/Makefile.hldll`), y `dlls/vehicle.cpp` se añade solo en Linux para reflejar `linux/Makefile.hldll`. C++20 queda reservado para futuros targets de scripting en Etapa 1+ sin añadir targets vacíos ni elevar globalmente el estándar heredado.

1. **Referencia Valve en Windows (PowerShell 5.1, rutas con espacios)**: `v142` y MFC no están disponibles en el host local; el baseline Win32 pasó con `v143`, `/MT`, MSVC 14.44 y Windows SDK `10.0.26100.0`. En Developer PowerShell:

   ```powershell
   $repo = "E:\Proyecto PavoTeam\halflife-angelscript"
   $sln = Join-Path $repo "projects\vs2019\projects.sln"
   & msbuild $sln /m /p:Configuration=Release /p:Platform=Win32 /p:PlatformToolset=v143 /p:RuntimeLibrary=MultiThreaded
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   Para un host que sí tenga `v142`, sustituir `v143` por `v142`. Confirmar `hldll` y `hl_cdll`, `Win32` y `MultiThreaded` en la salida. [Proyectos de Valve](https://github.com/ValveSoftware/halflife/tree/b1b5cf5892918535619b2937bb927e46cb097ba1/projects/vs2019)

2. **Referencia Valve en Linux scout**: en Windows no se debe extraer el tar en NTFS y luego hacer bind-mount para compilar la referencia, porque NTFS pierde symlinks (`linux/libSDL2.so`) y permisos ejecutables (`gendbg.sh`). Exportar el tar con `core.autocrlf=false` y extraerlo dentro del sistema de archivos Linux del contenedor con `tar -xf`:

   ```powershell
   $repo = "E:\Proyecto PavoTeam\halflife-angelscript"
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

   El build verificado normalizó CRLF únicamente en el helper efímero de post-build cuando el archive anterior lo arrastró; usar `make -C linux -j4 CREATE_OUTPUT_DIRS=1 hl hl_cdll` desde la raíz extraída. Registrar la plataforma Docker y el formato real de los ELF. [Makefile de Valve](https://github.com/ValveSoftware/halflife/blob/b1b5cf5892918535619b2937bb927e46cb097ba1/linux/Makefile)

3. **Servidor CMake en Win32 (VS 2022, v143, `/MT`)**: en PowerShell 5.1 con rutas con espacios:

   ```powershell
   $repo = "E:\Proyecto PavoTeam\halflife-angelscript"
   & cmake -S $repo --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   & cmake --build (Join-Path $repo "build\win32-release") --config Release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   O bien posicionado dentro del repositorio:

   ```powershell
   Set-Location -LiteralPath "E:\Proyecto PavoTeam\halflife-angelscript"
   & cmake --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   & cmake --build --preset win32-release
   if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
   ```

   Salida esperada: `build\win32-release\Release\hl.dll` (exporta `GiveFnptrsToDll @1` vía `dlls/hl.def` y conserva `.data READ WRITE`). [Runtime MSVC en CMake](https://cmake.org/cmake/help/latest/prop_tgt/MSVC_RUNTIME_LIBRARY.html)

4. **Servidor CMake en Linux scout (CMake 3.18.4, Ninja, `-m32`)**: el toolchain `cmake/toolchain-linux-x86-scout.cmake` fija `gcc-5`, `g++-5` y `-m32` en `CMAKE_*_FLAGS_INIT` para detección, compilación y enlace. En Docker se puede hacer bind-mount en solo lectura de un árbol Linux cuyos symlinks ya sean correctos, o extraer un tar generado con `git -c core.autocrlf=false archive` dentro del contenedor. Ejemplo desde PowerShell 5.1 con mount read-only (ajustando `$srcDir` y `$buildDir`):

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

   Si se parte de un tar en Windows en vez de un árbol Linux con symlinks intactos, montar solo el tar en `/archive:ro` y extraerlo con `tar -xf /archive/hl1-src.tar -C /work/src` antes de ejecutar `cmake -S /work/src -B /build -G Ninja ...`. En Linux nativo (o CI `ubuntu-latest`), usar `--user "$(id -u):$(id -g)" -e HOME=/tmp` con los mismos argumentos de `cmake`. Salida esperada: `hl.so` (sin prefijo `lib`) y `hl.so_map.txt`.

5. **Servidor CMake en Linux con CMake moderno (>= 3.21)**:

   ```bash
   cmake --preset linux-x86-release
   cmake --build --preset linux-x86-release
   ```

   Usa `cmake/toolchain-linux-x86.cmake` (`-m32` para detección, compilación y enlace, `gcc`/`g++` o `CC`/`CXX` del entorno). Para forzar `gcc-5`/`g++-5` con CMake moderno, añadir `-DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-x86-scout.cmake`.

6. **Base de análisis (`compile_commands.json`) y clangd**: `build/` está ignorado en `.gitignore` y el preset `analysis-ninja` usa `Ninja` con `CMAKE_EXPORT_COMPILE_COMMANDS=ON` para emitir las unidades reales del servidor (102 en Win32, 103 en Linux con `dlls/vehicle.cpp`). [Exportación de comandos en CMake](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html)

   - Windows (en Developer PowerShell x86, para que `cl.exe` apunte a 32 bits):

     ```powershell
     Set-Location -LiteralPath "E:\Proyecto PavoTeam\halflife-angelscript"
     & cmake --preset analysis-ninja
     if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
     ```

     El archivo queda en `build\analysis-ninja\compile_commands.json`. No hace falta enlazar para generar la base.

   - Linux moderno:

     ```bash
     cmake --preset analysis-ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-linux-x86.cmake
     ```

   - Linux scout (CMake 3.18.4, sin `--preset`):

     ```bash
     cmake -S /src -B /build-analysis -G Ninja \
       -DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchain-linux-x86-scout.cmake \
       -DCMAKE_BUILD_TYPE=Release \
       -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
     ```

   - Lectura con `clangd` (sin versionar `.clangd` ni `compile_commands.json`):

     ```powershell
     & clangd --compile-commands-dir="E:\Proyecto PavoTeam\halflife-angelscript\build\analysis-ninja" --check="E:\Proyecto PavoTeam\halflife-angelscript\dlls\zombie.cpp"
     ```

     En editores LSP, pasar `--compile-commands-dir=<directorio-build>` en los argumentos de `clangd` (o crear un `.clangd` local ignorado por Git apuntando a `CompilationDatabase: build/analysis-ninja`). Comprobar que entradas como `dlls/zombie.cpp` y `pm_shared/pm_shared.c` contienen los `-I`/`/I`, macros y opciones reales del target `hl`.

7. **Despliegue y arranque del mod**: preparar `<instalación>/half-life-angelscript` con `liblist.gam` y sus rutas de módulo verificadas, incluyendo la DLL/SO del servidor y el cliente de referencia donde corresponda. Usar contenido de una instalación legítima para el smoke. En Windows, arrancar HLDS con `"<ruta-hlds>\hlds.exe" -console -game half-life-angelscript +map crossfire` y Steam con `-game half-life-angelscript`, registrando rama, versión, PID y módulo mapeado.

   En Linux, mantener `scout` (EGLIBC 2.15) únicamente para **compilar** y usar un runtime moderno separado para ejecutar HLDS app 90 (`buildid 15961496`):

   - `scout` falló al cargar `engine_i486.so` por `undefined symbol: clock_gettime`.
   - Ubuntu 24.04 (`glibc 2.39` i386) sobre bind-mount Windows falló en `_stat` sobre `half-life-angelscript/liblist.gam`.
   - Imagen local verificada para runtime: `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32`), con `Ubuntu GLIBC 2.39-0ubuntu8.13`, `libc6:i386`, `libstdc++6:i386`, etc.

   Copiar la instalación HLDS app 90 (`buildid 15961496`) al subdirectorio `/native/hlds-linux` del volumen nativo Docker `hl-as-stage0-hlds-runtime` (el volumen se monta en `/native`, no en `/native/hlds-linux`), desplegar `hl.so` en `/native/hlds-linux/half-life-angelscript/dlls/hl.so` y ejecutar con `--network none`, `LD_LIBRARY_PATH` y los argumentos comprobados en `baseline/scripts/smoke_linux.ps1` y `smoke_linux.sh`:

   ```powershell
   $runtimeImage = "sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32"
   $soDir = "E:\Proyecto PavoTeam\halflife-angelscript-stage0-evidence\candidate\build\linux"
   $smokeHome = "E:\Proyecto PavoTeam\halflife-angelscript-stage0-evidence\candidate\hosts\smoke-home"
   & docker run --rm --init --network none `
     --mount "type=volume,source=hl-as-stage0-hlds-runtime,target=/native" `
     --mount "type=bind,source=$soDir,target=/artifact,readonly" `
     --mount "type=bind,source=$smokeHome,target=/smoke-home" `
     $runtimeImage `
     sh -eu -c 'host=/native/hlds-linux; mod="$host/half-life-angelscript"; module="$mod/dlls/hl.so"; cp /artifact/hl.so "$module"; sha256sum /artifact/hl.so "$module"; file "$host/hlds_linux" "$module"; export HOME=/smoke-home; cd "$host"; export LD_LIBRARY_PATH="$host:$host/linux32:$HOME/.steam/sdk32${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; ./hlds_linux -console -nobreakpad -insecure -nomaster -game half-life-angelscript -port 27190 +sv_lan 1 +log on +map crossfire +status'
   ```

   Con el proceso activo dentro del contenedor, capturar el PID de `hlds_linux`, filtrar `/native/hlds-linux/half-life-angelscript/dlls/hl.so` en `/proc/<pid>/maps` (entorno del proceso en el contenedor) y comprobar la línea `Started map "crossfire"` en la salida del servidor.

8. **CI en GitHub Actions**: el workflow `.github/workflows/hl1-build.yml` se dispara en `push` y `pull_request` hacia `exp/angelscript-hl1`. El job `win32-cmake-release` usa `windows-2022` con `cmake --preset win32-release` y `cmake --build --preset win32-release`. El job `linux-x86-scout-release` corre en `ubuntu-latest` e invoca `docker run` sobre la imagen scout fijada por digest (para no ejecutar Actions Node 20 dentro de EGLIBC 2.15), con los mismos comandos `cmake -S /src -B /build -G Ninja ...`. Ambos jobs retienen `manifest.txt` (SHA efectivo), `tools.txt`, `build.log`, reportes de formato/dependencias, `hashes.sha256` y el binario generado incluso al fallar cuando exista. Si se prueba un binario de CI en HLDS, usar el ID de ejecución y cotejar el SHA-256 del artefacto descargado y el desplegado.

## Etapa 1. Motor de scripts y runners CTest

- `external/angelscript` usa `anjo76/angelscript@4857f0b48a3122967478417c1270ecef1f4fe590` y `external/asbind20` usa `HenryAWE/asbind20@345570625e978efc0fe1a6f1536f9450490708a4`. El core se construye estático una vez por perfil. Sus consumidores y addons usan headers, opciones y runtime coherentes. asbind20 pide C++20 y un paquete compatible de AngelScript. Resolver la integración a los targets del pin local. [CMake de asbind20](https://github.com/HenryAWE/asbind20/blob/345570625e978efc0fe1a6f1536f9450490708a4/CMakeLists.txt)
- Hacer un build temprano de asbind20 en Win32 y Linux x86 para elegir los perfiles C++20. Mantener gcc-5/scout disponible para el baseline de Valve. En Linux comparar `readelf -V` y `ldd` entre candidato y entorno de HLDS. En Windows contrastar arquitectura, imports, CRT y convenciones con el perfil de carga.
- Preparar los ejecutables `script_smoke` y `test_feature` con nombres finales documentados. Copiar `sdk/tests/test_feature/bin` del pin con sus scripts y nombres completos, incluido el fichero no ASCII. Dar a cada ejecución un directorio de trabajo escribible y aislado. El CMake upstream de `test_feature` fija su salida en `bin` y construye el core, por lo que la integración debe redirigir la salida y reutilizar el core ya configurado. [Runner oficial](https://github.com/anjo76/angelscript/blob/4857f0b48a3122967478417c1270ecef1f4fe590/sdk/tests/test_feature/projects/cmake/CMakeLists.txt)
- Proponer presets de pruebas Release x86 para Windows y Linux y un preset `linux-x64-sanitizers` en Docker. Para el último, instrumentar core, addons y ejecutables con ASan y UBSan, activar detección de fugas y usar salida con error ante hallazgo. Marcar el caso upstream que falle y su entorno. Comando común `ctest --test-dir <directorio-build> -C Release --output-on-failure --no-tests=error`, con la configuración del preset sanitizado cuando corresponda.

## Etapas 2 y 3. Runtime y generación

1. Enlazar runtime, core y addons a la DLL de servidor experimental de ambos x86. Mantener el build de referencia y la selección de scripting deshabilitado para comparar paridad. Examinar exports, arquitectura y dependencias de la DLL final antes de desplegar.
2. Conservar el mismo procedimiento de arranque por plataforma. Añadir instalación de fixtures de dos mapas, scripts, plugins y configuración del runtime en el mod de pruebas. Los scripts/fixtures de aceptación quedan separados de la configuración distribuida. Registrar rutas y la forma definitiva de habilitar, deshabilitar y descargar scripting.
3. Para el generador, usar las órdenes de compilación de las unidades reales y una versión de Clang registrada. Declarar dependencias de manifiesto y fuentes en el build. Escribir fuentes copiadas/instrumentadas, bases de script y metadatos solo en el directorio de build. El target piloto elige su fuente generada en lugar de compilar también la unidad original.
4. Compilar el piloto con rutas de include y definiciones equivalentes a Valve. Asegurar que el test de enlace descubre símbolos duplicados y que el target de referencia sigue compilando el `zombie.cpp` original. Comparar la salida de dos generaciones limpias y una regeneración incremental.

## Etapa 4. Ensamblado y variantes

- Preparar un paquete Game/Mod reproducible con archivos propios del proyecto, licencias, SHA, hashes, metadatos del perfil y pasos de instalación y retirada. Mantener assets stock suministrados por Steam fuera del artefacto.
- Mantener los prototipos VPK, módulo por paquete, cliente, plantilla, JIT x64 y AOT x86 en builds o configuraciones distinguibles. Para cada prototipo promovido, fijar perfil, versión, entradas, comandos y diferencias con el candidato Game/Mod. Un prototipo JIT x64 usa un host x64 apto y AOT x86 genera artefactos para cada ABI x86 que se evalúe.
