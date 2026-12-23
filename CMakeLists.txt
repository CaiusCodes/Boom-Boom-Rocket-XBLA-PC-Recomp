# boom_boom_rocket - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(boom_boom_rocket LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BBR_GAME_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/private/input" CACHE PATH "Private extracted original game")
set(BBR_SDK_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/out/sdk-install" CACHE PATH "Pinned patched SDK install prefix")
if(NOT EXISTS "${BBR_SDK_PREFIX}/lib/cmake/rexglue/rexglueConfig.cmake")
    message(FATAL_ERROR "BBR's pinned SDK install is missing at ${BBR_SDK_PREFIX}; run tools/Setup-Sdk.ps1")
endif()
set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
set(rexglue_DIR "${BBR_SDK_PREFIX}/lib/cmake/rexglue" CACHE PATH "BBR's pinned ReXGlue package" FORCE)
list(PREPEND CMAKE_PREFIX_PATH "${BBR_SDK_PREFIX}")
function(bbr_check_sdk_dependency_dirs)
    foreach(_package SDL3 Snappy fmt spdlog utf8cpp)
        if(DEFINED ${_package}_DIR AND NOT "${${_package}_DIR}" STREQUAL "")
            cmake_path(IS_PREFIX BBR_SDK_PREFIX "${${_package}_DIR}" NORMALIZE _is_local)
            if(NOT _is_local)
                message(FATAL_ERROR "${_package}_DIR points outside BBR's pinned SDK: ${${_package}_DIR}. Clear stale package cache entries with cmake -U '*_DIR' --preset win-amd64-release")
            endif()
        endif()
    endforeach()
endfunction()
bbr_check_sdk_dependency_dirs()
# Prevent assert/__FILE__ strings from disclosing the developer's checkout.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options("-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/=project/")
    # SDK sources compiled into the game (e.g. share/rexglue/rex_app.cpp) can
    # come from an SDK install outside the checkout; map that prefix too.
    add_compile_options("-ffile-prefix-map=${BBR_SDK_PREFIX}/=sdk/")
endif()

include(generated/rexglue.cmake)

# CPU level for everything x86-64 that ships: the recompiled game code, the
# Plume plugin, and (through tools/Build-Sdk.ps1 / tools/build_sdk.sh) every SDK
# DLL and static library. x86-64-v2 = SSE4.2 + POPCNT, so the game runs on
# CPUs without AVX/AVX2 (Pentium/Celeron, Sandy/Ivy Bridge, AMD FX). The
# recompiler's SIMD goes through SIMDe and the SDK has no hand-written AVX, so
# this is only a compiler flag.
# v0.9.2 and older were built for x86-64-v3; on those CPUs Windows stopped the
# game with 0xC0000142 (most likely an AVX2 instruction while rexruntime.dll
# initialised) or 0xC000001D. Every object must share this level: one LZCNT/TZCNT left in an
# x86-64-v3 object runs silently as BSR/BSF on an older CPU and gives wrong
# results instead of crashing. -ffp-contract=off keeps floating-point results
# bit-identical whatever the level: only explicit std::fma is fused.
# (BBR_HOST_ISA, the old name of this setting, defaulted to x86-64-v3 and is
# ignored so that existing build folders cannot keep that value.)
set(BBR_X86_MARCH "x86-64-v2" CACHE STRING
    "CPU level (-march) for the game, the Plume plugin and the SDK; must match the SDK install")
if(DEFINED CACHE{BBR_HOST_ISA})
    message(STATUS "Ignoring old cache entry BBR_HOST_ISA=${BBR_HOST_ISA}; BBR_X86_MARCH=${BBR_X86_MARCH} is used")
    unset(BBR_HOST_ISA CACHE)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
    # Build-Sdk.ps1 / build_sdk.sh record the level the SDK was built at. An SDK
    # built before this check (x86-64-v3) has no record and must be rebuilt.
    set(_bbr_sdk_march_file "${BBR_SDK_PREFIX}/share/rexglue/bbr-x86-march.txt")
    if(EXISTS "${_bbr_sdk_march_file}")
        file(STRINGS "${_bbr_sdk_march_file}" _bbr_sdk_march LIMIT_COUNT 1)
    else()
        set(_bbr_sdk_march "x86-64-v3 (no record)")
    endif()
    if(NOT _bbr_sdk_march STREQUAL BBR_X86_MARCH)
        message(FATAL_ERROR "The SDK in ${BBR_SDK_PREFIX} was built for ${_bbr_sdk_march}, "
            "but BBR_X86_MARCH is ${BBR_X86_MARCH}. Rebuild it: tools/Build-Sdk.ps1 (Windows) "
            "or tools/build_sdk.sh (Linux).")
    endif()
endif()
function(bbr_apply_host_isa target)
    if(BBR_X86_MARCH AND CMAKE_CXX_COMPILER_ID MATCHES "Clang"
       AND CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64")
        target_compile_options(${target} PRIVATE "-march=${BBR_X86_MARCH}" -ffp-contract=off)
    endif()
endfunction()
bbr_check_sdk_dependency_dirs()

# Sources
set(BOOMBOOMROCKET_SOURCES
    src/main.cpp
    src/local_multiplayer.cpp
    src/visualiser_music.cpp
    src/song_clock.cpp
    src/frame_step.cpp
    src/gpu_wait.cpp
    src/judge_span.cpp
    src/intro_skip.cpp
    src/widescreen.cpp
    src/crash_report.cpp
)

if(WIN32)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/game.ico"
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/New-FireworkIcon.ps1"
            -OutputPath "${CMAKE_CURRENT_BINARY_DIR}/game.ico" -Design Game
        DEPENDS tools/New-FireworkIcon.ps1 VERBATIM)
    find_program(BBR_RC rc)
    if(NOT BBR_RC)
        file(GLOB BBR_KIT_RCS "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64/rc.exe")
        list(SORT BBR_KIT_RCS COMPARE NATURAL ORDER DESCENDING)
        list(LENGTH BBR_KIT_RCS BBR_KIT_COUNT)
        if(BBR_KIT_COUNT EQUAL 0)
            message(FATAL_ERROR "Windows SDK resource compiler not found; install the Windows SDK or set BBR_RC.")
        endif()
        list(GET BBR_KIT_RCS 0 BBR_RC)
    endif()
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/game.res"
        COMMAND "${BBR_RC}" /nologo /i "${CMAKE_CURRENT_BINARY_DIR}"
            /fo "${CMAKE_CURRENT_BINARY_DIR}/game.res" "${CMAKE_CURRENT_SOURCE_DIR}/src/game.rc"
        DEPENDS src/game.rc "${CMAKE_CURRENT_BINARY_DIR}/game.ico" VERBATIM)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/game.res" PROPERTIES EXTERNAL_OBJECT TRUE)
    list(APPEND BOOMBOOMROCKET_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/game.res")
    add_executable(boom_boom_rocket WIN32 ${BOOMBOOMROCKET_SOURCES})
    target_include_directories(boom_boom_rocket PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
else()
    add_executable(boom_boom_rocket ${BOOMBOOMROCKET_SOURCES})
endif()

# Experimental native renderer plugin (Settings > Graphics > Renderer). Off by
# default; Classic (xenos) is always built and is the default renderer.
option(BBR_NATIVE_RENDERER "Build the experimental native (Plume) renderer plugin" OFF)
set(BBR_GPU_PLUGINS xenos)
if(BBR_NATIVE_RENDERER)
    include(cmake/rexgpu_native.cmake)
    if(TARGET rexgpu-native)
        list(APPEND BBR_GPU_PLUGINS native)
    endif()
endif()

rexglue_setup_target(boom_boom_rocket GPU_PLUGINS ${BBR_GPU_PLUGINS})
bbr_apply_host_isa(boom_boom_rocket)
if(UNIX AND NOT APPLE)
    # The SDK gives the game a $ORIGIN search path but stages the runtime
    # library beside it only on Windows; do the same here so the build folder
    # runs as is (tools/make_linux_release.sh packs from it).
    add_custom_command(TARGET boom_boom_rocket POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:rex::runtime> $<TARGET_FILE_DIR:boom_boom_rocket>
        VERBATIM)
endif()

# Explicit diagnostic target; never included in a portable payload.
add_executable(bbr_input_tests EXCLUDE_FROM_ALL tests/keyboard_driver_test.cpp src/visualiser_music.cpp)
target_include_directories(bbr_input_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(bbr_input_tests PRIVATE rex::runtime)
target_compile_definitions(bbr_input_tests PRIVATE BBR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(bbr_profile_tests EXCLUDE_FROM_ALL tests/profile_welcome_test.cpp)
target_include_directories(bbr_profile_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(bbr_keycap_tests EXCLUDE_FROM_ALL tests/keycap_icons_test.cpp)
target_include_directories(bbr_keycap_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(bbr_timing_tests EXCLUDE_FROM_ALL tests/timing_calibration_test.cpp)
target_include_directories(bbr_timing_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(bbr_user_data_tests EXCLUDE_FROM_ALL tests/user_data_location_test.cpp)
target_include_directories(bbr_user_data_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
add_executable(bbr_player_name_tests EXCLUDE_FROM_ALL tests/player_name_test.cpp)
target_include_directories(bbr_player_name_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(bbr_player_name_tests PRIVATE BBR_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

# Isolated UI probe supplies a second synthetic pad using IJKL/U/O/N/M/F6.
# Production never includes this driver and requires two physical controllers.
add_executable(boom_boom_rocket_multiplayer_probe EXCLUDE_FROM_ALL WIN32 ${BOOMBOOMROCKET_SOURCES})
target_include_directories(boom_boom_rocket_multiplayer_probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(boom_boom_rocket_multiplayer_probe PRIVATE BBR_MULTIPLAYER_TEST=1)
rexglue_setup_target(boom_boom_rocket_multiplayer_probe GPU_PLUGINS xenos)
bbr_apply_host_isa(boom_boom_rocket_multiplayer_probe)

add_executable(bbr_multiplayer_tests EXCLUDE_FROM_ALL tests/local_multiplayer_test.cpp src/local_multiplayer.cpp)
target_include_directories(bbr_multiplayer_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(bbr_multiplayer_tests PRIVATE rex::runtime)
