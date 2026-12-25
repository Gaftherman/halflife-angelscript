option(HL_ENABLE_JIT "Enable angelscript-jit (x64 MIR JIT and x86 AOT)" OFF)
option(HL_BUILD_STAGE4_TESTS "Build Stage 4 JIT/AOT, client runtime, and template CTests" OFF)

set(HL_JIT_SRC_DIR "${CMAKE_SOURCE_DIR}/external/angelscript-jit")
set(HL_JIT_PATCH_FILE "${CMAKE_SOURCE_DIR}/cmake/patches/angelscript-jit-hl1.patch")

foreach(_hl_jit_req IN ITEMS
  "${HL_JIT_SRC_DIR}/CMakeLists.txt"
  "${HL_JIT_SRC_DIR}/include/angelsea.hpp"
  "${HL_JIT_SRC_DIR}/include/angelsea/config.hpp"
  "${HL_JIT_SRC_DIR}/vendor/fmt/CMakeLists.txt"
  "${HL_JIT_SRC_DIR}/vendor/mir/mir.h"
  "${HL_JIT_PATCH_FILE}"
)
  if(NOT EXISTS "${_hl_jit_req}")
    message(FATAL_ERROR "Required angelscript-jit dependency missing: ${_hl_jit_req}")
  endif()
endforeach()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${HL_JIT_PATCH_FILE}"
  "${HL_JIT_SRC_DIR}/include/angelsea/config.hpp"
)

file(SIZE "${HL_JIT_PATCH_FILE}" _hl_jit_patch_size)
if(NOT _hl_jit_patch_size GREATER 0)
  message(FATAL_ERROR "Required angelscript-jit patch is empty: ${HL_JIT_PATCH_FILE}")
endif()

find_package(Git REQUIRED)
file(SHA256 "${HL_JIT_PATCH_FILE}" _hl_jit_patch_sha)
file(SHA256 "${HL_JIT_SRC_DIR}/include/angelsea/config.hpp" _hl_jit_cfg_sha)
string(SUBSTRING "${_hl_jit_patch_sha}" 0 16 _hl_jit_patch_short)
string(SUBSTRING "${_hl_jit_cfg_sha}" 0 16 _hl_jit_cfg_short)
set(_hl_jit_stage_parent "${CMAKE_BINARY_DIR}/external/angelscript-jit-staged")
set(_hl_jit_stage_root "${_hl_jit_stage_parent}/${_hl_jit_patch_short}-${_hl_jit_cfg_short}")
set(_hl_jit_stage_tmp "${_hl_jit_stage_parent}/${_hl_jit_patch_short}-${_hl_jit_cfg_short}.tmp")
set(_hl_jit_stage_marker "${_hl_jit_stage_root}/.stage-complete")
set(_hl_jit_expected_marker "patch_sha256=${_hl_jit_patch_sha}\nconfig_sha256=${_hl_jit_cfg_sha}\n")
set(_hl_jit_ready FALSE)
if(EXISTS "${_hl_jit_stage_marker}")
  file(READ "${_hl_jit_stage_marker}" _hl_jit_actual)
  if("${_hl_jit_actual}" STREQUAL "${_hl_jit_expected_marker}")
    set(_hl_jit_ready TRUE)
  endif()
