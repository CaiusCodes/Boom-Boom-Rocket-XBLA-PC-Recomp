#include "native_culling.h"

#include <algorithm>
#include <cmath>

#include <rex/graphics/pipeline/shader/translator.h>
#include <rex/graphics/registers.h>

namespace bbr::native_gpu {

using namespace rex::graphics;

namespace {

// Not a modification of the shaders that are compiled.
constexpr uint64_t kAnalysisModification = UINT64_MAX;

constexpr uint32_t kRegisters = xenos::kMaxShaderTempRegisters;
constexpr size_t kMaxOps = 256;

// One component of a register while a shader is evaluated: a linear function
// of an attribute, a constant, the vertex index or unknown.
struct Value {
  static constexpr int32_t kConstant = -1;
  static constexpr int32_t kVertexIndex = -2;
  static constexpr int32_t kUnknown = -3;
  float c[5] = {};
  int32_t source = kConstant;  // or the index of the fetch the attribute is from

  static Value Constant(float value) {
    Value v;
    v.c[4] = value;
    return v;
  }
  static Value Unknown() {
    Value v;
    v.source = kUnknown;
    return v;
  }
  bool is_constant() const { return source == kConstant; }
  bool is_linear() const { return source >= kConstant; }
};

Value Add(const Value& a, const Value& b, float b_sign = 1.0f) {
  if (!a.is_linear() || !b.is_linear() ||
      (!a.is_constant() && !b.is_constant() && a.source != b.source)) {
    return Value::Unknown();
  }
  Value v;
  v.source = std::max(a.source, b.source);
  for (uint32_t i = 0; i < 5; ++i) v.c[i] = a.c[i] + b.c[i] * b_sign;
  return v;
}

Value Mul(const Value& a, const Value& b) {
  if (!a.is_linear() || !b.is_linear() || (!a.is_constant() && !b.is_constant())) {
    return Value::Unknown();
  }
  const Value& linear = a.is_constant() ? b : a;
  const float factor = a.is_constant() ? a.c[4] : b.c[4];
  Value v;
  v.source = linear.source;
  for (uint32_t i = 0; i < 5; ++i) v.c[i] = linear.c[i] * factor;
  return v;
}

uint32_t ComponentIndex(const InstructionOperand& op, uint32_t component) {
  return std::min(uint32_t(op.GetComponent(component)), 3u);
}

bool IsSame(const InstructionOperand& a, uint32_t component_a, const InstructionOperand& b,
            uint32_t component_b) {
  return a.storage_source == b.storage_source && a.storage_index == b.storage_index &&
         a.storage_addressing_mode == b.storage_addressing_mode && a.is_negated == b.is_negated &&
         a.is_absolute_value == b.is_absolute_value &&
         ComponentIndex(a, component_a) == ComponentIndex(b, component_b);
}

}  // namespace

// Collects the instructions of a shader through the SDK's parser.
class PositionProgramBuilder final : public ShaderTranslator {
 public:
  explicit PositionProgramBuilder(PositionProgram& program) : program_(program) {}

 protected:
  void ProcessLabel(uint32_t cf_index) override {
    if (cf_index) program_.supported_ = false;
  }
  void ProcessLoopStartInstruction(const ParsedLoopStartInstruction&) override {
    program_.supported_ = false;
  }
  void ProcessLoopEndInstruction(const ParsedLoopEndInstruction&) override {
    program_.supported_ = false;
  }
  void ProcessCallInstruction(const ParsedCallInstruction&) override {
    program_.supported_ = false;
  }
  void ProcessReturnInstruction(const ParsedReturnInstruction&) override {
    program_.supported_ = false;
  }
  void ProcessJumpInstruction(const ParsedJumpInstruction&) override {
    program_.supported_ = false;
  }
  void ProcessExecInstructionBegin(const ParsedExecInstruction& instr) override { exec_ = instr; }

