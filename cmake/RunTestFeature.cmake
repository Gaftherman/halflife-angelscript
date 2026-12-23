if(NOT DEFINED TEST_FEATURE_EXE OR NOT EXISTS "${TEST_FEATURE_EXE}")
  message(FATAL_ERROR "TEST_FEATURE_EXE missing or not found: ${TEST_FEATURE_EXE}")
endif()

if(NOT DEFINED FIXTURE_SCRIPTS_DIR OR NOT EXISTS "${FIXTURE_SCRIPTS_DIR}")
  message(FATAL_ERROR "FIXTURE_SCRIPTS_DIR missing or not found: ${FIXTURE_SCRIPTS_DIR}")
endif()

if(NOT DEFINED SCRATCH_ROOT OR "${SCRATCH_ROOT}" STREQUAL "")
  message(FATAL_ERROR "SCRATCH_ROOT must be set.")
endif()

string(TIMESTAMP _run_stamp "%Y%m%dT%H%M%S" UTC)
string(RANDOM LENGTH 8 ALPHABET "0123456789abcdef" _run_id)
set(_run_root "${SCRATCH_ROOT}/run-${_run_stamp}-${_run_id}")
set(_work_dir "${_run_root}/bin")
set(_log_dir "${_run_root}/logs")
file(MAKE_DIRECTORY "${_work_dir}" "${_log_dir}")

file(COPY "${FIXTURE_SCRIPTS_DIR}" DESTINATION "${_work_dir}")

file(GLOB_RECURSE _src_files RELATIVE "${FIXTURE_SCRIPTS_DIR}" "${FIXTURE_SCRIPTS_DIR}/*")
list(SORT _src_files)
list(LENGTH _src_files _src_count)
if(_src_count EQUAL 0)
  message(FATAL_ERROR "No fixture files found in ${FIXTURE_SCRIPTS_DIR}")
endif()

file(GLOB_RECURSE _dst_files RELATIVE "${_work_dir}/scripts" "${_work_dir}/scripts/*")
list(SORT _dst_files)
if(NOT _src_files STREQUAL _dst_files)
  message(FATAL_ERROR "Staged fixture set mismatch between ${FIXTURE_SCRIPTS_DIR} and ${_work_dir}/scripts")
endif()

if(NOT EXISTS "${_work_dir}/../bin/scripts/include.as")
  message(FATAL_ERROR "Relative fixture path missing: ${_work_dir}/../bin/scripts/include.as")
endif()

set(_stdout_log "${_log_dir}/stdout.log")
set(_stderr_log "${_log_dir}/stderr.log")
set(_result_log "${_log_dir}/result.txt")

execute_process(
  COMMAND "${TEST_FEATURE_EXE}"
  WORKING_DIRECTORY "${_work_dir}"
  RESULT_VARIABLE _exit_code
  OUTPUT_FILE "${_stdout_log}"
  ERROR_FILE "${_stderr_log}"
)

if(EXISTS "${_stdout_log}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${_stdout_log}")
endif()

set(_stderr_text "")
if(EXISTS "${_stderr_log}")
  file(SIZE "${_stderr_log}" _stderr_size)
  if(_stderr_size GREATER 0)
    file(READ "${_stderr_log}" _stderr_text)
    message("${_stderr_text}")
  endif()
endif()

set(_stdout_text "")
if(EXISTS "${_stdout_log}")
  file(READ "${_stdout_log}" _stdout_text)
endif()

set(_failures "")

if(NOT "${_exit_code}" STREQUAL "0")
  list(APPEND _failures "non-zero exit code: ${_exit_code}")
endif()

set(_required_markers
  "All of the tests passed with success."
  "-- Test_Addon_ScriptBuilder passed"
  "-- Test_Addon_ScriptArray passed"
  "-- Test_Addon_StdString passed"
  "-- TestExecuteScript passed"
  "-- TestCDecl_Class passed"
  "-- TestThisCallMethod passed"
  "-- TestThiscallClass passed"
  "-- TestVirtualMethod passed"
  "-- TestStdcall4Args passed"
  "-- TestReturnWithCDeclObjFirst passed"
)

foreach(_marker IN LISTS _required_markers)
  string(FIND "${_stdout_text}" "${_marker}" _pos)
  if(_pos EQUAL -1)
    list(APPEND _failures "missing marker: ${_marker}")
  endif()
endforeach()

set(_forbidden_stdout_markers
  "AS_MAX_PORTABILITY"
  "Skipping compiler tests as AS_NO_COMPILER is defined"
  "The build failed. Are you running the test from the correct path?"
)

foreach(_marker IN LISTS _forbidden_stdout_markers)
  string(FIND "${_stdout_text}" "${_marker}" _pos)
  if(NOT _pos EQUAL -1)
    list(APPEND _failures "unexpected marker in stdout: ${_marker}")
  endif()
endforeach()

if(SANITIZERS_ENABLED)
  set(_san_error_markers
    "ERROR: AddressSanitizer"
    "ERROR: LeakSanitizer"
    "SUMMARY: AddressSanitizer"
    "SUMMARY: UndefinedBehaviorSanitizer"
    "SUMMARY: LeakSanitizer"
    "runtime error:"
  )
  set(_combined_output "${_stdout_text}\n${_stderr_text}")
  foreach(_marker IN LISTS _san_error_markers)
    string(FIND "${_combined_output}" "${_marker}" _pos)
    if(NOT _pos EQUAL -1)
      list(APPEND _failures "sanitizer finding: ${_marker}")
    endif()
  endforeach()
endif()

if(_failures)
  set(_status "FAIL")
else()
  set(_status "PASS")
endif()

string(JOIN "; " _failure_summary ${_failures})
file(WRITE "${_result_log}"
  "status=${_status}\n"
  "exit_code=${_exit_code}\n"
  "executable=${TEST_FEATURE_EXE}\n"
  "work_dir=${_work_dir}\n"
  "stdout_log=${_stdout_log}\n"
  "stderr_log=${_stderr_log}\n"
  "fixture_count=${_src_count}\n"
  "sanitizers_enabled=${SANITIZERS_ENABLED}\n"
  "failures=${_failure_summary}\n"
)

if(_failures)
  message(FATAL_ERROR "test_feature runner failed (${_failure_summary}); logs preserved at ${_log_dir}")
endif()