endif()
if(NOT _hl_jit_ready)
  file(READ "${HL_JIT_PATCH_FILE}" _hl_jit_patch_raw)
  string(REPLACE "\r\n" "\n" _hl_jit_patch_lf "${_hl_jit_patch_raw}")
  set(_hl_jit_header_lines "")
  string(REGEX MATCHALL "(^|\n)--- [^\n]+" _hl_jit_minus "${_hl_jit_patch_lf}")
  string(REGEX MATCHALL "(^|\n)\\+\\+\\+ [^\n]+" _hl_jit_plus "${_hl_jit_patch_lf}")
  list(APPEND _hl_jit_header_lines ${_hl_jit_minus} ${_hl_jit_plus})
  set(_hl_jit_touched 0)
  foreach(_hl_jit_line IN LISTS _hl_jit_header_lines)
    string(REGEX REPLACE "^\n" "" _hl_jit_line "${_hl_jit_line}")
    string(REGEX REPLACE "^(--- |\\+\\+\\+ )" "" _hl_jit_rel "${_hl_jit_line}")
    string(REGEX REPLACE "\t.*$" "" _hl_jit_rel "${_hl_jit_rel}")
    string(STRIP "${_hl_jit_rel}" _hl_jit_rel)
    if(_hl_jit_rel STREQUAL "/dev/null")
      continue()
    endif()
    string(REGEX REPLACE "^(a/|b/)" "" _hl_jit_rel "${_hl_jit_rel}")
    if(NOT _hl_jit_rel MATCHES "^(include|src)/"
       OR _hl_jit_rel MATCHES "(^|/)\\.\\.($|/)"
       OR _hl_jit_rel MATCHES "\\\\"
       OR _hl_jit_rel MATCHES ":")
      message(FATAL_ERROR "Unsafe or unexpected patch target path in ${HL_JIT_PATCH_FILE}: ${_hl_jit_rel}")
    endif()
    math(EXPR _hl_jit_touched "${_hl_jit_touched} + 1")
  endforeach()
  if(_hl_jit_touched EQUAL 0)
    message(FATAL_ERROR "No include/ or src/ file paths found in patch: ${HL_JIT_PATCH_FILE}")
  endif()

  file(REMOVE_RECURSE "${_hl_jit_stage_tmp}" "${_hl_jit_stage_root}")
  file(MAKE_DIRECTORY "${_hl_jit_stage_tmp}")
  file(COPY "${HL_JIT_SRC_DIR}/" DESTINATION "${_hl_jit_stage_tmp}"
    PATTERN ".git" EXCLUDE
    PATTERN "tests/vendor" EXCLUDE
    PATTERN "vendor/angelscript" EXCLUDE
    PATTERN "vendor/mir/c-tests" EXCLUDE
    PATTERN "vendor/mir/c-benchmarks" EXCLUDE
    PATTERN "vendor/mir/mir-tests" EXCLUDE
    PATTERN "vendor/mir/adt-tests" EXCLUDE
    PATTERN "vendor/fmt/test" EXCLUDE
    PATTERN "vendor/fmt/doc" EXCLUDE
  )
  foreach(_hl_jit_step IN ITEMS check apply)
    if(_hl_jit_step STREQUAL "check")
      set(_hl_jit_args --check --ignore-whitespace --whitespace=nowarn "${HL_JIT_PATCH_FILE}")
    else()
      set(_hl_jit_args --ignore-whitespace --whitespace=nowarn "${HL_JIT_PATCH_FILE}")
    endif()
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${_hl_jit_stage_parent}"
        "${GIT_EXECUTABLE}" -c core.autocrlf=false apply ${_hl_jit_args}
      WORKING_DIRECTORY "${_hl_jit_stage_tmp}"
      RESULT_VARIABLE _hl_jit_apply_rc
      ERROR_VARIABLE _hl_jit_apply_err
    )
    if(NOT _hl_jit_apply_rc EQUAL 0)
      file(REMOVE_RECURSE "${_hl_jit_stage_tmp}")
      message(FATAL_ERROR "Failed to ${_hl_jit_step} angelscript-jit patch: ${_hl_jit_apply_err}")
    endif()
  endforeach()
  file(WRITE "${_hl_jit_stage_tmp}/.stage-complete" "${_hl_jit_expected_marker}")
  file(RENAME "${_hl_jit_stage_tmp}" "${_hl_jit_stage_root}")
endif()
set(HL_JIT_BUILD_SRC_DIR "${_hl_jit_stage_root}")

set(ASEA_ANGELSCRIPT_SYSTEM ON CACHE BOOL "" FORCE)
set(ASEA_ANGELSCRIPT_ROOT "${HL_AS_SDK_DIR}" CACHE STRING "" FORCE)
set(ASEA_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ASEA_FMT_SYSTEM OFF CACHE BOOL "" FORCE)
set(ASEA_MIR_SYSTEM OFF CACHE BOOL "" FORCE)
set(ASEA_FMT_ROOT "${HL_JIT_BUILD_SRC_DIR}/vendor/fmt" CACHE STRING "" FORCE)
set(ASEA_MIR_ROOT "${HL_JIT_BUILD_SRC_DIR}/vendor/mir" CACHE STRING "" FORCE)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(ASEA_NO_MIR ON CACHE BOOL "" FORCE)
else()
  set(ASEA_NO_MIR OFF CACHE BOOL "" FORCE)
endif()

