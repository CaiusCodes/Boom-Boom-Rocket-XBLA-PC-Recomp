#pragma once
// Display aspect-ratio planning for the PC port. Pure functions, so the
// mapping from the saved preference to guest/window/presenter settings can be
// tested without the runtime.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>

namespace bbr {

// The game renders a 16:9 frame. 4:3 shows its centred 4:3 part (the game's
// menus already live in a centred 4:3 area). 21:9 and 32:9 are an anamorphic
// wide view (src/widescreen.cpp): the game still draws its 16:9 frame, its
// cameras are given the wider shape and the presenter stretches the picture to
// that shape, so the sides show more of the city. Menus and the HUD are drawn
// back at their own shape, centred.
enum class AspectRatio { k16x9, k4x3, k21x9, k32x9 };

inline AspectRatio ParseAspectRatio(std::string_view text) {
  if (text == "4:3") return AspectRatio::k4x3;
  if (text == "21:9") return AspectRatio::k21x9;
  if (text == "32:9") return AspectRatio::k32x9;
  return AspectRatio::k16x9;
}

struct AspectPlan {
  uint32_t guest_width = 1280, guest_height = 720;    // video_mode_width/height
  uint32_t window_width = 1280, window_height = 720;  // logical window size
  int32_t crop_x = 0, crop_y = 0;                     // present_crop_aspect_x/y (0 = off)
  int32_t stretch_x = 0, stretch_y = 0;               // present_stretch_aspect_x/y (0 = off)
  float visible_aspect = 16.f / 9.f;                  // shape of the picture on screen
};

inline uint32_t EvenWidth(uint32_t height, uint32_t ratio_x, uint32_t ratio_y) {
  const uint64_t width = (uint64_t(height) * ratio_x + ratio_y / 2) / ratio_y;
  return uint32_t(width & ~uint64_t(1));
}

// height is the vertical size of the selected resolution (720/1080/1440/2160).
// Every shape keeps the 16:9 guest video mode, so they switch while the game
// runs.
inline AspectPlan PlanAspect(AspectRatio aspect, uint32_t height) {
  // The guest video mode is limited to 0x0FFF in each dimension, so a 16:9
  // mode can be at most 4094x2302.
  height = std::clamp<uint32_t>(height, 480, 2302);
  AspectPlan plan;
  plan.guest_height = plan.window_height = height;
  plan.guest_width = plan.window_width = EvenWidth(height, 16, 9);
  if (aspect == AspectRatio::k4x3) {
    plan.window_width = EvenWidth(height, 4, 3);
    plan.crop_x = 4;
    plan.crop_y = 3;
    plan.visible_aspect = 4.f / 3.f;
  } else if (aspect == AspectRatio::k21x9 || aspect == AspectRatio::k32x9) {
    const uint32_t ratio_x = aspect == AspectRatio::k21x9 ? 21 : 32;
    plan.window_width = EvenWidth(height, ratio_x, 9);
    plan.stretch_x = int32_t(ratio_x);
    plan.stretch_y = 9;
    plan.visible_aspect = float(ratio_x) / 9.f;
  }
  return plan;
}

// Width/height of the wide view the cameras are given, or 0 when the picture
// is not stretched (16:9 and 4:3). Read by the guest-side hooks.
inline float WideAspect(const AspectPlan& plan) {
  return plan.stretch_x > 0 && plan.stretch_y > 0 ? float(plan.stretch_x) / float(plan.stretch_y)
                                                   : 0.f;
}

// The menus and HUD keep their own 16:9 shape inside a wider picture (and the
// 4:3 crop shows their centred 4:3 part).
inline float MenuAspect(float picture_aspect) {
  return picture_aspect < 16.f / 9.f ? picture_aspect : 16.f / 9.f;
}

// Shape of the guest picture on screen (window aspect for the overlays and
// menu mouse mapping). Written on the UI thread, read on input threads.
inline std::atomic<float> visible_aspect{16.f / 9.f};

// Shape the cameras are given for 21:9/32:9 (0 = off). Written by the app,
// read on the guest thread by src/widescreen.cpp.
inline std::atomic<float> wide_aspect{0.f};

struct ContentBox { float left = 0, top = 0, width = 0, height = 0; };
inline ContentBox FitContent(float width, float height, float aspect) {
  if (width <= 0 || height <= 0 || !(aspect > 0)) return {};
  ContentBox box;
  if (width > height * aspect) {
    box.height = height;
    box.width = height * aspect;
  } else {
    box.width = width;
    box.height = width / aspect;
  }
  box.left = (width - box.width) * .5f;
  box.top = (height - box.height) * .5f;
  return box;
}

}  // namespace bbr
