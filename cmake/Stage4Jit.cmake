option(HL_ENABLE_JIT "Enable unified in-process AsmJit native JIT (Win32 x86, Linux x86, Linux x64)" OFF)
option(HL_BUILD_STAGE4_TESTS "Build Stage 4/14 JIT, client runtime, official JIT suite, and template CTests" OFF)
option(HL_JIT_DIAG_DUMP "Enable diagnostic-only JIT disassembly dump (never enable in timed/shipping builds)" OFF)

set(HL_ASMJIT_SRC_DIR "${CMAKE_SOURCE_DIR}/external/asmjit")
if(NOT EXISTS "${HL_ASMJIT_SRC_DIR}/CMakeLists.txt")
  message(FATAL_ERROR "Required asmjit dependency missing: ${HL_ASMJIT_SRC_DIR}/CMakeLists.txt")
endif()

_hl_save_var(ASMJIT_STATIC _hl_has_asmjit_static _hl_saved_asmjit_static)
_hl_save_var(ASMJIT_TEST _hl_has_asmjit_test _hl_saved_asmjit_test)
_hl_save_var(ASMJIT_NO_NATVIS _hl_has_asmjit_natvis _hl_saved_asmjit_natvis)
_hl_save_var(ASMJIT_NO_INSTALL _hl_has_asmjit_inst _hl_saved_asmjit_inst)
_hl_save_var(ASMJIT_NO_FOREIGN _hl_has_asmjit_foreign _hl_saved_asmjit_foreign)
_hl_save_var(ASMJIT_NO_AARCH64 _hl_has_asmjit_a64 _hl_saved_asmjit_a64)
_hl_save_var(ASMJIT_NO_UJIT _hl_has_asmjit_ujit _hl_saved_asmjit_ujit)
_hl_save_var(CMAKE_POLICY_DEFAULT_CMP0077 _hl_jit_has_cmp77 _hl_jit_saved_cmp77)
_hl_save_var(CMAKE_MSVC_RUNTIME_LIBRARY _hl_jit_has_msvc_rt _hl_jit_saved_msvc_rt)

set(ASMJIT_STATIC ON CACHE BOOL "" FORCE)
set(ASMJIT_TEST OFF CACHE BOOL "" FORCE)
set(ASMJIT_NO_NATVIS ON CACHE BOOL "" FORCE)
set(ASMJIT_NO_INSTALL ON CACHE BOOL "" FORCE)
set(ASMJIT_NO_FOREIGN ON CACHE BOOL "" FORCE)
set(ASMJIT_NO_AARCH64 ON CACHE BOOL "" FORCE)
set(ASMJIT_NO_UJIT ON CACHE BOOL "" FORCE)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_subdirectory(
  "${HL_ASMJIT_SRC_DIR}"
  "${CMAKE_BINARY_DIR}/external/asmjit-build"
  EXCLUDE_FROM_ALL
)

_hl_restore_var(CMAKE_POLICY_DEFAULT_CMP0077 _hl_jit_has_cmp77 _hl_jit_saved_cmp77)
_hl_restore_var(CMAKE_MSVC_RUNTIME_LIBRARY _hl_jit_has_msvc_rt _hl_jit_saved_msvc_rt)
_hl_restore_var(ASMJIT_STATIC _hl_has_asmjit_static _hl_saved_asmjit_static)
_hl_restore_var(ASMJIT_TEST _hl_has_asmjit_test _hl_saved_asmjit_test)
_hl_restore_var(ASMJIT_NO_NATVIS _hl_has_asmjit_natvis _hl_saved_asmjit_natvis)
_hl_restore_var(ASMJIT_NO_INSTALL _hl_has_asmjit_inst _hl_saved_asmjit_inst)
_hl_restore_var(ASMJIT_NO_FOREIGN _hl_has_asmjit_foreign _hl_saved_asmjit_foreign)
_hl_restore_var(ASMJIT_NO_AARCH64 _hl_has_asmjit_a64 _hl_saved_asmjit_a64)
_hl_restore_var(ASMJIT_NO_UJIT _hl_has_asmjit_ujit _hl_saved_asmjit_ujit)