set(_hl_jit_saved_msvc_rt "")
set(_hl_jit_had_msvc_rt FALSE)
if(DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
  set(_hl_jit_had_msvc_rt TRUE)
  set(_hl_jit_saved_msvc_rt "${CMAKE_MSVC_RUNTIME_LIBRARY}")
endif()
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(_hl_jit_saved_cmp0077 "")
set(_hl_jit_had_cmp0077 FALSE)
if(DEFINED CMAKE_POLICY_DEFAULT_CMP0077)
  set(_hl_jit_had_cmp0077 TRUE)
  set(_hl_jit_saved_cmp0077 "${CMAKE_POLICY_DEFAULT_CMP0077}")
endif()
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
add_subdirectory(
  "${HL_JIT_BUILD_SRC_DIR}"
  "${CMAKE_BINARY_DIR}/external/angelscript-jit-build"
  EXCLUDE_FROM_ALL
)
if(_hl_jit_had_cmp0077)
  set(CMAKE_POLICY_DEFAULT_CMP0077 "${_hl_jit_saved_cmp0077}")
else()
  unset(CMAKE_POLICY_DEFAULT_CMP0077)
endif()

if(_hl_jit_had_msvc_rt)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "${_hl_jit_saved_msvc_rt}")
else()
  unset(CMAKE_MSVC_RUNTIME_LIBRARY)
endif()

if(TARGET asea_angelscript)
  target_link_libraries(asea_angelscript INTERFACE angelscript)
endif()

foreach(_hl_jit_tgt IN ITEMS angelsea fmt asea_mir)
  if(TARGET "${_hl_jit_tgt}")
    get_target_property(_hl_tgt_type "${_hl_jit_tgt}" TYPE)
    if(NOT _hl_tgt_type STREQUAL "INTERFACE_LIBRARY")
      if(MSVC)
        set_target_properties("${_hl_jit_tgt}" PROPERTIES
          MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
      endif()
      if(UNIX AND NOT APPLE)
        set_target_properties("${_hl_jit_tgt}" PROPERTIES
          POSITION_INDEPENDENT_CODE ON
        )
      endif()
      if(HL_SCRIPT_SANITIZERS AND NOT _hl_jit_tgt STREQUAL "fmt")
        target_compile_options("${_hl_jit_tgt}" PRIVATE
          -fsanitize=address,undefined
          -fno-sanitize-recover=all
          -fno-omit-frame-pointer
        )
      endif()
    endif()
  endif()
endforeach()

target_link_libraries(hl_script_runtime PRIVATE angelsea)
target_compile_definitions(hl_script_runtime PUBLIC HL_ENABLE_JIT=1)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  target_compile_definitions(hl_script_runtime PUBLIC ASEA_NO_MIR=1)
endif()

add_executable(hl_as_aot_compiler "${CMAKE_SOURCE_DIR}/tools/hl_as_aot_compiler.cpp")
target_compile_features(hl_as_aot_compiler PRIVATE cxx_std_20)
target_include_directories(hl_as_aot_compiler PRIVATE "${CMAKE_SOURCE_DIR}/engine")
target_link_libraries(hl_as_aot_compiler PRIVATE hl_script_runtime angelsea)
target_compile_definitions(hl_as_aot_compiler PRIVATE HL_ENABLE_JIT=1)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
  target_compile_definitions(hl_as_aot_compiler PRIVATE ASEA_NO_MIR=1)
endif()
set_target_properties(hl_as_aot_compiler PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools"
)
if(MSVC)
  set_target_properties(hl_as_aot_compiler PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
endif()
if(HL_SCRIPT_SANITIZERS)
  target_compile_options(hl_as_aot_compiler PRIVATE
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
  )
  target_link_options(hl_as_aot_compiler PRIVATE
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
  )
endif()

if(HL_BUILD_STAGE4_TESTS)
  add_executable(stage4_jit_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage4JitTests.cpp")
  target_compile_features(stage4_jit_tests PRIVATE cxx_std_20)
  target_link_libraries(stage4_jit_tests PRIVATE hl_script_runtime angelsea)
  target_compile_definitions(stage4_jit_tests PRIVATE
    HL_ENABLE_JIT=1
    HL_JIT_SRC_DIR="${HL_JIT_BUILD_SRC_DIR}"
  )
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_definitions(stage4_jit_tests PRIVATE ASEA_NO_MIR=1)
  endif()
  set_target_properties(stage4_jit_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage4_jit_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage4_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage4_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(
    NAME stage4_jit_tests
    COMMAND stage4_jit_tests
  )
  if(HL_SCRIPT_SANITIZERS)
    set_tests_properties(stage4_jit_tests PROPERTIES
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
    )
  endif()
endif()
