// Boom Boom Rocket native renderer: Xenos microcode -> HLSL.
//
// Semantics follow the SDK's shader interpreter and SPIR-V translator (Xenia
// lineage): Direct3D 9 multiplication (0 * anything = 0), the previous-scalar
// register `ps`, the predicate `p0`, the address register `a0`, the loop
// counter/aL stacks and bool/loop constants.

#include "hlsl_shader_translator.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <rex/graphics/xenos.h>

#include "native_draw_info.h"

namespace bbr::native_gpu {

using namespace rex::graphics;

namespace {

std::string Format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string Format(const char* fmt, ...) {
  char buffer[1024];
  va_list args;
  va_start(args, fmt);
  int n = vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  if (n < int(sizeof(buffer))) {
    return std::string(buffer, size_t(std::max(n, 0)));
  }
  std::string out(size_t(n) + 1, '\0');
  va_start(args, fmt);
  vsnprintf(out.data(), out.size(), fmt, args);
  va_end(args);
  out.resize(size_t(n));
  return out;
}

std::string FloatLiteral(float value) {
  if (std::isnan(value)) {
    return "asfloat(0x7FC00000u)";
  }
  if (std::isinf(value)) {
    return value > 0 ? "asfloat(0x7F800000u)" : "asfloat(0xFF800000u)";
  }
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  return Format("asfloat(0x%08Xu)", bits);
}

const char kComponentChars[] = "xyzw";

constexpr uint32_t kEndPc = 0xFFFF;

}  // namespace

uint64_t PixelShaderState::ToModification() const {
  uint64_t modification = uint64_t(alpha_func & 7) | (uint64_t(std::min(param_gen_pos, 31u)) << 3) |
                          (uint64_t(float_targets) << 56);
  for (uint32_t i = 0; i < kTextureSlotsPerStage; ++i) {
    modification |= uint64_t(textures[i]) << (8 + i * 3);
  }
  return modification;
}

PixelShaderState PixelShaderState::FromModification(uint64_t modification) {
  PixelShaderState state;
  state.alpha_func = uint32_t(modification) & 7;
  state.param_gen_pos = uint32_t(modification >> 3) & 31;
  state.float_targets = (modification >> 56) & 1;
  for (uint32_t i = 0; i < kTextureSlotsPerStage; ++i) {
    state.textures[i] = TextureResult((modification >> (8 + i * 3)) & 7);
  }
  return state;
}

TextureResult GetTextureResult(uint32_t flags, uint32_t swizzle, bool has_exp_adjust) {
  if ((flags & 0xFF) != kTextureFlagValid || has_exp_adjust) {
    return TextureResult::kGeneral;
  }
  constexpr auto kSwizzle = [](uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
    return x | (y << 3) | (z << 6) | (w << 9);
  };
  switch (swizzle & 0xFFF) {
    case kSwizzle(0, 1, 2, 3):
      return TextureResult::kXYZW;
    case kSwizzle(2, 1, 0, 3):
      return TextureResult::kZYXW;
    case kSwizzle(0, 1, 2, 5):
      return TextureResult::kXYZ1;
    case kSwizzle(2, 1, 0, 5):
      return TextureResult::kZYX1;
    case kSwizzle(0, 0, 0, 5):
      return TextureResult::kXXX1;
    case kSwizzle(0, 0, 0, 0):
      return TextureResult::kXXXX;
    case kSwizzle(4, 4, 4, 0):
      return TextureResult::k000X;
    default:
      return TextureResult::kGeneral;
  }
}

uint32_t HlslShaderTranslator::InterpolatorCount(const Shader& pixel_shader) {
  if (pixel_shader.uses_register_dynamic_addressing()) {
    return xenos::kMaxInterpolators;
  }
  return std::min(pixel_shader.register_static_address_bound(), uint32_t(xenos::kMaxInterpolators));
}

const char* HlslShaderTranslator::CommonSource() {
  // Must match native_draw_info.h.
  return R"HLSL(
#ifdef NATIVE_VK
#define BIND(b, s) [[vk::binding(b, s)]]
#else
#define BIND(b, s)
#endif

BIND(0, 0) ByteAddressBuffer g_memory : register(t0, space0);
BIND(0, 1) Texture2D<float4> g_textures[4096] : register(t0, space1);
BIND(0, 2) SamplerState g_samplers[256] : register(s0, space2);
BIND(0, 3) Texture3D<float4> g_volume_textures[256] : register(t0, space3);

// The per-draw constants. On Direct3D 12 they are constant buffers: a buffer
// load in every pixel for each of them is slow, above all on Intel graphics.
// Plume has no root descriptors on Vulkan (the test bench), so there they are
// read from the pool.
#ifdef NATIVE_VK
BIND(1, 0) ByteAddressBuffer g_pool : register(t1, space0);
[[vk::push_constant]]
cbuffer PushConstants : register(b0, space3) {
  uint g_vs_float_offset;
  uint g_ps_float_offset;
  uint g_draw_offset;
  uint g_push_reserved;
};
uint DrawWord(uint i) { return g_pool.Load(g_draw_offset + i * 4u); }
#else
cbuffer DrawConstants : register(b0, space0) {
  uint4 g_draw[98];
};
uint DrawWord(uint i) { return g_draw[i >> 2u][i & 3u]; }
#endif
float DrawFloat(uint i) { return asfloat(DrawWord(i)); }

#define DW_FLAGS 0u
#define DW_NDC_SCALE 1u
#define DW_NDC_OFFSET 4u
#define DW_ALPHA_REF 7u
#define DW_INDEX_INFO 9u
#define DW_INDEX_BASE 10u
#define DW_INDEX_OFFSET 11u
#define DW_INDEX_MIN 12u
#define DW_INDEX_MAX 13u
#define DW_POINT_SIZE 14u
#define DW_POINT_MINMAX 16u
#define DW_POINT_TO_NDC 18u
#define DW_COLOR_EXP_BIAS 20u
#define DW_RES_SCALE 25u
#define DW_BOOL 32u
#define DW_LOOP 40u
#define DW_VFETCH 72u
#define DW_TEXTURES 264u

#define FLAG_XY_DIV_W 1u
#define FLAG_Z_DIV_W 2u
#define FLAG_W_NOT_RCP 4u
#define FLAG_POLYGONAL 8u
#define FLAG_LINE 16u
#define FLAG_NDC_Y_DOWN 32u

bool BoolConst(uint i) { return ((DrawWord(DW_BOOL + (i >> 5)) >> (i & 31u)) & 1u) != 0u; }
uint LoopConst(uint i) { return DrawWord(DW_LOOP + i); }

uint EndianSwap32(uint v, uint endian) {
  // xenos::Endian: 0 none, 1 8in16, 2 8in32, 3 16in32.
  if (endian == 1u || endian == 2u) {
    v = ((v & 0x00FF00FFu) << 8) | ((v & 0xFF00FF00u) >> 8);
  }
  if (endian == 2u || endian == 3u) {
    v = (v << 16) | (v >> 16);
  }
  return v;
}

uint LoadMemory32(int dword_address, uint endian) {
  return EndianSwap32(g_memory.Load(uint(dword_address) << 2), endian);
}

#ifdef GUEST_PIXEL_SHADER
// Pixel shaders use the plain operations, which are several times cheaper than
// the exact ones below. They only differ for infinities and NaN, so the
// instructions that make those from ordinary numbers (reciprocals, logarithms,
// exponentials) are limited to finite results: zero times them is still zero.
float DMul(float a, float b) { return a * b; }
float4 DMul4(float4 a, float4 b) { return a * b; }
float Dot4(float4 a, float4 b) { return dot(a, b); }
float Dot3(float4 a, float4 b) { return dot(a.xyz, b.xyz); }
float Max(float a, float b) { return max(a, b); }
float Min(float a, float b) { return min(a, b); }
float4 Max4(float4 a, float4 b) { return max(a, b); }
float4 Min4(float4 a, float4 b) { return min(a, b); }
// Reciprocals leave room for a few more multiplications.
float FiniteRcp(float v) { return clamp(v, -1.0e+18, 1.0e+18); }
float FiniteLog(float v) { return max(v, -3.402823466e+38); }
float FiniteExp(float v) { return min(v, 3.402823466e+38); }
float ClampInf(float v) { return FiniteRcp(v); }
// min and max drop NaN, so a square root of a negative number must not get
// that far: it would come out huge.
float Sqrt(float v) { return sqrt(max(v, 0.0)); }
float Rsqrt(float v) { return v < 0.0 ? 0.0 : rsqrt(v); }
#else
float Sqrt(float v) { return sqrt(v); }
float Rsqrt(float v) { return rsqrt(v); }
float FiniteRcp(float v) { return v; }
float FiniteLog(float v) { return v; }
float FiniteExp(float v) { return v; }
// Direct3D 9 multiplication: zero times anything (even infinity or NaN) is 0.
float DMul(float a, float b) { return (a == 0.0 || b == 0.0) ? 0.0 : a * b; }
float4 DMul4(float4 a, float4 b) {
  return float4(DMul(a.x, b.x), DMul(a.y, b.y), DMul(a.z, b.z), DMul(a.w, b.w));
}
float Dot4(float4 a, float4 b) {
  return DMul(a.x, b.x) + DMul(a.y, b.y) + DMul(a.z, b.z) + DMul(a.w, b.w);
}
float Dot3(float4 a, float4 b) { return DMul(a.x, b.x) + DMul(a.y, b.y) + DMul(a.z, b.z); }
float Max(float a, float b) { return a >= b ? a : b; }
float Min(float a, float b) { return a < b ? a : b; }
float4 Max4(float4 a, float4 b) {
  return float4(Max(a.x, b.x), Max(a.y, b.y), Max(a.z, b.z), Max(a.w, b.w));
}
float4 Min4(float4 a, float4 b) {
  return float4(Min(a.x, b.x), Min(a.y, b.y), Min(a.z, b.z), Min(a.w, b.w));
}
float ClampInf(float v) {
  // Xenos "clamped" results: infinities become +/-FLT_MAX.
  return isinf(v) ? (v > 0.0 ? 3.402823466e+38 : -3.402823466e+38) : v;
}
#endif
float ZeroInf(float v) { return isinf(v) ? (v > 0.0 ? 0.0 : -0.0) : v; }

float SwizzleComponent(float4 v, uint s) {
  if (s == 0u) return v.x;
  if (s == 1u) return v.y;
  if (s == 2u) return v.z;
  if (s == 3u) return v.w;
  return s == 5u ? 1.0 : 0.0;
}
float4 TextureSwizzle(float4 v, uint s) {
  return float4(SwizzleComponent(v, s & 7u), SwizzleComponent(v, (s >> 3) & 7u),
                SwizzleComponent(v, (s >> 6) & 7u), SwizzleComponent(v, (s >> 9) & 7u));
}

float XenosGammaToLinear(float v) {
  // Inverse of the piecewise-linear Xenos gamma curve.
  v = saturate(v);
  if (v < 0.25) return v * 0.25;
  if (v < 0.375) return 0.0625 + (v - 0.25) * 0.5;
  if (v < 0.75) return 0.125 + (v - 0.375);
  return 0.5 + (v - 0.75) * 2.0;
}

float4 FinishTexture(float4 v, uint binding) {
  uint base = DW_TEXTURES + binding * 4u;
  uint flags = DrawWord(base + 3u);
  if ((flags & 4u) == 0u) {
    return float4(0.0, 0.0, 0.0, 0.0);
  }
  if ((flags & 1u) != 0u) {
    v = v * 2.0 - 1.0;
  }
  v = TextureSwizzle(v, DrawWord(base + 1u));
  if ((flags & 2u) != 0u) {
    v.rgb = float3(XenosGammaToLinear(v.r), XenosGammaToLinear(v.g), XenosGammaToLinear(v.b));
  }
  return v * asfloat(DrawWord(base + 2u));
}
uint TextureIndex(uint binding) { return DrawWord(DW_TEXTURES + binding * 4u) & 0xFFFFu; }
uint SamplerIndex(uint binding) { return DrawWord(DW_TEXTURES + binding * 4u) >> 16; }
)HLSL";
}

