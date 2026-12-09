// D3DCompile HLSL -> DXBC SM 5.1 back end of ShaderCompiler (Windows /
// Direct3D 12). d3dcompiler_47.dll ships with Windows 10 and later.
#include "shader_compiler.h"

#include <windows.h>
#include <d3dcompiler.h>

#include <mutex>

namespace bbr::native_gpu {
namespace {

typedef HRESULT(WINAPI* D3DCompileFunc)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*,
                                        ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**,
                                        ID3DBlob**);

class D3DShaderCompiler final : public ShaderCompiler {
 public:
  explicit D3DShaderCompiler(D3DCompileFunc compile) : compile_(compile) {}

  std::vector<uint8_t> Compile(const std::string& hlsl, ShaderStage stage,
                               std::string* errors) override {
    ID3DBlob* code = nullptr;
    ID3DBlob* error_blob = nullptr;
    // O1 keeps compile times reasonable for the big branchy shaders; the
    // driver optimises the DXBC again anyway.
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL1 | D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES;
    HRESULT hr = compile_(hlsl.data(), hlsl.size(), "native_gpu", nullptr, nullptr, "main",
                          stage == ShaderStage::kVertex ? "vs_5_1" : "ps_5_1", flags, 0, &code,
                          &error_blob);
    if (error_blob) {
      if (errors) {
        errors->assign(static_cast<const char*>(error_blob->GetBufferPointer()),
                       error_blob->GetBufferSize());
      }
      error_blob->Release();
    }
    if (FAILED(hr) || !code) {
      if (code) code->Release();
      return {};
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(code->GetBufferPointer());
    std::vector<uint8_t> out(bytes, bytes + code->GetBufferSize());
    code->Release();
    return out;
  }

  bool is_spirv() const override { return false; }

 private:
  D3DCompileFunc compile_;
};

}  // namespace

std::unique_ptr<ShaderCompiler> CreateShaderCompiler() {
  HMODULE module = LoadLibraryW(L"d3dcompiler_47.dll");
  if (!module) return nullptr;
  auto compile = reinterpret_cast<D3DCompileFunc>(GetProcAddress(module, "D3DCompile"));
  if (!compile) return nullptr;
  return std::make_unique<D3DShaderCompiler>(compile);
}

}  // namespace bbr::native_gpu
