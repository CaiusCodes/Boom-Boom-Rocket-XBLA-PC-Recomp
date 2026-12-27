// Boom Boom Rocket native renderer: "Low Effects" (see native_low_effects.h).

#include "native_low_effects.h"

#include <string_view>

#include <rex/cvar.h>

namespace bbr::native_gpu::low_effects {
namespace {

// Guest pixel shader microcode hashes (results of the 2026-12 frame study).
constexpr uint64_t kDepthMask = 0xEF089312AED97BB7ull;    // depth of field mask
constexpr uint64_t kBlur16 = 0x161A315F43DB5BF8ull;       // 16-tap blur
constexpr uint64_t kDofComposite = 0x27B0BC07901A82C3ull; // final composite
constexpr uint64_t kBrightPass = 0x87522958F01DD220ull;   // glow source
constexpr uint64_t kGlowCombine = 0x644BD3A2791AD5BFull;  // glow + frame
constexpr uint64_t kWaterNormals = 0x0AA01D3D0F524EAAull; // water normal map

bool ReplaceOnce(std::string* text, std::string_view from, std::string_view to) {
  const size_t at = text->find(from);
  if (at == std::string::npos || text->find(from, at + from.size()) != std::string::npos) {
    return false;
  }
  text->replace(at, from.size(), to);
  return true;
}

}  // namespace

uint32_t ReadMask() {
  if (!rex::cvar::Query<bool>("bbr_low_effects")) {
    return 0;
  }
  return uint32_t(rex::cvar::Query<int32_t>("bbr_low_effects_mask")) & kAll;
}

DrawAction ForPixelShader(uint64_t ucode_hash, uint32_t mask) {
  if (mask & kDepthOfField) {
    if (ucode_hash == kDepthMask) return DrawAction::kSkipWithResolveCopy;
    if (ucode_hash == kBlur16) return DrawAction::kSkip;
  }
  if ((mask & kGlow) && ucode_hash == kBrightPass) {
    return DrawAction::kSkip;
  }
  return DrawAction::kDraw;
}

uint32_t PatchId(uint64_t ucode_hash, uint32_t mask) {
  if ((mask & kDepthOfField) && ucode_hash == kDofComposite) return 1;
  if ((mask & kGlow) && ucode_hash == kGlowCombine) return 2;
  if ((mask & kWater) && ucode_hash == kWaterNormals) return 3;
  return 0;
}

bool PatchHlsl(uint64_t ucode_hash, uint32_t mask, std::string* hlsl) {
  switch (PatchId(ucode_hash, mask)) {
    case 1:
      // The blend from the sharp scene (r3) towards the blurred one by the
      // depth/mask factor: keep the sharp scene. The blur and depth fetches
      // are then dead code.
      return ReplaceOnce(hlsl, "float4 vector_result = DMul4(r[1], r[0].yyyy) + r[3];",
                         "float4 vector_result = r[3];");
    case 2:
      // frame (r1) + bloom (r0) * strength: the frame alone.
      return ReplaceOnce(hlsl, "float4 vector_result = DMul4(r[0], FloatConst(1u).xxxx) + r[1];",
                         "float4 vector_result = r[1];");
    case 3:
      // A flat normal (0, 0, 1) stored as n * 0.5 + 0.5.
      return ReplaceOnce(hlsl, "GuestShader(input, o_color, o_depth);",
                         "GuestShader(input, o_color, o_depth);\n"
                         "  o_color[0] = float4(0.5, 0.5, 1.0, 1.0);");
    default:
      return false;
  }
}

}  // namespace bbr::native_gpu::low_effects
