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
// menus already live in a centred 4:3 area). Wider shapes are not offered: the
// game has no ultrawide support, so they could only stretch or crop.
enum class AspectRatio { k16x9, k4x3 };

inline AspectRatio ParseAspectRatio(std::string_view text) {
  return text == "4:3" ? AspectRatio::k4x3 : AspectRatio::k16x9;
}

struct AspectPlan {
  uint32_t guest_width = 1280, guest_height = 720;    // video_mode_width/height
  uint32_t window_width = 1280, window_height = 720;  // logical window size
  int32_t crop_x = 0, crop_y = 0;                     // present_crop_aspect_x/y (0 = off)
  float visible_aspect = 16.f / 9.f;                  // shape of the picture on screen
};

inline uint32_t EvenWidth(uint32_t height, uint32_t ratio_x, uint32_t ratio_y) {
  const uint64_t width = (uint64_t(height) * ratio_x + ratio_y / 2) / ratio_y;
  return uint32_t(width & ~uint64_t(1));
}

// height is the vertical size of the selected resolution (720/1080/1440/2160).
// Both shapes keep the 16:9 guest video mode, so they switch while the game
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
  }
  return plan;
}

// Shape of the guest picture on screen (window aspect for the overlays and
// menu mouse mapping). Written on the UI thread, read on input threads.
inline std::atomic<float> visible_aspect{16.f / 9.f};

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
