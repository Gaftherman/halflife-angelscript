# Validación por etapa

Cada caso se ejecuta sobre un SHA completo y en el perfil que indica la matriz. El verificador trabaja en una sesión y un checkout o snapshot independientes y entrega resultados con el código intacto. Cualquier corrección crea un candidato nuevo y se repiten las pruebas afectadas y las de cierre del candidato. Los comandos parametrizados se reemplazan por los comandos ejecutados en el registro de evidencia.

## Evidencia común

El manifiesto de cada corrida contiene SHA de fuente y dependencias, plataforma y arquitectura, versiones de toolchain, imágenes Docker, versión del host, preset, comandos, resultado y enlaces a logs y artefactos. Para cada binario guardar nombre, ruta, formato y SHA-256. Los hashes identifican el artefacto de una corrida. Las compilaciones independientes se verifican cada una con sus propios hashes.

En Windows, usar `dumpbin /headers`, `/dependents` y `/exports` según el caso y `Get-FileHash -Algorithm SHA256 -LiteralPath "<ruta-binario>"` (citando rutas con espacios en PowerShell 5.1). En Linux, usar `file`, `readelf -h -d -V`, `nm -D` según el caso, `ldd` en el entorno de carga correspondiente (`scout` para revisar la ABI de compilación; `pavoteam/h0-build:ubuntu24.04-libc-i386` para la carga real de HLDS app 90 `buildid 15961496`) y `sha256sum`. HLDS y Steam se verifican con el PID, la ruta del módulo mapeado y el hash del archivo desplegado. En Linux se inspecciona `/proc/<pid>/maps` desde el entorno del proceso dentro del contenedor (con el volumen `hl-as-stage0-hlds-runtime` montado en `/native` y `hlds_linux` en `/native/hlds-linux`). Un log de mapa cargado es evidencia complementaria al módulo correcto.

## Etapa 0. Baseline de Valve y servidor CMake

| Caso | Ejecución | Aceptación |
| --- | --- | --- |
| 0A · Referencia Valve | Compilar cliente y servidor en Win32 (`v143 /MT`, ausencia local de `v142` y MFC) y scout x86 desde snapshot `git archive` extraído dentro del contenedor. Desplegar el mod en Windows y en el volumen nativo Linux (`hl-as-stage0-hlds-runtime`) con `+map crossfire`. Lanzar el mod también desde Steam en Windows. | Cuatro binarios PE32/ELF32 identificados, dependencias reconocidas en sus hosts, DLL/SO correctos mapeados en ambos HLDS y arranque desde Steam acreditado con nombre de mod y mapa. Acreditado para `b1b5cf5892918535619b2937bb927e46cb097ba1`. |
| 0B · Servidor CMake | Compilar con `win32-release` en Windows, `-S`/`-B` Ninja con `cmake/toolchain-linux-x86-scout.cmake` en scout y verificar `linux-x86-release` si hay CMake moderno. Comparar exports y dependencias con la referencia. Repetir HLDS Win32, HLDS Linux en volumen nativo y Steam en Windows con el cliente Valve. Inspeccionar `compile_commands.json` de `analysis-ninja`. | Misma capacidad de carga y mapa en ambos hosts, binarios CMake identificados por ruta y hash en los procesos, unidades reales (102 en Win32, 103 en Linux con `dlls/vehicle.cpp`) y paridad de exports (`489`/`501`, diff `0` bytes). Acreditado para `5658f288a357bab2f82b00868d4aca33c33cfbd4`; no se atribuye automáticamente al futuro SHA documental consolidado. |
| 0C · Integración y CI | Revisar ramas, candidato consolidado, artefactos, logs y el SHA efectivo de `.github/workflows/hl1-build.yml`. Verificar el remoto y el resultado del push final. | SHA probado y publicado coinciden, CI verde del SHA publicado y evidencia de carga para las dos plataformas. Pendiente de ejecución sobre el SHA consolidado. |

En Etapa 0 **no existe suite CTest todavía** (`ctest` no aplica y ningún job de CI debe presentarse como suite de pruebas). Los perfiles alternativos necesitan el mismo resultado en el host real. Como los runners alojados de GitHub Actions carecen de HLDS y assets de Steam, enlazar la evidencia externa del verificador así:

