# C++ and Style

- Preserve Valve style in existing code. Always use explicitly named namespaces in first-party C++ files; anonymous `namespace {` blocks are forbidden and rejected by `tools/check_code_hygiene.py`.
- Limit `clang-format` to changed first-party C++ files; never run `clang-format` on upstream Valve files.
- Apply `antislop-code` in DURING mode. Do not add new source comments unless essential; keep any essential comment short and in English, covering only ABI decisions, ownership, host constraints, or non-obvious reasons the code cannot express on its own. Put longer explanations in English Markdown documentation.
- Keep all project-owned `.md` files in English without em dashes or en dashes. Leave upstream `README.md` and its license unchanged.
- Keep legacy configuration and new targets separate. Use C++20 for targets that require it, and keep `projects/vs2019/` and the `linux/` Makefiles working.