void HlslShaderTranslator::Reset() {
  ShaderTranslator::Reset();
  body_.clear();
  indent_ = 0;
  uses_control_flow_ = false;
  in_case_ = false;
  temp_counter_ = 0;
  variant_ = VertexShaderVariant::kNormal;
  interpolator_count_ = 0;
  has_point_coord_ = false;
  pixel_ = {};
}

void HlslShaderTranslator::Line(const std::string& text) {
  body_.append(size_t(indent_) * 2, ' ');
  body_ += text;
  body_ += '\n';
}

void HlslShaderTranslator::StartTranslation() {
  if (is_vertex_shader()) {
    uint64_t modification = current_translation().modification();
    variant_ = VertexShaderVariant(modification & 0xF);
    interpolator_count_ =
        std::min(uint32_t(modification >> 4) & 0x1F, uint32_t(xenos::kMaxInterpolators));
    has_point_coord_ = (modification >> 9) & 1;
  } else {
    pixel_ = PixelShaderState::FromModification(current_translation().modification());
    interpolator_count_ = InterpolatorCount(current_shader());
    has_point_coord_ = pixel_.param_gen_pos < register_count();
  }
  const Shader& shader = current_shader();
  uses_control_flow_ = !shader.label_addresses().empty();
  indent_ = 1;
  if (uses_control_flow_) {
    Line("uint pc = 0u;");
    Line("[loop] while (pc != 0xFFFFu) {");
    Indent();
    Line("[forcecase] switch (pc) {");
    Indent();
    Line("case 0u: {");
    Indent();
    in_case_ = true;
  }
}

void HlslShaderTranslator::ProcessLabel(uint32_t cf_index) {
  if (!uses_control_flow_ || cf_index == 0) {
    return;
  }
  // Fall through into the labelled block.
  Line(Format("pc = %uu;", cf_index));
  Outdent();
  Line("} break;");
  Line(Format("case %uu: {", cf_index));
  Indent();
}

std::string HlslShaderTranslator::ExecCondition(ParsedExecInstruction::Type type,
                                                uint32_t bool_constant_index,
                                                bool condition) const {
  switch (type) {
    case ParsedExecInstruction::Type::kConditional:
      return Format("BoolConst(%uu) == %s", bool_constant_index, condition ? "true" : "false");
    case ParsedExecInstruction::Type::kPredicated:
      return condition ? "p0" : "!p0";
    default:
      return std::string();
  }
}

void HlslShaderTranslator::ProcessExecInstructionBegin(const ParsedExecInstruction& instr) {
  std::string condition =
      ExecCondition(instr.type, instr.bool_constant_index, instr.condition);
  if (!condition.empty()) {
    Line("if (" + condition + ") {");
  } else {
    Line("{");
  }
  Indent();
}

void HlslShaderTranslator::ProcessExecInstructionEnd(const ParsedExecInstruction& instr) {
  Outdent();
  Line("}");
  if (instr.is_end) {
    if (uses_control_flow_) {
      Line("pc = 0xFFFFu;");
      Line("break;");
    } else {
      // Straight-line shader: the rest is unreachable.
      Line("return;");
    }
  }
}

void HlslShaderTranslator::ProcessLoopStartInstruction(const ParsedLoopStartInstruction& instr) {
  Line("{");
  Indent();
  Line(Format("uint loop_constant = LoopConst(%uu);", instr.loop_constant_index));
  Line("loop_count = uint4(loop_constant & 0xFFu, loop_count.xyz);");
  if (instr.is_repeat) {
    Line("loop_aL = int4(loop_aL.x, loop_aL.xyz);");
  } else {
    Line("loop_aL = int4(int((loop_constant >> 8) & 0xFFu), loop_aL.xyz);");
  }
  Line("if (loop_count.x == 0u) {");
  Indent();
  Line(Format("pc = %uu;", instr.loop_skip_address));
  Line("break;");
  Outdent();
  Line("}");
  Outdent();
  Line("}");
}

void HlslShaderTranslator::ProcessLoopEndInstruction(const ParsedLoopEndInstruction& instr) {
  Line("{");
  Indent();
  Line("uint new_count = loop_count.x - 1u;");
  std::string condition = "new_count != 0u";
  if (instr.is_predicated_break) {
    // Break when the predicate equals the condition.
    condition += instr.predicate_condition ? " && !p0" : " && p0";
  }
  Line("if (" + condition + ") {");
  Indent();
  Line("loop_count.x = new_count;");
  Line(Format("loop_aL.x += int(LoopConst(%uu) << 8) >> 24;", instr.loop_constant_index));
  Line(Format("pc = %uu;", instr.loop_body_address));
  Line("break;");
  Outdent();
  Line("}");
  Line("loop_count = uint4(loop_count.yzw, 0u);");
  Line("loop_aL = int4(loop_aL.yzw, 0);");
  Outdent();
  Line("}");
}

void HlslShaderTranslator::ProcessCallInstruction(const ParsedCallInstruction& instr) {
  // Calls are rare in game shaders; a 4-deep return stack.
  ParsedExecInstruction::Type type = ParsedExecInstruction::Type::kUnconditional;
  if (instr.type == ParsedCallInstruction::Type::kConditional) {
    type = ParsedExecInstruction::Type::kConditional;
  } else if (instr.type == ParsedCallInstruction::Type::kPredicated) {
    type = ParsedExecInstruction::Type::kPredicated;
  }
  std::string condition = ExecCondition(type, instr.bool_constant_index, instr.condition);
  Line(condition.empty() ? "{" : "if (" + condition + ") {");
  Indent();
  Line(Format("call_stack = uint4(%uu, call_stack.xyz);", instr.dword_index + 1));
  Line(Format("pc = %uu;", instr.target_address));
  Line("break;");
  Outdent();
  Line("}");
}

