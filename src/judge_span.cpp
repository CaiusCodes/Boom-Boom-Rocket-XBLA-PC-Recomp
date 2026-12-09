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
// from). At 60 fps or below the game's own span is used unchanged.

#include "generated/default/boom_boom_rocket_init.h"

#include <rex/hook.h>

#include <bit>
#include <cstdint>

REX_EXTERN(__imp__sub_82066700);

namespace {
constexpr uint32_t kThisFrameTime = 0x821BE9C8;
constexpr uint32_t kSpanEnd = 0x821BE9CC;
constexpr uint32_t kSpanStart = 0x821BE9D0;
constexpr float kFrameAt60 = 1.0f / 60.0f;
// Spans narrower than this (above ~70 fps) are replaced. Frame time jitter
// at a steady 60 stays well above it.
constexpr float kNarrowSpan = 0.85f * kFrameAt60;
}  // namespace

REX_HOOK_RAW(sub_82066700) {
  const uint32_t start_bits = REX_LOAD_U32(kSpanStart);
  const uint32_t end_bits = REX_LOAD_U32(kSpanEnd);
  const float start = std::bit_cast<float>(start_bits);
  const float end = std::bit_cast<float>(end_bits);
  const float now = std::bit_cast<float>(REX_LOAD_U32(kThisFrameTime));
  // Only a normal, forward-moving song clock: a song start, pause or loop
  // (time going back or standing still) keeps the game's own span.
  const bool narrow = start < end && end < now && end - start < kNarrowSpan;
  if (narrow) {
    REX_STORE_U32(kSpanEnd, std::bit_cast<uint32_t>(now - kFrameAt60));
    REX_STORE_U32(kSpanStart, std::bit_cast<uint32_t>(now - 2.0f * kFrameAt60));
  }
  __imp__sub_82066700(ctx, base);
  if (narrow) {
    // The game shifts these each frame; leave them as it wrote them.
    REX_STORE_U32(kSpanEnd, end_bits);
    REX_STORE_U32(kSpanStart, start_bits);
  }
}
