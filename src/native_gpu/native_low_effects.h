// Boom Boom Rocket native renderer: "Low Effects" for weak graphics chips.
//
// With bbr_low_effects on, the game's post-processing is cut down by
// recognising its full-screen passes by their guest pixel shader hash:
//
//   depth of field: the two depth-mask passes (EF08, on the water reflection
//     and on the scene) are skipped together with the copy that follows each,
//     so the textures keep the scene as drawn; the two 16-tap blurs (161A)
//     are skipped; the final composite (27B0) keeps its sharp term only.
//   glow: the bright-pass downsample (8752) is skipped and the last pass
//     (644B) keeps the frame without the added bloom.
//
// (Water ripples were measured too and cost nothing worth saving, so they
// stay.) Only the Plume renderer has this; the Graphics row is hidden with
// Classic.
//
// Everything else (HUD, menus, fades, fireworks, rockets) is drawn as usual.
// Off, nothing changes: no shader, draw or resolve is touched.
#pragma once

#include <cstdint>
#include <string>

namespace bbr::native_gpu::low_effects {

enum : uint32_t {
  kDepthOfField = 1u << 0,
  kGlow = 1u << 1,
  kAll = kDepthOfField | kGlow,
};

// The effects to leave out this frame (0 = Low Effects off). Read once per
// frame from the settings.
uint32_t ReadMask();

enum class DrawAction {
  kDraw,
  kSkip,
  // Skip, and leave the copy of this target that follows untouched.
  kSkipWithResolveCopy,
};
DrawAction ForPixelShader(uint64_t ucode_hash, uint32_t mask);

// A nonzero value when this shader's translation is changed for the mask; it
// goes into the shader cache key.
uint32_t PatchId(uint64_t ucode_hash, uint32_t mask);
// Applies that change to the translated HLSL. False (HLSL unchanged) when the
// translation doesn't look as expected.
bool PatchHlsl(uint64_t ucode_hash, uint32_t mask, std::string* hlsl);

}  // namespace bbr::native_gpu::low_effects