void HlslShaderTranslator::ProcessReturnInstruction(const ParsedReturnInstruction& instr) {
  (void)instr;
  Line("pc = call_stack.x;");
  Line("call_stack = uint4(call_stack.yzw, 0xFFFFu);");
  Line("break;");
}

void HlslShaderTranslator::ProcessJumpInstruction(const ParsedJumpInstruction& instr) {
  ParsedExecInstruction::Type type = ParsedExecInstruction::Type::kUnconditional;
  if (instr.type == ParsedJumpInstruction::Type::kConditional) {
    type = ParsedExecInstruction::Type::kConditional;
  } else if (instr.type == ParsedJumpInstruction::Type::kPredicated) {
    type = ParsedExecInstruction::Type::kPredicated;
  }
  std::string condition = ExecCondition(type, instr.bool_constant_index, instr.condition);
  Line(condition.empty() ? "{" : "if (" + condition + ") {");
  Indent();
  Line(Format("pc = %uu;", instr.target_address));
  Line("break;");
  Outdent();
  Line("}");
}

void HlslShaderTranslator::BeginPredication(bool is_predicated, bool condition) {
  if (is_predicated) {
    Line(condition ? "if (p0) {" : "if (!p0) {");
    Indent();
  }
}

void HlslShaderTranslator::EndPredication(bool is_predicated) {
  if (is_predicated) {
    Outdent();
    Line("}");
  }
}

std::string HlslShaderTranslator::StorageIndex(InstructionStorageAddressingMode mode,
                                               uint32_t index) const {
  switch (mode) {
    case InstructionStorageAddressingMode::kAddressRegisterRelative:
      return Format("(%u + a0)", index);
    case InstructionStorageAddressingMode::kLoopRelative:
      return Format("(%u + loop_aL.x)", index);
    default:
      return Format("%u", index);
  }
}

std::string HlslShaderTranslator::OperandStorage(const InstructionOperand& op) const {
  switch (op.storage_source) {
    case InstructionStorageSource::kRegister: {
      if (op.storage_addressing_mode == InstructionStorageAddressingMode::kAbsolute) {
        return Format("r[%u]", std::min(op.storage_index, register_count() - 1));
      }
      return Format("r[clamp(%s, 0, %u)]",
                    StorageIndex(op.storage_addressing_mode, op.storage_index).c_str(),
                    register_count() - 1);
    }
    case InstructionStorageSource::kConstantFloat: {
      const Shader::ConstantRegisterMap& map = current_shader().constant_register_map();
      if (op.storage_addressing_mode == InstructionStorageAddressingMode::kAbsolute) {
        uint32_t packed = map.GetPackedFloatConstantIndex(op.storage_index);
        if (packed == UINT32_MAX) {
          return "float4(0.0, 0.0, 0.0, 0.0)";
        }
        return Format("FloatConst(%uu)", packed);
      }
      return Format("FloatConst(uint(clamp(%s, 0, 255)))",
                    StorageIndex(op.storage_addressing_mode, op.storage_index).c_str());
    }
    default:
      return "float4(0.0, 0.0, 0.0, 0.0)";
  }
}

std::string HlslShaderTranslator::Operand(const InstructionOperand& op) const {
  std::string value = OperandStorage(op);
  if (!op.IsStandardSwizzle() || op.component_count != 4) {
    value += '.';
    for (uint32_t i = 0; i < 4; ++i) {
      SwizzleSource s = op.GetComponent(i);
      uint32_t c = uint32_t(s) - uint32_t(SwizzleSource::kX);
      value += kComponentChars[std::min(c, 3u)];
    }
  }
  if (op.is_absolute_value) {
    value = "abs(" + value + ")";
  }
  if (op.is_negated) {
    value = "(-" + value + ")";
  }
  return value;
}

std::string HlslShaderTranslator::OperandComponent(const InstructionOperand& op,
                                                   uint32_t component) const {
  SwizzleSource s = op.GetComponent(component);
  uint32_t c = std::min(uint32_t(s) - uint32_t(SwizzleSource::kX), 3u);
  std::string value = OperandStorage(op) + '.' + kComponentChars[c];
  if (op.is_absolute_value) {
    value = "abs(" + value + ")";
  }
  if (op.is_negated) {
    value = "(-" + value + ")";
  }
  return value;
}

void HlslShaderTranslator::StoreResult(const InstructionResult& result, const std::string& value,
                                       bool value_is_scalar) {
  uint32_t mask = result.GetUsedWriteMask();
  if (!mask) {
    return;
  }
  std::string target;
  switch (result.storage_target) {
    case InstructionStorageTarget::kRegister:
      if (result.storage_addressing_mode == InstructionStorageAddressingMode::kAbsolute) {
        target = Format("r[%u]", std::min(result.storage_index, register_count() - 1));
      } else {
        target = Format("r[clamp(%s, 0, %u)]",
                        StorageIndex(result.storage_addressing_mode, result.storage_index).c_str(),
                        register_count() - 1);
      }
      break;
    case InstructionStorageTarget::kInterpolator:
      if (!is_vertex_shader() || result.storage_index >= xenos::kMaxInterpolators) {
        return;
      }
      target = Format("o_interp[%u]", result.storage_index);
      break;
    case InstructionStorageTarget::kPosition:
      if (!is_vertex_shader()) {
        return;
      }
      target = "o_position";
      break;
    case InstructionStorageTarget::kPointSizeEdgeFlagKillVertex:
      if (!is_vertex_shader()) {
        return;
      }
      target = "o_point_size_edge_kill";
      mask &= 0b0111;
      break;
    case InstructionStorageTarget::kColor:
      if (!is_pixel_shader() || result.storage_index >= 4) {
        return;
      }
      target = Format("o_color[%u]", result.storage_index);
      break;
    case InstructionStorageTarget::kDepth:
      if (!is_pixel_shader()) {
        return;
      }
      target = "o_depth";
      mask &= 0b0001;
      break;
    default:
      // Memory export and anything else: not supported by this renderer.
      return;
  }

  std::string v = "result_value_" + std::to_string(temp_counter_++);
  if (value_is_scalar) {
    Line("{ float " + v + " = " + value + ";");
  } else {
    Line("{ float4 " + v + " = " + value + ";");
  }
  Indent();
  bool is_scalar_target = result.storage_target == InstructionStorageTarget::kDepth;
  for (uint32_t i = 0; i < 4; ++i) {
    if (!(mask & (1u << i))) {
      continue;
    }
    std::string component;
    SwizzleSource s = result.components[i];
    if (s == SwizzleSource::k0) {
      component = "0.0";
    } else if (s == SwizzleSource::k1) {
      component = "1.0";
    } else if (value_is_scalar) {
      component = v;
    } else {
      component = v + '.' + kComponentChars[uint32_t(s) - uint32_t(SwizzleSource::kX)];
    }
    if (result.is_clamped && s != SwizzleSource::k0 && s != SwizzleSource::k1) {
      component = "saturate(" + component + ")";
    }
    if (is_scalar_target) {
      Line(target + " = " + component + ";");
    } else {
      Line(target + "." + kComponentChars[i] + " = " + component + ";");
    }
  }
  Outdent();
  Line("}");
}

