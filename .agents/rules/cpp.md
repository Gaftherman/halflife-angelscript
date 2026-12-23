# C++ y estilo

- Conserva el estilo de Valve en el código existente. Usa namespaces con nombre en código nuevo donde corresponda y limita clang-format a las líneas cambiadas.
- Aplica `antislop-code` en modo DURING. Los comentarios deben conservar decisiones de ABI, propiedad, restricciones del host y razones que el código por sí solo no expresa.
- Mantén separadas la configuración heredada y los targets nuevos. Usa C++20 en los futuros targets que lo necesiten y mantén operativos `projects/vs2019/` y los Makefiles de `linux/`.
