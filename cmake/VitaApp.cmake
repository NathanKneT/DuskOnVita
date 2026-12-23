# Milestone 1: link the real game graph into a Vita executable.
#
#   twv_link_probe   main + runtime + game libraries, unresolved symbols allowed
#   gen_stubs.py     every strong undefined symbol -> named trap stub (or zeroed data)
#   twilight_vita    same inputs + generated stubs, strict link -> eboot.bin -> VPK
#
# The stub list (link_report.txt) is the measured porting backlog: Aurora, Borealis,
# Dusklight platform code and SDL3 that the Vita build does not provide yet.
include_guard(GLOBAL)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(TWV_TITLE_ID "TWVT00001")
set(TWV_VERSION "00.01" CACHE STRING "App version in param.sfo and on the settings page (NN.NN)")
# The name under the bubble on the home screen. A release build passes its own (-DTWV_APP_NAME=...).
set(TWV_APP_NAME "DuskOnVita (dev)" CACHE STRING "App name in param.sfo")
# The executable's name in a test package that holds two builds (runtime/run_sequence.hpp).
set(TWV_BUILD_NAME "eboot" CACHE STRING "This build's name for --vita-build: NAME.bin in the package")
option(TWV_VITA_RENDER_BUNDLE "Compile startup-selectable grouped Vita rendering optimizations" OFF)
option(TWV_VITA_GX_FAST_DECODE "Compile startup-selectable exact GX decode and cached shader-info reuse" OFF)

# SDK domain: psp2 headers and prebuilt SDK libraries, default short enums.
add_library(twv_vita_runtime STATIC
        platform/vita/runtime/telemetry.cpp
        platform/vita/runtime/system_probe.cpp
        platform/vita/runtime/stub_trap.cpp
        platform/vita/runtime/fault_receipts.cpp
        platform/vita/runtime/run_control.cpp
        platform/vita/runtime/gx_thread.cpp
        platform/vita/runtime/fast_shadow_collect.cpp
        platform/vita/runtime/fast_actors.cpp
        platform/vita/runtime/fast_painter.cpp
        platform/vita/runtime/cpu_counters.cpp
        platform/vita/runtime/player_settings.cpp
        platform/vita/runtime/system_params.cpp
        platform/vita/gfx_vgl/bundle_options.cpp
        platform/vita/gfx_vgl/gx_fast_control.cpp
        platform/vita/audio/audio_out.cpp)
set_property(SOURCE platform/vita/gfx_vgl/bundle_options.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS TWV_VITA_RENDER_BUNDLE=$<BOOL:${TWV_VITA_RENDER_BUNDLE}>)
set_property(SOURCE platform/vita/gfx_vgl/gx_fast_control.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS TWV_VITA_GX_FAST_DECODE=$<BOOL:${TWV_VITA_GX_FAST_DECODE}>)
if (TWV_PGO STREQUAL "GENERATE")
    # The counts' run-time half, itself not counted; the input script's end or the run's writes them.
    target_sources(twv_vita_runtime PRIVATE platform/vita/runtime/profile_counts.cpp)
    set_property(SOURCE platform/vita/runtime/profile_counts.cpp APPEND PROPERTY
            COMPILE_OPTIONS -fno-profile-generate -fno-profile-arcs -fno-profile-values)
    set_property(SOURCE platform/vita/main_vita.cpp platform/vita/runtime/run_control.cpp
            platform/vita/runtime/input_script.cpp APPEND PROPERTY COMPILE_DEFINITIONS TWV_PGO_COUNTS=1)
    target_link_libraries(twv_vita_runtime PUBLIC gcov) # __gcov_info_to_gcda
endif ()
target_include_directories(twv_vita_runtime PUBLIC platform/vita)
target_compile_options(twv_vita_runtime PRIVATE -fshort-enums)
# abort() goes through fault_receipts.cpp first, from every object and archive.
target_link_options(twv_vita_runtime INTERFACE -Wl,--wrap=abort)
# The pinned Vita linker script explicitly supports __sce_headroom before its
# 64 KiB RW alignment. Reserve room for vita-elf-create's SCE metadata; otherwise
# innocuous text growth can leave <4820 bytes and overlap the next load segment.
target_link_options(twv_vita_runtime INTERFACE -Wl,--defsym=__sce_headroom=0x2000)
target_link_libraries(twv_vita_runtime PUBLIC
        SceLibKernel_stub SceIofilemgr_stub SceKernelThreadMgr_stub SceProcessmgr_stub SceSysmem_stub ScePower_stub
        SceAudio_stub SceDisplay_stub SceCtrl_stub
        SceAppUtil_stub # runtime/system_params.cpp (language, Enter button)
        ScePerf_stub_weak SceSysmodule_stub # runtime/cpu_counters.cpp, which loads that module when asked
        SceAppMgr_stub) # runtime/run_control.cpp: a test sequence's next run