void HlslShaderTranslator::ProcessVertexFetchInstruction(
    const ParsedVertexFetchInstruction& instr) {
  BeginPredication(instr.is_predicated, instr.predicate_condition);
  uint32_t used_result_components = instr.result.GetUsedResultComponents();
  uint32_t needed_words =
      xenos::GetVertexFormatNeededWords(instr.attributes.data_format, used_result_components);
  uint32_t fetch_constant = instr.operands[1].storage_index;
  if (!instr.is_mini_fetch) {
    Line("{");
    Indent();
    Line(Format("uint vfetch_word0 = DrawWord(DW_VFETCH + %uu);", fetch_constant * 2));
    if (instr.attributes.stride) {
      std::string index = OperandComponent(instr.operands[0], 0);
      if (instr.attributes.is_index_rounded) {
        index = "(" + index + " + 0.5)";
      }
      Line(Format("vfetch_address = int(vfetch_word0 >> 2) + int(floor(%s)) * %d;", index.c_str(),
                  int(instr.attributes.stride)));
    } else {
      Line("vfetch_address = int(vfetch_word0 >> 2);");
    }
    Outdent();
    Line("}");
  }
  if (!needed_words) {
    StoreResult(instr.result, "float4(0.0, 0.0, 0.0, 0.0)", false);
    EndPredication(instr.is_predicated);
    return;
  }
  Line("{");
  Indent();
  Line(Format("uint vfetch_endian = DrawWord(DW_VFETCH + %uu) & 3u;", fetch_constant * 2 + 1));
  for (uint32_t w = 0; w < 4; ++w) {
    if (needed_words & (1u << w)) {
      Line(Format("uint word%u = LoadMemory32(vfetch_address + %d, vfetch_endian);", w,
                  instr.attributes.offset + int(w)));
    } else {
      Line(Format("uint word%u = 0u;", w));
    }
  }
  bool is_signed = instr.attributes.is_signed;
  bool normalized = !instr.attributes.is_integer;
  bool no_zero = instr.attributes.signed_rf_mode == xenos::SignedRepeatingFractionMode::kNoZero;
  auto packed = [&](int word, int offset, int width) -> std::string {
    std::string raw;
    if (is_signed) {
      raw = Format("float(int(word%d << %d) >> %d)", word, 32 - offset - width, 32 - width);
    } else {
      raw = Format("float((word%d >> %d) & 0x%Xu)", word, offset,
                   width >= 32 ? 0xFFFFFFFFu : ((1u << width) - 1));
    }
    if (!normalized) {
      return raw;
    }
    if (is_signed) {
      float scale = float((1u << (width - 1)) - 1);
      if (no_zero) {
        return Format("((%s + 0.5) * %s)", raw.c_str(), FloatLiteral(1.0f / (scale + 0.5f)).c_str());
      }
      return Format("max(%s * %s, -1.0)", raw.c_str(), FloatLiteral(1.0f / scale).c_str());
    }
    return Format("(%s * %s)", raw.c_str(),
                  FloatLiteral(1.0f / float((uint64_t(1) << width) - 1)).c_str());
  };
  std::string c[4] = {"0.0", "0.0", "0.0", "0.0"};
  switch (instr.attributes.data_format) {
    case xenos::VertexFormat::k_8_8_8_8:
      for (int i = 0; i < 4; ++i) c[i] = packed(0, i * 8, 8);
      break;
    case xenos::VertexFormat::k_2_10_10_10:
      c[0] = packed(0, 0, 10);
      c[1] = packed(0, 10, 10);
      c[2] = packed(0, 20, 10);
      c[3] = packed(0, 30, 2);
      break;
    case xenos::VertexFormat::k_10_11_11:
      c[0] = packed(0, 0, 11);
      c[1] = packed(0, 11, 11);
      c[2] = packed(0, 22, 10);
      break;
    case xenos::VertexFormat::k_11_11_10:
      c[0] = packed(0, 0, 10);
      c[1] = packed(0, 10, 11);
      c[2] = packed(0, 21, 11);
      break;
    case xenos::VertexFormat::k_16_16:
      c[0] = packed(0, 0, 16);
      c[1] = packed(0, 16, 16);
      break;
    case xenos::VertexFormat::k_16_16_16_16:
      c[0] = packed(0, 0, 16);
      c[1] = packed(0, 16, 16);
      c[2] = packed(1, 0, 16);
      c[3] = packed(1, 16, 16);
      break;
    case xenos::VertexFormat::k_16_16_FLOAT:
      c[0] = "f16tof32(word0)";
      c[1] = "f16tof32(word0 >> 16)";
      break;
    case xenos::VertexFormat::k_16_16_16_16_FLOAT:
      c[0] = "f16tof32(word0)";
      c[1] = "f16tof32(word0 >> 16)";
      c[2] = "f16tof32(word1)";
      c[3] = "f16tof32(word1 >> 16)";
      break;
    case xenos::VertexFormat::k_32:
    case xenos::VertexFormat::k_32_32:
    case xenos::VertexFormat::k_32_32_32_32: {
      int count = xenos::GetVertexFormatComponentCount(instr.attributes.data_format);
      for (int i = 0; i < count; ++i) {
        std::string raw = is_signed ? Format("float(int(word%d))", i) : Format("float(word%d)", i);
        if (normalized) {
          raw = is_signed ? Format("max(%s * %s, -1.0)", raw.c_str(),
                                   FloatLiteral(1.0f / 2147483647.0f).c_str())
                          : Format("(%s * %s)", raw.c_str(),
                                   FloatLiteral(1.0f / 4294967295.0f).c_str());
        }
        c[i] = raw;
      }
    } break;
    case xenos::VertexFormat::k_32_FLOAT:
    case xenos::VertexFormat::k_32_32_FLOAT:
    case xenos::VertexFormat::k_32_32_32_FLOAT:
    case xenos::VertexFormat::k_32_32_32_32_FLOAT: {
      int count = xenos::GetVertexFormatComponentCount(instr.attributes.data_format);
      for (int i = 0; i < count; ++i) {
        c[i] = Format("asfloat(word%d)", i);
      }
    } break;
    default:
      break;
  }
  std::string value = Format("float4(%s, %s, %s, %s)", c[0].c_str(), c[1].c_str(), c[2].c_str(),
                             c[3].c_str());
  if (instr.attributes.exp_adjust) {
    value = Format("(%s * %s)", value.c_str(),
                   FloatLiteral(std::ldexp(1.0f, instr.attributes.exp_adjust)).c_str());
  }
  StoreResult(instr.result, value, false);
  Outdent();
  Line("}");
  EndPredication(instr.is_predicated);
}

uint32_t HlslShaderTranslator::TextureBindingIndex(
    const ParsedTextureFetchInstruction& instr) const {
  const auto& bindings = current_shader().texture_bindings();
  uint32_t fetch_constant = instr.operands[1].storage_index;
  for (size_t i = 0; i < bindings.size(); ++i) {
    const Shader::TextureBinding& b = bindings[i];
    if (b.fetch_constant == fetch_constant && b.fetch_instr.dimension == instr.dimension &&
        b.fetch_instr.attributes.mag_filter == instr.attributes.mag_filter &&
        b.fetch_instr.attributes.min_filter == instr.attributes.min_filter &&
        b.fetch_instr.attributes.mip_filter == instr.attributes.mip_filter &&
        b.fetch_instr.attributes.aniso_filter == instr.attributes.aniso_filter) {
      return uint32_t(i);
    }
  }
  for (size_t i = 0; i < bindings.size(); ++i) {
    if (bindings[i].fetch_constant == fetch_constant) {
      return uint32_t(i);
    }
  }
  return 0;
}

