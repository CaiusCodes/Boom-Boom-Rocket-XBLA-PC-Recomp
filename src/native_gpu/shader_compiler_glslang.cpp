// glslang HLSL -> SPIR-V back end of ShaderCompiler (Linux / Vulkan).
#include "shader_compiler.h"

#include <cstring>
#include <mutex>

#include <SPIRV/GlslangToSpv.h>
#include <StandAlone/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

namespace bbr::native_gpu {
namespace {

class GlslangShaderCompiler final : public ShaderCompiler {
 public:
  GlslangShaderCompiler() {
    static std::once_flag once;
    std::call_once(once, [] { glslang::InitializeProcess(); });
  }

  std::vector<uint8_t> Compile(const std::string& hlsl, ShaderStage stage,
                               std::string* errors) override {
    EShLanguage language = stage == ShaderStage::kVertex ? EShLangVertex : EShLangFragment;
    glslang::TShader shader(language);
    const char* source = hlsl.c_str();
    shader.setStrings(&source, 1);
    shader.setPreamble("#define NATIVE_VK 1\n");
    shader.setEntryPoint("main");
    shader.setSourceEntryPoint("main");
    shader.setEnvInput(glslang::EShSourceHlsl, language, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_2);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_5);
    EShMessages messages =
        EShMessages(EShMsgSpvRules | EShMsgVulkanRules | EShMsgReadHlsl | EShMsgHlslLegalization);
    if (!shader.parse(&glslang::DefaultTBuiltInResource, 100, false, messages)) {
      if (errors) *errors = shader.getInfoLog();
      return {};
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
      if (errors) *errors = program.getInfoLog();
      return {};
    }
    std::vector<uint32_t> spirv;
    glslang::SpvOptions options;
    options.disableOptimizer = false;
    options.optimizeSize = false;
    glslang::GlslangToSpv(*program.getIntermediate(language), spirv, &options);
    if (spirv.empty()) {
      if (errors) *errors = "GlslangToSpv produced no code";
      return {};
    }
    std::vector<uint8_t> out(spirv.size() * 4);
    std::memcpy(out.data(), spirv.data(), out.size());
    return out;
  }

  bool is_spirv() const override { return true; }
};

}  // namespace

std::unique_ptr<ShaderCompiler> CreateShaderCompiler() {
  return std::make_unique<GlslangShaderCompiler>();
}

}  // namespace bbr::native_gpu