  void ProcessVertexFetchInstruction(const ParsedVertexFetchInstruction& instr) override {
    PositionProgram::Op& op = AddOp(PositionProgram::Op::Type::kFetch, instr.is_predicated);
    op.fetch = instr;
    op.results[0] = instr.result;
  }
  void ProcessTextureFetchInstruction(const ParsedTextureFetchInstruction& instr) override {
    PositionProgram::Op& op = AddOp(PositionProgram::Op::Type::kUnknown, instr.is_predicated);
    op.results[0] = instr.result;
  }
  void ProcessAluInstruction(const ParsedAluInstruction& instr, uint8_t) override {
    PositionProgram::Op& op = AddOp(PositionProgram::Op::Type::kAlu, instr.is_predicated);
    op.alu = instr;
    op.results[0] = instr.vector_and_constant_result;
    op.results[1] = instr.scalar_result;
  }

 private:
  PositionProgram::Op& AddOp(PositionProgram::Op::Type type, bool is_predicated) {
    PositionProgram::Op& op = program_.ops_.emplace_back();
    op.type = is_predicated || exec_.type == ParsedExecInstruction::Type::kPredicated
                  ? PositionProgram::Op::Type::kUnknown
                  : type;
    op.conditional = exec_.type == ParsedExecInstruction::Type::kConditional;
    op.condition = exec_.condition;
    op.bool_constant = exec_.bool_constant_index;
    return op;
  }