void HlslShaderTranslator::ProcessTextureFetchInstruction(
    const ParsedTextureFetchInstruction& instr) {
  BeginPredication(instr.is_predicated, instr.predicate_condition);
  switch (instr.opcode) {
    case ucode::FetchOpcode::kTextureFetch: {
      if (!instr.has_result()) {
        break;
      }
      // Pixel shader bindings use slots 0-15, vertex shader bindings 16-31
      // (kTextureSlotsPerStage in native_draw_info.h).
      uint32_t binding = TextureBindingIndex(instr);
      if (binding >= kTextureSlotsPerStage) {
        StoreResult(instr.result, "float4(0.0, 0.0, 0.0, 0.0)", false);
        break;
      }
      if (!is_pixel_shader()) {
        binding += kTextureSlotsPerStage;
      }
      std::string coords = Operand(instr.operands[0]);
      Line("{");
      Indent();
      std::string tex = Format("g_textures[TextureIndex(%uu)]", binding);
      std::string smp = Format("g_samplers[SamplerIndex(%uu)]", binding);
      Line("float4 tc = " + coords + ";");
      Line("float2 uv = tc.xy;");
      if (instr.dimension == xenos::FetchOpDimension::k1D) {
        Line("uv.y = 0.5;");
      }
      bool need_size = instr.attributes.unnormalized_coordinates ||
                       instr.attributes.offset_x != 0.0f || instr.attributes.offset_y != 0.0f;
      if (need_size) {
        Line("float2 tex_size; " + tex + ".GetDimensions(tex_size.x, tex_size.y);");
        // In guest texels: textures rendered by the GPU are at the resolution
        // scale (bits 8-15 of the texture flags).
        Line(Format("tex_size /= float(max((DrawWord(DW_TEXTURES + %uu * 4u + 3u) >> 8) & 0xFFu, 1u));",
                    binding));
        if (instr.attributes.unnormalized_coordinates) {
          Line("uv /= tex_size;");
        }
        if (instr.attributes.offset_x != 0.0f || instr.attributes.offset_y != 0.0f) {
          Line(Format("uv += float2(%s, %s) / tex_size;",
                      FloatLiteral(instr.attributes.offset_x).c_str(),
                      FloatLiteral(instr.attributes.offset_y).c_str()));
        }
      }
      // Derivatives are only valid in straight-line pixel shaders.
      bool implicit_lod = is_pixel_shader() && !uses_control_flow_ &&
                          instr.attributes.use_computed_lod && !instr.attributes.use_register_lod;
      auto sample_expr = [&](const std::string& texture, const std::string& coord) {
        if (implicit_lod) {
          if (instr.attributes.lod_bias != 0.0f) {
            return texture + ".SampleBias(" + smp + ", " + coord + ", " +
                   FloatLiteral(instr.attributes.lod_bias) + ")";
          }
          return texture + ".Sample(" + smp + ", " + coord + ")";
        }
        if (instr.attributes.use_register_lod) {
          return texture + ".SampleLevel(" + smp + ", " + coord + ", texture_lod + " +
                 FloatLiteral(instr.attributes.lod_bias) + ")";
        }
        return texture + ".SampleLevel(" + smp + ", " + coord + ", " +
               FloatLiteral(std::max(instr.attributes.lod_bias, 0.0f)) + ")";
      };
      std::string sample = sample_expr(tex, "uv");
      if (instr.dimension == xenos::FetchOpDimension::k3DOrStacked) {
        // A 3D texture (the binding's volume flag) or a stacked 2D one, which
        // isn't supported yet and samples its first layer.
        std::string volume = Format("g_volume_textures[TextureIndex(%uu)]", binding);
        Line("float4 sampled;");
        Line(Format("if ((DrawWord(DW_TEXTURES + %uu * 4u + 3u) & 8u) != 0u) {", binding));
        Indent();
        Line("float3 uvw = tc.xyz;");
        if (instr.attributes.unnormalized_coordinates || instr.attributes.offset_x != 0.0f ||
            instr.attributes.offset_y != 0.0f || instr.attributes.offset_z != 0.0f) {
          Line("float3 volume_size; " + volume +
               ".GetDimensions(volume_size.x, volume_size.y, volume_size.z);");
          if (instr.attributes.unnormalized_coordinates) {
            Line("uvw /= volume_size;");
          }
          Line(Format("uvw += float3(%s, %s, %s) / volume_size;",
                      FloatLiteral(instr.attributes.offset_x).c_str(),
                      FloatLiteral(instr.attributes.offset_y).c_str(),
                      FloatLiteral(instr.attributes.offset_z).c_str()));
        }
        Line("sampled = " + sample_expr(volume, "uvw") + ";");
        Outdent();
        Line("} else {");
        Indent();
        Line("sampled = " + sample + ";");
        Outdent();
        Line("}");
        sample = "sampled";
      }
      TextureResult texture_result =
          is_pixel_shader() ? pixel_.textures[binding] : TextureResult::kGeneral;
      if (texture_result == TextureResult::kGeneral) {
        Line(Format("float4 texel = FinishTexture(%s, %uu);", sample.c_str(), binding));
      } else {
        Line("float4 texel = " + sample + ";");
        switch (texture_result) {
          case TextureResult::kZYXW:
            Line("texel = texel.zyxw;");
            break;
          case TextureResult::kXYZ1:
            Line("texel.w = 1.0;");
            break;
          case TextureResult::kZYX1:
            Line("texel = float4(texel.zyx, 1.0);");
            break;
          case TextureResult::kXXX1:
            Line("texel = float4(texel.xxx, 1.0);");
            break;
          case TextureResult::kXXXX:
            Line("texel = texel.xxxx;");
            break;
          case TextureResult::k000X:
            Line("texel = float4(0.0, 0.0, 0.0, texel.x);");
            break;
          default:
            break;
        }
      }
      StoreResult(instr.result, "texel", false);
      Outdent();
      Line("}");
    } break;
    case ucode::FetchOpcode::kSetTextureLod:
      Line("texture_lod = " + OperandComponent(instr.operands[0], 0) + ";");
      break;
    case ucode::FetchOpcode::kGetTextureComputedLod:
      StoreResult(instr.result, "0.0", true);
      break;
    case ucode::FetchOpcode::kGetTextureWeights:
    case ucode::FetchOpcode::kGetTextureGradients:
    case ucode::FetchOpcode::kGetTextureBorderColorFrac:
      StoreResult(instr.result, "float4(0.0, 0.0, 0.0, 0.0)", false);
      break;
    default:
      break;
  }
  EndPredication(instr.is_predicated);
}

std::string HlslShaderTranslator::VectorOp(const ParsedAluInstruction& instr,
                                           bool& writes_predicate, bool& is_scalar_out) {
  writes_predicate = false;
  is_scalar_out = false;
  auto op = [&](uint32_t i) { return Operand(instr.vector_operands[i]); };
  switch (instr.vector_opcode) {
    case ucode::AluVectorOpcode::kAdd:
      return op(0) + " + " + op(1);
    case ucode::AluVectorOpcode::kMul:
      return "DMul4(" + op(0) + ", " + op(1) + ")";
    case ucode::AluVectorOpcode::kMax:
      if (op(0) == op(1)) {
        return op(0);  // How the guest writes a move.
      }
      return "Max4(" + op(0) + ", " + op(1) + ")";
    case ucode::AluVectorOpcode::kMin:
      return "Min4(" + op(0) + ", " + op(1) + ")";
    case ucode::AluVectorOpcode::kSeq:
      return "float4(" + op(0) + " == " + op(1) + ")";
    case ucode::AluVectorOpcode::kSgt:
      return "float4(" + op(0) + " > " + op(1) + ")";
    case ucode::AluVectorOpcode::kSge:
      return "float4(" + op(0) + " >= " + op(1) + ")";
    case ucode::AluVectorOpcode::kSne:
      return "float4(" + op(0) + " != " + op(1) + ")";
    case ucode::AluVectorOpcode::kFrc:
      return "frac(" + op(0) + ")";
    case ucode::AluVectorOpcode::kTrunc:
      return "trunc(" + op(0) + ")";
    case ucode::AluVectorOpcode::kFloor:
      return "floor(" + op(0) + ")";
    case ucode::AluVectorOpcode::kMad:
      return "DMul4(" + op(0) + ", " + op(1) + ") + " + op(2);
    case ucode::AluVectorOpcode::kCndEq:
      return "((" + op(0) + " == 0.0) ? " + op(1) + " : " + op(2) + ")";
    case ucode::AluVectorOpcode::kCndGe:
      return "((" + op(0) + " >= 0.0) ? " + op(1) + " : " + op(2) + ")";
    case ucode::AluVectorOpcode::kCndGt:
      return "((" + op(0) + " > 0.0) ? " + op(1) + " : " + op(2) + ")";
    case ucode::AluVectorOpcode::kDp4:
      is_scalar_out = true;
      return "Dot4(" + op(0) + ", " + op(1) + ")";
    case ucode::AluVectorOpcode::kDp3:
      is_scalar_out = true;
      return "Dot3(" + op(0) + ", " + op(1) + ")";
    case ucode::AluVectorOpcode::kDp2Add: {
      is_scalar_out = true;
      std::string a = op(0), b = op(1), c = op(2);
      return "(DMul((" + a + ").x, (" + b + ").x) + DMul((" + a + ").y, (" + b + ").y) + (" + c +
             ").x)";
    }
    case ucode::AluVectorOpcode::kCube: {
      // Result: T, S, 2 * major axis, face ID.
      Line("float4 cube_src = " + op(0) + ";");
      Line("float cube_x = cube_src.z, cube_y = cube_src.w, cube_z = cube_src.x;");
      Line("float4 cube_res;");
      Line("if (abs(cube_z) >= abs(cube_x) && abs(cube_z) >= abs(cube_y)) {");
      Line("  cube_res = float4(-cube_y, cube_z < 0.0 ? -cube_x : cube_x, cube_z, "
           "cube_z < 0.0 ? 5.0 : 4.0);");
      Line("} else if (abs(cube_y) >= abs(cube_x)) {");
      Line("  cube_res = float4(cube_y < 0.0 ? -cube_z : cube_z, cube_x, cube_y, "
           "cube_y < 0.0 ? 3.0 : 2.0);");
      Line("} else {");
      Line("  cube_res = float4(-cube_y, cube_x < 0.0 ? cube_z : -cube_z, cube_x, "
           "cube_x < 0.0 ? 1.0 : 0.0);");
      Line("}");
      Line("cube_res.z *= 2.0;");
      return "cube_res";
    }
    case ucode::AluVectorOpcode::kMax4: {
      is_scalar_out = true;
      std::string a = op(0);
      return "Max(Max((" + a + ").x, (" + a + ").y), Max((" + a + ").z, (" + a + ").w))";
    }
    case ucode::AluVectorOpcode::kSetpEqPush:
    case ucode::AluVectorOpcode::kSetpNePush:
    case ucode::AluVectorOpcode::kSetpGtPush:
    case ucode::AluVectorOpcode::kSetpGePush: {
      writes_predicate = true;
      is_scalar_out = true;
      const char* cmp = "==";
      switch (instr.vector_opcode) {
        case ucode::AluVectorOpcode::kSetpNePush:
          cmp = "!=";
          break;
        case ucode::AluVectorOpcode::kSetpGtPush:
          cmp = ">";
          break;
        case ucode::AluVectorOpcode::kSetpGePush:
          cmp = ">=";
          break;
        default:
          break;
      }
      Line("float4 push_a = " + op(0) + ";");
      Line("float4 push_b = " + op(1) + ";");
      Line(Format("p0 = push_a.w == 0.0 && push_b.w %s 0.0;", cmp));
      return Format("((push_a.x == 0.0 && push_b.x %s 0.0) ? 0.0 : push_a.x + 1.0)", cmp);
    }
    case ucode::AluVectorOpcode::kKillEq:
    case ucode::AluVectorOpcode::kKillGt:
    case ucode::AluVectorOpcode::kKillGe:
    case ucode::AluVectorOpcode::kKillNe: {
      is_scalar_out = true;
      const char* cmp = "==";
      if (instr.vector_opcode == ucode::AluVectorOpcode::kKillGt) cmp = ">";
      if (instr.vector_opcode == ucode::AluVectorOpcode::kKillGe) cmp = ">=";
      if (instr.vector_opcode == ucode::AluVectorOpcode::kKillNe) cmp = "!=";
      Line(Format("bool kill_vector = any(%s %s %s);", op(0).c_str(), cmp, op(1).c_str()));
      if (is_pixel_shader()) {
        Line("if (kill_vector) { discard; }");
      }
      return "(kill_vector ? 1.0 : 0.0)";
    }
    case ucode::AluVectorOpcode::kDst: {
      std::string a = op(0), b = op(1);
      return "float4(1.0, DMul((" + a + ").y, (" + b + ").y), (" + a + ").z, (" + b + ").w)";
    }
    case ucode::AluVectorOpcode::kMaxA: {
      std::string a = op(0), b = op(1);
      Line("float4 maxa_a = " + a + ";");
      Line("a0 = int(floor(clamp(maxa_a.w, -256.0, 255.0) + 0.5));");
      return "Max4(maxa_a, " + b + ")";
    }
    default:
      return "float4(0.0, 0.0, 0.0, 0.0)";
  }
}

