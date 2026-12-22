cmake_minimum_required(VERSION 3.25)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Build type" FORCE)
endif ()

project(twilight_vita LANGUAGES C CXX)

if (NOT VITA)
    message(FATAL_ERROR "Configure with the VitaSDK toolchain (tools/vita_build.sh does this)")
endif ()

# Optimisation of the RelWithDebInfo build. O2 (-O2 -g -DNDEBUG) is the default and the
# reference; O3 and the LTO variants are opt-in perf builds (tools/vita_perf_build.sh
# build-dir -DTWV_OPT=O3). None of them changes floating-point results: no -ffast-math,
# -ffp-contract stays GCC's default (identical at -O2 and -O3), the Cortex-A9 VFPv3 has no
# fused multiply-add, and GCC never vectorises float arithmetic onto ARMv7 NEON (flush to
# zero) without -funsafe-math-optimizations. -g is kept for crash symbols.
set(TWV_OPT "O2" CACHE STRING "Optimisation of the RelWithDebInfo build: O2, O3, O2LTO or O3LTO")
set_property(CACHE TWV_OPT PROPERTY STRINGS O2 O3 O2LTO O3LTO)
if (NOT TWV_OPT MATCHES "^(O2|O3|O2LTO|O3LTO)$")
    message(FATAL_ERROR "TWV_OPT must be O2, O3, O2LTO or O3LTO (got '${TWV_OPT}')")
endif ()
# -O3 also exploits out-of-bounds loops of the decompiled code that -O2 leaves alone: with
# loop splitting, d_a_e_rd.cpp's 11-joint loop writes field_0xabc[4] up to index 10, and GCC
# 15 bounds the loop to its first valid iteration (-Waggressive-loop-optimizations), which
# would freeze joints 4-10 of the Bulblin rider. -fno-aggressive-loop-optimizations keeps
# every such loop running its written iteration count (as the original does). -O2 needs it
# too: it already cut d_a_e_tk.cpp's mActionTimer[3] loop to 3 passes instead of the
# original's 4, so the flag applies at every level (retail behaviour).
foreach (_lang C CXX)
    string(APPEND CMAKE_${_lang}_FLAGS " -fno-aggressive-loop-optimizations")
endforeach ()
if (TWV_OPT MATCHES "^O3")
    foreach (_lang C CXX)
        string(REGEX REPLACE "(^| )-O2( |$)" "\\1-O3\\2"
                CMAKE_${_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_lang}_FLAGS_RELWITHDEBINFO}")
    endforeach ()
endif ()
set(TWV_LTO OFF)
if (TWV_OPT MATCHES "LTO$")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _twv_ipo OUTPUT _twv_ipo_log LANGUAGES C CXX)
    if (NOT _twv_ipo)
        message(FATAL_ERROR "TWV_OPT=${TWV_OPT}: the toolchain reports no LTO support: ${_twv_ipo_log}")
    endif ()
    # Targets created from here on (game, platform, fmt, abseil) compile to GCC IR;
    # vitaGL and the SDK's prebuilt libraries stay regular objects. VitaApp.cmake keeps
    # the translation units that define --wrap'd symbols out of LTO.
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    set(TWV_LTO ON)
endif ()
message(STATUS "TWV_OPT=${TWV_OPT}: C++ ${CMAKE_CXX_FLAGS_RELWITHDEBINFO}, LTO ${TWV_LTO}")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
# Static ELF only: no PIC (upstream turns it on for its shared-library platforms).
set(CMAKE_POSITION_INDEPENDENT_CODE OFF)

# Enum ABI (docs/ARCHITECTURE.md, "Enum ABI"): arm-vita-eabi defaults to
# short enums (__ARM_SIZEOF_MINIMAL_ENUM 1). The decomp, Aurora and Dusklight
# assume int-sized enums (GameCube -enum int, every desktop/mobile ABI; the mod
# API static_asserts it), so everything built from source here uses
# -fno-short-enums. Only platform/vita/sdk code, which includes psp2/SDL3
# headers whose prebuilt libraries use short enums, is built with -fshort-enums,
# and it exchanges no enum-typed data with the rest.
add_compile_options(-fno-short-enums -ffunction-sections -fdata-sections)
add_link_options(-Wl,--no-enum-size-warning -Wl,--gc-sections)

