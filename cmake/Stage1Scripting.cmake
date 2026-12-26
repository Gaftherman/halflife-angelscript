option(HL_SCRIPT_SANITIZERS "Enable strict ASan, UBSan, and LSan on Stage 1 targets" OFF)
option(HL_AS_JIT_OPT_PATCH "Enable optional AngelScript 2.39.0 JIT optimization patch" OFF)

if(HL_SCRIPT_SANITIZERS)
  if(NOT (UNIX AND NOT APPLE AND (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")))
    message(FATAL_ERROR "HL_SCRIPT_SANITIZERS is supported only with GCC or Clang on Linux.")
  endif()
endif()

set(HL_AS_ROOT "${CMAKE_SOURCE_DIR}/external/angelscript")
set(HL_AS_SRC_SDK_DIR "${HL_AS_ROOT}/sdk")
set(HL_AS_PATCH_FILE "${CMAKE_SOURCE_DIR}/cmake/patches/angelscript-2.39.0-alignment.patch")
set(HL_AS_JIT_OPT_PATCH_FILE "${CMAKE_SOURCE_DIR}/cmake/patches/angelscript-2.39.0-jit-opt.patch")
set(HL_ASBIND20_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/external/asbind20/include")

set(_hl_as_patch_files "${HL_AS_PATCH_FILE}")
if(HL_AS_JIT_OPT_PATCH)
  list(APPEND _hl_as_patch_files "${HL_AS_JIT_OPT_PATCH_FILE}")
endif()

foreach(_hl_required_path IN ITEMS
  "${HL_AS_SRC_SDK_DIR}/angelscript/include/angelscript.h"
  "${HL_AS_SRC_SDK_DIR}/angelscript/projects/cmake/CMakeLists.txt"
  "${HL_AS_SRC_SDK_DIR}/tests/test_feature/projects/cmake/CMakeLists.txt"
  "${HL_AS_SRC_SDK_DIR}/tests/test_feature/bin/scripts"
  ${_hl_as_patch_files}
  "${HL_ASBIND20_INCLUDE_DIR}/asbind20/asbind.hpp"
)
  if(NOT EXISTS "${_hl_required_path}")
    message(FATAL_ERROR "Required Stage 1 dependency path missing: ${_hl_required_path}")
  endif()
endforeach()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${_hl_as_patch_files}
  "${HL_AS_SRC_SDK_DIR}/angelscript/include/angelscript.h"
  "${HL_AS_SRC_SDK_DIR}/angelscript/projects/cmake/CMakeLists.txt"
  "${HL_AS_SRC_SDK_DIR}/tests/test_feature/projects/cmake/CMakeLists.txt"
)

file(READ "${HL_AS_SRC_SDK_DIR}/angelscript/include/angelscript.h" _hl_as_header_text)
if(NOT _hl_as_header_text MATCHES "#define ANGELSCRIPT_VERSION_STRING[ \t]+\"2\\.39\\.0\"")
  message(FATAL_ERROR "Expected pinned AngelScript 2.39.0 in ${HL_AS_SRC_SDK_DIR}/angelscript/include/angelscript.h")
endif()

find_package(Git REQUIRED)

file(SHA256 "${HL_AS_PATCH_FILE}" _hl_patch_sha)
file(SHA256 "${HL_AS_SRC_SDK_DIR}/angelscript/include/angelscript.h" _hl_as_header_sha)
set(_hl_jit_opt_flag "0")
set(_hl_jit_opt_sha "none")
if(HL_AS_JIT_OPT_PATCH)
  set(_hl_jit_opt_flag "1")
  file(SHA256 "${HL_AS_JIT_OPT_PATCH_FILE}" _hl_jit_opt_sha)
endif()
set(_hl_expected_marker "patch_sha256=${_hl_patch_sha}\njit_opt_patch=${_hl_jit_opt_flag}\njit_opt_patch_sha256=${_hl_jit_opt_sha}\nheader_sha256=${_hl_as_header_sha}\n")
string(SHA256 _hl_stage_key_sha "${_hl_expected_marker}")
string(SUBSTRING "${_hl_stage_key_sha}" 0 16 _hl_stage_key_short)
string(SUBSTRING "${_hl_as_header_sha}" 0 16 _hl_header_sha_short)

set(_hl_stage_parent "${CMAKE_BINARY_DIR}/external/as-staged")
set(_hl_stage_root "${_hl_stage_parent}/${_hl_stage_key_short}-${_hl_header_sha_short}")
set(_hl_stage_tmp "${_hl_stage_root}.tmp")
set(_hl_stage_marker "${_hl_stage_root}/.stage-complete")

set(_hl_stage_ready FALSE)
if(EXISTS "${_hl_stage_marker}")
  file(READ "${_hl_stage_marker}" _hl_actual_marker)
  if("${_hl_actual_marker}" STREQUAL "${_hl_expected_marker}"
     AND EXISTS "${_hl_stage_root}/sdk/angelscript/include/angelscript.h"
     AND EXISTS "${_hl_stage_root}/sdk/angelscript/projects/cmake/CMakeLists.txt"
     AND EXISTS "${_hl_stage_root}/sdk/tests/test_feature/projects/cmake/CMakeLists.txt"
     AND EXISTS "${_hl_stage_root}/sdk/tests/test_feature/bin/scripts")
    set(_hl_stage_ready TRUE)
  endif()
endif()

if(NOT _hl_stage_ready)
  file(REMOVE_RECURSE "${_hl_stage_tmp}" "${_hl_stage_root}")
  file(MAKE_DIRECTORY "${_hl_stage_tmp}")
  file(COPY "${HL_AS_SRC_SDK_DIR}" DESTINATION "${_hl_stage_tmp}")

  set(_hl_touched_paths "")
  foreach(_hl_pf IN LISTS _hl_as_patch_files)
    file(READ "${_hl_pf}" _hl_patch_raw)
    string(REPLACE "\r\n" "\n" _hl_patch_lf "${_hl_patch_raw}")
    set(_hl_patch_header_lines "")
    string(REGEX MATCHALL "(^|\n)--- [^\n]+" _hl_patch_minus "${_hl_patch_lf}")
    string(REGEX MATCHALL "(^|\n)\\+\\+\\+ [^\n]+" _hl_patch_plus "${_hl_patch_lf}")
    list(APPEND _hl_patch_header_lines ${_hl_patch_minus} ${_hl_patch_plus})
    foreach(_hl_line IN LISTS _hl_patch_header_lines)
      string(REGEX REPLACE "^\n" "" _hl_line "${_hl_line}")
      string(REGEX REPLACE "^(--- |\\+\\+\\+ )" "" _hl_rel_path "${_hl_line}")
      string(REGEX REPLACE "\t.*$" "" _hl_rel_path "${_hl_rel_path}")
      string(STRIP "${_hl_rel_path}" _hl_rel_path)
      if(_hl_rel_path STREQUAL "/dev/null")
        continue()
      endif()
      string(REGEX REPLACE "^(a/|b/)" "" _hl_rel_path "${_hl_rel_path}")
      if(NOT _hl_rel_path MATCHES "^sdk/"
         OR _hl_rel_path MATCHES "(^|/)\\.\\.($|/)"
         OR _hl_rel_path MATCHES "\\\\"
         OR _hl_rel_path MATCHES ":")
        file(REMOVE_RECURSE "${_hl_stage_tmp}")
        message(FATAL_ERROR "Unsafe or unexpected patch target path in ${_hl_pf}: ${_hl_rel_path}")
      endif()
      list(APPEND _hl_touched_paths "${_hl_rel_path}")
    endforeach()
  endforeach()

  list(REMOVE_DUPLICATES _hl_touched_paths)
  list(LENGTH _hl_touched_paths _hl_touched_count)
  if(_hl_touched_count EQUAL 0)
    file(REMOVE_RECURSE "${_hl_stage_tmp}")
    message(FATAL_ERROR "No sdk/ file paths found in AngelScript patch list.")
  endif()

  foreach(_hl_rel_path IN LISTS _hl_touched_paths)
    set(_hl_touched_abs "${_hl_stage_tmp}/${_hl_rel_path}")
    if(EXISTS "${_hl_touched_abs}" AND NOT IS_DIRECTORY "${_hl_touched_abs}")
      file(READ "${_hl_touched_abs}" _hl_file_hex HEX)
      string(FIND "${_hl_file_hex}" "0d0a" _hl_crlf_pos)
      if(NOT _hl_crlf_pos EQUAL -1 AND EXISTS "${HL_AS_ROOT}/.git")
        execute_process(
          COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HL_AS_ROOT}" -c core.autocrlf=false -c core.eol=lf -C "${HL_AS_ROOT}" show "HEAD:${_hl_rel_path}"
          OUTPUT_FILE "${_hl_touched_abs}"
          RESULT_VARIABLE _hl_show_rc
          ERROR_VARIABLE _hl_show_err
        )
        if(NOT "${_hl_show_rc}" STREQUAL "0")
          file(REMOVE_RECURSE "${_hl_stage_tmp}")
          message(FATAL_ERROR "Failed to restore LF blob for ${_hl_rel_path} from ${HL_AS_ROOT} (exit ${_hl_show_rc}):\n${_hl_show_err}")
        endif()
      endif()
    endif()
  endforeach()

  set(_hl_patch_idx 0)
  foreach(_hl_pf IN LISTS _hl_as_patch_files)
    set(_hl_stage_patch "${_hl_stage_tmp}/.applied-${_hl_patch_idx}.patch")
    file(COPY_FILE "${_hl_pf}" "${_hl_stage_patch}")
    foreach(_hl_apply_step IN ITEMS check apply)
      if(_hl_apply_step STREQUAL "check")
        set(_hl_apply_args --check --whitespace=nowarn "${_hl_stage_patch}")
      else()
        set(_hl_apply_args --whitespace=nowarn "${_hl_stage_patch}")
      endif()
      execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
          "GIT_CEILING_DIRECTORIES=${_hl_stage_parent}"
          "${GIT_EXECUTABLE}" -c core.autocrlf=false apply ${_hl_apply_args}
        WORKING_DIRECTORY "${_hl_stage_tmp}"
        RESULT_VARIABLE _hl_apply_rc
        OUTPUT_VARIABLE _hl_apply_out
        ERROR_VARIABLE _hl_apply_err
      )
      if(NOT "${_hl_apply_rc}" STREQUAL "0")
        file(REMOVE_RECURSE "${_hl_stage_tmp}")
        message(FATAL_ERROR "Patch ${_hl_apply_step} failed for ${_hl_pf} (exit ${_hl_apply_rc}):\n${_hl_apply_out}\n${_hl_apply_err}")
      endif()
    endforeach()
    file(REMOVE "${_hl_stage_patch}")
    math(EXPR _hl_patch_idx "${_hl_patch_idx} + 1")
  endforeach()

  file(WRITE "${_hl_stage_tmp}/.stage-complete" "${_hl_expected_marker}")
  file(RENAME "${_hl_stage_tmp}" "${_hl_stage_root}")
endif()

set(HL_AS_SDK_DIR "${_hl_stage_root}/sdk")
set(HL_AS_CMAKE_DIR "${HL_AS_SDK_DIR}/angelscript/projects/cmake")
set(HL_AS_ADDON_DIR "${HL_AS_SDK_DIR}/add_on")
set(HL_AS_TEST_FEATURE_DIR "${HL_AS_SDK_DIR}/tests/test_feature")
set(HL_AS_TEST_FEATURE_MANIFEST "${HL_AS_TEST_FEATURE_DIR}/projects/cmake/CMakeLists.txt")

macro(_hl_save_var _var _has_out _val_out)
  if(DEFINED ${_var})
    set(${_has_out} TRUE)
    set(${_val_out} "${${_var}}")
  else()
    set(${_has_out} FALSE)
    set(${_val_out} "")
  endif()
endmacro()

macro(_hl_restore_var _var _has_in _val_in)
  if(${_has_in})
    set(${_var} "${_val_in}")
  else()
    unset(${_var})
  endif()
endmacro()

_hl_save_var(BUILD_SHARED_LIBS _hl_has_bsl _hl_saved_bsl)
_hl_save_var(AS_DISABLE_INSTALL _hl_has_adi _hl_saved_adi)
_hl_save_var(CMAKE_POLICY_DEFAULT_CMP0077 _hl_has_cmp77 _hl_saved_cmp77)
_hl_save_var(CMAKE_POLICY_DEFAULT_CMP0091 _hl_has_cmp91 _hl_saved_cmp91)
_hl_save_var(CMAKE_MSVC_RUNTIME_LIBRARY _hl_has_msvc_rt _hl_saved_msvc_rt)

set(BUILD_SHARED_LIBS OFF)
set(AS_DISABLE_INSTALL ON)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_subdirectory(
  "${HL_AS_CMAKE_DIR}"
  "${CMAKE_BINARY_DIR}/external/angelscript-${_hl_stage_key_short}"
  EXCLUDE_FROM_ALL
)

_hl_restore_var(BUILD_SHARED_LIBS _hl_has_bsl _hl_saved_bsl)
_hl_restore_var(AS_DISABLE_INSTALL _hl_has_adi _hl_saved_adi)
_hl_restore_var(CMAKE_POLICY_DEFAULT_CMP0077 _hl_has_cmp77 _hl_saved_cmp77)
_hl_restore_var(CMAKE_POLICY_DEFAULT_CMP0091 _hl_has_cmp91 _hl_saved_cmp91)
_hl_restore_var(CMAKE_MSVC_RUNTIME_LIBRARY _hl_has_msvc_rt _hl_saved_msvc_rt)

if(NOT TARGET angelscript)
  message(FATAL_ERROR "Expected official AngelScript target 'angelscript' was not created.")
endif()

get_target_property(_hl_as_type angelscript TYPE)
if(NOT _hl_as_type STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "Expected angelscript to be STATIC_LIBRARY (got ${_hl_as_type}).")
endif()
target_compile_definitions(angelscript PUBLIC HL_AS_JIT_OPT_PATCH=$<BOOL:${HL_AS_JIT_OPT_PATCH}>)

set(_hl_common_addons
  "${HL_AS_ADDON_DIR}/scriptstdstring/scriptstdstring.cpp"
  "${HL_AS_ADDON_DIR}/scriptarray/scriptarray.cpp"
  "${HL_AS_ADDON_DIR}/scriptbuilder/scriptbuilder.cpp"
)
set(_hl_common_addons_norm "")
foreach(_hl_addon IN LISTS _hl_common_addons)
  if(NOT EXISTS "${_hl_addon}")
    message(FATAL_ERROR "Required AngelScript addon missing: ${_hl_addon}")
  endif()
  set(_hl_addon_norm "${_hl_addon}")
  cmake_path(NORMAL_PATH _hl_addon_norm)
  list(APPEND _hl_common_addons_norm "${_hl_addon_norm}")
endforeach()

add_library(hl_script_addons STATIC ${_hl_common_addons})
target_include_directories(hl_script_addons PUBLIC "${HL_AS_ADDON_DIR}")
target_link_libraries(hl_script_addons PUBLIC angelscript)

add_library(hl_asbind20 INTERFACE)
target_include_directories(hl_asbind20 INTERFACE "${HL_ASBIND20_INCLUDE_DIR}")
target_compile_features(hl_asbind20 INTERFACE cxx_std_20)
target_link_libraries(hl_asbind20 INTERFACE angelscript)

add_library(hl_script_engine STATIC "${CMAKE_SOURCE_DIR}/scripting/ScriptEngine.cpp")
target_include_directories(hl_script_engine PUBLIC "${CMAKE_SOURCE_DIR}")
target_compile_features(hl_script_engine PUBLIC cxx_std_20)
target_link_libraries(hl_script_engine PUBLIC angelscript hl_script_addons)
set_target_properties(hl_script_engine PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
)

if(HL_BUILD_SCRIPT_TESTS)
  add_executable(script_smoke "${CMAKE_SOURCE_DIR}/tests/scripting/ScriptSmoke.cpp")
  target_compile_features(script_smoke PRIVATE cxx_std_20)
  target_link_libraries(script_smoke PRIVATE hl_script_engine hl_asbind20)
  set_target_properties(script_smoke PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )

  file(READ "${HL_AS_TEST_FEATURE_MANIFEST}" _hl_tf_manifest_text)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${HL_AS_TEST_FEATURE_MANIFEST}")
  string(REGEX MATCH "add_executable[ \t\r\n]*\\([ \t\r\n]*test_feature[ \t\r\n]+([^\\)]+)\\)" _hl_tf_match "${_hl_tf_manifest_text}")
  if(NOT _hl_tf_match)
    message(FATAL_ERROR "Failed to parse test_feature source list from ${HL_AS_TEST_FEATURE_MANIFEST}")
  endif()

  string(REGEX REPLACE "[ \t\r\n]+" ";" _hl_tf_raw_sources "${CMAKE_MATCH_1}")
  set(_hl_tf_sources "")
  set(_hl_tf_seen "")
  set(_hl_tf_common_matched "")

  foreach(_hl_entry IN LISTS _hl_tf_raw_sources)
    if(_hl_entry STREQUAL "")
      continue()
    endif()
    set(_hl_abs_src "${_hl_entry}")
    cmake_path(ABSOLUTE_PATH _hl_abs_src BASE_DIRECTORY "${HL_AS_TEST_FEATURE_DIR}/projects/cmake" NORMALIZE)
    if(NOT EXISTS "${_hl_abs_src}")
      message(FATAL_ERROR "Missing test_feature source from upstream manifest: ${_hl_entry} (${_hl_abs_src})")
    endif()
    if(_hl_abs_src IN_LIST _hl_tf_seen)
      message(FATAL_ERROR "Duplicate test_feature source in upstream manifest: ${_hl_abs_src}")
    endif()
    list(APPEND _hl_tf_seen "${_hl_abs_src}")
    if(_hl_abs_src IN_LIST _hl_common_addons_norm)
      list(APPEND _hl_tf_common_matched "${_hl_abs_src}")
    else()
      list(APPEND _hl_tf_sources "${_hl_abs_src}")
    endif()
  endforeach()

  list(LENGTH _hl_tf_common_matched _hl_tf_common_count)
  list(LENGTH _hl_common_addons_norm _hl_common_expected_count)
  if(NOT _hl_tf_common_count EQUAL _hl_common_expected_count)
    message(FATAL_ERROR "Expected ${_hl_common_expected_count} shared addon sources in test_feature manifest, matched ${_hl_tf_common_count}.")
  endif()

  list(LENGTH _hl_tf_sources _hl_tf_source_count)
  if(_hl_tf_source_count EQUAL 0)
    message(FATAL_ERROR "Parsed empty test_feature extra source list from ${HL_AS_TEST_FEATURE_MANIFEST}")
  endif()

  add_executable(test_feature ${_hl_tf_sources})
  target_include_directories(test_feature PRIVATE "${HL_AS_TEST_FEATURE_DIR}/source")
  target_link_libraries(test_feature PRIVATE hl_script_addons angelscript)
  set_target_properties(test_feature PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/test_feature"
  )

  if(WIN32)
    target_link_libraries(test_feature PRIVATE ws2_32)
  endif()
endif()

if(MSVC)
  set_target_properties(
    angelscript
    hl_script_addons
    hl_script_engine
    PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
  if(HL_BUILD_SCRIPT_TESTS)
    set_target_properties(
      script_smoke
      test_feature
      PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
endif()

if(UNIX AND NOT APPLE)
  set_target_properties(
    angelscript
    hl_script_addons
    hl_script_engine
    PROPERTIES POSITION_INDEPENDENT_CODE ON
  )
  target_compile_options(angelscript PRIVATE -fno-strict-aliasing)
  target_compile_options(hl_script_addons PRIVATE -fno-strict-aliasing)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$")
    target_compile_options(angelscript PRIVATE -march=i686)
  endif()
endif()

if(HL_SCRIPT_SANITIZERS)
  set(_hl_san_flags
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
  )
  foreach(_hl_san_tgt IN ITEMS angelscript hl_script_addons hl_script_engine)
    target_compile_options(${_hl_san_tgt} PRIVATE ${_hl_san_flags})
  endforeach()
  if(HL_BUILD_SCRIPT_TESTS)
    foreach(_hl_san_tgt IN ITEMS script_smoke test_feature)
      target_compile_options(${_hl_san_tgt} PRIVATE ${_hl_san_flags})
      target_link_options(${_hl_san_tgt} PRIVATE ${_hl_san_flags})
    endforeach()
  endif()
endif()

if(HL_BUILD_SCRIPT_TESTS)
  add_test(
    NAME script_smoke
    COMMAND script_smoke --case smoke "${CMAKE_SOURCE_DIR}/scripts/test.as"
  )

  add_test(
    NAME script_native_abi
    COMMAND script_smoke --case native-abi
  )

  add_test(
    NAME test_feature
    COMMAND "${CMAKE_COMMAND}"
      "-DTEST_FEATURE_EXE=$<TARGET_FILE:test_feature>"
      "-DFIXTURE_SCRIPTS_DIR=${HL_AS_TEST_FEATURE_DIR}/bin/scripts"
      "-DSCRATCH_ROOT=${CMAKE_BINARY_DIR}/test_feature_runs"
      "-DSANITIZERS_ENABLED=${HL_SCRIPT_SANITIZERS}"
      -P "${CMAKE_SOURCE_DIR}/cmake/RunTestFeature.cmake"
  )

  if(HL_SCRIPT_SANITIZERS)
    set(_hl_san_env
      "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1"
      "UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1"
      "LSAN_OPTIONS=exitcode=1"
    )
    set_tests_properties(script_smoke script_native_abi test_feature PROPERTIES
      ENVIRONMENT "${_hl_san_env}"
    )
  endif()
endif()
