// Hit judging at any frame rate (src/judge_timing.h), checked against a model
// of the game's frame loop: each frame the rocket update counts the rocket's
// time left down and grades it at 0 (a miss unless a press took it), then the
// frame's presses are matched at the previous frame's song time, which must be
// inside the rocket's window (a press sets the time left to 0, so the rocket
// is graded as a hit on the next frame), then the three song times shift.
#include "src/judge_timing.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace bbr::judge;

static void Check(bool value, const char* label) {
  if (!value) throw std::runtime_error(label);
  std::cout << "PASS: " << label << '\n';
}

struct Result {
  bool hit = false;
  bool graded = false;
  float accuracy = 0;  // 1 - distance / (width / 2), as the game computes it
};

// One rocket due at `t` with hit window `width` (TargetWidth: +-width/2), a
// press at song time `press` (< 0: none), frames every `frame` s starting at
// `phase`. `fixed` applies src/judge_timing.h, otherwise the game's own rules.
static Result Play(float t, float width, float press, float frame, float phase, bool fixed) {
  Result result;
  float c8 = phase - frame, cc = c8 - frame, d0 = cc - frame;  // song times
  const float launch = t - 2.0f;
  float pool_time = launch;
  float left = -1;
  bool pressed = false, alive = false;
  for (float now = phase; now < t + 1.0f; now += frame) {
    // Rocket update (sub_82081C18).
    if (!alive && left < 0 && now >= launch) {
      alive = true;
      left = (t + 0.5f * width) - now;
      pool_time = now;
    } else if (alive) {
      const float dt = now - pool_time;
      pool_time = now;
      if (fixed && !pressed) {
        const float keep = KeepUnpressedRocket(left, dt);
        if (keep > 0) left = keep;
      }
      left -= dt;
      if (left <= 0) {
        float start = d0, end = cc;
        if (fixed) {
          const Span span = GradeSpan(d0, cc, c8, pressed, t, width);
          if (span.replace) start = span.start, end = span.end;
        }
        const float distance = t < start ? start - t : t > end ? t - end : 0.0f;
        result = {pressed, true, std::max(0.0f, 1.0f - distance / (0.5f * width))};
        return result;
      }
    }
    // Presses read this frame (the pad is read once a frame; a press since
    // the last read is latched).
    const float select = fixed ? SelectTime(c8, now, t, width) : c8;
    if (alive && !pressed && press >= 0 && press > now - frame && press <= now &&
        select >= t - 0.5f * width && select < t + 0.5f * width) {
      pressed = true;
      left = 0;
    }
    d0 = cc, cc = c8, c8 = now;
  }
  return result;
}

