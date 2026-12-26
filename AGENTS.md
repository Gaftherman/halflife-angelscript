# Repository Instructions

For Stage 18, read the [agent plan](docs/STAGE18-AGENT-PLAN.md) for the published baseline, parallel JIT profiles, SDK rollback and verification gates. Keep optimization decisions independent of benchmark names, fixture identities and expected answers. Preserve the frozen AOT archive.

The active stage and its exit criteria are defined in [docs/PLAN.md](docs/PLAN.md). Consult [docs/BUILD.md](docs/BUILD.md), [docs/TESTING.md](docs/TESTING.md), [docs/HANDOFF.md](docs/HANDOFF.md), and [docs/JIT_BACKEND_EVAL.md](docs/JIT_BACKEND_EVAL.md) before modifying build profiles, tests, or branches.

All project-owned Markdown files must be written in English (`README.md` is upstream English and remains unchanged, including its license). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation.

Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` before committing changes to first-party C++, AngelScript, or Python files. It enforces comment hygiene, formatting, zero anonymous C++ namespaces, and zero legacy client API shortcuts.

If `.codegraph/` exists at the repository root, query CodeGraph before searching or reading source files. Use `codegraph_explore` or `codegraph explore` with the relevant symbols or question. If the directory does not exist, use standard file-reading tools without creating an index.

- [C++ and Valve Style](.agents/rules/cpp.md)
- [AngelScript and ABI](.agents/rules/angelscript.md)
- [Testing and CI](.agents/rules/testing-ci.md)
- [Branches and Publishing](.agents/rules/git.md)