  PositionProgram& program_;
  ParsedExecInstruction exec_;
};

PositionProgram::PositionProgram(Shader& vertex_shader) {
  PositionProgramBuilder builder(*this);
  Shader::Translation* translation = vertex_shader.GetOrCreateTranslation(kAnalysisModification);
  if (!builder.TranslateAnalyzedShader(*translation)) {
    supported_ = false;
  }
  RemoveUnused();
}

void PositionProgram::RemoveUnused() {
  bool used[kRegisters][4] = {};
  bool position_used[4] = {true, true, true, true};
  bool previous_scalar_used = false;
  bool full_fetch_used = false;
  // Components a source operand reads.
  auto use = [&](const InstructionOperand& op, uint32_t count) {
    if (op.storage_source != InstructionStorageSource::kRegister) return;
    for (uint32_t i = 0; i < count; ++i) {
      if (op.storage_index < kRegisters) used[op.storage_index][ComponentIndex(op, i)] = true;
    }
  };
  // Whether anything used is written. What an instruction that always runs
  // writes isn't needed from before it.
  auto written = [&](const InstructionResult& result, bool always) {
    const uint32_t mask = result.GetUsedWriteMask();
    bool any = false;
    for (uint32_t i = 0; i < 4; ++i) {
      if (!(mask & (1u << i))) continue;
      bool* target = nullptr;
      if (result.storage_target == InstructionStorageTarget::kPosition) {
        target = &position_used[i];
      } else if (result.storage_target == InstructionStorageTarget::kRegister) {
        if (result.storage_addressing_mode != InstructionStorageAddressingMode::kAbsolute ||
            result.storage_index >= kRegisters) {
          supported_ = false;
          continue;
        }
        target = &used[result.storage_index][i];
      }
      if (!target || !*target) continue;
      any = true;
      if (always) *target = false;
    }
    return any;
  };
  std::vector<Op> kept;
  for (size_t n = ops_.size(); n-- > 0;) {
    Op& op = ops_[n];
    const bool always = !op.conditional && op.type != Op::Type::kUnknown;
    bool needed = written(op.results[0], always);
    needed |= written(op.results[1], always);
    if (op.type == Op::Type::kAlu) {
      const auto scalar = op.alu.scalar_opcode;
      if (previous_scalar_used && scalar != ucode::AluScalarOpcode::kRetainPrev) {
        needed = true;
        previous_scalar_used = !always;
      }
    } else if (previous_scalar_used && op.type == Op::Type::kUnknown) {
      needed = true;
    }
    if (op.type == Op::Type::kFetch && !op.fetch.is_mini_fetch && full_fetch_used) {
      needed = true;
      full_fetch_used = !always;
    }
    if (!needed) continue;
    if (op.type == Op::Type::kAlu) {
      for (uint32_t i = 0; i < op.alu.vector_operand_count; ++i) use(op.alu.vector_operands[i], 4);
      for (uint32_t i = 0; i < op.alu.scalar_operand_count; ++i) use(op.alu.scalar_operands[i], 2);
      switch (op.alu.scalar_opcode) {
        case ucode::AluScalarOpcode::kAddsPrev:
        case ucode::AluScalarOpcode::kMulsPrev:
        case ucode::AluScalarOpcode::kMulsPrev2:
        case ucode::AluScalarOpcode::kSubsPrev:
        case ucode::AluScalarOpcode::kRetainPrev:
          previous_scalar_used = true;
          break;
        default:
          break;
      }
    } else if (op.type == Op::Type::kFetch) {
      if (op.fetch.is_mini_fetch) {
        full_fetch_used = true;  // for its address
      } else {
        use(op.fetch.operands[0], 1);
      }
    }
    kept.push_back(std::move(op));
  }
  std::reverse(kept.begin(), kept.end());
  ops_ = std::move(kept);
  if (ops_.size() > kMaxOps) supported_ = false;
}

bool PositionProgram::Evaluate(const RegisterFile& regs, LinearPosition* out) const {
  if (!supported_) {
    return false;
  }
  Value registers[kRegisters][4];
  registers[0][0].source = Value::kVertexIndex;
  Value position[4];
  position[3] = Value::Constant(1.0f);
  Value previous_scalar;
  // Of the last full fetch, which mini fetches share. 0 if it doesn't use the
  // vertex index.
  uint32_t stride = 0;
  uint32_t strides[kMaxOps];

  auto load = [&](const InstructionOperand& op, uint32_t component) {
    if (op.storage_addressing_mode != InstructionStorageAddressingMode::kAbsolute) {
      return Value::Unknown();
    }
    const uint32_t c = ComponentIndex(op, component);
    Value v;
    if (op.storage_source == InstructionStorageSource::kRegister) {
      if (op.storage_index >= kRegisters) return Value::Unknown();
      v = registers[op.storage_index][c];
    } else if (op.storage_source == InstructionStorageSource::kConstantFloat) {
      v = Value::Constant(regs.Get<float>(XE_GPU_REG_SHADER_CONSTANT_000_X +
                                          (op.storage_index & 255) * 4 + c));
    } else {
      return Value::Unknown();
    }
    if (op.is_absolute_value) {
      if (!v.is_constant()) return Value::Unknown();
      v.c[4] = std::abs(v.c[4]);
    }
    if (op.is_negated) {
      if (!v.is_linear()) return Value::Unknown();
      for (float& f : v.c) f = -f;
    }
    return v;
  };
  auto store = [&](const InstructionResult& result, const Value* values) {
    const uint32_t mask = result.GetUsedWriteMask();
    for (uint32_t i = 0; i < 4; ++i) {
      if (!(mask & (1u << i))) continue;
      Value v;
      if (result.components[i] == SwizzleSource::k0) {
        v = Value::Constant(0.0f);
      } else if (result.components[i] == SwizzleSource::k1) {
        v = Value::Constant(1.0f);
      } else {
        v = values[uint32_t(result.components[i])];
        if (result.is_clamped) {
          v = v.is_constant() ? Value::Constant(std::clamp(v.c[4], 0.0f, 1.0f)) : Value::Unknown();
        }
      }
      if (result.storage_target == InstructionStorageTarget::kPosition) {
        position[i] = v;
      } else if (result.storage_target == InstructionStorageTarget::kRegister) {
        registers[result.storage_index][i] = v;
      }
    }
  };

  for (size_t n = 0; n < ops_.size(); ++n) {
    const Op& op = ops_[n];
    if (op.conditional) {
      const uint32_t word =
          regs[XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031 + ((op.bool_constant >> 5) & 7)];
      if (bool((word >> (op.bool_constant & 31)) & 1) != op.condition) continue;
    }
    if (op.type == Op::Type::kUnknown) {
      const Value unknown[4] = {Value::Unknown(), Value::Unknown(), Value::Unknown(),
                                Value::Unknown()};
      store(op.results[0], unknown);
      store(op.results[1], unknown);
      previous_scalar = Value::Unknown();
      continue;
    }
    if (op.type == Op::Type::kFetch) {
      const ParsedVertexFetchInstruction& fetch = op.fetch;
      Value values[4];
      uint32_t components = 0;
      switch (fetch.attributes.data_format) {
        case xenos::VertexFormat::k_32_FLOAT:
        case xenos::VertexFormat::k_32_32_FLOAT:
        case xenos::VertexFormat::k_32_32_32_FLOAT:
        case xenos::VertexFormat::k_32_32_32_32_FLOAT:
        case xenos::VertexFormat::k_16_16_FLOAT:
        case xenos::VertexFormat::k_16_16_16_16_FLOAT:
          components = xenos::GetVertexFormatComponentCount(fetch.attributes.data_format);
          break;
        default:
          break;
      }
      if (!fetch.is_mini_fetch) {
        const InstructionOperand& index = fetch.operands[0];
        const bool is_vertex_index = !index.is_absolute_value && !index.is_negated &&
                                     load(index, 0).source == Value::kVertexIndex;
        stride = is_vertex_index ? fetch.attributes.stride : 0;
      }
      strides[n] = stride;
      if (!components || !stride || fetch.attributes.exp_adjust) {
        for (Value& v : values) v = Value::Unknown();
      } else {
        for (uint32_t i = 0; i < components; ++i) {
          values[i].source = int32_t(n);
          values[i].c[i] = 1.0f;
        }
      }
      store(fetch.result, values);
      continue;
    }

    const ParsedAluInstruction& alu = op.alu;
    Value vector[4];
    auto v = [&](uint32_t operand, uint32_t component) {
      return load(alu.vector_operands[operand], component);
    };
    for (Value& value : vector) value = Value::Unknown();
    switch (alu.vector_opcode) {
      case ucode::AluVectorOpcode::kAdd:
        for (uint32_t i = 0; i < 4; ++i) vector[i] = Add(v(0, i), v(1, i));
        break;
      case ucode::AluVectorOpcode::kMul:
        for (uint32_t i = 0; i < 4; ++i) vector[i] = Mul(v(0, i), v(1, i));
        break;
      case ucode::AluVectorOpcode::kMad:
        for (uint32_t i = 0; i < 4; ++i) vector[i] = Add(Mul(v(0, i), v(1, i)), v(2, i));
        break;
      case ucode::AluVectorOpcode::kMax:
        // Only the guest's way to write a move.
        for (uint32_t i = 0; i < 4; ++i) {
          if (IsSame(alu.vector_operands[0], i, alu.vector_operands[1], i)) vector[i] = v(0, i);
        }
        break;
      case ucode::AluVectorOpcode::kDp4:
      case ucode::AluVectorOpcode::kDp3:
      case ucode::AluVectorOpcode::kDp2Add: {
        const uint32_t count = alu.vector_opcode == ucode::AluVectorOpcode::kDp4   ? 4
                               : alu.vector_opcode == ucode::AluVectorOpcode::kDp3 ? 3
                                                                                   : 2;
        Value sum;
        for (uint32_t i = 0; i < count; ++i) sum = Add(sum, Mul(v(0, i), v(1, i)));
        if (count == 2) sum = Add(sum, v(2, 0));
        for (Value& value : vector) value = sum;
      } break;
      default:
        break;
    }

    Value scalar = Value::Unknown();
    auto s = [&](uint32_t operand, uint32_t component) {
      return load(alu.scalar_operands[operand], component);
    };
    switch (alu.scalar_opcode) {
      case ucode::AluScalarOpcode::kAdds:
        scalar = Add(s(0, 0), s(0, 1));
        break;
      case ucode::AluScalarOpcode::kAddsPrev:
        scalar = Add(s(0, 0), previous_scalar);
        break;
      case ucode::AluScalarOpcode::kSubs:
        scalar = Add(s(0, 0), s(0, 1), -1.0f);
        break;
      case ucode::AluScalarOpcode::kSubsPrev:
        scalar = Add(s(0, 0), previous_scalar, -1.0f);
        break;
      case ucode::AluScalarOpcode::kMuls:
        scalar = Mul(s(0, 0), s(0, 1));
        break;
      case ucode::AluScalarOpcode::kMulsPrev:
        scalar = Mul(s(0, 0), previous_scalar);
        break;
      case ucode::AluScalarOpcode::kMaxs:
        if (IsSame(alu.scalar_operands[0], 0, alu.scalar_operands[0], 1)) scalar = s(0, 0);
        break;
      case ucode::AluScalarOpcode::kMulsc0:
      case ucode::AluScalarOpcode::kMulsc1:
        scalar = Mul(s(0, 0), s(1, 0));
        break;
      case ucode::AluScalarOpcode::kAddsc0:
      case ucode::AluScalarOpcode::kAddsc1:
        scalar = Add(s(0, 0), s(1, 0));
        break;
      case ucode::AluScalarOpcode::kSubsc0:
      case ucode::AluScalarOpcode::kSubsc1:
        scalar = Add(s(0, 0), s(1, 0), -1.0f);
        break;
      case ucode::AluScalarOpcode::kRetainPrev:
        scalar = previous_scalar;
        break;
      default:
        break;
    }
    // Both halves have read their operands: store.
    previous_scalar = scalar;
    store(alu.vector_and_constant_result, vector);
    const Value scalars[4] = {scalar, scalar, scalar, scalar};
    store(alu.scalar_result, scalars);
  }

  int32_t source = Value::kConstant;
  for (const Value& v : position) {
    if (!v.is_linear() ||
        (!v.is_constant() && source != Value::kConstant && v.source != source)) {
      return false;
    }
    source = std::max(source, v.source);
    for (float f : v.c) {
      if (!std::isfinite(f)) return false;
    }
  }
  if (source < 0) {
    return false;
  }
  const ParsedVertexFetchInstruction& fetch = ops_[size_t(source)].fetch;
  out->attribute.fetch_constant = fetch.operands[1].storage_index;
  out->attribute.stride = strides[size_t(source)];
  out->attribute.offset = fetch.attributes.offset;
  out->attribute.components =
      xenos::GetVertexFormatComponentCount(fetch.attributes.data_format);
  out->attribute.half_floats =
      fetch.attributes.data_format == xenos::VertexFormat::k_16_16_FLOAT ||
      fetch.attributes.data_format == xenos::VertexFormat::k_16_16_16_16_FLOAT;
  for (uint32_t i = 0; i < 4; ++i) {
    std::copy(position[i].c, position[i].c + 5, out->rows[i]);
  }
  return true;
}

void LinearPosition::Transform(const float attribute_value[4], float position_out[4]) const {
  for (uint32_t i = 0; i < 4; ++i) {
    float sum = rows[i][4];
    for (uint32_t j = 0; j < 4; ++j) sum += rows[i][j] * attribute_value[j];
    position_out[i] = sum;
  }
}

ViewVolume::ViewVolume(const LinearPosition& position, const float ndc_scale[3],
                       const float ndc_offset[3], bool depth_clip) {
  const auto& rows = position.rows;
  auto add_side = [&](uint32_t axis, float sign, float w_factor) {
    float* side = sides_[side_count_++];
    for (uint32_t i = 0; i < 5; ++i) {
      side[i] = sign * (rows[axis][i] * ndc_scale[axis] + rows[3][i] * ndc_offset[axis]) +
                w_factor * rows[3][i];
    }
  };
  for (uint32_t axis = 0; axis < 2; ++axis) {
    add_side(axis, 1.0f, 1.0f);
    add_side(axis, -1.0f, 1.0f);
  }
  if (depth_clip) {
    add_side(2, 1.0f, 0.0f);
    add_side(2, -1.0f, 1.0f);
  }
}

bool ViewVolume::IsOutside(const AttributeBounds& bounds) const {
  for (uint32_t n = 0; n < side_count_; ++n) {
    const float* side = sides_[n];
    // The largest value in the box.
    float largest = side[4], magnitude = std::abs(side[4]);
    for (uint32_t i = 0; i < 4; ++i) {
      const float low = side[i] * bounds.min[i];
      const float high = side[i] * bounds.max[i];
      largest += std::max(low, high);
      magnitude += std::max(std::abs(low), std::abs(high));
    }
    // The margin is for the different rounding on the GPU. NaN is not outside.
    if (largest < magnitude * -1.0e-5f) {
      return true;
    }
  }
  return false;
}

}  // namespace bbr::native_gpu
