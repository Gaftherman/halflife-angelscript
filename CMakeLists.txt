cmake_minimum_required(VERSION 3.18)

# C stays enabled because pm_shared/*.c are pure C units; C++20 is reserved for future targets.
project(halflife_angelscript LANGUAGES C CXX)

option(HL_BUILD_SERVER "Build GoldSrc server target hl" ON)
option(HL_BUILD_SCRIPT_TESTS "Build AngelScript engine, smoke tests, and official suite" OFF)
option(HL_ENABLE_SCRIPTING "Link Stage 2 AngelScript runtime into GoldSrc server target hl" OFF)
option(HL_BUILD_RUNTIME_TESTS "Build Stage 2 portable runtime unit tests" OFF)
option(HL_ENABLE_STAGE3_CODEGEN "Enable Stage 3 Clang AST codegen and CZombie::TakeDamage pilot dispatch" OFF)
option(HL_ENABLE_STAGE3_TEST_COMMANDS "Expose Stage 3 server acceptance test commands" OFF)
option(HL_BUILD_CODEGEN_TESTS "Build Stage 3 codegen and dispatch CTest suites" OFF)
option(HL_ENABLE_JIT "Enable unified in-process AsmJit native JIT (Win32 x86, Linux x86, Linux x64)" OFF)
option(HL_BUILD_STAGE4_TESTS "Build Stage 4/14 JIT, client runtime, official JIT suite, and template CTests" OFF)
option(HL_BUILD_CLIENT "Build GoldSrc client target client" OFF)
option(HL_ENABLE_CLIENT_SCRIPTING "Link Stage 4 AngelScript runtime into GoldSrc client target" OFF)

if(HL_ENABLE_SCRIPTING OR HL_BUILD_SCRIPT_TESTS OR HL_BUILD_RUNTIME_TESTS OR HL_ENABLE_STAGE3_CODEGEN OR HL_BUILD_CODEGEN_TESTS OR HL_ENABLE_JIT OR HL_BUILD_STAGE4_TESTS OR HL_ENABLE_CLIENT_SCRIPTING)
  if(CMAKE_VERSION VERSION_LESS 3.26)
    message(FATAL_ERROR "AngelScript targets require CMake 3.26 or newer (got ${CMAKE_VERSION}).")
  endif()
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Stage1Scripting.cmake")
  if(HL_ENABLE_SCRIPTING OR HL_BUILD_RUNTIME_TESTS OR HL_ENABLE_STAGE3_CODEGEN OR HL_BUILD_CODEGEN_TESTS OR HL_ENABLE_JIT OR HL_BUILD_STAGE4_TESTS OR HL_ENABLE_CLIENT_SCRIPTING)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Stage2Runtime.cmake")
  endif()
  if(HL_ENABLE_JIT)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Stage4Jit.cmake")
  endif()
  if(HL_ENABLE_STAGE3_CODEGEN OR HL_BUILD_CODEGEN_TESTS)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Stage3Codegen.cmake")
  endif()
endif()

if(HL_BUILD_SERVER)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
      "Half-Life GoldSrc server requires a 32-bit target (got ${CMAKE_SIZEOF_VOID_P}-byte pointers). "
      "Use Win32 on Windows or an x86 (-m32) toolchain on Linux."
    )
  endif()