std::string HlslShaderTranslator::ScalarOp(const ParsedAluInstruction& instr,
                                           bool& writes_predicate) {
  writes_predicate = false;
  auto a = [&]() { return OperandComponent(instr.scalar_operands[0], 0); };
  auto b_xy = [&]() { return OperandComponent(instr.scalar_operands[0], 1); };
  auto b_op1 = [&]() { return OperandComponent(instr.scalar_operands[1], 0); };
  switch (instr.scalar_opcode) {
    case ucode::AluScalarOpcode::kAdds:
      return a() + " + " + b_xy();
    case ucode::AluScalarOpcode::kAddsPrev:
      return a() + " + ps";
    case ucode::AluScalarOpcode::kMuls:
      return "DMul(" + a() + ", " + b_xy() + ")";
    case ucode::AluScalarOpcode::kMulsPrev:
      return "DMul(" + a() + ", ps)";
    case ucode::AluScalarOpcode::kMulsPrev2: {
      Line("float mp2_a = " + a() + ";");
      Line("float mp2_b = " + b_xy() + ";");
      return "((ps == -3.402823466e+38 || isinf(ps) || isnan(ps) || isinf(mp2_b) || isnan(mp2_b) "
             "|| mp2_b <= 0.0) ? -3.402823466e+38 : DMul(mp2_a, ps))";
    }
    case ucode::AluScalarOpcode::kMaxs:
      if (a() == b_xy()) {
        return a();
      }
      return "Max(" + a() + ", " + b_xy() + ")";
    case ucode::AluScalarOpcode::kMins:
      return "Min(" + a() + ", " + b_xy() + ")";
    case ucode::AluScalarOpcode::kSeqs:
      return "float(" + a() + " == 0.0)";
    case ucode::AluScalarOpcode::kSgts:
      return "float(" + a() + " > 0.0)";
    case ucode::AluScalarOpcode::kSges:
      return "float(" + a() + " >= 0.0)";
    case ucode::AluScalarOpcode::kSnes:
      return "float(" + a() + " != 0.0)";
    case ucode::AluScalarOpcode::kFrcs:
      return "frac(" + a() + ")";
    case ucode::AluScalarOpcode::kTruncs:
      return "trunc(" + a() + ")";
    case ucode::AluScalarOpcode::kFloors:
      return "floor(" + a() + ")";
    case ucode::AluScalarOpcode::kExp:
      return "FiniteExp(exp2(" + a() + "))";
    case ucode::AluScalarOpcode::kLogc: {
      if (is_pixel_shader()) {
        return "FiniteLog(log2(" + a() + "))";
      }
      Line("float logc_v = log2(" + a() + ");");
      return "((isinf(logc_v) && logc_v < 0.0) ? -3.402823466e+38 : logc_v)";
    }
    case ucode::AluScalarOpcode::kLog:
      return "FiniteLog(log2(" + a() + "))";
    case ucode::AluScalarOpcode::kRcpc:
      return "ClampInf(1.0 / " + a() + ")";
    case ucode::AluScalarOpcode::kRcpf:
      return "ZeroInf(1.0 / " + a() + ")";
    case ucode::AluScalarOpcode::kRcp:
      return "FiniteRcp(1.0 / " + a() + ")";
    case ucode::AluScalarOpcode::kRsqc:
      return "ClampInf(Rsqrt(" + a() + "))";
    case ucode::AluScalarOpcode::kRsqf:
      return "ZeroInf(Rsqrt(" + a() + "))";
    case ucode::AluScalarOpcode::kRsq:
      return "FiniteRcp(Rsqrt(" + a() + "))";
    case ucode::AluScalarOpcode::kMaxAs:
    case ucode::AluScalarOpcode::kMaxAsf: {
      Line("float maxas_a = " + a() + ";");
      if (instr.scalar_opcode == ucode::AluScalarOpcode::kMaxAs) {
        Line("a0 = int(floor(clamp(maxas_a, -256.0, 255.0) + 0.5));");
      } else {
        Line("a0 = int(floor(clamp(maxas_a, -256.0, 255.0)));");
      }
      return "Max(maxas_a, " + b_xy() + ")";
    }
    case ucode::AluScalarOpcode::kSubs:
      return a() + " - " + b_xy();
    case ucode::AluScalarOpcode::kSubsPrev:
      return a() + " - ps";
    case ucode::AluScalarOpcode::kSetpEq:
      writes_predicate = true;
      Line("p0 = " + a() + " == 0.0;");
      return "(p0 ? 0.0 : 1.0)";
    case ucode::AluScalarOpcode::kSetpNe:
      writes_predicate = true;
      Line("p0 = " + a() + " != 0.0;");
      return "(p0 ? 0.0 : 1.0)";
    case ucode::AluScalarOpcode::kSetpGt:
      writes_predicate = true;
      Line("p0 = " + a() + " > 0.0;");
      return "(p0 ? 0.0 : 1.0)";
    case ucode::AluScalarOpcode::kSetpGe:
      writes_predicate = true;
      Line("p0 = " + a() + " >= 0.0;");
      return "(p0 ? 0.0 : 1.0)";
    case ucode::AluScalarOpcode::kSetpInv:
      writes_predicate = true;
      Line("float setp_a = " + a() + ";");
      Line("p0 = setp_a == 1.0;");
      return "(p0 ? 0.0 : (setp_a == 0.0 ? 1.0 : setp_a))";
    case ucode::AluScalarOpcode::kSetpPop:
      writes_predicate = true;
      Line("float setp_c = " + a() + " - 1.0;");
      Line("p0 = setp_c <= 0.0;");
      return "(p0 ? 0.0 : setp_c)";
    case ucode::AluScalarOpcode::kSetpClr:
      writes_predicate = true;
      Line("p0 = false;");
      return "3.402823466e+38";
    case ucode::AluScalarOpcode::kSetpRstr:
      writes_predicate = true;
      Line("float setp_r = " + a() + ";");
      Line("p0 = setp_r == 0.0;");
      return "(p0 ? 0.0 : setp_r)";
    case ucode::AluScalarOpcode::kKillsEq:
    case ucode::AluScalarOpcode::kKillsGt:
    case ucode::AluScalarOpcode::kKillsGe:
    case ucode::AluScalarOpcode::kKillsNe:
    case ucode::AluScalarOpcode::kKillsOne: {
      const char* test = "== 0.0";
      if (instr.scalar_opcode == ucode::AluScalarOpcode::kKillsGt) test = "> 0.0";
      if (instr.scalar_opcode == ucode::AluScalarOpcode::kKillsGe) test = ">= 0.0";
      if (instr.scalar_opcode == ucode::AluScalarOpcode::kKillsNe) test = "!= 0.0";
      if (instr.scalar_opcode == ucode::AluScalarOpcode::kKillsOne) test = "== 1.0";
      Line(Format("bool kill_scalar = %s %s;", a().c_str(), test));
      if (is_pixel_shader()) {
        Line("if (kill_scalar) { discard; }");
      }
      return "(kill_scalar ? 1.0 : 0.0)";
    }
    case ucode::AluScalarOpcode::kSqrt:
      return "Sqrt(" + a() + ")";
    case ucode::AluScalarOpcode::kSin:
      return "sin(" + a() + ")";
    case ucode::AluScalarOpcode::kCos:
      return "cos(" + a() + ")";
    case ucode::AluScalarOpcode::kMulsc0:
    case ucode::AluScalarOpcode::kMulsc1:
      return "DMul(" + a() + ", " + b_op1() + ")";
    case ucode::AluScalarOpcode::kAddsc0:
    case ucode::AluScalarOpcode::kAddsc1:
      return a() + " + " + b_op1();
    case ucode::AluScalarOpcode::kSubsc0:
    case ucode::AluScalarOpcode::kSubsc1:
      return a() + " - " + b_op1();
    case ucode::AluScalarOpcode::kRetainPrev:
      return std::string();
    default:
      return "0.0";
  }
}

