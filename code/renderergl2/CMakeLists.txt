cmake_minimum_required(VERSION 3.12)

project(omohrenderergl2)

# HZM: touch to re-glob (added tr_gore.c; 2026-07-28 added glsl/tonemap_hzm_fp.glsl - gl1 parity grade;
#      2026-09-13 added glsl/fsr_easu_fp.glsl, fsr_rcas_fp.glsl, fsr_downscale_fp.glsl - render scale + FSR 1;
#      2026-09-26 added tr_hzm_spot.c, tr_hzm_spot_rb.c - headlight Phase S spot cones + lamp flares;
#      2026-09-27 added tr_hzm_lodfog.c, tr_hzm_lodfog_rb.c - fog-owned LOD + fog-faded SSAO, r_hzmLodFog / r_hzmFogAO;
#      2026-09-27 added tr_hzm_wet.c - rain wetness r_hzmWet, docs/proposals/water_wetness_2026-09-27;
#      2026-09-27 added tr_hzm_water.c, glsl/hzmwater_vp.glsl, glsl/hzmwater_fp.glsl - water pass r_hzmWater;
#      2026-09-29 added tr_hzm_groundvar.c - ground variety r_groundVariety, docs/proposals/ground_variety_2026-09-29;
#      2026-10-05 added tr_hzm_scope.c, glsl/hzmscope_fp.glsl - modern scope optics, bug-3462;
#      2026-10-25 added tr_hzm_lens.c, glsl/hzmlens_fp.glsl - PiP scope lens (scopes1025);
#      2026-10-12 added tr_hzm_clouds.c + glsl/vclouds_*.glsl - volumetric clouds r_hzmClouds, docs/proposals/volumetric_clouds_2026-09-26;
#      2026-11-13 added glsl/hzmcaustic_fp.glsl - water extras caustics (tr_hzm_water.c);
#      2026-11-13 added tr_hzm_mist.c + glsl/hzmmist_fp.glsl - low mist (hzm_mist worldspawn key);
#      2026-11-11 added tr_hzm_reflect.c - real reflections r_hzmReflect, docs/proposals/reflections_2026-11-11;
#      2026-11-23 added tr_hzm_volsmoke.c + glsl/hzmvolsmoke_fp.glsl, hzmvolsmokec_fp.glsl - volumetric smoke r_hzmVolSmoke (prototype, off))
file(GLOB SOURCES_RENDERER "*.c" "*.cpp" "../renderercommon/tr_*.c")
# Remove Quake III old model source
list(REMOVE_ITEM SOURCES_RENDERER "${CMAKE_CURRENT_SOURCE_DIR}/tr_model.c")

include("glsl/shaders.cmake")

if (${USE_RENDERER_DLOPEN})
	add_library(omohrenderergl2 SHARED ${SOURCES_RENDERER} ${SHADER_SRCS})
else()
	add_library(omohrenderergl2 STATIC ${SOURCES_RENDERER} ${SHADER_SRCS})
endif()

target_compile_features(omohrenderergl2 PUBLIC cxx_nullptr)
target_compile_features(omohrenderergl2 PUBLIC c_variadic_macros)
target_link_libraries(omohrenderergl2 PRIVATE omohrenderer_common)
# HZM [2026-11-01] gl2 (from ioquake3, where it is C) names a struct member `or`, which is a reserved alternative
# token in C++. MSVC does not enforce that by default; GCC/Clang do, so every gl2 .cpp failed on Linux.
if(NOT MSVC)
	target_compile_options(omohrenderergl2 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-operator-names>)
endif()

get_target_property(target_type omohrenderergl2 TYPE)
if (target_type STREQUAL "SHARED_LIBRARY")
	target_compile_definitions(omohrenderergl2 PUBLIC USE_RENDERER_DLOPEN=1)
	target_compile_definitions(omohrenderergl2 PRIVATE REF_DLL=1)
endif ()

set_target_properties(omohrenderergl2 PROPERTIES PREFIX "")
set_target_properties(omohrenderergl2 PROPERTIES OUTPUT_NAME "renderer_opengl2${TARGET_BIN_SUFFIX}")

if (target_type STREQUAL "SHARED_LIBRARY")
	INSTALL(TARGETS omohrenderergl2 DESTINATION ${CMAKE_INSTALL_LIBDIR}/${LIB_INSTALL_SUBDIR})

	if(MSVC)
		INSTALL(FILES $<TARGET_PDB_FILE:omohrenderergl2> DESTINATION ${CMAKE_INSTALL_LIBDIR}/${LIB_INSTALL_SUBDIR} OPTIONAL)
	endif()
endif ()
