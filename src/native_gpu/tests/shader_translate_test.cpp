// Translates hand-assembled Xenos shaders to HLSL and writes them out, so
// they can be compiled with glslang (Vulkan) or fxc/D3DCompile (Direct3D 12).
//   shader_translate_test <output directory>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/string/buffer.h>

#include "../hlsl_shader_translator.h"
#include "ucode_assembler.h"

using namespace bbr::native_gpu;
using namespace bbr::native_gpu::test;
using rex::graphics::Shader;
namespace xenos = rex::graphics::xenos;

namespace {

bool Translate(const char* name, xenos::ShaderType type, const std::vector<uint32_t>& ucode,
               uint64_t modification, const std::filesystem::path& out_dir) {
  Shader shader(type, std::hash<std::string>{}(name), ucode.data(), ucode.size(),
                std::endian::native);
  rex::string::StringBuffer disasm;
  shader.AnalyzeUcode(disasm);
  HlslShaderTranslator translator;
  Shader::Translation* translation = shader.GetOrCreateTranslation(modification);
  bool ok = translator.TranslateAnalyzedShader(*translation);
  for (const auto& e : translation->errors()) {
    std::printf("%s: %s%s\n", name, e.is_fatal ? "error: " : "warning: ", e.message.c_str());
  }
  std::ofstream ucode_file(out_dir / (std::string(name) + ".ucode.txt"));
  ucode_file << shader.ucode_disassembly();
  const auto& bin = translation->translated_binary();
  std::ofstream f(out_dir / (std::string(name) + ".hlsl"), std::ios::binary);
  f.write(reinterpret_cast<const char*>(bin.data()), std::streamsize(bin.size()));
  std::printf("%s: %s, %zu bytes of HLSL\n", name, ok ? "translated" : "FAILED", bin.size());
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  std::filesystem::path out_dir = argc > 1 ? argv[1] : ".";
  std::filesystem::create_directories(out_dir);
  bool ok = true;

  // Vertex shader: position (float4) and color (8888) from fetch constant 0
  // (stride 5 dwords), exported to position and interpolator 0.
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 4, 0b00000101, true));  // fetch, fetch, alu, alu
    b.AddInstr(VFetch(1, 0, 0, 0, /*k_32_32_32_32_FLOAT*/ 38, 5, 0, true));
    b.AddInstr(VFetch(2, 0, 0, 0, /*k_8_8_8_8*/ 6, 5, 4, true));
    // max oPos, r1, r1 (export 62)
    b.AddInstr(Alu(/*kMax*/ 2, 62, 0xF, true, R(1), R(1)));
    // max o0, r2, r2 (export 0)
    b.AddInstr(Alu(/*kMax*/ 2, 0, 0xF, true, R(2), R(2)));
    ok &= Translate("vs_color", xenos::ShaderType::kVertex, b.Build(),
                    HlslShaderTranslator::MakeVertexModification(VertexShaderVariant::kNormal, 1,
                                                                 false),
                    out_dir);
    ok &= Translate("vs_color_points", xenos::ShaderType::kVertex, b.Build(),
                    HlslShaderTranslator::MakeVertexModification(VertexShaderVariant::kPointSprite, 1,
                                                                 true),
                    out_dir);
    ok &= Translate("vs_color_rect", xenos::ShaderType::kVertex, b.Build(),
                    HlslShaderTranslator::MakeVertexModification(VertexShaderVariant::kRectangle, 0,
                                                                 false),
                    out_dir);
  }

  // Pixel shader: oC0 = interpolator 0 * c0.
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 1, 0, true));
    b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(0), C(0)));
    ok &= Translate("ps_color", xenos::ShaderType::kPixel, b.Build(),
                    PixelShaderState().ToModification(), out_dir);
  }

  // Pixel shader: oC0 = tex0(interpolator 1.xy) * interpolator 0.
  {
    ShaderBuilder b;
    b.AddCf(CfExec(1, 2, 0b01, true));  // fetch, alu
    b.AddInstr(TFetch2D(2, 1, 0));
    b.AddInstr(Alu(/*kMul*/ 1, 0, 0xF, true, R(2), R(0)));
    ok &= Translate("ps_texture", xenos::ShaderType::kPixel, b.Build(),
                    PixelShaderState().ToModification(), out_dir);
  }

  // Pixel shader with a conditional exec (bool constant 3) to exercise the
  // control-flow path: oC0 = b3 ? r0 : c1.
  {
    ShaderBuilder b;
    b.AddCf(CfExec(2, 1, 0, false));             // r1 = c1
    b.AddCf(CfCondExec(3, 1, 0, 3, true));       // if b3: r1 = r0
    b.AddCf(CfExec(4, 1, 0, true));              // oC0 = r1
    // CF takes 2 slots (3 CF padded to 4): instructions start at slot 2.
    b.AddInstr(Alu(2, 1, 0xF, false, C(1), C(1)));
    b.AddInstr(Alu(2, 1, 0xF, false, R(0), R(0)));
    b.AddInstr(Alu(2, 0, 0xF, true, R(1), R(1)));
    ok &= Translate("ps_condexec", xenos::ShaderType::kPixel, b.Build(),
                    PixelShaderState().ToModification(), out_dir);
  }

  return ok ? 0 : 1;
}
