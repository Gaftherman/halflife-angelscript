# Repository Instructions

The active stage and its exit criteria are defined in [docs/PLAN.md](docs/PLAN.md). Consult [docs/BUILD.md](docs/BUILD.md), [docs/TESTING.md](docs/TESTING.md), and [docs/HANDOFF.md](docs/HANDOFF.md) before modifying build profiles, tests, or branches.

All project-owned Markdown files must be written in English (`README.md` is upstream English and remains unchanged, including its license). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation.

If `.codegraph/` exists at the repository root, query CodeGraph before searching or reading source files. Use `codegraph_explore` or `codegraph explore` with the relevant symbols or question. If the directory does not exist, use standard file-reading tools without creating an index.

- [C++ and Valve Style](.agents/rules/cpp.md)
- [AngelScript and ABI](.agents/rules/angelscript.md)
- [Testing and CI](.agents/rules/testing-ci.md)
- [Branches and Publishing](.agents/rules/git.md)