set_source_files_properties(platform/vita/main_vita.cpp platform/vita/compat/newlib_gaps.c PROPERTIES COMPILE_OPTIONS -fshort-enums)
set_property(SOURCE platform/vita/main_vita.cpp APPEND PROPERTY COMPILE_DEFINITIONS "TWV_BUILD_NAME=\"${TWV_BUILD_NAME}\"")
# patches/dusklight/0016: game.buttonPrompts=playstation draws its button glyphs here (no artwork).
target_sources(twv_vita_runtime PRIVATE platform/vita/ui/ps_glyphs.cpp)
# Start-up progress and error screens (ui/startup_screen.hpp): CPU-drawn, shown with sceDisplay.
target_sources(twv_vita_runtime PRIVATE platform/vita/ui/startup_screen.cpp)
# The app version and source commit (settings page footer, build_version receipt), regenerated at
# every build and rewritten only when it changes (cmake/BuildVersion.cmake).
set(TWV_BUILD_VERSION_HEADER "${CMAKE_BINARY_DIR}/generated/twv_build_version.h")
add_custom_target(twv_build_version
        COMMAND "${CMAKE_COMMAND}" -DOUT=${TWV_BUILD_VERSION_HEADER} -DSRC=${CMAKE_SOURCE_DIR}
                -DVERSION=${TWV_VERSION} -P "${CMAKE_SOURCE_DIR}/cmake/BuildVersion.cmake"
        BYPRODUCTS "${TWV_BUILD_VERSION_HEADER}"
        COMMENT "Build version header"
        VERBATIM)
add_dependencies(twv_vita_runtime twv_build_version)
target_include_directories(twv_vita_runtime PRIVATE "${CMAKE_BINARY_DIR}/generated")
# The shader warm-up bundle inside the VPK (app0:shader_warmup.bin), read when the data folder has
# none. Off by default: the bundle is derived from the game's materials and whether to distribute it
# is the project owner's decision. It is never part of the repository; name a local file to package.
option(TWV_VITA_APP_WARMUP_BUNDLE "Package a shader warm-up bundle as app0:shader_warmup.bin and read it when ux0 has none" OFF)
set(TWV_VITA_APP_WARMUP_BUNDLE_FILE "" CACHE FILEPATH "Local shader_warmup.bin to package with TWV_VITA_APP_WARMUP_BUNDLE")
set(TWV_VPK_EXTRA_FILES)
if(TWV_VITA_APP_WARMUP_BUNDLE)
    if(NOT EXISTS "${TWV_VITA_APP_WARMUP_BUNDLE_FILE}")
        message(FATAL_ERROR "TWV_VITA_APP_WARMUP_BUNDLE needs TWV_VITA_APP_WARMUP_BUNDLE_FILE (a local shader_warmup.bin)")
    endif()
    set(TWV_VPK_EXTRA_FILES FILE "${TWV_VITA_APP_WARMUP_BUNDLE_FILE}" shader_warmup.bin)
endif()
# LiveArea: the bubble's icon, the page background and the gate picture, drawn in code by
# tools/make_livearea.py (8-bit palette PNGs, which is what the Vita installs), and the page layout.
foreach(asset icon0.png livearea/contents/bg.png livearea/contents/startup.png livearea/contents/template.xml)
    list(APPEND TWV_VPK_EXTRA_FILES FILE "${CMAKE_SOURCE_DIR}/platform/vita/sce_sys/${asset}" "sce_sys/${asset}")
endforeach()
# The license texts travel with the binary: LICENSE, NOTICE and the texts NOTICE refers to.
foreach(doc LICENSE NOTICE)
    list(APPEND TWV_VPK_EXTRA_FILES FILE "${CMAKE_SOURCE_DIR}/${doc}" "${doc}")
