// Hit judging that feels the same at any frame rate.
//
// Addresses from the retail default.xex, as documented by Boom Boom Rocket
// Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt), docs/TIMING.md.
//
// Once per frame the game keeps its last three song times: 0x821BE9C8 (this
// frame), 0x821BE9CC (the previous frame) and 0x821BE9D0 (the one before).
// sub_82066700 judges a press against a rocket's time T with the span
// W = [0x821BE9D0, 0x821BE9CC]: a T inside W is a perfect hit, outside it
// accuracy falls with the distance. So a press counts as made somewhere in
// the frame before last.
//
// At 60 fps that span is 16.7 ms wide and ends 16.7 ms before this frame. At
// 240 fps it is 4.2 ms wide and ends 4.2 ms before this frame, so hits land
// about 19 ms later than at 60 and the Perfect window shrinks (it is only 5%
// of half the chart's TargetWidth: 3-12 ms either side of W). Above 60 fps
// the span is therefore judged as it would be at 60: [now - 2/60, now - 1/60].
// Timing Offset applies as before (it moves the clock the three times come
// from).
//
// Below ~52 fps (a slow PC) three things went wrong, see src/judge_timing.h:
// on-time presses were graded a whole frame early; a press made early in the
// window but read a frame later was dropped (sub_82064EA8 matches presses at
// the previous frame's song time, still before the window); a rocket ran out of time
// (sub_82081C18, the rocket update, counts its +0x40 down by the frame time
// and grades it as a miss at 0) before a press made in time but read a frame
// later could take it; and such a miss was graded against the same old span,
// which could still hold the rocket's time, so the game showed "Perfect" for
// a rocket it counted as missed. Between ~52 and ~70 fps the game's own code
// runs unchanged.

#include "generated/default/boom_boom_rocket_init.h"

#include <rex/hook.h>

#include "judge_timing.h"

#include <bit>
#include <cstdint>

REX_EXTERN(__imp__sub_82066700);
REX_EXTERN(__imp__sub_82081C18);
REX_EXTERN(__imp__sub_82064EA8);

namespace {
constexpr uint32_t kThisFrameTime = 0x821BE9C8;
constexpr uint32_t kSpanEnd = 0x821BE9CC;
constexpr uint32_t kSpanStart = 0x821BE9D0;
constexpr uint32_t kTargetWidth = 0x821A0564;  // the chart's TargetWidth (s)
constexpr uint32_t kRocketPool = 0x821C0518;   // pointer to the rocket pool
// Rocket (pool entry, 128 bytes): +11 is 2 until a press takes it, +0x40
// time left, +0x7C its note, whose +0x48 is the rocket's time T.
constexpr uint32_t kRocketState = 11, kRocketLeft = 0x40, kRocketNote = 0x7C;
constexpr uint32_t kNoteTime = 0x48;
constexpr uint8_t kNotPressed = 2;

float LoadFloat(uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(REX_LOAD_U32(address));
}
}  // namespace

REX_HOOK_RAW(sub_82066700) {
  const uint32_t rocket = ctx.r4.u32;
  const uint32_t start_bits = REX_LOAD_U32(kSpanStart);
  const uint32_t end_bits = REX_LOAD_U32(kSpanEnd);
  bool pressed = true;
  float rocket_time = 0;
  if (rocket >= 0x10000) {
    pressed = REX_LOAD_U8(rocket + kRocketState) != kNotPressed;
    const uint32_t note = REX_LOAD_U32(rocket + kRocketNote);
    if (note >= 0x10000) rocket_time = LoadFloat(base, note + kNoteTime);
  }
  const bbr::judge::Span span = bbr::judge::GradeSpan(
      std::bit_cast<float>(start_bits), std::bit_cast<float>(end_bits),
      LoadFloat(base, kThisFrameTime), pressed, rocket_time,
      rocket_time > 0 ? LoadFloat(base, kTargetWidth) : 0.0f);
  if (span.replace) {
    REX_STORE_U32(kSpanEnd, std::bit_cast<uint32_t>(span.end));
    REX_STORE_U32(kSpanStart, std::bit_cast<uint32_t>(span.start));
  }
  __imp__sub_82066700(ctx, base);
  if (span.replace) {
    // The game shifts these each frame; leave them as it wrote them.
    REX_STORE_U32(kSpanEnd, end_bits);
    REX_STORE_U32(kSpanStart, start_bits);
  }
}

// sub_82081C18(pool, song time): moves every rocket, counts its time left
// down by the frame time and grades and removes the rockets that reach 0.
// With long frames a rocket nobody has pressed yet gets one more frame while
// its window was still open 1/60 s after the last frame (judge_timing.h).
REX_HOOK_RAW(sub_82081C18) {
  const uint32_t pool = ctx.r3.u32;
  if (pool >= 0x10000 && pool == REX_LOAD_U32(kRocketPool)) {
    const float frame = float(ctx.f1.f64) - LoadFloat(base, pool + 4);
    const uint32_t entries = REX_LOAD_U32(pool + 20);
    const uint32_t count = REX_LOAD_U32(pool + 28);
    if (frame > bbr::judge::kWideFrame && entries >= 0x10000 && count <= 1024) {
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t rocket = entries + i * 128;
        if (REX_LOAD_U8(rocket + kRocketState) != kNotPressed) continue;
        const float keep =
            bbr::judge::KeepUnpressedRocket(LoadFloat(base, rocket + kRocketLeft), frame);
        if (keep > 0) REX_STORE_U32(rocket + kRocketLeft, std::bit_cast<uint32_t>(keep));
      }
    }
  }
  __imp__sub_82081C18(ctx, base);
}

// sub_82064EA8(obj, f1 = song time, r4 = pressed buttons, r5 = rocket): takes
// the rocket for a press while f1 is inside its window. The game passes the
// previous frame's song time; with long frames it is moved to the press frame
// (judge_timing.h). The rocket update has already run this frame, so the pool
// holds this frame's song time.
REX_HOOK_RAW(sub_82064EA8) {
  const uint32_t rocket = ctx.r5.u32;
  const uint32_t pool = REX_LOAD_U32(kRocketPool);
  if (rocket >= 0x10000 && pool >= 0x10000) {
    const float previous = float(ctx.f1.f64);
    const float now = LoadFloat(base, pool + 4);
    const uint32_t note = REX_LOAD_U32(rocket + kRocketNote);
    const float rocket_time = note >= 0x10000 ? LoadFloat(base, note + kNoteTime) : 0.0f;
    const float time = bbr::judge::SelectTime(previous, now, rocket_time,
                                              rocket_time > 0 ? LoadFloat(base, kTargetWidth) : 0.0f);
    if (time != previous) ctx.f1.f64 = double(time);  // f1 is not kept across calls
  }
  __imp__sub_82064EA8(ctx, base);
}
