// Skip Intro: fast-forwards the start-up logo and legal screens.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).
//
// Main\StartScreen.lua (EA and other splashes, on timers) and Main\Loading.lua
// (developer logo, legal text, waits for loading) run before
// Main\TitleScreen.lua. StartScreen also starts the game's initialisation, so
// the screens cannot simply be dropped. Instead the UI clock runs 16 times
// faster until the title screen is requested: the timers and fades finish in a
// moment while real loading still takes as long as it needs.
//
//   sub_820A3FB0(timer): per-frame UI clock, writes the delta seconds to +8.
//   sub_820A3DA8(screen manager, name): Screen.SetNextScreen from Lua.
//
// Off by default and not in the menus for now (owner's choice, 2026-11-29);
// bbr_skip_intro = true in the config turns it on for testing.

#include "generated/default/boom_boom_rocket_init.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>

REXCVAR_DEFINE_BOOL(bbr_skip_intro, false, "BBR/Gameplay",
                    "Fast-forward the start-up logo and legal screens");

REX_EXTERN(__imp__sub_820A3FB0);
REX_EXTERN(__imp__sub_820A3DA8);

namespace {
constexpr float kSpeed = 16.0f;        // UI clock multiplier while skipping
constexpr float kMaxStep = 0.5f;       // never hand the UI more than this per frame
constexpr double kGiveUpSeconds = 45;  // safety net if the title screen never comes

std::atomic<bool> g_intro{true};  // from boot until the title screen is requested
std::chrono::steady_clock::time_point g_start;
bool g_started = false;
}  // namespace

REX_HOOK_RAW(sub_820A3FB0) {
  const uint32_t timer = ctx.r3.u32;
  __imp__sub_820A3FB0(ctx, base);
  if (!g_intro.load(std::memory_order_relaxed)) return;
  const auto now = std::chrono::steady_clock::now();
  if (!g_started) {
    g_started = true;
    g_start = now;
  }
  if (std::chrono::duration<double>(now - g_start).count() > kGiveUpSeconds) {
    g_intro = false;
    return;
  }
  if (!REXCVAR_GET(bbr_skip_intro)) return;
  float dt = std::bit_cast<float>(uint32_t(REX_LOAD_U32(timer + 8))) * kSpeed;
  if (dt > kMaxStep) dt = kMaxStep;
  REX_STORE_U32(timer + 8, std::bit_cast<uint32_t>(dt));
}

REX_HOOK_RAW(sub_820A3DA8) {
  if (g_intro.load(std::memory_order_relaxed) && ctx.r4.u32) {
    const char* name = reinterpret_cast<const char*>(REX_RAW_ADDR(ctx.r4.u32));
    if (std::strstr(name, "TitleScreen")) {
      g_intro = false;
      REXLOG_INFO("BBR: title screen reached{}",
                  REXCVAR_GET(bbr_skip_intro) ? " (intro fast-forwarded)" : "");
    }
  }
  __imp__sub_820A3DA8(ctx, base);
}