endforeach()
file(GLOB twv_license_texts RELATIVE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/LICENSES/*.txt")
foreach(doc ${twv_license_texts})
    list(APPEND TWV_VPK_EXTRA_FILES FILE "${CMAKE_SOURCE_DIR}/${doc}" "${doc}")
endforeach()

# Dusklight's own platform/UI layer (src/dusk: OS threads/queues, settings,
# config, audio DSP emulation, menus). Linked; what it needs from Aurora,
# Borealis, SDL3, RmlUi and ImGui is stubbed until milestone 2.
set(TWV_DUSK_AUDIO_FILES
        ${DUSK_ROOT}/src/dusk/audio/DuskAudioSystem.cpp
        ${DUSK_ROOT}/src/dusk/audio/JASCriticalSection.cpp
        ${DUSK_ROOT}/src/dusk/audio/DuskDsp.cpp
        ${DUSK_ROOT}/src/dusk/audio/Adpcm.cpp
        ${DUSK_ROOT}/src/dusk/audio/DspStub.cpp
        ${DUSK_ROOT}/src/dusk/imgui/ImGuiAudio.cpp)
# patches/dusklight/0004: the mods gfx service (WebGPU device access) is not built on the Vita.
list(REMOVE_ITEM DUSK_FILES "${DUSK_ROOT}/src/dusk/mods/svc/gfx.cpp")
# platform/vita/touch.cpp: front touch to the menu pointer (patches/dusklight/0017).
# platform/vita/dusk/settings_bridge.cpp: the settings page's game side (Dusklight settings).
add_library(twv_dusk STATIC ${DUSK_FILES} ${TWV_DUSK_AUDIO_FILES} platform/vita/dusk/mods_gfx_vita.cpp
        platform/vita/touch.cpp platform/vita/dusk/settings_bridge.cpp)
set_property(SOURCE platform/vita/dusk/settings_bridge.cpp APPEND PROPERTY
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0003: DuskAudioSystem.cpp includes the Vita output header (plain types only).
# patches/dusklight/0099: DuskDsp.cpp includes the lighter mixer loops (audio/fast_mix.hpp).
set_property(SOURCE ${DUSK_ROOT}/src/dusk/audio/DuskAudioSystem.cpp ${DUSK_ROOT}/src/dusk/audio/DuskDsp.cpp APPEND PROPERTY
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
target_link_libraries(twv_dusk PUBLIC twv_game_headers)
target_precompile_headers(twv_dusk PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_SOURCE_DIR}/platform/vita/compat/twv_prelude.h>"
        "$<$<COMPILE_LANGUAGE:CXX>:${DUSK_ROOT}/include/dusk_pch.hpp>")

# GNU ld resolves static archives in one pass; the game and JSystem libraries
# reference each other (upstream uses the same RESCAN group). CMake only knows
# the feature for hosted platforms, so declare it for the Vita toolchain.
set(CMAKE_CXX_LINK_GROUP_USING_RESCAN "LINKER:--start-group" "LINKER:--end-group")
set(CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED TRUE)

# Aurora's matrix library (extern/aurora/cmake/aurora_mtx.cmake): plain C, no platform work.
add_library(twv_aurora_mtx STATIC
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/mtx.c
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/mtxstack.c
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/mtxvec.c
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/mtx44.c
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/vec.c
        ${DUSK_ROOT}/extern/aurora/lib/dolphin/mtx/quat.c)
target_include_directories(twv_aurora_mtx PUBLIC "${DUSK_ROOT}/extern/aurora/include")
target_compile_definitions(twv_aurora_mtx PRIVATE MTX_USE_PS=1) # as Dusklight's CMakeLists.txt sets it
# patches/aurora/0022 (--vita-fast-mtx): C_MTXConcat's NEON kernel, runtime/fast_mtx.h.
target_compile_definitions(twv_aurora_mtx PRIVATE TARGET_VITA=1)
target_include_directories(twv_aurora_mtx PRIVATE "${CMAKE_SOURCE_DIR}/platform/vita")

# In-tree freeverb (Dusklight's reverb for the DSP emulation); its own CMakeLists.
add_subdirectory("${DUSK_ROOT}/libs/freeverb" "${CMAKE_BINARY_DIR}/_deps/freeverb" EXCLUDE_FROM_ALL)

# Milestone 2: Borealis, Aurora (null gfx), the disc reader.
include(cmake/PlatformLibs.cmake)
if(TWV_VITA_GX_FAST_DECODE AND NOT TWV_VITA_GFX_VGL)
    message(FATAL_ERROR "TWV_VITA_GX_FAST_DECODE requires the VitaGL backend")
endif()

option(TWV_VITA_BENCHMARK "Build opt-in isolated original-input combat fixture (disabled without explicit args)" OFF)
if(TWV_VITA_BENCHMARK)
    target_sources(twv_game PRIVATE platform/vita/benchmark/fixture.cpp)
    set_property(SOURCE platform/vita/benchmark/fixture.cpp APPEND PROPERTY
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
    set_property(SOURCE platform/vita/main_vita.cpp platform/vita/aurora/aurora_vita.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_BENCHMARK=1)
else()
    # Test-only scripted pad input (--vita-input-script), on the same pad hook as the fixture.
    target_sources(twv_game PRIVATE platform/vita/runtime/input_script.cpp)
    set_property(SOURCE platform/vita/runtime/input_script.cpp APPEND PROPERTY
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita/runtime")
    # main_vita.cpp and the pad hook refer to it weakly, which never pulls an archive member in.
    target_link_options(twv_game INTERFACE -Wl,-u,twv_vita_input_script_load)
endif()

option(TWV_VITA_SCENE_PROBE "Read-only stage/player receipts after FIFO drain" OFF)
if(TWV_VITA_SCENE_PROBE)
    target_sources(twv_game PRIVATE platform/vita/runtime/scene_probe.cpp platform/vita/runtime/target_probe.cpp)
    set_property(SOURCE platform/vita/runtime/scene_probe.cpp platform/vita/runtime/target_probe.cpp APPEND PROPERTY
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita/runtime")
    set_property(SOURCE platform/vita/aurora/aurora_vita.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_SCENE_PROBE=1)
endif()

# Main-thread actor profile (measurement only, full receipts only): per-profile execute/draw time,
# culling and camera distance, J3DModel parts (patches/dusklight/0020 calls it, so always built).
target_sources(twv_game PRIVATE platform/vita/runtime/actor_profile.cpp)
set_property(SOURCE platform/vita/runtime/actor_profile.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita/runtime")
# Area changes (runtime/area_probe.cpp reads the place the game started from): memory receipts and
# the texture pool's release at each change (gfx_vgl/textures.cpp). Called every frame, every build.
target_sources(twv_game PRIVATE platform/vita/runtime/area_probe.cpp)
set_property(SOURCE platform/vita/runtime/area_probe.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita/runtime")
# Visual-only speed-ups and the game-state digest (runtime/visual_skips.cpp reads game structures).
target_sources(twv_game PRIVATE platform/vita/runtime/visual_skips.cpp)
set_property(SOURCE platform/vita/runtime/visual_skips.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0082 (--vita-fast-leaves): the grass and flower blocks, runtime/fast_leaves.hpp.
set_property(SOURCE "${DUSK_ROOT}/src/d/actor/d_a_grass.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0106 (--vita-fast-mist): runtime/fast_mist.hpp.
set_property(SOURCE "${DUSK_ROOT}/src/d/d_kankyo_rain.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0091 (--vita-fast-bg-boxes): runtime/fast_bg_boxes.hpp.
set_property(SOURCE "${DUSK_ROOT}/src/d/d_bg_s.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0093 and 0094 (--vita-fast-hidden-weights, --vita-fast-hidden-lines): runtime/kept_places.hpp.
set_property(SOURCE "${DUSK_ROOT}/libs/JSystem/src/J3DGraphAnimator/J3DMtxBuffer.cpp"
    "${DUSK_ROOT}/src/m_Do/m_Do_ext.cpp" APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0095 (--vita-fast-joints): runtime/fast_joints.hpp.
set_property(SOURCE "${DUSK_ROOT}/libs/JSystem/src/J3DGraphAnimator/J3DJoint.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0083 (--vita-fast-gd-blocks): runtime/fast_gd_blocks.hpp; 0088 and
# patches/aurora/0034 (--vita-fast-shape-mtx): runtime/fast_shape_mtx.hpp.
set_property(SOURCE "${DUSK_ROOT}/libs/JSystem/src/J3DGraphBase/J3DMatBlock.cpp"
                    "${DUSK_ROOT}/libs/JSystem/src/J3DGraphBase/J3DShapeMtx.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0103: JKRDvdRipper.cpp includes the faster unpacking (runtime/fast_unpack.hpp).
set_property(SOURCE "${DUSK_ROOT}/libs/JSystem/src/JKernel/JKRDvdRipper.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# patches/dusklight/0105: d_stage.cpp finds an actor's entry by its name in an index (runtime/name_index.hpp).
set_property(SOURCE "${DUSK_ROOT}/src/d/d_stage.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita")
# J3D probe build (measurement only, patches/dusklight/0036): repeats one joint-calc step per profile
# window on sampled frames, so the console splits the calc's cost. Never in a play or release build.
option(TWV_VITA_J3D_PROBE "Repeat one J3D joint-calc step per profile window (measurement build)" OFF)
set_property(SOURCE platform/vita/runtime/actor_profile.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS TWV_VITA_J3D_PROBE=$<BOOL:${TWV_VITA_J3D_PROBE}>)
target_link_options(twv_game INTERFACE -Wl,-u,twv_actprof_phase
    -Wl,--wrap=_Z13fpcEx_ExecuteP18base_process_class -Wl,--wrap=_Z13fpcDw_ExecuteP18base_process_class
    -Wl,--wrap=_Z19fopAcM_cullingCheckPK10fopAc_ac_c -Wl,--wrap=_Z17fpcM_DrawIteraterPFiPvS_E
    -Wl,--wrap=_ZNK13J3DDrawBuffer4drawEv)
# Execute detail on sub frames (actor_profile.cpp, patches/dusklight/0030): calls across translation
# units, timed per profile; outside sub frames one flag test per call.
target_link_options(twv_game INTERFACE
    -Wl,--wrap=_ZN8J3DModel4calcEv -Wl,--wrap=_ZN12J3DJointTree4calcEP12J3DMtxBufferRK3VecRA3_A4_Kf
    -Wl,--wrap=_ZN12J3DMtxBuffer21calcWeightEnvelopeMtxEv -Wl,--wrap=_ZN4dBgS6SphChkEP11dBgS_SphChkPv
    -Wl,--wrap=_ZN4dBgS11WallCorrectEP9dBgS_Acch -Wl,--wrap=_ZN4dBgS15WallCorrectSortEP9dBgS_Acch
    -Wl,--wrap=_ZN4dBgS7RoofChkEP12dBgS_RoofChk -Wl,--wrap=_Z16fpcLyIt_AllJudgePFPvS_S_ES_
    -Wl,--wrap=_Z13fopAcIt_JudgePFPvS_S_ES_ -Wl,--wrap=_ZN16mDoExt_McaMorfSO4playEja
    -Wl,--wrap=_ZN14mDoExt_McaMorf9modelCalcEv -Wl,--wrap=_ZN16mDoExt_McaMorfSO9modelCalcEv
    -Wl,--wrap=_ZN15mDoExt_McaMorf29modelCalcEv
    -Wl,--wrap=_ZN19mDoExt_3DlineMat0_c6updateEifR7GXColortP12dKy_tevstr_c
    -Wl,--wrap=_ZN19mDoExt_3DlineMat0_c6updateEiR7GXColorP12dKy_tevstr_c
    -Wl,--wrap=_ZN14mDoExt_McaMorf4playEP3Vecja -Wl,--wrap=_ZN15mDoExt_McaMorf24playEja
    -Wl,--wrap=_ZN10Z2Creature9frameworkEja -Wl,--wrap=_ZN4cCcS3SetEP8cCcD_Obj
    -Wl,--wrap=_ZN10dMsgFlow_c4initEP10fopAc_ac_ciiPS1_ -Wl,--wrap=_ZN4dusk4flow13bind_resourceEPKvt)

# Painter profile (measurement only, full receipts only): the painter's draw lists, particle groups,
# shadows and 2D lists, the FIFO hand-over to the GX worker, JPA resources and 2D draw classes.
target_sources(twv_game PRIVATE platform/vita/runtime/painter_profile.cpp)
set_property(SOURCE platform/vita/runtime/painter_profile.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/platform/vita/runtime")
set(TWV_PAINTPROF_WRAPS
    _Z19dComIfGd_drawCopy2Dv
    _Z24dComIfGd_imageDrawShadowPA4_f _Z12dKy_setLightv _Z23dComIfGd_drawOpaListSkyv
    _Z23dComIfGd_drawXluListSkyv _Z22dComIfGd_drawOpaListBGv _Z26dComIfGd_drawOpaListDarkBGv
    _Z26dComIfGd_drawOpaListMiddlev _Z31dComIfGp_particle_drawFogPri0_BP11JPADrawInfo
    _Z34dComIfGp_particle_drawNormalPri0_BP11JPADrawInfo _Z19dComIfGd_drawShadowPA4_f
    _Z20dComIfGd_drawOpaListv _Z24dComIfGd_drawOpaListDarkv _Z26dComIfGd_drawOpaListPacketv
    _Z22dComIfGd_drawXluListBGv _Z26dComIfGd_drawXluListDarkBGv _Z31dComIfGp_particle_drawFogPri0_AP11JPADrawInfo
    _Z34dComIfGp_particle_drawNormalPri0_AP11JPADrawInfo _Z20dComIfGd_drawXluListv _Z24dComIfGd_drawXluListDarkv
    _ZN6J3DSys8drawInitEv _ZN6J3DSys8reinitGXEv _Z29dComIfGd_drawOpaListInvisiblev
    _Z29dComIfGd_drawXluListInvisiblev _Z29dComIfGp_particle_drawFogPri4P11JPADrawInfo
    _Z32dComIfGp_particle_drawProjectionP11JPADrawInfo _Z21dComIfGd_drawListZxluv _Z26dComIfGd_drawOpaListFilterv
    _Z29dComIfGp_particle_drawFogPri1P11JPADrawInfo _Z22dComIfGp_particle_drawP11JPADrawInfo
    _Z29dComIfGp_particle_drawFogPri2P11JPADrawInfo _Z25dComIfGp_particle_drawFogP11JPADrawInfo
    _Z29dComIfGp_particle_drawFogPri3P11JPADrawInfo _Z24dComIfGp_particle_drawP1P11JPADrawInfo
    _Z31dComIfGp_particle_drawDarkworldP11JPADrawInfo _Z28dComIfGp_particle_drawScreenP11JPADrawInfo
    _Z22dComIfGd_drawIndScreenv _Z28dComIfGd_drawXluList2DScreenv _Z26dComIfGd_drawOpaList3Dlastv
    _Z28dComIfGp_particle_draw2DgameP11JPADrawInfo _ZN12dDlst_list_c8calcWipeEv
    _Z28dComIfGp_particle_draw2DbackP11JPADrawInfo _Z32dComIfGp_particle_draw2DmenuBackP11JPADrawInfo
    _Z18dComIfGd_draw2DOpav _Z21dComIfGd_draw2DOpaTopv _Z18dComIfGd_draw2DXluv
    _Z28dComIfGp_particle_draw2DforeP11JPADrawInfo _Z32dComIfGp_particle_draw2DmenuForeP11JPADrawInfo
    _ZN11JPAResource4drawEP18JPAEmitterWorkDataP14JPABaseEmitter
    _ZN12dDlst_list_c4drawEPP12dDlst_base_cS2_ _ZN6aurora2gx4fifo7publishEv _ZN6aurora2gx4fifo11finish_drawEv
    GXCallDisplayListStatic GXCallDisplayList)
list(TRANSFORM TWV_PAINTPROF_WRAPS PREPEND "-Wl,--wrap=")
target_link_options(twv_game INTERFACE ${TWV_PAINTPROF_WRAPS})

if(TWV_VITA_GFX_VGL)
    include(cmake/VitaGL.cmake)
    option(TWV_VITA_SAMPLER_CACHE "Skip identical object sampler updates with bounded exact texture-ID shadows" ON)
    option(TWV_VITA_UNIFORM_CACHE "Skip byte-identical vec4 uploads with bounded program-object shadows" ON)
    option(TWV_VITA_RASTER_CACHE "Skip unchanged draw raster state; invalidate at clear/frame/context boundaries" ON)
    option(TWV_VITA_SHADER_STAGE_CACHE "Share exact compiled Cg stages between independently linked programs" ON)
    option(TWV_VITA_SHADER_WARMUP "Prepare optional private Cg source bundle before gameplay; retain startup time receipts" ON)
    option(TWV_VITA_SHADER_SOURCE_CAPTURE "Record bounded generated Cg source for a private warmup bundle (diagnostic IO)" OFF)
    # gpu_dispatch.cpp exports twv_vgl_* and forwards to the start-up backend
    # (--vita-gpu); gpu_api.cpp is the vitaGL backend, gpu_common.cpp the shared receipts.
    target_sources(twv_vita_runtime PRIVATE platform/vita/gfx_vgl/gpu_api.cpp
        platform/vita/gfx_vgl/gpu_dispatch.cpp
        platform/vita/gfx_vgl/submit_thread.cpp
        platform/vita/gfx_vgl/gpu_common.cpp
        platform/vita/gfx_vgl/frame_capture.cpp
        platform/vita/gfx_vgl/shader_preparation.cpp
        platform/vita/gfx_vgl/resident_geometry.cpp
        # The settings page (ui/settings_screen.hpp): opened from aurora_vita.cpp, game paused.
        platform/vita/ui/settings_screen.cpp)
    set_property(SOURCE platform/vita/gfx_vgl/gpu_common.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_DRAW_TIMERS=$<BOOL:${TWV_VITA_DRAW_TIMERS}>)
    # G1: the direct GXM backend, selected at start-up with --vita-gpu=gxm (vitaGL stays default).
    option(TWV_VITA_GFX_GXM "Compile the start-up selectable direct GXM backend" ON)
    if(TWV_VITA_GFX_GXM)
        target_sources(twv_vita_runtime PRIVATE platform/vita/gfx_gxm/gxm_backend.cpp)
    endif()
    set_property(SOURCE platform/vita/gfx_vgl/gpu_dispatch.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_GFX_GXM=$<BOOL:${TWV_VITA_GFX_GXM}>)
    set_property(SOURCE platform/vita/gfx_vgl/shader_preparation.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_SHADER_WARMUP=$<BOOL:${TWV_VITA_SHADER_WARMUP}>
                            TWV_VITA_SHADER_SOURCE_CAPTURE=$<BOOL:${TWV_VITA_SHADER_SOURCE_CAPTURE}>
                            TWV_VITA_APP_WARMUP_BUNDLE=$<BOOL:${TWV_VITA_APP_WARMUP_BUNDLE}>)
    set_property(SOURCE platform/vita/gfx_vgl/gpu_api.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS TWV_VITA_SAMPLER_CACHE=$<BOOL:${TWV_VITA_SAMPLER_CACHE}>
                            TWV_VITA_UNIFORM_CACHE=$<BOOL:${TWV_VITA_UNIFORM_CACHE}>
                            TWV_VITA_RASTER_CACHE=$<BOOL:${TWV_VITA_RASTER_CACHE}>
                            TWV_VITA_SHADER_STAGE_CACHE=$<BOOL:${TWV_VITA_SHADER_STAGE_CACHE}>
                            TWV_VITA_DRAW_TIMERS=$<BOOL:${TWV_VITA_DRAW_TIMERS}>)
    target_link_libraries(twv_vita_runtime PUBLIC
        twv_xxhash twv_vitagl vitashark SceShaccCgExt mathneon zip z taihen_stub toloader
        SceShaccCg_stub SceGxm_stub SceDisplay_stub SceSysmodule_stub
        SceCommonDialog_stub SceAppMgr_stub SceAppUtil_stub SceKernelDmacMgr_stub SceCtrl_stub PNG::PNG)
endif()

# SDL3 is the image's prebuilt static library (short enums). It is linked now that
# twv_abi_audit has cleared the SDL structs our code reads (docs/ARCHITECTURE.md, "Enum ABI").
# twv_vita_runtime is in the group because patched game-side code (DuskAudioSystem)
# calls into it; outside, ld would scan it before those references exist.
set(TWV_GAME_LINK
        "$<LINK_GROUP:RESCAN,twv_vita_runtime,twv_game,twv_dusk,${JSYSTEM_LIBRARIES},twv_aurora,twv_borealis>"
        twv_aurora_mtx freeverb
        fmt::fmt absl::flat_hash_map twv_miniz twv_xxhash
        SDL3::SDL3-static
        # Whole archive: libstdc++'s gthread layer finds pthread through weak references
        # (__gthread_active_p). Linked normally they stay unresolved, std::thread throws
        # "Enable multithreading to use std::thread" (measured in Vita3K) and emutls
        # (thread_local) silently runs single-threaded.
        "-Wl,--whole-archive" pthread "-Wl,--no-whole-archive")

# newlib_gaps.c is an object of the executable, not an archive member, so it resolves
# references from libraries linked after the game group (fmt).
add_executable(twv_link_probe platform/vita/main_vita.cpp platform/vita/compat/newlib_gaps.c)
target_link_libraries(twv_link_probe PRIVATE ${TWV_GAME_LINK})
target_link_options(twv_link_probe PRIVATE -Wl,--unresolved-symbols=ignore-all)

set(TWV_STUBS_C "${CMAKE_BINARY_DIR}/generated/twv_stubs.c")
add_custom_command(
        OUTPUT "${TWV_STUBS_C}" "${CMAKE_BINARY_DIR}/link_report.txt"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen_stubs.py"
                --elf "$<TARGET_FILE:twv_link_probe>"
                --nm "${CMAKE_NM}" --readelf "${CMAKE_READELF}"
                --cxxfilt "$ENV{VITASDK}/bin/arm-vita-eabi-c++filt"
                --out "${TWV_STUBS_C}" --report "${CMAKE_BINARY_DIR}/link_report.txt"
        DEPENDS twv_link_probe "${CMAKE_SOURCE_DIR}/tools/gen_stubs.py"
        COMMENT "Generating trap stubs for unresolved symbols"
        VERBATIM)

add_executable(twilight_vita platform/vita/main_vita.cpp platform/vita/compat/newlib_gaps.c "${TWV_STUBS_C}")
target_link_libraries(twilight_vita PRIVATE ${TWV_GAME_LINK})
set_target_properties(twilight_vita PROPERTIES SUFFIX ".elf")

# TWV_OPT=*LTO and ld --wrap: GCC LTO binds a call straight to a definition that is in
# the same LTO unit, so ld never sees the undefined reference it would wrap (measured with
# arm-vita-eabi GCC 15.2 / binutils 2.46: caller and callee both IR -> the wrapper is never
# called; either one a regular object -> wrapped). The profile hooks, --vita-pipeline-fast,
# the build_uniform replacement and the decode probe all depend on wraps, so every
# translation unit that defines a wrapped symbol stays a regular object (same call sites
# as the -O2 build). Aurora's io.cpp too: its -Werror=frame-larger-than guard (32 KiB worker
# stacks) only runs on a regular compile. Keep this list in step with the --wrap options.
if (TWV_LTO)
    set_property(SOURCE
            ${DUSK_ROOT}/src/f_ap/f_ap_game.cpp                   # fapGm_Execute
            ${DUSK_ROOT}/src/m_Do/m_Do_audio.cpp                  # mDoAud_Execute
            ${DUSK_ROOT}/src/SSystem/SComponent/c_API_graphic.cpp # cAPIGph_Painter
            ${DUSK_ROOT}/src/f_pc/f_pc_executor.cpp               # fpcEx_Handler
            ${DUSK_ROOT}/src/f_pc/f_pc_draw.cpp                   # fpcDw_Handler
            ${DUSK_ROOT}/src/d/d_particle.cpp                     # dPa_control_c::calc3D
            ${DUSK_ROOT}/src/d/d_bg_s.cpp                         # cBgS::ShdwDraw, GroundCross, LineCross
            ${DUSK_ROOT}/src/d/d_bg_s_acch.cpp                    # dBgS_Acch::CrrPos
            ${DUSK_ROOT}/src/d/d_cc_s.cpp                         # dCcS::Move
            ${DUSK_ROOT}/src/d/d_demo.cpp                         # dDemo_c::update
            ${DUSK_ROOT}/src/dusk/stubs.cpp                       # VIWaitForRetrace
            ${AURORA_ROOT}/lib/gx/command_processor.cpp           # fifo::process
            ${AURORA_ROOT}/lib/gx/regs.cpp                        # fifo::handle_bp/cp/xf, copy_xf_data
            ${AURORA_ROOT}/lib/gx/shader_info.cpp                 # build_uniform
            ${AURORA_ROOT}/lib/gx/texture.cpp                     # texture::current_bind_generation
            platform/vita/gfx_vgl/backend.cpp                     # populate_pipeline_config, pipeline_ref,
                                                                  # push_verts/indices, push_draw_command
            platform/vita/gfx_vgl/vertex.cpp                      # twv_gfx_static_dl, twv_gfx_array_base
            ${AURORA_ROOT}/lib/io.cpp
            APPEND PROPERTY COMPILE_OPTIONS -fno-lto)
endif ()

vita_create_self(eboot.bin twilight_vita.elf UNSAFE)
vita_create_vpk(twilight_vita.vpk ${TWV_TITLE_ID} eboot.bin
        VERSION ${TWV_VERSION}
        NAME "${TWV_APP_NAME}"
        ${TWV_VPK_EXTRA_FILES})

# Audio output probe (platform/vita/probes/audio_probe.cpp): the SceAudioOut path
# without the game, same title ID so tools/vita3k_smoke.sh runs it as is.
add_executable(twv_audio_probe platform/vita/probes/audio_probe.cpp)
target_link_libraries(twv_audio_probe PRIVATE twv_vita_runtime "-Wl,--whole-archive" pthread "-Wl,--no-whole-archive")
set_source_files_properties(platform/vita/probes/audio_probe.cpp PROPERTIES COMPILE_OPTIONS -fshort-enums)
set_target_properties(twv_audio_probe PROPERTIES SUFFIX ".elf")
vita_create_self(twv_audio_probe.self twv_audio_probe.elf UNSAFE)
vita_create_vpk(twilight_vita_audio_probe.vpk ${TWV_TITLE_ID} twv_audio_probe.self
        VERSION ${TWV_VERSION}
        NAME "DuskOnVita audio probe")