set(HL_SHARED_SOURCES
  dlls/aflock.cpp
  dlls/agrunt.cpp
  dlls/airtank.cpp
  dlls/animating.cpp
  dlls/animation.cpp
  dlls/apache.cpp
  dlls/barnacle.cpp
  dlls/barney.cpp
  dlls/bigmomma.cpp
  dlls/bloater.cpp
  dlls/bmodels.cpp
  dlls/bullsquid.cpp
  dlls/buttons.cpp
  dlls/cbase.cpp
  dlls/client.cpp
  dlls/combat.cpp
  dlls/controller.cpp
  dlls/crossbow.cpp
  dlls/crowbar.cpp
  dlls/defaultai.cpp
  dlls/doors.cpp
  dlls/effects.cpp
  dlls/egon.cpp
  dlls/explode.cpp
  dlls/flyingmonster.cpp
  dlls/func_break.cpp
  dlls/func_tank.cpp
  dlls/game.cpp
  dlls/gamerules.cpp
  dlls/gargantua.cpp
  dlls/gauss.cpp
  dlls/genericmonster.cpp
  dlls/ggrenade.cpp
  dlls/globals.cpp
  dlls/gman.cpp
  dlls/h_ai.cpp
  dlls/h_battery.cpp
  dlls/h_cine.cpp
  dlls/h_cycler.cpp
  dlls/h_export.cpp
  dlls/handgrenade.cpp
  dlls/hassassin.cpp
  dlls/headcrab.cpp
  dlls/healthkit.cpp
  dlls/hgrunt.cpp
  dlls/hornet.cpp
  dlls/hornetgun.cpp
  dlls/houndeye.cpp
  dlls/ichthyosaur.cpp
  dlls/islave.cpp
  dlls/items.cpp
  dlls/leech.cpp
  dlls/lights.cpp
  dlls/maprules.cpp
  dlls/monstermaker.cpp
  dlls/monsters.cpp
  dlls/monsterstate.cpp
  dlls/mortar.cpp
  dlls/mp5.cpp
  dlls/multiplay_gamerules.cpp
  dlls/nihilanth.cpp
  dlls/nodes.cpp
  dlls/observer.cpp
  dlls/osprey.cpp
  dlls/pathcorner.cpp
  dlls/plane.cpp
  dlls/plats.cpp
  dlls/player.cpp
  dlls/python.cpp
  dlls/rat.cpp
  dlls/roach.cpp
  dlls/rpg.cpp
  dlls/satchel.cpp
  dlls/schedule.cpp
  dlls/scientist.cpp
  dlls/scripted.cpp
  dlls/shotgun.cpp
  dlls/singleplay_gamerules.cpp
  dlls/skill.cpp
  dlls/sound.cpp
  dlls/soundent.cpp
  dlls/spectator.cpp
  dlls/squadmonster.cpp
  dlls/squeakgrenade.cpp
  dlls/subs.cpp
  dlls/talkmonster.cpp
  dlls/teamplay_gamerules.cpp
  dlls/tempmonster.cpp
  dlls/tentacle.cpp
  dlls/triggers.cpp
  dlls/tripmine.cpp
  dlls/turret.cpp
  dlls/util.cpp
  dlls/weapons.cpp
  dlls/world.cpp
  dlls/wpn_shared/hl_wpn_glock.cpp
  dlls/xen.cpp
  dlls/zombie.cpp
  game_shared/voice_gamemgr.cpp
  pm_shared/pm_debug.c
  pm_shared/pm_math.c
  pm_shared/pm_shared.c
)

# Valve's linux/Makefile.hldll compiles vehicle.cpp; projects/vs2019/hldll.vcxproj omits it.
set(HL_LINUX_ONLY_SOURCES
  dlls/vehicle.cpp
)

if(HL_ENABLE_STAGE3_CODEGEN)
  foreach(_rel_tu IN LISTS HL_REFLECTED_SOURCES)
    list(REMOVE_ITEM HL_SHARED_SOURCES "${_rel_tu}")
  endforeach()
  list(APPEND HL_SHARED_SOURCES ${HL_GENERATED_TU_OUTPUTS})
endif()

add_library(hl SHARED ${HL_SHARED_SOURCES})

if(HL_ENABLE_STAGE3_CODEGEN)
  add_dependencies(hl hl_stage3_codegen)
  target_compile_definitions(hl PRIVATE HL_ENABLE_STAGE3_CODEGEN=1)
endif()

target_include_directories(hl PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/dlls"
  "${CMAKE_CURRENT_SOURCE_DIR}/engine"
  "${CMAKE_CURRENT_SOURCE_DIR}/common"
  "${CMAKE_CURRENT_SOURCE_DIR}/pm_shared"
  "${CMAKE_CURRENT_SOURCE_DIR}/game_shared"
  "${CMAKE_CURRENT_SOURCE_DIR}/public"
)

set_target_properties(hl PROPERTIES
  OUTPUT_NAME "hl"
  PREFIX ""
)