1. Tomar `effective_head_sha`, `github_sha` y `pr_head_sha` (si aplica) del archivo `manifest.txt` en los artefactos `win32-cmake-release` y `linux-x86-scout-release`.
2. Verificar que el verificador corrió HLDS/Steam sobre exactamente ese mismo commit (`effective_head_sha` en `push`, o el commit probado del PR distinguido explícitamente del merge temporal).
3. Registrar en `docs/HANDOFF.md` la URL de la ejecución de CI, el tipo de evento (`push` o `pull_request`), el `SHA-256` de los binarios CI (`hashes.sha256`), el `SHA-256` de los binarios probados en HLDS y el enlace o ruta de los logs externos del verificador.

## Etapa 1. Smoke, ABI y sanitizadores

| Caso | Ejecución | Aceptación |
| --- | --- | --- |
| 1A · Inicialización y addons | Ejecutar `scripts/test.as` desde el runner dedicado con string, array, builder y salida conocida. En pruebas provocar un registro inválido, error de compilación de script y salida tras fallo de inicialización, incluyendo Release. | Éxito funcional, diagnósticos con archivo y ubicación cuando aplique y ausencia de recursos retenidos. Para registros con retorno, comprobar códigos. Para `RegisterStdString` y `RegisterScriptArray`, que devuelven `void`, comprobar tipos registrados y uso efectivo. |
| 1B · ABI nativa y suite oficial | Win32 y Linux x86 Release con asbind20. Ejecutar casos para funciones y métodos nativos, convenciones de cada plataforma, `this`, parámetros/retornos por valor y referencia, tipos con construcción y destrucción y handles. Incluir un valor como `Vector` y un método virtual representativo cuando estén en la frontera prevista. Ejecutar también `test_feature` con los fixtures del pin. | Confirmar que la configuración elegida realmente ejecutó los caminos de ABI nativos que usará el runtime y que los valores, ownership y contadores son correctos. Registrar disponibilidad de `AS_MAX_PORTABILITY` y casos omitidos. CTest debe ejecutar casos y devolver éxito. |
| 1C · Memoria y UB | Docker Linux x64 con ASan, LSan y UBSan estrictos. Ejecutar smoke y `test_feature`, incluidos los fallos intencionales cubiertos por la suite. | Exit code correcto, cero hallazgos sin resolver y reporte CTest con casos ejecutados. Los dos resultados x86 de 1B siguen siendo obligatorios. |

