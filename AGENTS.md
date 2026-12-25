# Repository Instructions

Stages 0 through 12 are finished, verified, and published on `exp/angelscript-hl1` at `a642a52a45d11fe65e779e07d96ff62b6b9d2028`. Stage 13 (named C++ namespaces, true 1:1 client API parity, and documentation sync) passed independent Pass 1 verification at `fbd1877cc301654df108cb544788ba83b8925acc` and is publishing to `exp/angelscript-hl1` (with `archive/hl1-aot-legacy` frozen at the published SHA); Stage 14 will introduce a clean-room in-process x86-32 AsmJit JIT backend and retire offline AOT.

The active stage and its exit criteria are defined in [docs/PLAN.md](docs/PLAN.md). Consult [docs/BUILD.md](docs/BUILD.md), [docs/TESTING.md](docs/TESTING.md), [docs/HANDOFF.md](docs/HANDOFF.md), and [docs/JIT_BACKEND_EVAL.md](docs/JIT_BACKEND_EVAL.md) before modifying build profiles, tests, or branches.

All project-owned Markdown files must be written in English (`README.md` is upstream English and remains unchanged, including its license). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation.

Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` before committing changes to first-party C++, AngelScript, or Python files. It enforces comment hygiene, formatting, zero anonymous C++ namespaces, and zero legacy client API shortcuts.

If `.codegraph/` exists at the repository root, query CodeGraph before searching or reading source files. Use `codegraph_explore` or `codegraph explore` with the relevant symbols or question. If the directory does not exist, use standard file-reading tools without creating an index.

- [C++ and Valve Style](.agents/rules/cpp.md)
- [AngelScript and ABI](.agents/rules/angelscript.md)
- [Testing and CI](.agents/rules/testing-ci.md)
- [Branches and Publishing](.agents/rules/git.md)
