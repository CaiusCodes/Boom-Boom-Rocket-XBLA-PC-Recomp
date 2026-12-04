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

class HlslShaderTranslator : public rex::graphics::ShaderTranslator {
 public:
  HlslShaderTranslator() = default;
  ~HlslShaderTranslator() override = default;

  // The modification is the VertexShaderVariant for vertex shaders, 0 for
  // pixel shaders.
  static uint64_t MakeVertexModification(VertexShaderVariant variant) {
    return uint64_t(variant);
  }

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
};

}  // namespace bbr::native_gpu
