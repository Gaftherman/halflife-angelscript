if(NOT DEFINED OBS_EXE OR NOT DEFINED PROD_EXE OR NOT DEFINED SCRATCH_DIR)
  message(FATAL_ERROR "OBS_EXE, PROD_EXE, and SCRATCH_DIR are required")
endif()

file(MAKE_DIRECTORY "${SCRATCH_DIR}")
set(_obs_trace "${SCRATCH_DIR}/obs_traces.txt")
set(_obs_manifest "${SCRATCH_DIR}/obs_manifest.jsonl")
set(_obs_cov "${SCRATCH_DIR}/obs_coverage.md")

execute_process(
  COMMAND "${OBS_EXE}" --self-test --count 64 --seed 18803
          --export-manifest "${_obs_manifest}"
          --export-traces "${_obs_trace}"
          --coverage-report "${_obs_cov}"
  RESULT_VARIABLE _obs_rc
)
if(NOT _obs_rc EQUAL 0)
  message(FATAL_ERROR "Observer fuzzer failed with rc=${_obs_rc}")
endif()

execute_process(
  COMMAND "${PROD_EXE}" --count 64 --seed 18803
          --compare-traces "${_obs_trace}"
          --no-fast-path-check
  RESULT_VARIABLE _prod_rc
)
if(NOT _prod_rc EQUAL 0)
  message(FATAL_ERROR "Observer vs production parity comparison failed with rc=${_prod_rc}")
endif()

message(STATUS "Observer vs production fuzzer parity PASS (64 cases, seed=18803)")
