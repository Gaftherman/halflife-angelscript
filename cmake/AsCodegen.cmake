option(HL_ENABLE_STAGE3_CODEGEN "Enable Clang AST reflection codegen and entity dispatch" OFF)
option(HL_ENABLE_STAGE3_TEST_COMMANDS "Expose server acceptance test commands" OFF)
option(HL_BUILD_CODEGEN_TESTS "Build codegen, dispatch, and generic reflection CTest suites" OFF)

set(HL_REFLECTED_SOURCES
  "dlls/zombie.cpp"
  "dlls/hgrunt.cpp"
  "dlls/crowbar.cpp"
  CACHE STRING "Semicolon-separated translation units scanned for AS_CLASS/AS_ENTITY annotations and replaced by generated TUs"
)

set(HL_ANALYSIS_ONLY_SOURCES
  "dlls/items.cpp"
  "dlls/flyingmonster.cpp"
)

set(HL_STAGE3_GEN_DIR "${CMAKE_BINARY_DIR}/generated")
set(HL_STAGE3_ZOMBIE_CPP "${HL_STAGE3_GEN_DIR}/dlls/zombie.cpp")
set(HL_STAGE3_DISPATCH_H "${HL_STAGE3_GEN_DIR}/cpp/stage3_dispatch_gen.h")
set(HL_STAGE3_DISPATCH_CPP "${HL_STAGE3_GEN_DIR}/cpp/stage3_dispatch_gen.cpp")
set(HL_STAGE5_FIELDS_H "${HL_STAGE3_GEN_DIR}/cpp/stage5_fields_gen.h")
set(HL_STAGE5_FIELDS_CPP "${HL_STAGE3_GEN_DIR}/cpp/stage5_fields_gen.cpp")
set(HL_AS_HOOKS_H "${HL_STAGE3_GEN_DIR}/cpp/as_hooks_gen.h")
set(HL_AS_HOOKS_CPP "${HL_STAGE3_GEN_DIR}/cpp/as_hooks_gen.cpp")
set(HL_SCRIPTED_ADAPTERS_H "${HL_STAGE3_GEN_DIR}/cpp/scripted_adapters_gen.h")
set(HL_STAGE3_BASE_AS "${HL_STAGE3_GEN_DIR}/scripts/hl_generated_base.as")
set(HL_STAGE5_EXTERN_AS "${HL_STAGE3_GEN_DIR}/scripts/hl_generated_extern.as")
set(HL_STAGE3_METADATA "${HL_STAGE3_GEN_DIR}/metadata.json")
set(HL_STAGE3_DEPFILE "${HL_STAGE3_GEN_DIR}/stage3_codegen.d")
set(HL_STAGE3_ANALYSIS_CC "${HL_STAGE3_GEN_DIR}/analysis_compile_commands.json")
set(HL_TYPES_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/codegen/hl1_types.json")
set(HL_STAGE3_TOOL "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/cli.py")

set(HL_GENERATED_TU_OUTPUTS "")
foreach(_rel_tu IN LISTS HL_REFLECTED_SOURCES)
  list(APPEND HL_GENERATED_TU_OUTPUTS "${HL_STAGE3_GEN_DIR}/${_rel_tu}")
endforeach()

if(WIN32)
  set(HL_STAGE3_TARGET_ABI "win32_msvc")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.venv-stage3/Scripts/python.exe")
    set(HL_STAGE3_PYTHON_DEFAULT "${CMAKE_CURRENT_SOURCE_DIR}/.venv-stage3/Scripts/python.exe")
  endif()
else()
  set(HL_STAGE3_TARGET_ABI "linux_gcc_x86")
  find_program(HL_STAGE3_PYTHON_DEFAULT NAMES python3 python)
endif()

set(HL_STAGE3_PYTHON "${HL_STAGE3_PYTHON_DEFAULT}" CACHE FILEPATH "Python interpreter with libclang 18 for AST codegen")
if(NOT HL_STAGE3_PYTHON OR NOT EXISTS "${HL_STAGE3_PYTHON}")
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(HL_STAGE3_PYTHON "${Python3_EXECUTABLE}")
endif()

string(REPLACE "\\" "/" _hl_s3_src_dir "${CMAKE_CURRENT_SOURCE_DIR}")
string(REPLACE "\\" "/" _hl_s3_bin_dir "${CMAKE_BINARY_DIR}")
set(_hl_s3_cc_entries "")

foreach(_rel_tu IN LISTS HL_REFLECTED_SOURCES HL_ANALYSIS_ONLY_SOURCES)
  set(_tu_abs "${_hl_s3_src_dir}/${_rel_tu}")
  if(HL_STAGE3_TARGET_ABI STREQUAL "win32_msvc")
    set(_hl_s3_args
      "cl.exe" "/nologo" "/TP"
      "-DWIN32" "-D_WINDOWS" "-DQUIVER" "-DVOXEL" "-DQUAKE2" "-DVALVE_DLL" "-DCLIENT_WEAPONS" "-DNDEBUG" "-DHL_AS_CODEGEN_PARSE"
      "-I${_hl_s3_src_dir}/dlls"
      "-I${_hl_s3_src_dir}/engine"
      "-I${_hl_s3_src_dir}/common"
      "-I${_hl_s3_src_dir}/pm_shared"
      "-I${_hl_s3_src_dir}/game_shared"
      "-I${_hl_s3_src_dir}/public"
      "/c" "${_tu_abs}"
    )
  else()
    set(_hl_s3_args
      "g++-13" "-m32"
      "-DPOSIX" "-D_POSIX" "-DLINUX" "-D_LINUX" "-DGNUC" "-DHL1"
      "-Dstricmp=strcasecmp" "-D_strnicmp=strncasecmp" "-D_snprintf=snprintf" "-D_vsnprintf=vsnprintf" "-D_alloca=alloca"
      "-DQUIVER" "-DQUAKE2" "-DVALVE_DLL" "-DNO_MALLOC_OVERRIDE" "-DCLIENT_WEAPONS" "-DNDEBUG" "-DHL_AS_CODEGEN_PARSE"
      "-I${_hl_s3_src_dir}/dlls"
      "-I${_hl_s3_src_dir}/engine"
      "-I${_hl_s3_src_dir}/common"
      "-I${_hl_s3_src_dir}/pm_shared"
      "-I${_hl_s3_src_dir}/game_shared"
      "-I${_hl_s3_src_dir}/public"
      "-fno-strict-aliasing" "-fpermissive"
      "-c" "${_tu_abs}"
    )
  endif()

  set(_hl_s3_args_json "")
  foreach(_arg IN LISTS _hl_s3_args)
    string(REPLACE "\\" "/" _arg_esc "${_arg}")
    string(REPLACE "\"" "\\\"" _arg_esc "${_arg_esc}")
    if(_hl_s3_args_json STREQUAL "")
      set(_hl_s3_args_json "\"${_arg_esc}\"")
    else()
      set(_hl_s3_args_json "${_hl_s3_args_json}, \"${_arg_esc}\"")
    endif()
  endforeach()

  set(_entry_json "  {\n    \"directory\": \"${_hl_s3_bin_dir}\",\n    \"file\": \"${_tu_abs}\",\n    \"arguments\": [${_hl_s3_args_json}]\n  }")
  if(_hl_s3_cc_entries STREQUAL "")
    set(_hl_s3_cc_entries "${_entry_json}")
  else()
    set(_hl_s3_cc_entries "${_hl_s3_cc_entries},\n${_entry_json}")
  endif()
endforeach()

file(MAKE_DIRECTORY "${HL_STAGE3_GEN_DIR}")
set(_hl_s3_cc_content "[\n${_hl_s3_cc_entries}\n]\n")
set(_hl_s3_write_cc TRUE)
if(EXISTS "${HL_STAGE3_ANALYSIS_CC}")
  file(READ "${HL_STAGE3_ANALYSIS_CC}" _hl_s3_old_cc)
  if(_hl_s3_old_cc STREQUAL _hl_s3_cc_content)
    set(_hl_s3_write_cc FALSE)
  endif()
endif()
if(_hl_s3_write_cc)
  file(WRITE "${HL_STAGE3_ANALYSIS_CC}" "${_hl_s3_cc_content}")
endif()

set(_hl_s3_depfile_opt "")
if(CMAKE_GENERATOR STREQUAL "Ninja")
  set(_hl_s3_depfile_opt DEPFILE "${HL_STAGE3_DEPFILE}")
endif()

set(_hl_codegen_deps
  "${HL_TYPES_CONFIG}"
  "${HL_STAGE3_TOOL}"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/annotations.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/ast_scanner.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/type_mapper.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/emit_cpp.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/emit_adapters.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/emit_as.py"
  "${CMAKE_CURRENT_SOURCE_DIR}/tools/as_codegen/instrument_tu.py"
  "${HL_STAGE3_ANALYSIS_CC}"
  "${CMAKE_CURRENT_SOURCE_DIR}/public/as_reflect.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/codegen/hl1_constants.as"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/activity.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/schedule.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/monsters.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/cbase.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/basemonster.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/squadmonster.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/weapons.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/player.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/items.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/talkmonster.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls/flyingmonster.h"
)
foreach(_rel_tu IN LISTS HL_REFLECTED_SOURCES HL_ANALYSIS_ONLY_SOURCES)
  list(APPEND _hl_codegen_deps "${CMAKE_CURRENT_SOURCE_DIR}/${_rel_tu}")
endforeach()

add_custom_command(
  OUTPUT
    ${HL_GENERATED_TU_OUTPUTS}
    "${HL_STAGE3_DISPATCH_H}"
    "${HL_STAGE3_DISPATCH_CPP}"
    "${HL_STAGE5_FIELDS_H}"
    "${HL_STAGE5_FIELDS_CPP}"
    "${HL_AS_HOOKS_H}"
    "${HL_AS_HOOKS_CPP}"
    "${HL_SCRIPTED_ADAPTERS_H}"
    "${HL_STAGE3_BASE_AS}"
    "${HL_STAGE5_EXTERN_AS}"
    "${HL_STAGE3_METADATA}"
  COMMAND "${HL_STAGE3_PYTHON}" "${HL_STAGE3_TOOL}"
    --types-config "${HL_TYPES_CONFIG}"
    --compile-commands "${HL_STAGE3_ANALYSIS_CC}"
    --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
    --output-dir "${HL_STAGE3_GEN_DIR}"
    --target-abi "${HL_STAGE3_TARGET_ABI}"
    --depfile "${HL_STAGE3_DEPFILE}"
  DEPENDS ${_hl_codegen_deps}
  ${_hl_s3_depfile_opt}
  COMMENT "Generating AngelScript reflection bindings and instrumented TUs via Clang 18"
  VERBATIM
)

add_custom_target(hl_stage3_codegen ALL
  DEPENDS
    ${HL_GENERATED_TU_OUTPUTS}
    "${HL_STAGE3_DISPATCH_H}"
    "${HL_STAGE3_DISPATCH_CPP}"
    "${HL_STAGE5_FIELDS_H}"
    "${HL_STAGE5_FIELDS_CPP}"
    "${HL_AS_HOOKS_H}"
    "${HL_AS_HOOKS_CPP}"
    "${HL_SCRIPTED_ADAPTERS_H}"
    "${HL_STAGE3_BASE_AS}"
    "${HL_STAGE5_EXTERN_AS}"
    "${HL_STAGE3_METADATA}"
)

if(HL_BUILD_CODEGEN_TESTS)
  add_test(
    NAME stage3_codegen_tests
    COMMAND "${HL_STAGE3_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/codegen/test_codegen.py"
      --tool "${HL_STAGE3_TOOL}"
      --types-config "${HL_TYPES_CONFIG}"
      --compile-commands "${HL_STAGE3_ANALYSIS_CC}"
      --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
      --target-abi "${HL_STAGE3_TARGET_ABI}"
  )
  add_test(
    NAME code_hygiene_check
    COMMAND "${HL_STAGE3_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_code_hygiene.py"
      --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
  )

  if(TARGET hl_script_runtime)
    set(_hl_s3_san_flags
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    foreach(_test_spec
      "stage3_dispatch_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage3DispatchTests.cpp;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/stage3_fixtures;${HL_STAGE3_GEN_DIR}/scripts"
      "stage5_metadata_api_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage5MetadataApiTests.cpp;${HL_STAGE3_GEN_DIR}/scripts;${HL_STAGE3_METADATA}"
      "stage6_generic_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage6GenericTests.cpp;${HL_STAGE3_GEN_DIR}/scripts;${HL_STAGE3_METADATA}"
      "stage6b_hgrunt_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage6BHGruntTests.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
      "stage7_weapon_perf_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage7CppVsAsBench.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
      "stage8_universal_api_bench;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage8UniversalApiBench.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
      "stage9_jit009_bench;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage9Jit009Bench.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
      "stage10_codegen_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage10CodegenTests.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
      "stage12_showcase_tests;${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage12ShowcaseTests.cpp;${HL_STAGE3_GEN_DIR}/scripts;${CMAKE_CURRENT_SOURCE_DIR}/mod/half-life-angelscript/scripts"
    )
      list(GET _test_spec 0 _tname)
      list(GET _test_spec 1 _tsrc)
      list(GET _test_spec 2 _targ1)
      list(GET _test_spec 3 _targ2)
      add_executable(${_tname} "${_tsrc}")
      add_dependencies(${_tname} hl_stage3_codegen)
      target_compile_features(${_tname} PRIVATE cxx_std_20)
      target_link_libraries(${_tname} PRIVATE hl_script_runtime)
      target_include_directories(${_tname} PRIVATE "${HL_STAGE3_GEN_DIR}/cpp")
      if(_tname STREQUAL "stage6_generic_tests" OR _tname STREQUAL "stage6b_hgrunt_tests" OR _tname STREQUAL "stage7_weapon_perf_tests" OR _tname STREQUAL "stage8_universal_api_bench" OR _tname STREQUAL "stage9_jit009_bench" OR _tname STREQUAL "stage10_codegen_tests" OR _tname STREQUAL "stage12_showcase_tests")
        target_sources(${_tname} PRIVATE "${HL_AS_HOOKS_CPP}")
      endif()
      set_target_properties(${_tname} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
      )
      if(MSVC)
        set_target_properties(${_tname} PROPERTIES
          MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
      endif()
      if(HL_SCRIPT_SANITIZERS)
        target_compile_options(${_tname} PRIVATE ${_hl_s3_san_flags})
        target_link_options(${_tname} PRIVATE ${_hl_s3_san_flags})
      endif()
      add_test(NAME ${_tname} COMMAND ${_tname} "${_targ1}" "${_targ2}")
      if(HL_SCRIPT_SANITIZERS)
        set_tests_properties(${_tname} PROPERTIES
          ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
        )
      endif()
    endforeach()
  endif()
endif()
