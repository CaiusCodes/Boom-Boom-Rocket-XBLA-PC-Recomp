// 21:9 and 32:9: an anamorphic wide view.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).
//
// The game always draws a 1280x720 frame. Its cameras keep {fov, aspect} as
// their first two floats, and the init code (sub_8207ECD8) gives them 16:9. For
// a wide choice we keep the 1280x720 target, give the cameras the wide aspect
// ratio, and the presenter shows the frame stretched to that shape
// (present_stretch_aspect_x/y, src/boom_boom_rocket_app.h). The stretch and the
// wider cameras cancel out, so the city gains view at the sides instead of
// looking stretched.
//
// Everything drawn flat has to be narrowed again by the same factor:
//  - the 2D layer (menus, HUD, text): its renderer sub_820A2D10 lays out a
//    640x480 design with vertex shader constants vScale.x / vOffset.x and a
//    CPU-side x scale and offset. Mid-function hooks (generated code, see
//    patches/generated.json) recompute them so the layer keeps its 16:9 shape,
//    centred. Quads that cover the whole 16:9 screen (dimmers, fades) are
//    widened to the real edges after each UI update (sub_820A1A98).
//  - the arrow icons around each rocket (sub_8206A600), built in clip space
//    with half-width = half-height * 9/16: 9/16 becomes 1/aspect.
//  - point sprites (firework particles), sized in pixels of the 1280x720 frame:
//    the SDK's point_sprite_scale_x narrows them.
// 16:9 and 4:3 leave all of this alone (bbr::wide_aspect is 0).

#include "generated/default/boom_boom_rocket_init.h"
#include "aspect_ratio.h"
#include "widescreen_hooks.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

REX_EXTERN(__imp__sub_8207ECD8);
REX_EXTERN(__imp__sub_820A1A98);

namespace bbr {
void ApplyWideView(uint8_t* base);
}