Usar `ctest --output-on-failure --no-tests=error` en el directorio de build. Inspeccionar la lista de tests y las señales positivas del smoke y del runner oficial. Una fixture ausente, ruta de trabajo errónea o caso nativo saltado necesita diagnóstico antes de acreditar la cobertura. [Runner y casos oficiales](https://github.com/anjo76/angelscript/tree/4857f0b48a3122967478417c1270ecef1f4fe590/sdk/tests/test_feature)

## Etapa 2. Integración y ciclo de vida

Repetir los siguientes casos en HLDS Win32 y Docker Linux x86 con dos mapas y configuración reproducible. Registrar conteos antes y después de cada cambio. Fijar en el protocolo la cantidad de ciclos y el plazo de detección. La propuesta inicial es 20 transiciones para detectar acumulaciones en un mismo proceso.

| Caso | Ejecución | Aceptación |
| --- | --- | --- |
| 2A · Arranque y modo deshabilitado | Trazar entradas de inicialización, carga de entidades, activación, frame, desactivación y cierre. Repetir con scripting deshabilitado y comparar acciones con `0B`. | Orden real que soporta los hooks de la etapa, mapa jugable y comportamiento stock equivalente en la comparación acordada. |
| 2B · Transiciones, identidad y persistencia | Alternar los dos mapas. En un plugin persistente guardar un contador y handle del mapa anterior. Borrar una entidad, reutilizar su slot y probar el handle antes y después del cambio. Disparar hooks y comandos del mapa y del plugin. | El plugin y su contador sobreviven. Los handles antiguos se rechazan incluso tras reutilizar slot. Los hooks y comandos del mapa anterior desaparecen y en el mapa siguiente no hay dobles registros. |
| 2C · Error, timeout y recuperación | Provocar excepción y script que agota presupuesto. Verificar invocación posterior exitosa en el mismo servidor. Cubrir reentrada, bindings que retornan al VM, inicializadores y destructores alcanzables, o probar las restricciones que impiden trabajo no acotable en esos puntos. | El host recupera control y atiende una llamada posterior. El contexto sale por la ruta prevista y los scripts restantes y próximos mapas siguen operativos. Los logs distinguen excepción y timeout. |
| 2D · Retirada y apagado | Descargar tras invocaciones y con una retirada solicitada durante un callback. Forzar GC en el punto definido, volver a cargar y cerrar HLDS. | No vuelven a ejecutarse callbacks retirados. Los contextos prestados y referencias del módulo regresan al nivel esperado, los recursos presupuestados no crecen de un ciclo a otro y el cierre no provoca fallo. |

## Etapa 3. Generación, override y paridad

| Caso | Ejecución | Aceptación |
| --- | --- | --- |
| 3A · API de autor | Compilar scripts con `MyMonster : CBaseMonster`, `MyWeapon : CBasePlayerWeapon` y una variante generada. Instanciar por la factory prevista y liberar. | El compilador reconoce bases y métodos, el proxy invoca al objeto correcto y sus referencias se liberan. |
| 3B · Llamada interna y original | En el target real de HLDS con la copia del zombi instrumentada, provocar daño desde el juego y seguir la llamada C++ en Win32 y Linux x86. Repetir con intento de reentrada, excepción antes y después del original y solicitud de retirada en pleno despacho. Comparar los contadores de evento, override y original. | Para el caso normal se observa llamada C++ → override → original una vez → retorno. Cada evento tiene un único original según el contrato de fallback, el daño no se duplica y después de descargar el siguiente evento sigue el camino stock. |
| 3C · Regeneración y diagnósticos | Build limpio dos veces y build incremental. En copias, mover la firma, cambiar tipos, eliminarla y crear una coincidencia ambigua. | Regeneración para cambios válidos y error accionable para firma incompatible, ausente o ambigua. Chequeo de símbolos confirma un solo cuerpo enlazado. El diff de `CBase*` y entidades originales queda vacío. |
| 3D · Descarga y restauración | Enlazar nuevamente las pruebas de 2B/2D a una instancia generada. Probar Save/Restore si la entidad piloto entra en el camino de guardado. Si queda fuera de alcance, comprobar que ese camino se rechaza o degrada de forma explícita y deja estable el camino stock. | La referencia y el override se retiran, la reutilización de entidad no recupera una instancia vencida y el modo de restauración observado coincide con el contrato documentado. |

## Etapa 4. Entrega, evaluaciones y aceleración

| Caso | Ejecución | Aceptación |
| --- | --- | --- |
| 4A · Game/Mod limpio | Instalar el candidato sobre una instalación legítima desde cero, iniciar en Steam, cargar ambos HLDS y recuperar la revisión anterior. | Pasos documentados suficientes, paquetes verificables por SHA-256, smoke completo con scripts, datos stock en su ubicación y recuperación comprobada. |
| 4B · VPK, paquetes, cliente y plantillas | Evaluar cada capacidad con su caso mínimo y fallos del plan. Para VPK incluir formato ausente o ilegible. Para paquetes, conflicto y descarga. Para cliente, conexión y versiones. Para plantillas, creación y build limpios. | Una decisión y evidencia por capacidad. Las funciones promovidas pasan sus casos con el perfil y la plataforma que ofrecen. |
| 4C · Intérprete | En HLDS real medir stock, scripting sin carga y carga representativa con mapa, frecuencia de ticks, duración, repeticiones y entorno documentados. Medir frame p50/p95/p99, costo de VM y bindings, memoria y errores. | Corridas comparables y perfil que identifica si la VM explica el costo. El criterio previo de presupuesto determina si se abre el prototipo JIT. |
| 4D · JIT/AOT condicionados | JIT x64, si se justifica, con workload equivalente y corrección en host x64. AOT x86, si se abre, con la matriz ABI x86, resultados del intérprete como oráculo y carga real Win32/Linux. | Se registra la decisión de no abrir o el veredicto del prototipo, con costo, beneficio y límites medidos. Promover un acelerador exige paridad de resultados, fallos y ciclo de vida además del beneficio medido en su plataforma. |