int main() {
  try {
    const float f60 = 1.0f / 60.0f;
    // The spans themselves.
    Check(!GradeSpan(10 - 2 * f60, 10 - f60, 10, true, 10, 0.2f).replace,
          "60 fps keeps the game's span");
    Check(!GradeSpan(10 - 2.1f * f60, 10 - 1.1f * f60, 10, true, 10, 0.2f).replace &&
              !GradeSpan(10 - 2 * f60, 10 - 1.12f * f60, 10, false, 10, 0.2f).replace,
          "60 fps with frame time jitter keeps the game's span");
    {
      const Span s = GradeSpan(10 - 2.0f / 240, 10 - 1.0f / 240, 10, true, 10, 0.2f);
      Check(s.replace && std::fabs(s.start - (10 - 2 * f60)) < 1e-5f &&
                std::fabs(s.end - (10 - f60)) < 1e-5f,
            "240 fps is judged with the 60 fps span");
    }
    {
      const float frame = 1.0f / 23;
      const Span s = GradeSpan(10 - 2 * frame, 10 - frame, 10, true, 10, 0.2f);
      Check(s.replace && std::fabs((s.end - s.start) - f60) < 1e-5f &&
                std::fabs(0.5f * (s.start + s.end) - (10 - 0.5f * frame - f60)) < 1e-5f,
            "23 fps press: a 1/60 span on the press frame's middle, 1/60 back");
      const Span m = GradeSpan(10 - 2 * frame, 10 - frame, 10, false, 9.95f, 0.125f);
      Check(m.replace && m.start == 9.95f + 0.125f && m.end == m.start,
            "23 fps miss: judged a whole target width away (grade 0)");
    }
    Check(!GradeSpan(10, 10, 10, true, 10, 0.2f).replace &&
              !GradeSpan(10, 9.5f, 10, true, 10, 0.2f).replace,
          "paused or looping clock keeps the game's span");
    Check(KeepUnpressedRocket(0.01f, f60) < 0 && KeepUnpressedRocket(0.01f, 1.1f * f60) < 0,
          "60 fps: rockets run out as before");
    Check(KeepUnpressedRocket(0.03f, 1.0f / 23) > 0 && KeepUnpressedRocket(0.01f, 1.0f / 23) < 0 &&
              KeepUnpressedRocket(0.05f, 1.0f / 23) < 0,
          "23 fps: one more frame only while the window was open 1/60 after the last frame");

    // The model at 60 fps: the fix changes nothing.
    bool same = true;
    for (float width : {0.125f, 0.2f, 0.4f})
      for (float phase = 0; phase < f60; phase += f60 / 7)
        for (float offset = -0.3f; offset < 0.3f; offset += 0.0013f) {
          const Result a = Play(10, width, 10 + offset, f60, phase, false);
          const Result b = Play(10, width, 10 + offset, f60, phase, true);
          same = same && a.hit == b.hit && a.graded == b.graded && a.accuracy == b.accuracy;
        }
    Check(same, "model at 60 fps: hits, misses and grades unchanged");

    // The reported bug: at 23 fps the game counts presses made in time as
    // misses and grades them Perfect.
    int perfect_misses = 0, lost = 0;
    for (float phase = 0; phase < 1.0f / 23; phase += 0.002f)
      for (float offset = 0.0f; offset < 0.1f; offset += 0.001f) {
        const Result r = Play(10, 0.2f, 10 + offset, 1.0f / 23, phase, false);
        perfect_misses += !r.hit && r.accuracy >= 0.95f;
        lost += !r.hit && offset < 0.1f - f60 - 0.001f;
      }
    Check(perfect_misses > 0 && lost > 0, "model reproduces Perfect misses at 23 fps (game rules)");
    int early_lost = 0;
    for (float phase = 0; phase < 1.0f / 15; phase += 0.002f)
      for (float offset = -0.09f; offset < -0.05f; offset += 0.001f)
        early_lost += !Play(10, 0.2f, 10 + offset, 1.0f / 15, phase, false).hit;
    Check(early_lost > 0, "model drops early presses in the window at 15 fps (game rules)");
    Check(SelectTime(10 - f60, 10, 10, 0.2f) == 10 - f60 &&
              std::fabs(SelectTime(10 - 1.0f / 15, 10, 10, 0.2f) - (10 - 0.5f / 15 - 0.5f * f60)) < 1e-5f &&
              SelectTime(10 - 1.0f / 15, 10, 9.9f, 0.2f) < 10.0f,
          "press matching time: unchanged at 60, press frame's middle at 15, inside the window");

    for (float fps : {15.0f, 20.0f, 23.0f, 30.0f, 45.0f, 60.0f, 90.0f, 144.0f, 240.0f}) {
      const float frame = 1.0f / fps;
      bool ok = true;
      double on_time_distance = 0;
      int on_time = 0;
      for (float width : {0.125f, 0.2f, 0.4f})
        for (float phase = 0; phase < frame; phase += frame / 9)
          for (float offset = -0.5f * width + 0.004f; offset < 0.5f * width + 0.05f; offset += 0.001f) {
            const Result r = Play(10, width, 10 + offset, frame, phase, true);
            // In the window from half a frame (+1/120) after its start up to 1/60
            // before its end (as at 60 fps): a hit.
            const float early = std::max(0.5f * frame + 0.5f * f60, frame > kWideFrame ? 0.0f : frame);
            if (offset > -0.5f * width + early + 0.002f && offset < 0.5f * width - f60 - 0.002f)
              ok = ok && r.hit;
            // A miss never shows a grade below ~52 fps.
            if (!r.hit && frame > kWideFrame) ok = ok && r.accuracy == 0;
            if (r.hit && std::fabs(offset - f60) < 0.0005f) {
              on_time_distance += 1 - r.accuracy;
              ++on_time;
            }
          }
      std::cout << "  " << fps << " fps: mean grade loss of a press 1/60 late " << on_time_distance / on_time
                << '\n';
      Check(ok, "model: presses in the window hit, misses show no grade");
    }
    // On average a press grades the same at 23 fps as at 60.
    auto mean = [&](float fps, float offset) {
      double sum = 0;
      int n = 0;
      for (float phase = 0; phase < 1.0f / fps; phase += 0.0005f) {
        const Result r = Play(10, 0.2f, 10 + offset, 1.0f / fps, phase, true);
        sum += r.accuracy;
        ++n;
      }
      return sum / n;
    };
    for (float offset : {-0.04f, 0.0f, 0.02f, 0.05f})
      Check(std::fabs(mean(23, offset) - mean(60, offset)) < 0.08, "23 fps grades match 60 fps on average");
  } catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
  std::cout << "All judge timing tests passed\n";
  return 0;
}
