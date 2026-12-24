// Frame-rate independent fades and fail slow-down.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).
//
// sub_82077100 is the game's per-frame time update. Song timing is driven by
// the music, but two things in it count frames:
//  - a fade timer steps by the float at 0x821D4330, which the game sets once to
//    1/60 s, so fades run too fast above 60 fps and too slow below;
//  - after a failed song the music winds down by the float at 0x821A0794 (0.01)
//    per frame: 100 frames, 1.67 s at 60 fps but a fraction of that with VSync
//    off.
// Before each call both are set from the real time since the last frame, so
// they last the same at any frame rate (and are unchanged at a steady 60).
//
// It also ends the startup guard (src/startup_guard.h) once the game has run
// 300 frames, or for 5 seconds on a slow PC, and keeps the cameras at the
// 21:9/32:9 wide view when one is chosen (src/widescreen.cpp).

#include "generated/default/boom_boom_rocket_init.h"
#include "startup_guard.h"

#include <rex/hook.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>

REX_EXTERN(__imp__sub_82077100);

namespace bbr {
void ApplyWideView(uint8_t* base);
}

namespace {
constexpr uint32_t kFadeStepAddr = 0x821D4330;
constexpr uint32_t kFailStepAddr = 0x821A0794;
constexpr float kFailStepAt60 = 0.01f;

std::chrono::steady_clock::time_point g_first_frame;
std::chrono::steady_clock::time_point g_last_frame;
uint64_t g_frames = 0;
}  // namespace

REX_HOOK_RAW(sub_82077100) {
  const auto now = std::chrono::steady_clock::now();
  double dt = 1.0 / 60.0;
  if (g_frames++ > 0) dt = std::chrono::duration<double>(now - g_last_frame).count();
  if (g_frames == 1) g_first_frame = now;
  g_last_frame = now;
  // Loading, a window drag or a breakpoint must not jump a fade to its end.
  dt = std::clamp(dt, 0.0, 0.1);
  REX_STORE_U32(kFadeStepAddr, std::bit_cast<uint32_t>(float(dt)));
  REX_STORE_U32(kFailStepAddr, std::bit_cast<uint32_t>(kFailStepAt60 * float(dt * 60.0)));
  if (!bbr::boot_completed.load(std::memory_order_relaxed)) {
    bbr::boot_frames.store(g_frames, std::memory_order_relaxed);
    if (bbr::StartupIsOver(g_frames,
                           std::chrono::duration<double>(now - g_first_frame).count())) {
      bbr::CompleteStartupGuard();
    }
  }
  bbr::ApplyWideView(base);
  __imp__sub_82077100(ctx, base);
}
