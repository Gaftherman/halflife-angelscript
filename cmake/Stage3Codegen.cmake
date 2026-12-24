option(HL_ENABLE_STAGE3_CODEGEN "Enable Stage 3 Clang AST codegen and CZombie::TakeDamage pilot dispatch" OFF)
option(HL_ENABLE_STAGE3_TEST_COMMANDS "Expose Stage 3 server acceptance test commands" OFF)
option(HL_BUILD_CODEGEN_TESTS "Build Stage 3 codegen and dispatch CTest suites" OFF)

set(HL_STAGE3_GEN_DIR "${CMAKE_BINARY_DIR}/generated")
set(HL_STAGE3_ZOMBIE_CPP "${HL_STAGE3_GEN_DIR}/dlls/zombie.cpp")
set(HL_STAGE3_DISPATCH_H "${HL_STAGE3_GEN_DIR}/cpp/stage3_dispatch_gen.h")
set(HL_STAGE3_DISPATCH_CPP "${HL_STAGE3_GEN_DIR}/cpp/stage3_dispatch_gen.cpp")
set(HL_STAGE5_FIELDS_H "${HL_STAGE3_GEN_DIR}/cpp/stage5_fields_gen.h")
set(HL_STAGE5_FIELDS_CPP "${HL_STAGE3_GEN_DIR}/cpp/stage5_fields_gen.cpp")
set(HL_STAGE3_BASE_AS "${HL_STAGE3_GEN_DIR}/scripts/hl_generated_base.as")
set(HL_STAGE5_EXTERN_AS "${HL_STAGE3_GEN_DIR}/scripts/hl_generated_extern.as")
set(HL_STAGE3_METADATA "${HL_STAGE3_GEN_DIR}/metadata.json")
set(HL_STAGE3_DEPFILE "${HL_STAGE3_GEN_DIR}/stage3_codegen.d")
set(HL_STAGE3_ANALYSIS_CC "${HL_STAGE3_GEN_DIR}/analysis_compile_commands.json")
set(HL_STAGE3_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/codegen/pilot_manifest.json")
set(HL_STAGE3_TOOL "${CMAKE_CURRENT_SOURCE_DIR}/tools/hl_codegen.py")

if(WIN32)
  set(HL_STAGE3_TARGET_ABI "win32_msvc")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.venv-stage3/Scripts/python.exe")
    set(HL_STAGE3_PYTHON_DEFAULT "${CMAKE_CURRENT_SOURCE_DIR}/.venv-stage3/Scripts/python.exe")
  endif()
else()
  set(HL_STAGE3_TARGET_ABI "linux_gcc_x86")
  find_program(HL_STAGE3_PYTHON_DEFAULT NAMES python3 python)
endif()

set(HL_STAGE3_PYTHON "${HL_STAGE3_PYTHON_DEFAULT}" CACHE FILEPATH "Python interpreter with libclang 18 for Stage 3 codegen")
if(NOT HL_STAGE3_PYTHON OR NOT EXISTS "${HL_STAGE3_PYTHON}")
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(HL_STAGE3_PYTHON "${Python3_EXECUTABLE}")
endif()

if(HL_STAGE3_TARGET_ABI STREQUAL "win32_msvc")
  set(_hl_s3_args
    "cl.exe"
    "/nologo" "/TP"
    "-DWIN32" "-D_WINDOWS" "-DQUIVER" "-DVOXEL" "-DQUAKE2" "-DVALVE_DLL" "-DCLIENT_WEAPONS" "-DNDEBUG"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/dlls"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/common"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/pm_shared"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/game_shared"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/public"
    "/c" "${CMAKE_CURRENT_SOURCE_DIR}/dlls/zombie.cpp"
  )
else()
  set(_hl_s3_args
    "g++-13"
    "-m32"
    "-DPOSIX" "-D_POSIX" "-DLINUX" "-D_LINUX" "-DGNUC" "-DHL1"
    "-Dstricmp=strcasecmp" "-D_strnicmp=strncasecmp" "-D_snprintf=snprintf" "-D_vsnprintf=vsnprintf" "-D_alloca=alloca"
    "-DQUIVER" "-DQUAKE2" "-DVALVE_DLL" "-DNO_MALLOC_OVERRIDE" "-DCLIENT_WEAPONS" "-DNDEBUG"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/dlls"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/common"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/pm_shared"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/game_shared"
    "-I${CMAKE_CURRENT_SOURCE_DIR}/public"
    "-fno-strict-aliasing" "-fpermissive"
    "-c" "${CMAKE_CURRENT_SOURCE_DIR}/dlls/zombie.cpp"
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

string(REPLACE "\\" "/" _hl_s3_src_dir "${CMAKE_CURRENT_SOURCE_DIR}")
string(REPLACE "\\" "/" _hl_s3_bin_dir "${CMAKE_BINARY_DIR}")
file(MAKE_DIRECTORY "${HL_STAGE3_GEN_DIR}")
set(_hl_s3_cc_content
"[\n  {\n    \"directory\": \"${_hl_s3_bin_dir}\",\n    \"file\": \"${_hl_s3_src_dir}/dlls/zombie.cpp\",\n    \"arguments\": [${_hl_s3_args_json}]\n  }\n]\n"
)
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

add_custom_command(
  OUTPUT
    "${HL_STAGE3_ZOMBIE_CPP}"
    "${HL_STAGE3_DISPATCH_H}"
    "${HL_STAGE3_DISPATCH_CPP}"
    "${HL_STAGE5_FIELDS_H}"
    "${HL_STAGE5_FIELDS_CPP}"
    "${HL_STAGE3_BASE_AS}"
    "${HL_STAGE5_EXTERN_AS}"
    "${HL_STAGE3_METADATA}"
  COMMAND "${HL_STAGE3_PYTHON}" "${HL_STAGE3_TOOL}"
    --manifest "${HL_STAGE3_MANIFEST}"
    --compile-commands "${HL_STAGE3_ANALYSIS_CC}"
    --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
    --output-dir "${HL_STAGE3_GEN_DIR}"
    --target-abi "${HL_STAGE3_TARGET_ABI}"
    --depfile "${HL_STAGE3_DEPFILE}"
  DEPENDS
    "${HL_STAGE3_MANIFEST}"
    "${HL_STAGE3_TOOL}"
    "${HL_STAGE3_ANALYSIS_CC}"
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls/zombie.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls/basemonster.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls/weapons.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls/cbase.h"
  ${_hl_s3_depfile_opt}
  COMMENT "Generating Stage 3 AngelScript base classes and instrumented zombie.cpp"
  VERBATIM
)

add_custom_target(hl_stage3_codegen ALL
  DEPENDS
    "${HL_STAGE3_ZOMBIE_CPP}"
    "${HL_STAGE3_DISPATCH_H}"
    "${HL_STAGE3_DISPATCH_CPP}"
    "${HL_STAGE5_FIELDS_H}"
    "${HL_STAGE5_FIELDS_CPP}"
    "${HL_STAGE3_BASE_AS}"
    "${HL_STAGE5_EXTERN_AS}"
    "${HL_STAGE3_METADATA}"
)

if(HL_BUILD_CODEGEN_TESTS)
  add_test(
    NAME stage3_codegen_tests
    COMMAND "${HL_STAGE3_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/codegen/test_codegen.py"
      --tool "${HL_STAGE3_TOOL}"
      --manifest "${HL_STAGE3_MANIFEST}"
      --compile-commands "${HL_STAGE3_ANALYSIS_CC}"
      --source-root "${CMAKE_CURRENT_SOURCE_DIR}"
      --target-abi "${HL_STAGE3_TARGET_ABI}"
  )

  if(TARGET hl_script_runtime)
    add_executable(stage3_dispatch_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage3DispatchTests.cpp")
    add_dependencies(stage3_dispatch_tests hl_stage3_codegen)
    target_compile_features(stage3_dispatch_tests PRIVATE cxx_std_20)
    target_link_libraries(stage3_dispatch_tests PRIVATE hl_script_runtime)
    target_include_directories(stage3_dispatch_tests PRIVATE "${HL_STAGE3_GEN_DIR}/cpp")
    set_target_properties(stage3_dispatch_tests PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
    )
    if(MSVC)
      set_target_properties(stage3_dispatch_tests PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
      )
    endif()
    if(HL_SCRIPT_SANITIZERS)
      set(_hl_s3_san_flags
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -fno-omit-frame-pointer
      )
      target_compile_options(stage3_dispatch_tests PRIVATE ${_hl_s3_san_flags})
      target_link_options(stage3_dispatch_tests PRIVATE ${_hl_s3_san_flags})
    endif()
    add_test(
      NAME stage3_dispatch_tests
      COMMAND stage3_dispatch_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/stage3_fixtures" "${HL_STAGE3_GEN_DIR}/scripts"
    )
    if(HL_SCRIPT_SANITIZERS)
      set_tests_properties(stage3_dispatch_tests PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
      )
    endif()

    add_executable(stage5_metadata_api_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripting/Stage5MetadataApiTests.cpp")
    add_dependencies(stage5_metadata_api_tests hl_stage3_codegen)
    target_compile_features(stage5_metadata_api_tests PRIVATE cxx_std_20)
    target_link_libraries(stage5_metadata_api_tests PRIVATE hl_script_runtime)
    target_include_directories(stage5_metadata_api_tests PRIVATE "${HL_STAGE3_GEN_DIR}/cpp")
    set_target_properties(stage5_metadata_api_tests PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
    )
    if(MSVC)
      set_target_properties(stage5_metadata_api_tests PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
      )
    endif()
    if(HL_SCRIPT_SANITIZERS)
      target_compile_options(stage5_metadata_api_tests PRIVATE ${_hl_s3_san_flags})
      target_link_options(stage5_metadata_api_tests PRIVATE ${_hl_s3_san_flags})
    endif()
    add_test(
      NAME stage5_metadata_api_tests
      COMMAND stage5_metadata_api_tests "${HL_STAGE3_GEN_DIR}/scripts" "${HL_STAGE3_METADATA}"
    )
    if(HL_SCRIPT_SANITIZERS)
      set_tests_properties(stage5_metadata_api_tests PROPERTIES
        ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
      )
    endif()
  endif()
endif()
