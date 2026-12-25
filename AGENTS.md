# Repository Instructions

Stages 0 through 13 are finished, verified, and published on `exp/angelscript-hl1` at `2ae24c82bca76d954e193a180735c3e8909cb336` (with the legacy offline AOT snapshot frozen on `archive/hl1-aot-legacy` at the same commit). Stage 14 (clean-room unified `asmjit/asmjit` in-process JIT for Win32 x86, Linux x86 `-m32`, and Linux x64 sanitizers, with complete offline AOT and `external/angelscript-jit` removal) passed Design Review Pass 2 (`NO BLOCKERS`) and Independent Pass 1 Verification (`PASS`) at `1d6174d903aec38a3dd087e4640c16120f306862` and is publishing to `exp/angelscript-hl1`.

The active stage and its exit criteria are defined in [docs/PLAN.md](docs/PLAN.md). Consult [docs/BUILD.md](docs/BUILD.md), [docs/TESTING.md](docs/TESTING.md), [docs/HANDOFF.md](docs/HANDOFF.md), and [docs/JIT_BACKEND_EVAL.md](docs/JIT_BACKEND_EVAL.md) before modifying build profiles, tests, or branches.

All project-owned Markdown files must be written in English (`README.md` is upstream English and remains unchanged, including its license). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation.

Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` before committing changes to first-party C++, AngelScript, or Python files. It enforces comment hygiene, formatting, zero anonymous C++ namespaces, and zero legacy client API shortcuts.

If `.codegraph/` exists at the repository root, query CodeGraph before searching or reading source files. Use `codegraph_explore` or `codegraph explore` with the relevant symbols or question. If the directory does not exist, use standard file-reading tools without creating an index.

- [C++ and Valve Style](.agents/rules/cpp.md)
- [AngelScript and ABI](.agents/rules/angelscript.md)
- [Testing and CI](.agents/rules/testing-ci.md)
- [Branches and Publishing](.agents/rules/git.md)
