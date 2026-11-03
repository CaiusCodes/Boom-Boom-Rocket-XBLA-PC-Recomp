#pragma once
// Display aspect-ratio planning for the PC port. Pure functions, so the
// mapping from the saved preference to guest/window/presenter settings can be
// tested without the runtime.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace bbr {

enum class AspectRatio { k16x9, k4x3, k21x9, k32x9 };
// crop: the game keeps rendering its 16:9 frame and the presenter shows the
//       centred 4:3 part (the game's menus already live in a centred 4:3 area).
// native: the guest is told the display has this shape (and, for 4:3, that it
//       is not widescreen); the presenter keeps square pixels if the game
//       ignores it, so the result is never stretched.
enum class AspectMethod { kCrop, kNative };

struct AspectRatioValue { uint32_t x, y; };

inline AspectRatioValue AspectRatioOf(AspectRatio aspect) {
  switch (aspect) {
    case AspectRatio::k4x3: return {4, 3};
    case AspectRatio::k21x9: return {64, 27};  // 2560x1080 family.
    case AspectRatio::k32x9: return {32, 9};
    default: return {16, 9};
  }
}

inline AspectRatio ParseAspectRatio(std::string_view text) {
  if (text == "4:3") return AspectRatio::k4x3;
  if (text == "21:9") return AspectRatio::k21x9;
  if (text == "32:9") return AspectRatio::k32x9;
  return AspectRatio::k16x9;
}

inline AspectMethod ParseAspectMethod(std::string_view text) {
  return text == "native" ? AspectMethod::kNative : AspectMethod::kCrop;
}

struct AspectPlan {
  uint32_t guest_width = 1280, guest_height = 720;    // video_mode_width/height
  uint32_t window_width = 1280, window_height = 720;  // logical window size
  const char* source_aspect = "display";              // present_source_aspect
  const char* crop_aspect = "";                       // present_crop_aspect
  float visible_aspect = 16.f / 9.f;                  // shape of the picture on screen
};

inline uint32_t EvenWidth(uint32_t height, AspectRatioValue ratio) {
  const uint64_t width = (uint64_t(height) * ratio.x + ratio.y / 2) / ratio.y;
  return uint32_t(width & ~uint64_t(1));
}

// height is the vertical size of the selected resolution (720/1080/1440/2160).
inline AspectPlan PlanAspect(AspectRatio aspect, AspectMethod method, uint32_t height) {
  // The guest video mode is limited to 0x0FFF in each dimension.
  constexpr uint32_t kMaxGuestDimension = 4094;
  height = std::clamp<uint32_t>(height, 480, kMaxGuestDimension);
  const AspectRatioValue ratio = AspectRatioOf(aspect);
  AspectPlan plan;
  plan.window_height = height;
  plan.window_width = std::min<uint32_t>(EvenWidth(height, ratio), 8192);
  plan.visible_aspect = float(ratio.x) / float(ratio.y);
  plan.guest_height = height;
  plan.guest_width = EvenWidth(height, {16, 9});
  if (aspect == AspectRatio::k16x9) {
    return plan;
  }
  if (aspect == AspectRatio::k4x3 && method == AspectMethod::kCrop) {
    plan.crop_aspect = "4:3";
    return plan;
  }
  // Report the requested shape to the guest, staying inside its limits.
  uint32_t guest_height = height;
  uint32_t guest_width = EvenWidth(guest_height, ratio);
  if (guest_width > kMaxGuestDimension) {
    guest_height = uint32_t(uint64_t(kMaxGuestDimension) * ratio.y / ratio.x) & ~1u;
    guest_width = EvenWidth(guest_height, ratio);
  }
  if (guest_width < 640) {  // e.g. never below the 640x480 standard mode.
    guest_width = 640;
    guest_height = 480;
  }
  plan.guest_width = guest_width;
  plan.guest_height = guest_height;
  plan.source_aspect = "auto";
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
