// Boom Boom Rocket native renderer: Xenos microcode -> HLSL.
//
// Part of the experimental "native" GPU plugin. The SDK's ShaderTranslator
// walks and parses the guest microcode; this class turns each parsed
// instruction into plain HLSL text, compiled later with D3DCompile (Direct3D
// 12, DXBC) or glslang (Vulkan, SPIR-V). Bindings follow native_bindings.h.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/pipeline/shader/translator.h>

#include "native_draw_info.h"

namespace bbr::native_gpu {

// What the host vertex shader has to do besides running the guest shader.
enum class VertexShaderVariant : uint32_t {
  // One host vertex per guest vertex; index buffers, quad lists and
  // triangle fans are remapped at runtime from SV_VertexID.
  kNormal = 0,
  // Point list: 6 host vertices (two triangles) per guest point.
  kPointSprite = 1,
  // Rectangle list: 6 host vertices per rectangle, 4th corner derived.
  kRectangle = 2,
};

// What a texture fetch returns, for the common cases that need no more than a
// fixed swizzle. kGeneral (sign, gamma, exponent, volume textures, missing
// textures, other swizzles) reads the binding's words in DrawInfo.
enum class TextureResult : uint32_t {
  kGeneral = 0,
  kXYZW = 1,
  kZYXW = 2,
  kXYZ1 = 3,
  kZYX1 = 4,
  kXXX1 = 5,
  kXXXX = 6,
  k000X = 7,
};

// flags are the binding's kTextureFlag bits, swizzle its fetch swizzle.
TextureResult GetTextureResult(uint32_t flags, uint32_t swizzle, bool has_exp_adjust);

// Draw state compiled into pixel shaders, so that they don't test it in every
// pixel. The shader modification.
struct PixelShaderState {
  uint32_t alpha_func = 7;      // xenos::CompareFunction, 7 (always) for no alpha test
  uint32_t param_gen_pos = 31;  // the register ps_param_gen writes, 31 for none
  bool float_targets = false;   // a color target is floating-point on the host
  TextureResult textures[kTextureSlotsPerStage] = {};

  uint64_t ToModification() const;
  static PixelShaderState FromModification(uint64_t modification);
};

class HlslShaderTranslator : public rex::graphics::ShaderTranslator {
 public:
  HlslShaderTranslator() = default;
  ~HlslShaderTranslator() override = default;

  // The modification of a vertex shader; PixelShaderState has the pixel
  // shaders'. A vertex shader writes exactly what the pixel shader it is used
  // with reads: the first interpolator_count interpolators, and the point
  // coordinate if the pixel shader has a param_gen_pos.
  static uint64_t MakeVertexModification(VertexShaderVariant variant, uint32_t interpolator_count,
                                         bool point_coord) {
    return uint64_t(variant) | (uint64_t(interpolator_count) << 4) | (uint64_t(point_coord) << 9);
  }

  // Interpolators the (analyzed) pixel shader reads, counted from 0.
  static uint32_t InterpolatorCount(const rex::graphics::Shader& pixel_shader);

  // Helpers shared by every generated shader (bindings and the draw-info
  // accessors). Prepended to each translation.
  static const char* CommonSource();

 protected:
  void Reset() override;
  void StartTranslation() override;
  std::vector<uint8_t> CompleteTranslation() override;

  void ProcessLabel(uint32_t cf_index) override;
  void ProcessExecInstructionBegin(const rex::graphics::ParsedExecInstruction& instr) override;
  void ProcessExecInstructionEnd(const rex::graphics::ParsedExecInstruction& instr) override;
  void ProcessLoopStartInstruction(const rex::graphics::ParsedLoopStartInstruction& instr) override;
  void ProcessLoopEndInstruction(const rex::graphics::ParsedLoopEndInstruction& instr) override;
  void ProcessCallInstruction(const rex::graphics::ParsedCallInstruction& instr) override;
  void ProcessReturnInstruction(const rex::graphics::ParsedReturnInstruction& instr) override;
  void ProcessJumpInstruction(const rex::graphics::ParsedJumpInstruction& instr) override;
  void ProcessVertexFetchInstruction(
      const rex::graphics::ParsedVertexFetchInstruction& instr) override;
  void ProcessTextureFetchInstruction(
      const rex::graphics::ParsedTextureFetchInstruction& instr) override;
  void ProcessAluInstruction(const rex::graphics::ParsedAluInstruction& instr,
                             uint8_t memexport_eM_potentially_written_before) override;

 private:
  void Line(const std::string& text);
  void Indent() { ++indent_; }
  void Outdent() { --indent_; }

  std::string ExecCondition(rex::graphics::ParsedExecInstruction::Type type,
                            uint32_t bool_constant_index, bool condition) const;
  void BeginPredication(bool is_predicated, bool condition);
  void EndPredication(bool is_predicated);

  // Operand access. Returns an HLSL float4 expression with the swizzle and
  // modifiers applied (all 4 components, the last swizzle repeated).
  std::string OperandStorage(const rex::graphics::InstructionOperand& op) const;
  std::string Operand(const rex::graphics::InstructionOperand& op) const;
  // A single component of an operand, with modifiers.
  std::string OperandComponent(const rex::graphics::InstructionOperand& op,
                               uint32_t component) const;
  std::string StorageIndex(rex::graphics::InstructionStorageAddressingMode mode,
                           uint32_t index) const;

  // Writes `value` (a float4 expression for vectors, float for scalars) to
  // the instruction result, honouring the write mask, the result swizzle and
  // constant 0/1 components.
  void StoreResult(const rex::graphics::InstructionResult& result, const std::string& value,
                   bool value_is_scalar);

  std::string VectorOp(const rex::graphics::ParsedAluInstruction& instr, bool& writes_predicate,
                       bool& is_scalar_out);
  std::string ScalarOp(const rex::graphics::ParsedAluInstruction& instr, bool& writes_predicate);

  uint32_t TextureBindingIndex(const rex::graphics::ParsedTextureFetchInstruction& instr) const;

  std::string body_;
  int indent_ = 0;
  bool uses_control_flow_ = false;
  bool in_case_ = false;
  uint32_t temp_counter_ = 0;
  VertexShaderVariant variant_ = VertexShaderVariant::kNormal;
  PixelShaderState pixel_;
  uint32_t interpolator_count_ = 0;
  bool has_point_coord_ = false;
};

}  // namespace bbr::native_gpu
