// rexgpu-native plugin entry points (SDK GPU plugin ABI).
//
// The factory never fails once the plugin is loaded: the SDK unloads a plugin
// whose factory returns nullptr, and cvars it registered would then point into
// an unloaded DLL. The game checks the prerequisites (D3D12, d3dcompiler_47)
// before it asks for this plugin.

#include <string_view>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/gpu_plugin.h>

#include "native_graphics_system.h"

// resolution_scale (the game's Render Scale) is defined by the SDK texture
// cache source, compiled into this plugin as into rexgpu-xenos.

extern "C" REX_GPU_PLUGIN_EXPORT uint32_t rex_gpu_abi_version(void) {
  return rex::system::kGpuPluginAbiVersion;
}

extern "C" REX_GPU_PLUGIN_EXPORT rex::system::IGraphicsSystem* rex_gpu_create(
    uint32_t abi_version, const rex::system::GpuCreateInfo* info) {
  if (abi_version != rex::system::kGpuPluginAbiVersion) {
    REXLOG_ERROR("rexgpu-native: host requested ABI {}, plugin is ABI {}", abi_version,
                 rex::system::kGpuPluginAbiVersion);
    return nullptr;
  }
  std::string_view backend = (info && info->backend) ? info->backend : "any";
  if (backend != "any" && backend != "d3d12") {
    REXLOG_WARN("rexgpu-native: only Direct3D 12 is supported (asked for '{}')", backend);
  }
  return new bbr::native_gpu::NativeGraphicsSystem();
}