namespace {
constexpr uint32_t kDataStart = 0x821A0000, kDataEnd = 0x822EE000;  // .data (holds the game object)
constexpr uint32_t kMainCameraAspect = 0x821C1420 + 0x104B4;        // game object camera, +4 = aspect
constexpr float kOriginalAspect = 16.0f / 9.0f;

// UI renderer object: +0 = quad count, +8 = quad array (0x98 bytes each). A
// quad starts with 4 vertices of 0x20 bytes (x, y first, in 640x480 design
// units; the 16:9 screen is x = -106.67..746.67). Byte 0x80 & 3: 0 = quad,
// 1 = scissor rectangle (2 vertices), 2 = scissor off.
constexpr uint32_t kUiRenderer = 0x822E7188;
constexpr uint32_t kQuadSize = 0x98;
constexpr uint32_t kMaxQuads = 0x200;
constexpr float kLeft16x9 = -100.0f, kRight16x9 = 740.0f;  // just inside the 16:9 edges

std::vector<uint32_t> g_patched;  // where a camera aspect of exactly 16:9 was found
float g_written = 0.0f;           // last wide aspect written there (0 = none)
uint32_t g_frame = 0;

uint32_t LoadU32(const uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return __builtin_bswap32(v);
}
float LoadF(const uint8_t* base, uint32_t addr) {
  const uint32_t v = LoadU32(base, addr);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void StoreF(uint8_t* base, uint32_t addr, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(base + addr, &v, 4);
}

float CurrentWideAspect() { return bbr::wide_aspect.load(std::memory_order_relaxed); }
bool Near(double a, double b) { return std::fabs(a - b) < 1e-5; }

// Point sprites are sized in pixels of the 1280x720 frame, which is shown
// stretched: narrow them by the same factor. The setting belongs to the GPU
// plugin, so check it every half second and set it again if it differs.
void ApplyPointSpriteScale(float aspect) {
  static int logs = 0;
  const double scale = aspect > 0.0f ? double(kOriginalAspect) / aspect : 1.0;
  const std::string current = rex::cvar::GetFlagByName("point_sprite_scale_x");
  if (current.empty()) {
    if (aspect > 0.0f && logs++ < 3) REXLOG_WARN("BBR: point_sprite_scale_x is not available yet");
    return;
  }
  if (std::fabs(std::atof(current.c_str()) - scale) > 1e-4) {
    rex::cvar::SetFlagByName("point_sprite_scale_x", std::to_string(scale));
    if (logs++ < 20) REXLOG_INFO("BBR: point sprite width scale {:.4f}", scale);
  }
}
}  // namespace

// Once per game frame (src/frame_step.cpp) and after the game's camera set-up.
void bbr::ApplyWideView(uint8_t* base) {
  const float target = CurrentWideAspect();
  const bool check = g_frame++ % 30 == 0;
  if (target > 0.0f && check) {
    // Cameras copy and set up their aspect at different times, so look for
    // the exact 16:9 value in the game's data about every half second.
    for (uint32_t addr = kDataStart; addr < kDataEnd; addr += 4) {
      if (LoadF(base, addr) == kOriginalAspect &&
          std::find(g_patched.begin(), g_patched.end(), addr) == g_patched.end()) {
        g_patched.push_back(addr);
      }
    }
    if (std::find(g_patched.begin(), g_patched.end(), kMainCameraAspect) == g_patched.end()) {
      const float current = LoadF(base, kMainCameraAspect);
      if (current > 1.2f && current < 4.0f) g_patched.push_back(kMainCameraAspect);
    }
  }
  if (target > 0.0f || g_written > 0.0f) {
    // Only touch values that are still the original or what we wrote last;
    // back at 16:9 or 4:3 the original value is put back.
    const float value = target > 0.0f ? target : kOriginalAspect;
    for (uint32_t addr : g_patched) {
      const float current = LoadF(base, addr);
      if (current == kOriginalAspect || (g_written > 0.0f && current == g_written)) StoreF(base, addr, value);
    }
    if (target != g_written) {
      REXLOG_INFO("BBR: camera aspect ratio {:.3f} ({} places)", value, g_patched.size());
    }
    g_written = target;
  }
  if (check) ApplyPointSpriteScale(target);
}

// Game and camera set-up: apply straight away so the first frames are right.
REX_HOOK_RAW(sub_8207ECD8) {
  __imp__sub_8207ECD8(ctx, base);
  bbr::ApplyWideView(base);
}

// CPU-side scale and offset of the 2D layer (16:9: 0.75 and 106.67, which fit
// the 640-wide design into the 16:9 screen). Keep the design's own shape,
// centred in the wider picture.
void BbrUiTransformHook(PPCRegister& f31, PPCRegister& f30, PPCRegister& r9) {
  const double aspect = CurrentWideAspect();
  if (r9.u32 == 0 || aspect <= 0.0) return;  // the game's 4:3 path, or not wide
  f31.f64 = (f31.f64 / 0.75) * (4.0 / 3.0) / aspect;
  f30.f64 = (480.0 * aspect - 640.0) / 2.0;
}

// vScale.x: the 16:9 value is (2/640) * 0.75. Clip-space x = x * scale + offset.
void BbrUiScaleXHook(PPCRegister& f0) {
  const double aspect = CurrentWideAspect();
  if (aspect <= 0.0 || !Near(f0.f64, 1.5 / 640.0)) return;
  f0.f64 = double(float((2.0 / 640.0) * (4.0 / 3.0) / aspect));
}

// vOffset.x: the 16:9 value is -0.75 (so x = 320 lands in the centre).
void BbrUiOffsetXHook(PPCRegister& f0) {
  const double aspect = CurrentWideAspect();
  if (aspect <= 0.0 || !Near(f0.f64, -0.75)) return;
  f0.f64 = double(float(-(4.0 / 3.0) / aspect));
}

// Arrow icons: half-width = half-height * 9/16 in clip space; use 1/aspect.
void BbrArrowAspectHook(PPCRegister& f0) {
  const double aspect = CurrentWideAspect();
  if (aspect <= 0.0 || !Near(f0.f64, 0.5625)) return;
  f0.f64 = double(float(1.0 / aspect));
}

// UI update: rebuilds the quad list. Quads (and scissor rectangles) that span
// the whole 16:9 screen are dimmers, fades and backdrops: stretch their side
// edges out to the edges of the wide picture.
REX_HOOK_RAW(sub_820A1A98) {
  __imp__sub_820A1A98(ctx, base);
  const double aspect = CurrentWideAspect();
  if (aspect <= 0.0) return;
  const uint32_t count = std::min(LoadU32(base, kUiRenderer), kMaxQuads);
  const uint32_t list = LoadU32(base, kUiRenderer + 8);
  if (count == 0 || list == 0) return;
  const float new_left = float(320.0 - 240.0 * aspect), new_right = float(320.0 + 240.0 * aspect);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t quad = list + i * kQuadSize;
    const uint32_t type = base[quad + 0x80] & 3;
    const int vertices = type == 0 ? 4 : type == 1 ? 2 : 0;
    float x0 = 1e9f, x1 = -1e9f;
    for (int v = 0; v < vertices; ++v) {
      const float x = LoadF(base, quad + v * 0x20);
      x0 = std::min(x0, x);
      x1 = std::max(x1, x);
    }
    if (!(x0 <= kLeft16x9 && x1 >= kRight16x9)) continue;
    for (int v = 0; v < vertices; ++v) {
      const uint32_t a = quad + v * 0x20;
      const float x = LoadF(base, a);
      if (x <= kLeft16x9) StoreF(base, a, std::min(x, new_left));
      else if (x >= kRight16x9) StoreF(base, a, std::max(x, new_right));
    }
  }
}
