# rexgpu-native: the experimental native renderer (Plume on Direct3D 12) as a
# second GPU plugin beside rexgpu-xenos. Off unless BBR_NATIVE_RENDERER is ON;
# the game picks it only when the bbr_renderer setting says "native".
#
# Needs the patched SDK source (tools/Setup-Sdk.ps1 puts it in
# out/dependencies/rexglue-sdk) for the GPU sources rexgpu-xenos is also built
# from, and Plume (tools/Get-Plume.ps1 puts it in out/dependencies/plume).

set(BBR_SDK_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/rexglue-sdk" CACHE PATH
    "Patched ReXGlue SDK source tree (for the native renderer plugin)")
set(BBR_PLUME_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/out/dependencies/plume" CACHE PATH
    "Plume source tree with BBR's patch applied")

if(NOT WIN32)
    message(STATUS "Native renderer: only built on Windows (Direct3D 12)")
    return()
endif()
foreach(_needed "${BBR_SDK_SOURCE}/src/graphics/command_processor.cpp" "${BBR_PLUME_SOURCE}/plume_d3d12.cpp")
    if(NOT EXISTS "${_needed}")
        message(FATAL_ERROR "Native renderer: ${_needed} is missing; run tools/Setup-Sdk.ps1 and tools/Get-Plume.ps1")
    endif()
endforeach()

set(_sdk_gpu "${BBR_SDK_SOURCE}/src/graphics")
set(_native "${CMAKE_CURRENT_SOURCE_DIR}/src/native_gpu")

# The same portable GPU sources as rexgpu-xenos (registers, PM4 command
# processor, guest memory tracking, ucode analysis); none of its backends.
set(REXGPU_NATIVE_SOURCES
    ${_sdk_gpu}/flags.cpp
    ${_sdk_gpu}/register_file.cpp
    ${_sdk_gpu}/registers.cpp
    ${_sdk_gpu}/pipeline/shader/shader.cpp
    ${_sdk_gpu}/format/ucode.cpp
    ${_sdk_gpu}/sampler_info.cpp
    ${_sdk_gpu}/graphics_system.cpp
    ${_sdk_gpu}/command_processor.cpp
    ${_sdk_gpu}/trace_writer.cpp
    ${_sdk_gpu}/util/draw_extent_estimator.cpp
    ${_sdk_gpu}/util/draw.cpp
    ${_sdk_gpu}/packet_disassembler.cpp
    ${_sdk_gpu}/primitive_processor.cpp
    ${_sdk_gpu}/pipeline/render_target/cache.cpp
    ${_sdk_gpu}/shared_memory.cpp
    ${_sdk_gpu}/pipeline/texture/cache.cpp
    ${_sdk_gpu}/pipeline/shader/interpreter.cpp
    ${_sdk_gpu}/pipeline/shader/translator.cpp
    ${_sdk_gpu}/pipeline/shader/translator_disasm.cpp

    ${_native}/hlsl_shader_translator.cpp
    ${_native}/native_culling.cpp
    ${_native}/native_low_effects.cpp
    ${_native}/native_draw_area.cpp
    ${_native}/native_indices.cpp
    ${_native}/native_renderer.cpp
    ${_native}/native_textures.cpp
    ${_native}/shader_compiler_d3d.cpp
    ${_native}/plugin/native_shared_memory.cpp
    ${_native}/plugin/native_command_processor.cpp
    ${_native}/plugin/native_present_d3d12.cpp
    ${_native}/plugin/native_graphics_system.cpp
    ${_native}/plugin/plugin_main.cpp

    ${BBR_PLUME_SOURCE}/plume_d3d12.cpp
    ${BBR_PLUME_SOURCE}/contrib/D3D12MemoryAllocator/src/D3D12MemAlloc.cpp
)

add_library(rexgpu-native SHARED ${REXGPU_NATIVE_SOURCES})
set_target_properties(rexgpu-native PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(rexgpu-native PRIVATE
    "${_native}"
    "${BBR_PLUME_SOURCE}"
    "${BBR_PLUME_SOURCE}/contrib/D3D12MemoryAllocator/include"
    "${BBR_SDK_SOURCE}"
    "${BBR_SDK_SOURCE}/thirdparty/renderdoc")
target_compile_definitions(rexgpu-native PRIVATE REX_HAS_D3D12=1 NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(rexgpu-native PRIVATE -Wno-unused-variable)
# Like the game's own sources: keep the SDK and Plume checkout paths (which can
# lie outside this checkout) out of the plugin's __FILE__ strings.
target_compile_options(rexgpu-native PRIVATE
    "-ffile-prefix-map=${BBR_SDK_SOURCE}/=sdk-source/"
    "-ffile-prefix-map=${BBR_PLUME_SOURCE}/=plume/")
# Like rexgpu-xenos: never link the runtime's object libraries again.
target_link_libraries(rexgpu-native PRIVATE rex::runtime rex::xxhash d3d12 dxgi dxguid)
# trace_writer.cpp needs snappy; the SDK installs snappy.lib but exports no target for it.
find_library(BBR_SNAPPY_LIB snappy PATHS "${BBR_SDK_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
target_link_libraries(rexgpu-native PRIVATE "${BBR_SNAPPY_LIB}")
bbr_apply_host_isa(rexgpu-native)
bbr_add_version_info(rexgpu-native "Plume renderer for Boom Boom Rocket")
