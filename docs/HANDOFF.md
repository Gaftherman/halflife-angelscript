# Seguimiento y entrega

El checkout de trabajo está en `E:\Proyecto PavoTeam\halflife-angelscript`. Los documentos que se aprobaron en `E:\Proyecto Half-Life - Angelscript\docs` se incorporaron a este checkout para ejecutar la Etapa 0. El plan, el build y las pruebas se detallan en [PLAN.md](PLAN.md), [BUILD.md](BUILD.md) y [TESTING.md](TESTING.md).

## Identidad y referencias

| Elemento | Valor |
| --- | --- |
| Fork y destino | [Gaftherman/halflife-angelscript](https://github.com/Gaftherman/halflife-angelscript) |
| Upstream | [ValveSoftware/halflife](https://github.com/ValveSoftware/halflife) |
| Base | `b1b5cf5892918535619b2937bb927e46cb097ba1` |
| Rama de integración | `exp/angelscript-hl1` |
| Primer cambio | `feat/hl1-stage0-baseline` |
| Mod y opción de lanzamiento | `half-life-angelscript`, `-game half-life-angelscript` |
| Referencia de solo lectura | `PavoTeam/limitlesspotential-sdk`, `feature/pavoscript-implementation-incomplete`, `ef92acf43a1d942a3091a4945438c097ad7b8da1` |
| Referencia de solo lectura | PavoScript, H1-02 (`14c60da5dc89de9f246b871519588ffab4e22a5a`) |

## Roles y traspaso

| Rol | Sesión y entregable |
| --- | --- |
| Revisor de diseño | `agy --model gemini-4-neon-high` en chat independiente. Cuestiona decisiones de build, ABI, ciclo de vida y despacho con fuentes, riesgos y un caso que invalide la propuesta. |
| Implementador | `agy --model gemini-helium-high` para C++, CMake y CI, y `gemini-helium-medium` cuando baste para documentación o inventario acotado. Devuelve diffs, SHA y puntos que verificar. |
| Verificador | Otro chat nuevo de `agy --model gemini-helium-high`, con candidato, comandos, entorno y criterios, en checkout o snapshot y builds propios. Ejecuta las pruebas sin historial del implementador y devuelve logs y diagnósticos con el código intacto. |
| Coordinador | Define el orden, revisa diffs y evidencia, devuelve fallos al implementador y envía el candidato corregido al verificador. Integra y publica dentro del alcance autorizado. |

En cada traspaso al verificador incluir base y SHA candidato, URL o ruta del snapshot, estado esperado del árbol, submódulos o pins, comandos, perfiles, fixtures, herramientas y criterios de [TESTING.md](TESTING.md). Si hay un fallo, el diagnóstico debe incluir el comando exacto, código de salida, primer síntoma, entorno y log. Documentar con qué SHA se acreditó cada resultado al cerrar.

Abrir una rama por entrega según el acuerdo de la etapa. Mantener la historia compartida y `master`. Usar commits sencillos, descriptivos y sin coautores. La Etapa 0 se entrega en `exp/angelscript-hl1` tras su validación y se comprueba el resultado del push. Las siguientes publicaciones se acuerdan al revisar los cierres.

## Registro de decisiones

| Tema | Estado y criterio |
| --- | --- |
| Perfiles de Valve | v142 `/MT` Win32 y scout Linux x86 son las referencias. La consulta local no encontró v142 registrado. Si se necesita un sustituto, registrar motivo y evidencia de carga del perfil elegido. |
| Perfil C++20 | Seleccionar tras la prueba temprana de asbind20 en ambos x86. Registrar toolchain y dependencias de carga. La matriz upstream de asbind20 no acredita el perfil Linux x86 del proyecto. |
| Carga | Acreditar que el proceso mapeó el módulo del mod con la ruta y hash esperados. El smoke externo y la compilación CI se vinculan al SHA efectivo. |
| Alcance de scripting | Etapa 1 soporta pruebas independientes del motor. Etapa 2 lo conecta al servidor. Etapa 3 valida el despacho de entidades generado. |
| Original del zombi | Propuesta de piloto. El original se invoca una vez por evento y su resultado se conserva si el override falla después. Retirar callbacks al desactivar el módulo. |
| Extensiones de Etapa 4 | VPK, módulos por paquete, cliente y plantillas se evalúan por separado. JIT x64 requiere evidencia del intérprete. AOT x86, si se abre, exige paridad y ABI propias. |

## Estado al preparar el plan

| Etapa | Estado de ejecución | Pendiente inmediato |
| --- | --- | --- |
| 0 | En ejecución | Builds y smokes Win32 y Linux acreditados para baseline (`b1b5cf58...`) y candidato CMake (`5658f288...`). Falta verificar el SHA consolidado, publicar al remoto y validar CI. |
| 1 | Sin iniciar | Baseline aceptado y decisión de inicio. |
| 2 | Sin iniciar | Suite y ABI x86 de la Etapa 1 aceptadas. |
| 3 | Sin iniciar | Ciclo de vida y contratos del runtime aceptados. |
| 4 | Sin iniciar | Validación en hosts del runtime y del despacho generado. |

Se observó que `master` del fork apunta a la base indicada y GitHub Actions está habilitado. Se clonó el fork, se añadió upstream y se crearon las dos ramas locales desde la base. El checkout aislado del verificador apunta al mismo SHA. En Windows, 16 `.dsp` de Valve aparecían modificados inmediatamente después del clone. Se comprobó que cada archivo coincidía byte a byte con su blob y se excluyó su normalización en `.git/info/attributes` de ambos checkouts. No hizo falta cambiar los archivos ni los atributos versionados. Se localizaron Half-Life en Steam, Docker en modo Linux x86_64 y los modelos `agy` solicitados. Se verificaron los pins de AngelScript y asbind20 en sus repositorios. Quedan por acreditar toolchains y hosts x86 con las pruebas del plan.

## Referencia Valve de la Etapa 0

El verificador trabajó sobre `b1b5cf5892918535619b2937bb927e46cb097ba1` en `halflife-angelscript-stage0-verify`. La evidencia está en `E:\Proyecto PavoTeam\halflife-angelscript-stage0-evidence\baseline`.

- **Win32.** VS 2022 17.14, MSVC 14.44.35207 (`v143`), SDK 10.0.26100.0 y `/MT` (sin `v142` ni ATL/MFC en el host). `hl.dll` (`1,202,176` B, SHA-256 `29448c16be960c1abe406de1e30360afece47228cc928781cf50a98473e33f20`, `KERNEL32.dll`, `489` exports) y `client.dll` (`819,200` B, SHA-256 `9cdcce4a330dcf9620aab754746008c112df9508e8633060b734b8820ff3a6e8`, `640` exports). Smokes PASS en HLDS (PID `19336`, `crossfire` CRC `1997150937`, marcador `STAGE0_MAP_LOADED_639335834808244232`) y Steam `hl.exe` (PID `30292`, ambas DLL mapeadas y verificadas).
- **Linux.** Build en `scout` (`sha256:d721294557004228c91057292a61d108d9192aca0cd2623792b065e05c0babc7`, gcc/g++ 5.4.1) extrayendo un `git archive` dentro del contenedor (`make -C linux -j4 CREATE_OUTPUT_DIRS=1 hl hl_cdll`; CRLF normalizado solo en el helper efímero de post-build). `hl.so` (`7,611,382` B, SHA-256 `77f728eaa982890cf0d0c57c7a52c7b176de8a3b8d6edfe15160cde8b2e4d773`, `NEEDED: libgcc_s.so.1, libc.so.6`, máx. `GLIBC_2.4` / `GCC_3.0`) y `client.so` (`4,303,315` B, SHA-256 `913466e2b08925c9abb5c21df1c05953cbc51deb2fc7b9cbc28172359dbb1323`). Smoke HLDS app 90 (`buildid 15961496`) PASS en `pavoteam/h0-build:ubuntu24.04-libc-i386` (`sha256:2adee33a9343819ee6839f767ef16ff0cc0a4042a32197cab7b5518341226d32`, `Ubuntu GLIBC 2.39-0ubuntu8.13`) sobre volumen nativo `hl-as-stage0-hlds-runtime`: PID `18`, `/native/hlds-linux/half-life-angelscript/dlls/hl.so` mapeado con SHA-256 coincidente, marcador `STAGE0_MAP_LOADED_1797989405_7` y `Started map "crossfire" (CRC "1997150937")` (`baseline/logs/hlds-linux-valve-proof.log`).

## Candidato CMake de la Etapa 0 (`5658f288a357bab2f82b00868d4aca33c33cfbd4`)

Los resultados y hashes siguientes pertenecen exclusivamente al commit de build `5658f288a357bab2f82b00868d4aca33c33cfbd4` (no deben atribuirse al futuro SHA consolidado de documentación). Evidencia en `E:\Proyecto PavoTeam\halflife-angelscript-stage0-evidence\candidate`.

- **Win32 CMake (`win32-release`).** MSVC `19.44.35230.0`, CMake `3.31.6-msvc6`, SDK `10.0.26100.0`, `/MT`. `hl.dll` (`1,177,088` B, SHA-256 `8433862a212f11630b707b2e0c8da122ce7d31559f5e56b32fdc5c34011fbfa3`, PE32 x86, `KERNEL32.dll`, `489` funciones / `489` nombres, `windows-exports-diff.txt` = `0` bytes vs Valve). Base Ninja: `102` entradas (`logs/compile_commands.json`). Smokes PASS en HLDS (PID `12592`, `Loading map "crossfire"`, marcador `STAGE0_MAP_LOADED_639335841190428086`) y Steam `hl.exe` (PID `36884`, `client.dll` Valve `9cdcce4a330dcf9620aab754746008c112df9508e8633060b734b8820ff3a6e8` + `hl.dll` CMake `8433862a...`, mismo marcador).
- **Linux CMake (`scout`).** ELF32 i386, `hl.so` (`7,552,445` B, SHA-256 `f7d634f8f13778248c8327ae4e16897b400dba9c284942e9d79168812d44da82`, `SONAME: hl.so`, `NEEDED: libstdc++.so.6, libm.so.6, libgcc_s.so.1, libc.so.6`, máx. `GLIBC_2.4` / `GLIBCXX_3.4` / `CXXABI_1.3.8` / `GCC_3.0`, `501` líneas de exports, `linux-exports-diff.txt` = `0` bytes vs Valve). Base Ninja: `103` entradas (`logs/compile_commands-linux.json`, incluye `dlls/vehicle.cpp`). Smoke HLDS app 90 (`buildid 15961496`) PASS en el mismo runtime Ubuntu 24.04 y volumen nativo `hl-as-stage0-hlds-runtime`: PID `15`, `/native/hlds-linux/half-life-angelscript/dlls/hl.so` mapeado con SHA-256 coincidente, marcador `STAGE0_MAP_LOADED_1797989430_7` y `Started map "crossfire" (CRC "1997150937")` (`candidate/logs/hlds-linux-cmake-proof.log`).
- **Perfiles Linux HLDS descartados.** Se conservaron los fallos previos en `baseline/logs/hlds-linux-scout-failed.log` (`clock_gettime` en `scout`) y en los intentos sobre bind-mount Windows (`_stat` sobre `liblist.gam`, reflejados todavía en `STATUS.md`/`manifest.json` antes de repetir en volumen nativo; ver detalles en [BUILD.md](BUILD.md)).
- **Pendiente para cerrar Etapa 0.** Solo faltan la verificación del SHA documental consolidado, la publicación al remoto y el CI correspondiente. El coordinador realizará el commit documental, verificará esa revisión y completará el cierre en el manifiesto externo para evitar autorreferencia.

## Registro por candidato

Completar para cada intento que deba quedar como evidencia, incluido un intento bloqueado.

| Campo | Valor a registrar |
| --- | --- |
| Identidad | Etapa, fecha UTC, rama y SHAs base, candidato, verificado y remoto |
| Build | Archivos creados/modificados, directorios, presets y comandos efectivos por plataforma |
| Entorno | Toolchains, digests Docker, SDK, versiones o ramas Steam/HLDS y mapa publicado o usado en la prueba |
| Binarios | Enlace a artefacto, formato, arquitectura, exports relevantes, dependencias, SHA-256 y módulo mapeado |
| Pruebas | IDs del protocolo, resultados, matriz de plataformas, logs por corrida y registro CTest si aplica |
| CI | URL de la ejecución, evento, SHA efectivo, estado y artefactos |
| Estado | Aceptado, bloqueado o pendiente, con paso exacto, diagnóstico, responsable y siguiente revisión |
| Decisiones | Cambio aprobado, motivo, alternativas descartadas, evidencia y efecto sobre etapas siguientes |

## Cierre y entrega final

1. Por etapa, revisar cada criterio de aceptación sobre el mismo candidato y registrar el estado de las pruebas aplicables. Distinguir evidencia pendiente, bloqueada y obtenida. Revisar el diff y los archivos protegidos.
2. En Etapa 0, entregar URL de rama, commit base y candidato, SHA remoto, archivos creados o modificados, comandos, formato y SHA-256 de DLL/SO, logs por plataforma, resultado CI y pasos concretos para abrir el mod desde Steam. Un bloqueo de plataforma deja la etapa abierta y se conserva el log en el paso exacto que falló.
3. En cada etapa siguiente, registrar las versiones de dependencias y las decisiones nuevas. Llevar al próximo candidato la matriz que deba seguir pasando, incluyendo la carga de HLDS y el modo stock.
4. Para la entrega final, incluir el candidato Game/Mod, licencias, artefactos verificables, pasos de instalación y vuelta al candidato anterior, guía de scripting y diagnóstico, resultados de CI y pruebas y decisiones fundamentadas de Etapa 4. Comprobar que los enlaces pertenecen al SHA final, que se puede reconstruir con las instrucciones y que el estado de cada etapa se puede leer sin este chat.