void HlslShaderTranslator::ProcessAluInstruction(const ParsedAluInstruction& instr,
                                                 uint8_t memexport_eM_potentially_written_before) {
  (void)memexport_eM_potentially_written_before;
  if (instr.IsNop()) {
    return;
  }
  BeginPredication(instr.is_predicated, instr.predicate_condition);
  Line("{");
  Indent();

  // Both operations read their operands before either result is written.
  bool vector_writes_predicate = false, vector_is_scalar = false;
  bool has_vector = instr.vector_and_constant_result.GetUsedWriteMask() != 0 ||
                    ucode::GetAluVectorOpcodeInfo(instr.vector_opcode).changed_state;
  std::string vector_value;
  if (has_vector) {
    vector_value = VectorOp(instr, vector_writes_predicate, vector_is_scalar);
    Line(std::string(vector_is_scalar ? "float" : "float4") + " vector_result = " + vector_value +
         ";");
  }
  bool scalar_writes_predicate = false;
  std::string scalar_value = ScalarOp(instr, scalar_writes_predicate);
  if (!scalar_value.empty()) {
    Line("ps = " + scalar_value + ";");
  }
  if (has_vector) {
    StoreResult(instr.vector_and_constant_result, "vector_result", vector_is_scalar);
  } else if (instr.vector_and_constant_result.GetUsedWriteMask()) {
    StoreResult(instr.vector_and_constant_result, "float4(0.0, 0.0, 0.0, 0.0)", false);
  }
  StoreResult(instr.scalar_result, "ps", true);

  Outdent();
  Line("}");
  EndPredication(instr.is_predicated);
}

std::vector<uint8_t> HlslShaderTranslator::CompleteTranslation() {
  const Shader& shader = current_shader();
  if (uses_control_flow_) {
    Line("pc = 0xFFFFu;");
    Outdent();
    Line("} break;");
    Line("default: pc = 0xFFFFu; break;");
    Outdent();
    Line("}");
    Outdent();
    Line("}");
  }

  std::string src;
  if (is_pixel_shader()) {
    src += "#define GUEST_PIXEL_SHADER 1\n";
  }
  src += CommonSource();
  uint32_t reg_count = std::max(register_count(), 1u);
  const char* stage_float_offset = is_vertex_shader() ? "g_vs_float_offset" : "g_ps_float_offset";
  const auto& constant_map = shader.constant_register_map();
  uint32_t float_count =
      constant_map.float_dynamic_addressing ? 256u : std::max(constant_map.float_count, 1u);
  src += Format(
      "#ifdef NATIVE_VK\n"
      "float4 FloatConst(uint i) { return asfloat(g_pool.Load4(%s + i * 16u)); }\n"
      "#else\n"
      "cbuffer FloatConstants : register(b%u, space0) { float4 g_float_constants[%u]; };\n"
      "float4 FloatConst(uint i) { return g_float_constants[i]; }\n"
      "#endif\n",
      stage_float_offset, is_vertex_shader() ? 1u : 2u, float_count);

  // What the vertex shader hands to the pixel shader. Both sides must declare
  // the same members in the same order: Direct3D 12 matches them by register.
  std::string interpolators = "  float4 position : SV_Position;\n";
  if (has_point_coord_) {
    interpolators += "  float2 point_coord : TEXCOORD16;\n";
  }
  for (uint32_t i = 0; i < interpolator_count_; ++i) {
    interpolators += Format("  float4 interp%u : TEXCOORD%u;\n", i, i);
  }

  // The guest program as a function, so the vertex shader can run it for
  // several vertices (rectangle lists).
  std::string locals = Format(
      "  float4 r[%u];\n"
      "  [unroll] for (uint ri = 0u; ri < %uu; ++ri) { r[ri] = float4(0.0, 0.0, 0.0, 0.0); }\n"
      "  float ps = 0.0;\n"
      "  bool p0 = false;\n"
      "  int a0 = 0;\n"
      "  uint4 loop_count = uint4(0u, 0u, 0u, 0u);\n"
      "  int4 loop_aL = int4(0, 0, 0, 0);\n"
      "  uint4 call_stack = uint4(0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu);\n"
      "  int vfetch_address = 0;\n"
      "  float texture_lod = 0.0;\n",
      reg_count, reg_count);

  if (is_vertex_shader()) {
    src +=
        "void GuestShader(float vertex_index, out float4 o_position, out float4 o_interp[16], "
        "out float3 o_point_size_edge_kill) {\n";
    src += locals;
    src +=
        "  o_position = float4(0.0, 0.0, 0.0, 1.0);\n"
        "  [unroll] for (uint oi = 0u; oi < 16u; ++oi) { o_interp[oi] = float4(0.0, 0.0, 0.0, "
        "0.0); }\n"
        "  o_point_size_edge_kill = float3(0.0, 0.0, 0.0);\n"
        "  r[0].x = vertex_index;\n";
    src += body_;
    src += "}\n";

    src += "struct VSOutput {\n" + interpolators + "};\n";
    src += R"HLSL(
float GuestVertexIndex(uint element) {
  uint info = DrawWord(DW_INDEX_INFO);
  uint index_format = info & 15u;
  uint endian = (info >> 4) & 3u;
  uint index;
  if (index_format == 1u) {
    uint address = DrawWord(DW_INDEX_BASE) + element * 2u;
    uint word = g_memory.Load(address & ~3u);
    // 16-bit indices: swap the pair as 8in16 first, then pick the half.
    if (endian == 1u || endian == 2u) {
      word = ((word & 0x00FF00FFu) << 8) | ((word & 0xFF00FF00u) >> 8);
    }
    index = (address & 2u) != 0u ? (word >> 16) : (word & 0xFFFFu);
  } else if (index_format == 2u) {
    index = EndianSwap32(g_memory.Load(DrawWord(DW_INDEX_BASE) + element * 4u), endian);
  } else {
    index = element;
  }
  index = uint(int(index) + int(DrawWord(DW_INDEX_OFFSET)));
  index = clamp(index, DrawWord(DW_INDEX_MIN), DrawWord(DW_INDEX_MAX));
  return float(index);
}

float4 HostPosition(float4 guest) {
  uint flags = DrawWord(DW_FLAGS);
  float w = guest.w;
  if ((flags & FLAG_W_NOT_RCP) == 0u) {
    w = 1.0 / w;
  }
  float2 xy = (flags & FLAG_XY_DIV_W) != 0u ? guest.xy * w : guest.xy;
  float z = (flags & FLAG_Z_DIV_W) != 0u ? guest.z * w : guest.z;
  float3 ndc_scale = float3(DrawFloat(DW_NDC_SCALE), DrawFloat(DW_NDC_SCALE + 1u),
                            DrawFloat(DW_NDC_SCALE + 2u));
  float3 ndc_offset = float3(DrawFloat(DW_NDC_OFFSET), DrawFloat(DW_NDC_OFFSET + 1u),
                             DrawFloat(DW_NDC_OFFSET + 2u));
  return float4(float3(xy, z) * ndc_scale + ndc_offset * w, w);
}

)HLSL";
    src += "VSOutput MakeOutput(float4 position, float4 interp[16], float2 point_coord) {\n"
           "  VSOutput o;\n"
           "  o.position = position;\n";
    for (uint32_t i = 0; i < interpolator_count_; ++i) {
      src += Format("  o.interp%u = interp[%u];\n", i, i);
    }
    if (has_point_coord_) {
      src += "  o.point_coord = point_coord;\n";
    }
    src += "  return o;\n}\n";

    switch (variant_) {
      case VertexShaderVariant::kPointSprite:
        src += R"HLSL(
VSOutput main(uint vertex_id : SV_VertexID) {
  uint point_index = vertex_id / 6u;
  uint corner = vertex_id % 6u;
  // Two triangles: (0,1,2) (2,1,3) with corners 0 TL, 1 TR, 2 BL, 3 BR.
  static const uint kCorners[6] = {0u, 1u, 2u, 2u, 1u, 3u};
  uint c = kCorners[corner];
  float2 corner_sign = float2((c & 1u) != 0u ? 1.0 : -1.0, (c & 2u) != 0u ? 1.0 : -1.0);
  float4 guest_position;
  float4 interp[16];
  float3 psek;
  GuestShader(GuestVertexIndex(point_index), guest_position, interp, psek);
  float4 position = HostPosition(guest_position);
  float2 diameter = float2(DrawFloat(DW_POINT_SIZE), DrawFloat(DW_POINT_SIZE + 1u));
  if (psek.x > 0.0) {
    diameter = psek.xx;
  }
  diameter = clamp(diameter, DrawFloat(DW_POINT_MINMAX), DrawFloat(DW_POINT_MINMAX + 1u));
  float2 radius_ndc = diameter * float2(DrawFloat(DW_POINT_TO_NDC), DrawFloat(DW_POINT_TO_NDC + 1u));
  // corner_sign.y is screen-down; NDC +Y is up unless the host says otherwise.
  float y_sign = (DrawWord(DW_FLAGS) & FLAG_NDC_Y_DOWN) != 0u ? 1.0 : -1.0;
  position.xy += float2(corner_sign.x, corner_sign.y * y_sign) * radius_ndc * position.w;
  return MakeOutput(position, interp, corner_sign * 0.5 + 0.5);
}
)HLSL";
        break;
      case VertexShaderVariant::kRectangle:
        src += R"HLSL(
VSOutput main(uint vertex_id : SV_VertexID) {
  uint rect = vertex_id / 6u;
  uint corner = vertex_id % 6u;
  float4 p[3];
  float4 interp0[16], interp1[16], interp2[16];
  float3 psek;
  float4 guest_position;
  GuestShader(GuestVertexIndex(rect * 3u), guest_position, interp0, psek);
  p[0] = HostPosition(guest_position);
  GuestShader(GuestVertexIndex(rect * 3u + 1u), guest_position, interp1, psek);
  p[1] = HostPosition(guest_position);
  GuestShader(GuestVertexIndex(rect * 3u + 2u), guest_position, interp2, psek);
  p[2] = HostPosition(guest_position);
  // The vertex opposite the longest edge is the right-angle corner.
  float l0 = dot(p[2].xy - p[1].xy, p[2].xy - p[1].xy);
  float l1 = dot(p[0].xy - p[2].xy, p[0].xy - p[2].xy);
  float l2 = dot(p[1].xy - p[0].xy, p[1].xy - p[0].xy);
  uint3 order;
  if (l1 < l0 && l2 < l0) {
    order = uint3(0u, 1u, 2u);
  } else if (l2 < l1) {
    order = uint3(1u, 2u, 0u);
  } else {
    order = uint3(2u, 0u, 1u);
  }
  // Strip (o0, o1, o2, o1 + o2 - o0) as two triangles.
  static const uint kStrip[6] = {0u, 1u, 2u, 2u, 1u, 3u};
  uint s = kStrip[corner];
  float3 weights;
  if (s == 3u) {
    weights = float3(-1.0, 1.0, 1.0);
  } else {
    weights = float3(s == 0u ? 1.0 : 0.0, s == 1u ? 1.0 : 0.0, s == 2u ? 1.0 : 0.0);
  }
  float3 w = float3(0.0, 0.0, 0.0);
  // FXC can't write a vector element by a dynamic index.
  w += weights.x * float3(order.x == 0u, order.x == 1u, order.x == 2u);
  w += weights.y * float3(order.y == 0u, order.y == 1u, order.y == 2u);
  w += weights.z * float3(order.z == 0u, order.z == 1u, order.z == 2u);
  float4 position = p[0] * w.x + p[1] * w.y + p[2] * w.z;
  float4 interp[16];
  [unroll] for (uint i = 0u; i < 16u; ++i) {
    interp[i] = interp0[i] * w.x + interp1[i] * w.y + interp2[i] * w.z;
  }
  return MakeOutput(position, interp, float2(0.0, 0.0));
}
)HLSL";
        break;
      default:
        src += R"HLSL(
