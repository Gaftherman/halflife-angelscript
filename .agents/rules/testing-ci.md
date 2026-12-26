# Testing and CI

- The independent verifier works in its own checkout or snapshot and build directories, using the candidate SHA, commands, and acceptance criteria. It delivers logs without editing code.
- Never assert that tests passed before verification evidence exists for the candidate SHA and profile.
- Check binary formats, dependencies, and hashes. To verify a server load, identify the DLL or SO mapped inside the HLDS PID and the map that booted.
- Run documented commands in CI and retain the effective checkout SHA, logs, and artifacts. A CTest suite requires executed test cases (`ctest --output-on-failure --no-tests=error`). External smokes are tied to the same SHA.
- For Stage 18, follow the [JIT verification plan](../../docs/STAGE18-AGENT-PLAN.md). Keep the interpreter oracle independent, record actual fast-path coverage and replay failures. Run mutation tests in isolated copies with passing controls. Reserve fresh holdout cases for the independent verifier.
