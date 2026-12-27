# Repository Instructions

For Stage 19, the lead agent decides how to organize the work. One agent can complete all steps. No specific model, delegation or separate chat is required. Earlier staffing instructions are historical. Keep the review and clean-checkout verification steps, and describe who performed them accurately. See [the Stage 19 handoff](docs/HANDOFF.md#stage-19-session-handoff).

For Stage 19, start with [19A, JIT optimization](docs/STAGE19A-AGENT-PLAN.md). Establish the practical limit against published Stage 18.8 before starting [19B, weapons and dependencies](docs/STAGE19B-AGENT-PLAN.md). Both stages use the shared verification and delivery protocol in 19A. Keep optimizations independent of benchmark names, fixture identities and expected answers. Preserve the frozen AOT archive. Planning does not authorize implementation or publication.

The active stage and its exit criteria are defined in [docs/PLAN.md](docs/PLAN.md). Consult [docs/BUILD.md](docs/BUILD.md), [docs/TESTING.md](docs/TESTING.md), [docs/HANDOFF.md](docs/HANDOFF.md), and [docs/JIT_BACKEND_EVAL.md](docs/JIT_BACKEND_EVAL.md) before modifying build profiles, tests, or branches.

All project-owned Markdown files must be written in English (`README.md` is upstream English and remains unchanged, including its license). Do not add new source comments unless essential; any essential comment must be short and in English. Longer explanations belong in English Markdown documentation.

Run `python tools/check_code_hygiene.py --source-root . --require-clang-format` before committing changes to first-party C++, AngelScript, or Python files. It enforces comment hygiene, formatting, zero anonymous C++ namespaces, and zero legacy client API shortcuts.

If `.codegraph/` exists at the repository root, query CodeGraph before searching or reading source files. Use `codegraph_explore` or `codegraph explore` with the relevant symbols or question. If the directory does not exist, use standard file-reading tools without creating an index.

- [C++ and Valve Style](.agents/rules/cpp.md)
- [AngelScript and ABI](.agents/rules/angelscript.md)
- [Testing and CI](.agents/rules/testing-ci.md)
- [Branches and Publishing](.agents/rules/git.md)
