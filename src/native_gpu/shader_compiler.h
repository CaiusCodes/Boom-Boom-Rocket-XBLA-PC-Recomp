// Boom Boom Rocket native renderer: compiles the HLSL made by
// HlslShaderTranslator for the host API.
//   Windows (Direct3D 12): D3DCompile from d3dcompiler_47.dll, DXBC SM 5.1.
//   Linux (Vulkan): glslang, SPIR-V (the HLSL is compiled with NATIVE_VK=1).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bbr::native_gpu {

enum class ShaderStage { kVertex, kPixel };

class ShaderCompiler {
 public:
  virtual ~ShaderCompiler() = default;
  // Returns an empty vector on failure (errors are written to *errors).
  virtual std::vector<uint8_t> Compile(const std::string& hlsl, ShaderStage stage,
                                       std::string* errors) = 0;
  virtual bool is_spirv() const = 0;
};

// The compiler for the platform the game is built for. nullptr if it can't be
// loaded (for example d3dcompiler_47.dll is missing).
std::unique_ptr<ShaderCompiler> CreateShaderCompiler();

}  // namespace bbr::native_gpu
