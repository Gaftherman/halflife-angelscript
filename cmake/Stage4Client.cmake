if(HL_ENABLE_CLIENT_SCRIPTING OR HL_BUILD_STAGE4_TESTS)
  add_library(hl_client_script_runtime STATIC
    "${CMAKE_SOURCE_DIR}/scripting/client/ClientDefsStore.cpp"
    "${CMAKE_SOURCE_DIR}/scripting/client/ClientScriptRuntime.cpp"
  )
  target_include_directories(hl_client_script_runtime PUBLIC
    "${CMAKE_SOURCE_DIR}"
  )
  target_compile_features(hl_client_script_runtime PRIVATE cxx_std_20)
  target_link_libraries(hl_client_script_runtime PUBLIC hl_script_runtime)
  set_target_properties(hl_client_script_runtime PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
  )
  if(HL_ENABLE_JIT)
    target_compile_definitions(hl_client_script_runtime PUBLIC HL_ENABLE_JIT=1)
  endif()
  if(MSVC)
    set_target_properties(hl_client_script_runtime PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_compile_options(hl_client_script_runtime PRIVATE /W3 /GR)
  elseif(UNIX AND NOT APPLE)
    set_target_properties(hl_client_script_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(hl_client_script_runtime PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(hl_client_script_runtime PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
endif()

if(HL_BUILD_CLIENT)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
      "Half-Life GoldSrc client requires a 32-bit target (got ${CMAKE_SIZEOF_VOID_P}-byte pointers). "
      "Use Win32 on Windows or an x86 (-m32) toolchain on Linux."
    )
  endif()

  set(HL_CLIENT_SOURCES
    cl_dll/ammo.cpp
    cl_dll/ammohistory.cpp
    cl_dll/ammo_secondary.cpp
    cl_dll/battery.cpp
    cl_dll/cdll_int.cpp
    cl_dll/com_weapons.cpp
    cl_dll/death.cpp
    cl_dll/demo.cpp
    cl_dll/entity.cpp
    cl_dll/events.cpp
    cl_dll/ev_common.cpp
    cl_dll/ev_hldm.cpp
    cl_dll/flashlight.cpp
    cl_dll/GameStudioModelRenderer.cpp
    cl_dll/geiger.cpp
    cl_dll/health.cpp
    cl_dll/hl/hl_baseentity.cpp
    cl_dll/hl/hl_events.cpp
    cl_dll/hl/hl_objects.cpp
    cl_dll/hl/hl_weapons.cpp
    cl_dll/hud.cpp
    cl_dll/hud_bench.cpp
    cl_dll/hud_benchtrace.cpp
    cl_dll/hud_msg.cpp
    cl_dll/hud_redraw.cpp
    cl_dll/hud_servers.cpp
    cl_dll/hud_spectator.cpp
    cl_dll/hud_update.cpp
    cl_dll/input.cpp
    cl_dll/inputw32.cpp
    cl_dll/interpolation.cpp
    cl_dll/in_camera.cpp
    cl_dll/menu.cpp
    cl_dll/message.cpp
    cl_dll/saytext.cpp
    cl_dll/statusbar.cpp
    cl_dll/status_icons.cpp
    cl_dll/StudioModelRenderer.cpp
    cl_dll/studio_util.cpp
    cl_dll/text_message.cpp
    cl_dll/train.cpp
    cl_dll/tri.cpp
    cl_dll/util.cpp
    cl_dll/vgui_ClassMenu.cpp
    cl_dll/vgui_ControlConfigPanel.cpp
    cl_dll/vgui_CustomObjects.cpp
    cl_dll/vgui_int.cpp
    cl_dll/vgui_MOTDWindow.cpp
    cl_dll/vgui_SchemeManager.cpp
    cl_dll/vgui_ScorePanel.cpp
    cl_dll/vgui_ServerBrowser.cpp
    cl_dll/vgui_SpectatorPanel.cpp
    cl_dll/vgui_TeamFortressViewport.cpp
    cl_dll/vgui_teammenu.cpp
    cl_dll/view.cpp
    cl_dll/voice_status.cpp
    common/parsemsg.cpp
    dlls/crossbow.cpp
    dlls/crowbar.cpp
    dlls/egon.cpp
    dlls/gauss.cpp
    dlls/handgrenade.cpp
    dlls/hornetgun.cpp
    dlls/mp5.cpp
    dlls/python.cpp
    dlls/rpg.cpp
    dlls/satchel.cpp
    dlls/shotgun.cpp
    dlls/squeakgrenade.cpp
    dlls/tripmine.cpp
    dlls/wpn_shared/hl_wpn_glock.cpp
    game_shared/vgui_checkbutton2.cpp
    game_shared/vgui_grid.cpp
    game_shared/vgui_helpers.cpp
    game_shared/vgui_listbox.cpp
    game_shared/vgui_loadtga.cpp
    game_shared/vgui_scrollbar2.cpp
    game_shared/vgui_slider2.cpp
    game_shared/voice_banmgr.cpp
    pm_shared/pm_debug.c
    pm_shared/pm_math.c
    pm_shared/pm_shared.c
    public/interface.cpp
  )

  add_library(hl_client SHARED ${HL_CLIENT_SOURCES})

  target_include_directories(hl_client PRIVATE
    "${CMAKE_SOURCE_DIR}/dlls"
    "${CMAKE_SOURCE_DIR}/cl_dll"
    "${CMAKE_SOURCE_DIR}/public"
    "${CMAKE_SOURCE_DIR}/common"
    "${CMAKE_SOURCE_DIR}/pm_shared"
    "${CMAKE_SOURCE_DIR}/engine"
    "${CMAKE_SOURCE_DIR}/utils/vgui/include"
    "${CMAKE_SOURCE_DIR}/game_shared"
    "${CMAKE_SOURCE_DIR}/external"
  )

  set_target_properties(hl_client PROPERTIES
    OUTPUT_NAME "client"
    PREFIX ""
  )

  if(WIN32)
    set_target_properties(hl_client PROPERTIES SUFFIX ".dll")
    target_compile_definitions(hl_client PRIVATE
      WIN32
      _WINDOWS
      CLIENT_DLL
      CLIENT_WEAPONS
      HL_DLL
      $<$<CONFIG:Debug>:_DEBUG>
      $<$<CONFIG:Release>:NDEBUG>
    )
    if(MSVC)
      set_target_properties(hl_client PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
      )
      target_compile_options(hl_client PRIVATE
        /W3
        /GR
        $<$<CONFIG:Debug>:/Od>
        $<$<CONFIG:Release>:/O2>
        $<$<CONFIG:Release>:/Oi>
        $<$<CONFIG:Release>:/Oy->
        $<$<CONFIG:Release>:/Gy>
        $<$<CONFIG:Release>:/GL>
        $<$<CONFIG:Release>:/Zi>
      )
      target_link_options(hl_client PRIVATE
        /SUBSYSTEM:WINDOWS
        /DEBUG
        $<$<CONFIG:Debug>:/INCREMENTAL>
        $<$<CONFIG:Release>:/INCREMENTAL:NO>
        $<$<CONFIG:Release>:/LTCG>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
      )
    endif()
    target_link_libraries(hl_client PRIVATE
      "${CMAKE_SOURCE_DIR}/utils/vgui/lib/win32_vc16/vgui.lib"
      "${CMAKE_SOURCE_DIR}/lib/public/SDL2.lib"
      "${CMAKE_SOURCE_DIR}/lib/public/game_controls.lib"
      wsock32.lib
    )
  elseif(UNIX AND NOT APPLE)
    set_target_properties(hl_client PROPERTIES
      SUFFIX ".so"
      CXX_STANDARD 11
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS ON
    )
    target_compile_definitions(hl_client PRIVATE
      POSIX
      _POSIX
      LINUX
      _LINUX
      GNUC
      HL1
      CLIENT_DLL
      CLIENT_WEAPONS
      HL_DLL
      NO_MALLOC_OVERRIDE
      DISABLE_JUMP_ORIGIN
      DISABLE_VEC_ORIGIN
      stricmp=strcasecmp
      _strnicmp=strncasecmp
      strnicmp=strncasecmp
      _snprintf=snprintf
      _vsnprintf=vsnprintf
      _snwprintf=swprintf
      _alloca=alloca
      $<$<CONFIG:Debug>:_DEBUG>
      $<$<CONFIG:Release>:NDEBUG>
    )
    target_compile_options(hl_client PRIVATE
      -fno-delete-null-pointer-checks
      -fvisibility=hidden
      -fno-strict-aliasing
      -march=pentium-m
      -mfpmath=387
      -gdwarf-2
      -g2
      -Werror=return-type
      -w
      $<$<CONFIG:Release>:-O3>
      $<$<COMPILE_LANGUAGE:CXX>:-fpermissive>
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      target_compile_options(hl_client PRIVATE
        -fexpensive-optimizations
        $<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>
      )
    endif()
    target_link_options(hl_client PRIVATE
      -gdwarf-2
      -g2
      "LINKER:-rpath,\$ORIGIN"
      "LINKER:-rpath,\$ORIGIN/../.."
    )
    target_link_directories(hl_client PRIVATE "${CMAKE_SOURCE_DIR}/linux")
    target_link_libraries(hl_client PRIVATE
      "-l:vgui.so"
      "-l:libSDL2-2.0.so.0"
      m
      stdc++
    )
  else()
    message(FATAL_ERROR "Unsupported platform for GoldSrc client target hl_client.")
  endif()

  if(HL_ENABLE_CLIENT_SCRIPTING)
    add_library(hl_client_script_bridge STATIC "${CMAKE_SOURCE_DIR}/cl_dll/client_script_bridge.cpp")
    target_include_directories(hl_client_script_bridge PRIVATE
      "${CMAKE_SOURCE_DIR}"
      "${CMAKE_SOURCE_DIR}/dlls"
      "${CMAKE_SOURCE_DIR}/cl_dll"
      "${CMAKE_SOURCE_DIR}/public"
      "${CMAKE_SOURCE_DIR}/common"
      "${CMAKE_SOURCE_DIR}/pm_shared"
      "${CMAKE_SOURCE_DIR}/engine"
      "${CMAKE_SOURCE_DIR}/utils/vgui/include"
      "${CMAKE_SOURCE_DIR}/game_shared"
      "${CMAKE_SOURCE_DIR}/external"
    )
    target_compile_features(hl_client_script_bridge PRIVATE cxx_std_20)
    set_target_properties(hl_client_script_bridge PROPERTIES
      CXX_STANDARD 20
      CXX_STANDARD_REQUIRED ON
    )
    target_compile_definitions(hl_client_script_bridge PRIVATE
      HL_ENABLE_CLIENT_SCRIPTING=1
      CLIENT_DLL
      CLIENT_WEAPONS
      HL_DLL
      $<$<CONFIG:Debug>:_DEBUG>
      $<$<CONFIG:Release>:NDEBUG>
    )
    if(WIN32)
      target_compile_definitions(hl_client_script_bridge PRIVATE WIN32 _WINDOWS)
      if(MSVC)
        set_target_properties(hl_client_script_bridge PROPERTIES
          MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
        target_compile_options(hl_client_script_bridge PRIVATE
          /W3
          /GR
          $<$<CONFIG:Debug>:/Od>
          $<$<CONFIG:Release>:/O2>
          $<$<CONFIG:Release>:/Oi>
          $<$<CONFIG:Release>:/Oy->
          $<$<CONFIG:Release>:/Gy>
          $<$<CONFIG:Release>:/GL>
          $<$<CONFIG:Release>:/Zi>
        )
      endif()
    elseif(UNIX AND NOT APPLE)
      set_target_properties(hl_client_script_bridge PROPERTIES POSITION_INDEPENDENT_CODE ON)
      target_compile_definitions(hl_client_script_bridge PRIVATE
        POSIX _POSIX LINUX _LINUX GNUC HL1 NO_MALLOC_OVERRIDE
        DISABLE_JUMP_ORIGIN DISABLE_VEC_ORIGIN
        stricmp=strcasecmp
        _strnicmp=strncasecmp
        strnicmp=strncasecmp
        _snprintf=snprintf
        _vsnprintf=vsnprintf
        _snwprintf=swprintf
        _alloca=alloca
      )
      target_compile_options(hl_client_script_bridge PRIVATE
        -fno-delete-null-pointer-checks
        -fvisibility=hidden
        -fno-strict-aliasing
        -march=pentium-m
        -mfpmath=387
        -gdwarf-2
        -g2
        -Werror=return-type
        -w
        $<$<CONFIG:Release>:-O3>
        -fpermissive
      )
    endif()
    target_link_libraries(hl_client_script_bridge PRIVATE hl_client_script_runtime)
    target_compile_definitions(hl_client PRIVATE HL_ENABLE_CLIENT_SCRIPTING=1)
    target_link_libraries(hl_client PRIVATE hl_client_script_bridge)
  endif()
  if(TARGET hl_as_aot_compiler)
    target_link_libraries(hl_as_aot_compiler PRIVATE hl_client_script_runtime)
    target_compile_definitions(hl_as_aot_compiler PRIVATE HL_ENABLE_CLIENT_AOT=1)
  endif()
endif()

if(HL_BUILD_STAGE4_TESTS)
  add_executable(client_runtime_tests "${CMAKE_SOURCE_DIR}/tests/scripting/ClientRuntimeTests.cpp")
  target_compile_features(client_runtime_tests PRIVATE cxx_std_20)
  target_link_libraries(client_runtime_tests PRIVATE hl_client_script_runtime)
  set_target_properties(client_runtime_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(client_runtime_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(client_runtime_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(client_runtime_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(
    NAME client_runtime_tests
    COMMAND client_runtime_tests
  )
  if(HL_SCRIPT_SANITIZERS)
    set_tests_properties(client_runtime_tests PROPERTIES
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
    )
  endif()

  add_executable(stage11_client_tests "${CMAKE_SOURCE_DIR}/tests/scripting/Stage11ClientTests.cpp")
  target_compile_features(stage11_client_tests PRIVATE cxx_std_20)
  target_link_libraries(stage11_client_tests PRIVATE hl_client_script_runtime)
  set_target_properties(stage11_client_tests PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/scripting"
  )
  if(MSVC)
    set_target_properties(stage11_client_tests PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
  endif()
  if(HL_SCRIPT_SANITIZERS)
    target_compile_options(stage11_client_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
    target_link_options(stage11_client_tests PRIVATE
      -fsanitize=address,undefined
      -fno-sanitize-recover=all
      -fno-omit-frame-pointer
    )
  endif()
  add_test(
    NAME stage11_client_tests
    COMMAND stage11_client_tests "${CMAKE_SOURCE_DIR}/mod/half-life-angelscript/scripts/client"
  )
  if(HL_SCRIPT_SANITIZERS)
    set_tests_properties(stage11_client_tests PROPERTIES
      ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:symbolize=1:exitcode=1;UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1;LSAN_OPTIONS=exitcode=1"
    )
  endif()

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME stage4_template_tests
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/eval/test_template.py"
    )
  endif()
endif()