# Profile-guided build (tools/vita_pgo.sh, docs/PERFORMANCE.md). GENERATE counts how often every
# branch runs and writes the counts at the end of a test run; USE compiles with those counts:
# hot code together and laid out for the common path, cold code small and out of the way. Like
# TWV_OPT it changes no floating-point result. Code the counted runs never reached keeps the plain
# TWV_OPT treatment (-fprofile-partial-training) instead of being compiled for size.
set(TWV_PGO "OFF" CACHE STRING "Profile-guided optimisation: OFF, GENERATE or USE")
set_property(CACHE TWV_PGO PROPERTY STRINGS OFF GENERATE USE)
set(TWV_PGO_DIR "${CMAKE_SOURCE_DIR}/../pgo" CACHE PATH "Merged counts (.gcda) for TWV_PGO=USE")
get_filename_component(TWV_PGO_DIR "${TWV_PGO_DIR}" ABSOLUTE)
if (TWV_PGO STREQUAL "GENERATE")
    add_compile_options(-fprofile-generate=${TWV_PGO_DIR} -fprofile-prefix-path=${CMAKE_BINARY_DIR}
            -fprofile-info-section=twv_gcov -fprofile-update=single)
    # Nobody debugs this build, and its debug information names wrapped functions the link drops.
    add_link_options(-Wl,--strip-debug)
elseif (TWV_PGO STREQUAL "USE")
    file(GLOB _twv_counts "${TWV_PGO_DIR}/*.gcda")
    if (NOT _twv_counts)
        message(FATAL_ERROR "TWV_PGO=USE: no .gcda in ${TWV_PGO_DIR} (tools/vita_pgo.sh merge makes them)")
    endif ()
    # Nothing else tells the build system that the counts changed: with their hash in the options,
    # new counts compile everything again.
    set(_twv_hashes "")
    foreach (_twv_file IN LISTS _twv_counts)
        file(SHA256 "${_twv_file}" _twv_hash)
        string(APPEND _twv_hashes "${_twv_hash}")
    endforeach ()
    string(SHA256 _twv_hash "${_twv_hashes}")
    string(SUBSTRING "${_twv_hash}" 0 16 _twv_hash)
    list(LENGTH _twv_counts _twv_units)
    message(STATUS "TWV_PGO=USE: counts of ${_twv_units} units, ${_twv_hash}")
    # Threads share counters without locks (-fprofile-correction). A function whose branches are no
    # longer those of the counted build is compiled without counts; one that kept its shape takes the
    # old ones, which can only cost speed.
    add_compile_options(-fprofile-use=${TWV_PGO_DIR} -fprofile-prefix-path=${CMAKE_BINARY_DIR}
            -fprofile-partial-training -fprofile-correction -Wno-missing-profile -Wno-coverage-mismatch
            -DTWV_PGO_COUNTS_HASH=0x${_twv_hash})
elseif (NOT TWV_PGO STREQUAL "OFF")
    message(FATAL_ERROR "TWV_PGO must be OFF, GENERATE or USE (got '${TWV_PGO}')")
endif ()
message(STATUS "TWV_PGO=${TWV_PGO}")

include(cmake/TwvDeps.cmake)
include(cmake/DusklightSources.cmake)

# Milestone 0 aggregate: every game TU compiles for arm-vita-eabi.
add_custom_target(twv_m0_game_libs DEPENDS twv_game ${JSYSTEM_LIBRARIES})

# Milestone 1: whole-graph link with generated trap stubs -> eboot.bin / VPK.
include(cmake/VitaApp.cmake)
