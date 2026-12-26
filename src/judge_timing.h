#pragma once
// Frame-rate rules for hit judging (src/judge_span.cpp), kept apart so the
// unit tests can check them without the game.
//
// Times are song seconds. "now" is 0x821BE9C8 when a rocket is graded: the
// song time of the frame whose presses are being judged (the press happened
// between "previous", 0x821BE9CC, and "now"). The game judges against
// [0x821BE9D0, previous], which at 60 fps is [now - 2/60, now - 1/60].

#include <algorithm>

namespace bbr::judge {

inline constexpr float kFrameAt60 = 1.0f / 60.0f;
// Above ~70 fps the span is widened to the 60 fps one (judge_span.cpp).
inline constexpr float kNarrowFrame = 0.85f * kFrameAt60;
// Below ~52 fps the rules below apply; between the two the game's own code
// runs unchanged, so a steady 60 with normal jitter is untouched.
inline constexpr float kWideFrame = 1.15f * kFrameAt60;

struct Span {
  bool replace = false;
  float start = 0, end = 0;
};

// The span a rocket is graded against.
//  - Above ~70 fps: [now - 2/60, now - 1/60].
//  - Below ~52 fps, a pressed rocket: a 1/60 wide span centred on the middle
//    of the frame the press came in, moved back 1/60 as at 60 fps. At 60 this
//    is exactly the game's span; at 23 fps the game's span lies a whole frame
//    (43 ms) earlier than the press, so on-time presses were graded early and
//    Perfect needed a late press.
//  - Below ~52 fps, a rocket that was not pressed (it ran out of time): a span
//    a whole target width after the rocket, so the grade is 0 and the game
//    shows Missed. With the game's span a missed rocket could be graded, and
//    shown, as Perfect when frames are longer than about a third of the hit
//    window (the miss is graded against the frame before last, which can
//    still hold the rocket's time).
inline Span GradeSpan(float start, float previous, float now, bool pressed, float rocket_time,
                      float target_width) {
  Span span;
  // Only a normal, forward-moving song clock: a song start, pause or loop
  // keeps the game's own span.
  if (!(start < previous && previous < now)) return span;
  const float frame = now - previous;
  if (previous - start < kNarrowFrame) {
    span = {true, now - 2.0f * kFrameAt60, now - kFrameAt60};
  } else if (frame > kWideFrame) {
    if (pressed) {
      const float middle = now - 0.5f * frame - kFrameAt60;
      span = {true, middle - 0.5f * kFrameAt60, middle + 0.5f * kFrameAt60};
    } else if (target_width > 0) {
      span = {true, rocket_time + target_width, rocket_time + target_width};
    }
  }
  return span;
}

// The song time a frame's presses are matched to rockets at (sub_82064EA8,
// whose time argument is the previous frame's song time): a press is taken
// only while that time is inside the rocket's window. At 60 fps it trails
// the press by 0-1/60 s; with long frames by up to a whole frame, so a press
// made early in the window but read a frame later found the time still
// before the window, was dropped, and the rocket ran out as a miss. Below
// ~52 fps: the middle of the press frame, 1/120 back (exactly the previous
// frame's time at 60), kept inside the window's end so a rocket kept by
// KeepUnpressedRocket can still be taken. Otherwise `previous`.
inline float SelectTime(float previous, float now, float rocket_time, float target_width) {
  if (!(previous < now)) return previous;
  const float frame = now - previous;
  if (frame <= kWideFrame) return previous;
  float time = now - 0.5f * frame - 0.5f * kFrameAt60;
  if (target_width > 0) time = std::min(time, rocket_time + 0.5f * target_width - 1e-4f);
  return std::max(time, previous);
}

// A rocket that has not been pressed runs out when its time left (game
// +0x40, counted down by the frame time) reaches 0, and is graded as a miss
// before that frame's presses are looked at. At 60 fps that ends the window
// up to 1/60 s early; with long frames up to a whole frame early, so a press
// made in time but read a frame later missed. Returns the time left to put
// back before the countdown so the rocket lives one more frame, or a
// negative number to leave it.
inline float KeepUnpressedRocket(float left, float frame) {
  if (frame <= kWideFrame || left - frame > 0) return -1.0f;
  // The game would end it now. Keep it while the window was still open 1/60
  // s after the last frame, as at 60 fps.
  if (left <= kFrameAt60) return -1.0f;
  return frame + 1e-4f;  // ends on the next frame unless a press takes it
}

}  // namespace bbr::judge