VSOutput main(uint vertex_id : SV_VertexID) {
  uint remap = (DrawWord(DW_INDEX_INFO) >> 8) & 15u;
  uint element = vertex_id;
  if (remap == 1u) {
    // Quad list: (0, 1, 2) (0, 2, 3).
    static const uint kQuad[6] = {0u, 1u, 2u, 0u, 2u, 3u};
    element = (vertex_id / 6u) * 4u + kQuad[vertex_id % 6u];
  } else if (remap == 2u) {
    // Triangle fan: (0, i + 1, i + 2).
    uint corner = vertex_id % 3u;
    element = corner == 0u ? 0u : (vertex_id / 3u) + corner;
  }
  float4 guest_position;
  float4 interp[16];
  float3 psek;
  GuestShader(GuestVertexIndex(element), guest_position, interp, psek);
  return MakeOutput(HostPosition(guest_position), interp, float2(0.0, 0.0));
}
)HLSL";
        break;
    }
  } else {
    uint32_t color_targets = shader.writes_color_targets();
    src += "struct PSInput {\n" + interpolators + "  bool front_facing : SV_IsFrontFace;\n};\n";
    src += "struct PSOutput {\n";
    for (uint32_t i = 0; i < 4; ++i) {
      if (color_targets & (1u << i)) {
        src += Format("  float4 color%u : SV_Target%u;\n", i, i);
      }
    }
    if (shader.writes_depth()) {
      src += "  float depth : SV_Depth;\n";
    }
    if (!color_targets && !shader.writes_depth()) {
      // Keep the struct non-empty; the pipeline masks this target out.
      src += "  float4 color0 : SV_Target0;\n";
    }
    src += "};\n";

    src += "void GuestShader(PSInput input, out float4 o_color[4], out float o_depth) {\n";
    src += locals;
    for (uint32_t i = 0; i < std::min(interpolator_count_, reg_count); ++i) {
      src += Format("  r[%u] = input.interp%u;\n", i, i);
    }
    if (has_point_coord_) {
      src += Format(
          "  {\n"
          "    float inv_scale = 1.0 / DrawFloat(DW_RES_SCALE);\n"
          "    float2 pixel = floor(input.position.xy) * inv_scale;\n"
          "    uint flags = DrawWord(DW_FLAGS);\n"
          "    float facing_x = ((flags & FLAG_POLYGONAL) == 0u || input.front_facing) ? "
          "abs(pixel.x) : -abs(pixel.x);\n"
          "    float4 pg = float4(facing_x, abs(pixel.y), (flags & FLAG_LINE) != 0u ? -0.0 : 0.0, "
          "0.0);\n"
          "    if ((flags & (FLAG_POLYGONAL | FLAG_LINE)) == 0u) {\n"
          "      pg.y = -abs(pixel.y);\n"
          "      pg.zw = saturate(input.point_coord);\n"
          "    }\n"
          "    r[%u] = pg;\n"
          "  }\n",
          pixel_.param_gen_pos);
    }
    src +=
        "  [unroll] for (uint oc = 0u; oc < 4u; ++oc) { o_color[oc] = float4(0.0, 0.0, 0.0, "
        "0.0); }\n"
        "  o_depth = input.position.z;\n";
    src += body_;
    src += "}\n";

    src += "PSOutput main(PSInput input) {\n";
    src += "  float4 o_color[4];\n  float o_depth;\n";
    src += "  GuestShader(input, o_color, o_depth);\n";
    src += "  PSOutput output;\n";
    // Alpha test against color 0. Only in the shaders of draws that use it: a
    // pixel shader that can discard keeps the GPU from rejecting hidden pixels
    // before shading them.
    // Not `if (!(...)) discard`: FXC reverses the comparison, which then lets NaN
    // pass.
    if (pixel_.alpha_func != 7) {
      std::string pass;
      const char* tests[3] = {"alpha < ref", "alpha == ref", "alpha > ref"};
      for (uint32_t i = 0; i < 3; ++i) {
        if (pixel_.alpha_func & (1u << i)) {
          pass += (pass.empty() ? "" : " || ") + std::string(tests[i]);
        }
      }
      src += "  float alpha = o_color[0].a;\n"
             "  float ref = DrawFloat(DW_ALPHA_REF);\n"
             "  if (" + (pass.empty() ? std::string("false") : pass) + ") {} else { discard; }\n";
    }
    for (uint32_t i = 0; i < 4; ++i) {
      if (!(color_targets & (1u << i))) {
        continue;
      }
      src += Format("  output.color%u = o_color[%u] * DrawFloat(DW_COLOR_EXP_BIAS + %uu);\n", i, i,
                    i);
      if (pixel_.float_targets) {
        // Too large for a 16-bit float would be stored as infinity, and zero
        // times that in a later pass is NaN.
        src += Format("  output.color%u = clamp(output.color%u, -65504.0, 65504.0);\n", i, i);
      }
    }
    if (!color_targets && !shader.writes_depth()) {
      src += "  output.color0 = float4(0.0, 0.0, 0.0, 0.0);\n";
    }
    if (shader.writes_depth()) {
      src += "  output.depth = saturate(o_depth);\n";
    }
    src += "  return output;\n}\n";
  }

  return std::vector<uint8_t>(src.begin(), src.end());
}

}  // namespace bbr::native_gpu
