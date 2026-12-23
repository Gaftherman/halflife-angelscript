# Pruebas y CI

- El verificador trabaja en un checkout o snapshot y directorios de build propios, con el SHA, los comandos y los criterios del candidato. Entrega logs sin editar el código.
- Coteja formatos, dependencias y hashes. Para acreditar la carga de un servidor, identifica la DLL o SO mapeada en el PID de HLDS y el mapa que arrancó.
- Ejecuta los comandos documentados en CI y retén el SHA efectivo del checkout, logs y artefactos. Una suite CTest necesita casos ejecutados. Los smokes externos quedan vinculados al mismo SHA.
