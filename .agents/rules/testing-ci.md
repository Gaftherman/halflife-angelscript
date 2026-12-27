# Testing and CI

- Verify the candidate SHA in a clean checkout or snapshot with separate build directories. Record commands, acceptance criteria and logs without editing the candidate. In Stage 19 the lead agent may perform this step directly. Distinguish self-review from an independent review in reports.
- Never assert that tests passed before verification evidence exists for the candidate SHA and profile.
- Check binary formats, dependencies, and hashes. To verify a server load, identify the DLL or SO mapped inside the HLDS PID and the map that booted.
- Run documented commands in CI and retain the effective checkout SHA, logs, and artifacts. A CTest suite requires executed test cases (`ctest --output-on-failure --no-tests=error`). External smokes are tied to the same SHA.
- For Stage 18, follow the [JIT verification plan](../../docs/STAGE18-AGENT-PLAN.md). Keep the interpreter oracle independent, record actual fast-path coverage and replay failures. Run mutation tests in isolated copies with passing controls. Reserve fresh holdout cases for the independent verifier.