if(WIN32)
  set_target_properties(hl PROPERTIES
    SUFFIX ".dll"
  )

  # Export GiveFnptrsToDll @1 and match .data READ WRITE from hldll.vcxproj.
  target_sources(hl PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls/hl.def"
  )

  target_compile_definitions(hl PRIVATE
    WIN32
    _WINDOWS
    QUIVER
    VOXEL
    QUAKE2
    VALVE_DLL
    CLIENT_WEAPONS
    $<$<CONFIG:Debug>:_DEBUG>
    $<$<CONFIG:Release>:NDEBUG>
  )

  if(MSVC)
    set_target_properties(hl PROPERTIES
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )

    target_compile_options(hl PRIVATE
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

    target_link_options(hl PRIVATE
      /SUBSYSTEM:WINDOWS
      /DEBUG
      $<$<CONFIG:Debug>:/INCREMENTAL>
      $<$<CONFIG:Release>:/INCREMENTAL:NO>
      $<$<CONFIG:Release>:/LTCG>
      $<$<CONFIG:Release>:/OPT:REF>
      $<$<CONFIG:Release>:/OPT:ICF>
    )
  endif()
elseif(UNIX AND NOT APPLE)
  set_target_properties(hl PROPERTIES
    SUFFIX ".so"
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS ON
  )

  target_sources(hl PRIVATE ${HL_LINUX_ONLY_SOURCES})

  target_compile_definitions(hl PRIVATE
    POSIX
    _POSIX
    LINUX
    _LINUX
    GNUC
    HL1
    stricmp=strcasecmp
    _strnicmp=strncasecmp
    strnicmp=strncasecmp
    _snprintf=snprintf
    _vsnprintf=vsnprintf
    _alloca=alloca
    QUIVER
    QUAKE2
    VALVE_DLL
    NO_MALLOC_OVERRIDE
    CLIENT_WEAPONS
    $<$<CONFIG:Debug>:_DEBUG>
    $<$<CONFIG:Release>:NDEBUG>
  )

  # Match Valve's linux/Makefile flags; x87 FP and null-check flags preserve legacy GoldSrc semantics.
  target_compile_options(hl PRIVATE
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
    target_compile_options(hl PRIVATE
      -fexpensive-optimizations
      $<$<COMPILE_LANGUAGE:CXX>:-fno-gnu-unique>
    )
  endif()

  target_link_options(hl PRIVATE
    -gdwarf-2
    -g2
    "LINKER:-Map,${CMAKE_CURRENT_BINARY_DIR}/hl.so_map.txt"
  )

  target_link_libraries(hl PRIVATE
    m
    stdc++
  )
else()
  message(FATAL_ERROR "Unsupported platform for GoldSrc server target hl.")
endif()

if(HL_ENABLE_SCRIPTING)
  add_library(hl_script_bridge STATIC "${CMAKE_CURRENT_SOURCE_DIR}/dlls/script_bridge.cpp")
  target_include_directories(hl_script_bridge PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/dlls"
    "${CMAKE_CURRENT_SOURCE_DIR}/engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
    "${CMAKE_CURRENT_SOURCE_DIR}/pm_shared"
    "${CMAKE_CURRENT_SOURCE_DIR}/game_shared"
    "${CMAKE_CURRENT_SOURCE_DIR}/public"
  )
  target_compile_features(hl_script_bridge PRIVATE cxx_std_20)
  set_target_properties(hl_script_bridge PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
  )
  target_compile_definitions(hl_script_bridge PRIVATE
    HL_ENABLE_SCRIPTING=1
    VALVE_DLL
    CLIENT_WEAPONS
    $<$<CONFIG:Debug>:_DEBUG>
    $<$<CONFIG:Release>:NDEBUG>
  )
  if(WIN32)
    target_compile_definitions(hl_script_bridge PRIVATE WIN32 _WINDOWS QUIVER VOXEL QUAKE2)
    if(MSVC)
      set_target_properties(hl_script_bridge PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
      )
      target_compile_options(hl_script_bridge PRIVATE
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
    set_target_properties(hl_script_bridge PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(hl_script_bridge PRIVATE
      POSIX _POSIX LINUX _LINUX GNUC HL1
      stricmp=strcasecmp
      _strnicmp=strncasecmp
      strnicmp=strncasecmp
      _snprintf=snprintf
      _vsnprintf=vsnprintf
      _alloca=alloca
      QUIVER QUAKE2 NO_MALLOC_OVERRIDE
    )
    target_compile_options(hl_script_bridge PRIVATE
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
  target_link_libraries(hl_script_bridge PRIVATE hl_script_runtime)
  if(HL_ENABLE_STAGE3_CODEGEN)
    add_dependencies(hl_script_bridge hl_stage3_codegen)
    target_sources(hl_script_bridge PRIVATE "${HL_STAGE3_DISPATCH_CPP}" "${HL_STAGE5_FIELDS_CPP}" "${HL_AS_HOOKS_CPP}")
    target_include_directories(hl_script_bridge PRIVATE "${HL_STAGE3_GEN_DIR}/cpp")
    target_compile_definitions(hl_script_bridge PRIVATE HL_ENABLE_STAGE3_CODEGEN=1)
  endif()
  if(HL_ENABLE_STAGE3_TEST_COMMANDS)
    target_compile_definitions(hl_script_bridge PRIVATE HL_ENABLE_STAGE3_TEST_COMMANDS=1)
  endif()
  target_compile_definitions(hl PRIVATE HL_ENABLE_SCRIPTING=1)
  target_link_libraries(hl PRIVATE hl_script_bridge)
endif()
endif()

if(HL_BUILD_CLIENT OR HL_ENABLE_CLIENT_SCRIPTING OR HL_BUILD_STAGE4_TESTS)
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Stage4Client.cmake")
endif()

if(HL_BUILD_SCRIPT_TESTS OR HL_BUILD_RUNTIME_TESTS OR HL_BUILD_CODEGEN_TESTS OR HL_BUILD_STAGE4_TESTS)
  enable_testing()
endif()