if(TARGET asmjit)
  if(MSVC)
    set_target_properties(asmjit PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(UNIX AND NOT APPLE)
    set_target_properties(asmjit PROPERTIES
      POSITION_INDEPENDENT_CODE ON
    )
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(asmjit PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
endif()

set(HL_AS_JIT_SOURCES
  "${CMAKE_SOURCE_DIR}/scripting/jit/AsmJitCompiler.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/BytecodeAnalysis.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/BytecodeHelpers.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitCalls.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitControlFlow.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitHl1Intrinsics.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitNumeric.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitStackMemory.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/EmitTier2.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/Emitter.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/FastCallBridge.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/ir/SsaFrontend.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/ir/SsaLowerAsmJit.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/ir/SsaOptPasses.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/jit/ir/SsaVerify.cpp"
)

add_library(hl_as_jit STATIC ${HL_AS_JIT_SOURCES})
if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
target_compile_features(hl_as_jit PUBLIC cxx_std_20)
target_include_directories(hl_as_jit
  PUBLIC "${CMAKE_SOURCE_DIR}"
  PRIVATE "${HL_AS_SDK_DIR}/angelscript/source"
)
target_link_libraries(hl_as_jit PUBLIC angelscript asmjit::asmjit)
set_target_properties(hl_as_jit PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
)
if(MSVC)
  target_compile_definitions(hl_as_jit PRIVATE NOMINMAX)
  set_target_properties(hl_as_jit PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
  target_compile_options(hl_as_jit PRIVATE /W3 /GR)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_options(hl_as_jit PRIVATE /arch:SSE2)
  endif()
elseif(UNIX AND NOT APPLE)
  set_target_properties(hl_as_jit PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_options(hl_as_jit PRIVATE -fno-strict-aliasing)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_compile_options(hl_as_jit PRIVATE -msse2 -mfpmath=sse)
  endif()
endif()
if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
  target_compile_options(hl_as_jit PRIVATE
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
  )
endif()

target_link_libraries(hl_script_runtime PRIVATE hl_as_jit)
target_compile_definitions(hl_script_runtime PUBLIC HL_ENABLE_JIT=1)

if(HL_BUILD_STAGE4_TESTS)
  add_executable(stage4_jit_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage4JitTests.cpp")
  target_compile_features(stage4_jit_tests PRIVATE cxx_std_20)
  target_link_libraries(stage4_jit_tests PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage4_jit_tests PRIVATE HL_ENABLE_JIT=1)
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
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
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
  add_test(NAME stage4_jit_tests COMMAND stage4_jit_tests)

  add_executable(stage14_jit_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage14JitTests.cpp")
  target_compile_features(stage14_jit_tests PRIVATE cxx_std_20)
  target_link_libraries(stage14_jit_tests PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage14_jit_tests PRIVATE HL_ENABLE_JIT=1)
  set_target_properties(stage14_jit_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage14_jit_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage14_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage14_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage14_jit_tests COMMAND stage14_jit_tests)

  add_executable(stage15_jit_opt_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage15JitOptTests.cpp")
  target_compile_features(stage15_jit_opt_tests PRIVATE cxx_std_20)
  target_link_libraries(stage15_jit_opt_tests PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage15_jit_opt_tests PRIVATE HL_ENABLE_JIT=1)
  set_target_properties(stage15_jit_opt_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage15_jit_opt_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage15_jit_opt_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage15_jit_opt_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage15_jit_opt_tests COMMAND stage15_jit_opt_tests)

  add_executable(stage16_entity_jit_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage16EntityJitTests.cpp")
  target_compile_features(stage16_entity_jit_tests PRIVATE cxx_std_20)
  target_link_libraries(stage16_entity_jit_tests PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage16_entity_jit_tests PRIVATE HL_ENABLE_JIT=1)
  set_target_properties(stage16_entity_jit_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage16_entity_jit_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage16_entity_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage16_entity_jit_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage16_entity_jit_tests COMMAND stage16_entity_jit_tests)

  add_executable(stage17_stress_bench "${CMAKE_SOURCE_DIR}/tests/scripting/Stage17StressBench.cpp")
  target_compile_features(stage17_stress_bench PRIVATE cxx_std_20)
  target_link_libraries(stage17_stress_bench PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage17_stress_bench PRIVATE HL_ENABLE_JIT=1)
  set_target_properties(stage17_stress_bench PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage17_stress_bench PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_link_options(stage17_stress_bench PRIVATE "/MAP:${CMAKE_BINARY_DIR}/tests/scripting/stage17_stress_bench.map")
  elseif(UNIX AND NOT APPLE)
    target_link_options(stage17_stress_bench PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/tests/scripting/stage17_stress_bench.map")
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage17_stress_bench PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage17_stress_bench PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage17_stress_bench COMMAND stage17_stress_bench)

  add_library(hl_as_jit_obs STATIC
    ${HL_AS_JIT_SOURCES}
    "${CMAKE_SOURCE_DIR}/scripting/jit/JitExecObserver.cpp"
  )
  target_compile_features(hl_as_jit_obs PUBLIC cxx_std_20)
  target_compile_definitions(hl_as_jit_obs PUBLIC HL_JIT_TEST_OBSERVER=1)
  target_include_directories(hl_as_jit_obs
    PUBLIC "${CMAKE_SOURCE_DIR}"
    PRIVATE "${HL_AS_SDK_DIR}/angelscript/source"
  )
  target_link_libraries(hl_as_jit_obs PUBLIC angelscript asmjit::asmjit)
  set_target_properties(hl_as_jit_obs PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
  )
  if(MSVC)
    target_compile_definitions(hl_as_jit_obs PRIVATE NOMINMAX)
    set_target_properties(hl_as_jit_obs PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(hl_as_jit_obs PRIVATE /W3 /GR)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
      target_compile_options(hl_as_jit_obs PRIVATE /arch:SSE2)
    endif()
  elseif(UNIX AND NOT APPLE)
    set_target_properties(hl_as_jit_obs PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(hl_as_jit_obs PRIVATE -fno-strict-aliasing)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
      target_compile_options(hl_as_jit_obs PRIVATE -msse2 -mfpmath=sse)
    endif()
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(hl_as_jit_obs PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()

  add_library(hl_script_core_obs STATIC
    "${CMAKE_SOURCE_DIR}/scripting/core/ScriptContextPool.cpp"
    "${CMAKE_SOURCE_DIR}/scripting/core/ScriptJitManager.cpp"
    "${CMAKE_SOURCE_DIR}/scripting/core/ScriptMathBindings.cpp"
  )
  target_compile_features(hl_script_core_obs PUBLIC cxx_std_20)
  target_compile_definitions(hl_script_core_obs PUBLIC HL_ENABLE_JIT=1 HL_JIT_TEST_OBSERVER=1)
  target_include_directories(hl_script_core_obs PUBLIC "${CMAKE_SOURCE_DIR}")
  target_link_libraries(hl_script_core_obs PUBLIC hl_script_engine hl_asbind20 hl_as_jit_obs)
  set_target_properties(hl_script_core_obs PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
  )
  if(MSVC)
    set_target_properties(hl_script_core_obs PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  elseif(UNIX AND NOT APPLE)
    set_target_properties(hl_script_core_obs PROPERTIES POSITION_INDEPENDENT_CODE ON)
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(hl_script_core_obs PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()

  add_executable(stage18_diff_fuzzer "${CMAKE_SOURCE_DIR}/tests/scripting/Stage18DiffFuzzer.cpp")
  target_include_directories(stage18_diff_fuzzer PRIVATE "${CMAKE_SOURCE_DIR}" "${HL_AS_SDK_DIR}/angelscript/include" "${HL_AS_SDK_DIR}/add_on")
  target_compile_features(stage18_diff_fuzzer PRIVATE cxx_std_20)
  target_link_libraries(stage18_diff_fuzzer PRIVATE hl_script_core_obs hl_script_addons angelscript)
  target_sources(stage18_diff_fuzzer PRIVATE "${HL_AS_ADDON_DIR}/weakref/weakref.cpp")
  set_target_properties(stage18_diff_fuzzer PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage18_diff_fuzzer PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(stage18_diff_fuzzer PRIVATE /W3 /GR)
    target_link_options(stage18_diff_fuzzer PRIVATE "/MAP:${CMAKE_BINARY_DIR}/tests/scripting/stage18_diff_fuzzer.map")
  elseif(UNIX AND NOT APPLE)
    target_link_options(stage18_diff_fuzzer PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/tests/scripting/stage18_diff_fuzzer.map")
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage18_diff_fuzzer PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage18_diff_fuzzer PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage18_diff_fuzzer COMMAND stage18_diff_fuzzer --self-test --timeout-lane --count 64)

  add_executable(stage18_diff_fuzzer_prod "${CMAKE_SOURCE_DIR}/tests/scripting/Stage18DiffFuzzer.cpp")
  target_include_directories(stage18_diff_fuzzer_prod PRIVATE "${CMAKE_SOURCE_DIR}" "${HL_AS_SDK_DIR}/angelscript/include" "${HL_AS_SDK_DIR}/add_on")
  target_compile_features(stage18_diff_fuzzer_prod PRIVATE cxx_std_20)
  target_compile_definitions(stage18_diff_fuzzer_prod PRIVATE HL_JIT_TEST_OBSERVER=0)
  target_link_libraries(stage18_diff_fuzzer_prod PRIVATE hl_script_runtime hl_as_jit hl_script_addons angelscript)
  target_sources(stage18_diff_fuzzer_prod PRIVATE "${HL_AS_ADDON_DIR}/weakref/weakref.cpp")
  set_target_properties(stage18_diff_fuzzer_prod PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage18_diff_fuzzer_prod PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(stage18_diff_fuzzer_prod PRIVATE /W3 /GR)
    target_link_options(stage18_diff_fuzzer_prod PRIVATE "/MAP:${CMAKE_BINARY_DIR}/tests/scripting/stage18_diff_fuzzer_prod.map")
  elseif(UNIX AND NOT APPLE)
    target_link_options(stage18_diff_fuzzer_prod PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/tests/scripting/stage18_diff_fuzzer_prod.map")
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage18_diff_fuzzer_prod PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage18_diff_fuzzer_prod PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(
    NAME stage18_diff_fuzzer_prod_parity
    COMMAND "${CMAKE_COMMAND}"
      "-DOBS_EXE=$<TARGET_FILE:stage18_diff_fuzzer>"
      "-DPROD_EXE=$<TARGET_FILE:stage18_diff_fuzzer_prod>"
      "-DSCRATCH_DIR=${CMAKE_BINARY_DIR}/fuzzer_prod_parity_runs"
      -P "${CMAKE_SOURCE_DIR}/cmake/RunFuzzerProdParity.cmake"
  )

  add_executable(stage18_jit_ceiling_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage18JitCeilingTests.cpp")
  target_include_directories(stage18_jit_ceiling_tests PRIVATE "${CMAKE_SOURCE_DIR}" "${HL_AS_SDK_DIR}/angelscript/include" "${HL_AS_SDK_DIR}/add_on")
  target_compile_features(stage18_jit_ceiling_tests PRIVATE cxx_std_20)
  target_link_libraries(stage18_jit_ceiling_tests PRIVATE hl_script_core_obs hl_script_addons angelscript)
  target_sources(stage18_jit_ceiling_tests PRIVATE "${HL_AS_ADDON_DIR}/weakref/weakref.cpp")
  set_target_properties(stage18_jit_ceiling_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage18_jit_ceiling_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(stage18_jit_ceiling_tests PRIVATE /W3 /GR)
    target_link_options(stage18_jit_ceiling_tests PRIVATE "/MAP:${CMAKE_BINARY_DIR}/tests/scripting/stage18_jit_ceiling_tests.map")
  elseif(UNIX AND NOT APPLE)
    target_link_options(stage18_jit_ceiling_tests PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/tests/scripting/stage18_jit_ceiling_tests.map")
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage18_jit_ceiling_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage18_jit_ceiling_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage18_jit_ceiling_tests COMMAND stage18_jit_ceiling_tests)

  add_executable(stage19_gameplay_bench "${CMAKE_SOURCE_DIR}/tests/scripting/Stage19GameplayBench.cpp")
  target_compile_features(stage19_gameplay_bench PRIVATE cxx_std_20)
  target_link_libraries(stage19_gameplay_bench PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage19_gameplay_bench PRIVATE HL_ENABLE_JIT=1)
  set_target_properties(stage19_gameplay_bench PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage19_gameplay_bench PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_link_options(stage19_gameplay_bench PRIVATE "/MAP:${CMAKE_BINARY_DIR}/tests/scripting/stage19_gameplay_bench.map")
  elseif(UNIX AND NOT APPLE)
    target_link_options(stage19_gameplay_bench PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/tests/scripting/stage19_gameplay_bench.map")
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage19_gameplay_bench PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage19_gameplay_bench PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage19_gameplay_bench COMMAND stage19_gameplay_bench)

  add_executable(stage19_hardening_tests
    "${CMAKE_SOURCE_DIR}/tests/scripting/Stage19HardeningTests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppSse2.cpp"
    "${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppAvx2.cpp"
  )
  target_compile_features(stage19_hardening_tests PRIVATE cxx_std_20)
  target_link_libraries(stage19_hardening_tests PRIVATE hl_script_runtime hl_as_jit)
  target_compile_definitions(stage19_hardening_tests PRIVATE HL_ENABLE_JIT=1)
  if(MSVC)
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)
      set_source_files_properties("${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppSse2.cpp" PROPERTIES
        COMPILE_OPTIONS "/arch:SSE2"
      )
    endif()
    set_source_files_properties("${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppAvx2.cpp" PROPERTIES
      COMPILE_OPTIONS "/arch:AVX2"
    )
  elseif(UNIX AND NOT APPLE)
    set_source_files_properties("${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppSse2.cpp" PROPERTIES
      COMPILE_OPTIONS "-msse2;-mno-avx;-mno-avx2"
    )
    set_source_files_properties("${CMAKE_SOURCE_DIR}/tests/scripting/Stage19MicrobenchCppAvx2.cpp" PROPERTIES
      COMPILE_OPTIONS "-mavx2"
    )
  endif()
  set_target_properties(stage19_hardening_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage19_hardening_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage19_hardening_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage19_hardening_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage19_hardening_tests COMMAND stage19_hardening_tests)

  add_executable(stage19_observer_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage19ObserverTests.cpp")
  target_include_directories(stage19_observer_tests PRIVATE "${CMAKE_SOURCE_DIR}" "${HL_AS_SDK_DIR}/angelscript/include" "${HL_AS_SDK_DIR}/add_on")
  target_compile_features(stage19_observer_tests PRIVATE cxx_std_20)
  target_link_libraries(stage19_observer_tests PRIVATE hl_script_core_obs hl_script_addons angelscript)
  set_target_properties(stage19_observer_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage19_observer_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(stage19_observer_tests PRIVATE /W3 /GR)
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage19_observer_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage19_observer_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(NAME stage19_observer_tests COMMAND stage19_observer_tests)

  file(READ "${HL_AS_TEST_FEATURE_MANIFEST}" _hl_tfj_manifest_text)
  string(REGEX MATCH "add_executable[ \t\r\n]*\\([ \t\r\n]*test_feature[ \t\r\n]+([^\\)]+)\\)" _hl_tfj_match "${_hl_tfj_manifest_text}")
  if(NOT _hl_tfj_match)
    message(FATAL_ERROR "Failed to parse test_feature source list for test_feature_jit from ${HL_AS_TEST_FEATURE_MANIFEST}")
  endif()
  string(REGEX REPLACE "[ \t\r\n]+" ";" _hl_tfj_raw_sources "${CMAKE_MATCH_1}")
  set(_hl_tfj_sources "")
  foreach(_hl_entry IN LISTS _hl_tfj_raw_sources)
    if(_hl_entry STREQUAL "")
      continue()
    endif()
    set(_hl_abs_src "${_hl_entry}")
    cmake_path(ABSOLUTE_PATH _hl_abs_src BASE_DIRECTORY "${HL_AS_TEST_FEATURE_DIR}/projects/cmake" NORMALIZE)
    if(NOT _hl_abs_src IN_LIST _hl_common_addons_norm)
      list(APPEND _hl_tfj_sources "${_hl_abs_src}")
    endif()
  endforeach()

  add_library(hl_tfj_shim STATIC "${CMAKE_SOURCE_DIR}/tests/scripting/TestFeatureJitMain.cpp")
  target_compile_features(hl_tfj_shim PRIVATE cxx_std_20)
  target_link_libraries(hl_tfj_shim PUBLIC hl_as_jit)
  set_target_properties(hl_tfj_shim PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
  )

  add_executable(test_feature_jit ${_hl_tfj_sources})
  target_include_directories(test_feature_jit PRIVATE "${HL_AS_TEST_FEATURE_DIR}/source")
  target_link_libraries(test_feature_jit PRIVATE hl_tfj_shim hl_script_addons angelscript)
  set_target_properties(test_feature_jit PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/test_feature_jit"
  )
  set(_hl_tfj_shim_sources "")
  # Exclude test files coupled to non-JIT offsets/CRC32/v1 interface; see docs/JIT_ISSUES.md.
  foreach(_hl_src IN LISTS _hl_tfj_sources)
    if(_hl_src MATCHES "/test_feature/source/"
       AND NOT _hl_src MATCHES "/test_addon_debugger\\.cpp$"
       AND NOT _hl_src MATCHES "/test_compiler\\.cpp$"
       AND NOT _hl_src MATCHES "/test_debug\\.cpp$"
       AND NOT _hl_src MATCHES "/test_shared\\.cpp$"
       AND NOT _hl_src MATCHES "/test_getset\\.cpp$"
       AND NOT _hl_src MATCHES "/test_saveload\\.cpp$"
       AND NOT _hl_src MATCHES "/utils\\.cpp$")
      list(APPEND _hl_tfj_shim_sources "${_hl_src}")
    endif()
  endforeach()
  set_target_properties(test_feature_jit PROPERTIES HL_USE_TFJ_SHIM ON)
  if(MSVC)
    set_source_files_properties(${_hl_tfj_shim_sources} PROPERTIES
      COMPILE_OPTIONS "$<$<BOOL:$<TARGET_PROPERTY:HL_USE_TFJ_SHIM>>:/FI${CMAKE_SOURCE_DIR}/tests/scripting/TestFeatureJitShim.h>"
    )
    set_target_properties(hl_tfj_shim test_feature_jit PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  else()
    set_source_files_properties(${_hl_tfj_shim_sources} PROPERTIES
      COMPILE_OPTIONS "$<$<BOOL:$<TARGET_PROPERTY:HL_USE_TFJ_SHIM>>:-include>;$<$<BOOL:$<TARGET_PROPERTY:HL_USE_TFJ_SHIM>>:${CMAKE_SOURCE_DIR}/tests/scripting/TestFeatureJitShim.h>"
    )
  endif()
  if(WIN32)
    target_link_libraries(test_feature_jit PRIVATE ws2_32)
  endif()
  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    foreach(_hl_tfj_tgt IN ITEMS hl_tfj_shim test_feature_jit)
      target_compile_options(${_hl_tfj_tgt} PRIVATE
        -fsanitize=address,undefined
        -fno-sanitize-recover=all
        -fno-omit-frame-pointer
      )
    endforeach()
    target_link_options(test_feature_jit PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()

  add_test(
    NAME test_feature_jit
    COMMAND "${CMAKE_COMMAND}"
      "-DTEST_FEATURE_EXE=$<TARGET_FILE:test_feature_jit>"
      "-DFIXTURE_SCRIPTS_DIR=${HL_AS_TEST_FEATURE_DIR}/bin/scripts"
      "-DSCRATCH_ROOT=${CMAKE_BINARY_DIR}/test_feature_jit_runs"
      "-DSANITIZERS_ENABLED=${HL_SCRIPT_SANITIZERS}"
      -P "${CMAKE_SOURCE_DIR}/cmake/RunTestFeature.cmake"
  )

  if(HL_JIT_DIAG_DUMP)
  target_compile_definitions(hl_as_jit PRIVATE HL_JIT_DIAG_DUMP=1)
endif()
if(HL_SCRIPT_SANITIZERS)
    set_tests_properties(stage4_jit_tests stage14_jit_tests stage15_jit_opt_tests stage16_entity_jit_tests stage17_stress_bench stage18_diff_fuzzer stage18_diff_fuzzer_prod_parity stage18_jit_ceiling_tests stage19_gameplay_bench stage19_hardening_tests stage19_observer_tests test_feature_jit PROPERTIES
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
    )
  endif()
endif()
