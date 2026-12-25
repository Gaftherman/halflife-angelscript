set(HL_RUNTIME_SOURCES
  "${CMAKE_SOURCE_DIR}/scripting/core/HookTable.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/core/ScriptContextPool.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/core/ScriptJitManager.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/core/ScriptMathBindings.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/core/ScriptMetadata.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/core/ScriptModuleManager.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/EntityFactoryHook.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptScheduleRegistry.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptAiBindings.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptBindings.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptDispatchRegistry.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptEntityRegistry.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptEntVars.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptGameRulesRegistry.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptHookRegistry.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptMetadataBinder.cpp"
  "${CMAKE_SOURCE_DIR}/scripting/hl1/ScriptRuntime.cpp"
)

add_library(hl_script_runtime STATIC ${HL_RUNTIME_SOURCES})
target_include_directories(hl_script_runtime PUBLIC "${CMAKE_SOURCE_DIR}")
target_compile_features(hl_script_runtime PUBLIC cxx_std_20)
target_link_libraries(hl_script_runtime PUBLIC hl_script_engine hl_asbind20)
set_target_properties(hl_script_runtime PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
)

if(MSVC)
  set_target_properties(hl_script_runtime PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
endif()

if(UNIX AND NOT APPLE)
  set_target_properties(hl_script_runtime PROPERTIES
    POSITION_INDEPENDENT_CODE ON
  )
endif()

if(HL_BUILD_RUNTIME_TESTS)
  add_executable(script_runtime_tests "${CMAKE_SOURCE_DIR}/tests/scripting/RuntimeTests.cpp")
  target_compile_features(script_runtime_tests PRIVATE cxx_std_20)
  target_link_libraries(script_runtime_tests PRIVATE hl_script_runtime)
  set_target_properties(script_runtime_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(script_runtime_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
endif()

if(HL_SCRIPT_SANITIZERS)
  set(_hl_rt_san_flags
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
  )
  target_compile_options(hl_script_runtime PRIVATE ${_hl_rt_san_flags})
  if(HL_BUILD_RUNTIME_TESTS)
    target_compile_options(script_runtime_tests PRIVATE ${_hl_rt_san_flags})
    target_link_options(script_runtime_tests PRIVATE ${_hl_rt_san_flags})
  endif()
endif()

if(HL_BUILD_RUNTIME_TESTS)
  add_test(
    NAME script_runtime_tests
    COMMAND script_runtime_tests "${CMAKE_SOURCE_DIR}/tests/scripting/stage2_fixtures"
  )
  if(HL_SCRIPT_SANITIZERS)
    set_tests_properties(script_runtime_tests PROPERTIES
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
    )
  endif()
endif()
