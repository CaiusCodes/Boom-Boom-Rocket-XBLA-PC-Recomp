// Smooth song clock and audio-lag correction.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).
//
// The game places every arrow from the music's playback position.
// sub_82080928 refreshes the music player's sample counters from its XAudio
// voice; then sub_82080A40 turns player+0xC4 into the frame delta and
// sub_82080B00 turns player+0xCC into the song time used for beats, arrows and
// judging. The voice position only moves when an audio buffer is mixed (steps
// of about 5 ms), so a once-per-frame read moves unevenly and the arrows judder
// at any frame rate.
//
// After each refresh this hook replaces both counters with an estimate that
// advances with the host clock and is steered towards the real audio position,
// so it cannot drift from the music. The raw values are put back before the
// game's next refresh, so its own loop/wrap logic never sees ours.
//
// Audio-lag correction: the guest mixer runs audio_maxqframes frames (256
// samples at 48 kHz each, 8 by default = 42.7 ms) ahead of the sound device,
// and the position the game reads is the mixed one. So the music you hear is
// behind the song clock by that queue. With bbr_audio_sync on, the song time
// (+0xCC only, so frame deltas are untouched) is moved back by the queue.
// When the audio stops advancing (end of a song, the slow-down after failing)
// the clock runs on to the real position and the shift is handed back, so the
// game still sees the song finish.

#include "generated/default/boom_boom_rocket_init.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_map>

REXCVAR_DEFINE_BOOL(bbr_smooth_song_clock, true, "BBR/Gameplay",
                    "Smooth the music position used for arrow movement (fixes arrow judder)");
REXCVAR_DEFINE_BOOL(bbr_audio_sync, true, "BBR/Gameplay",
                    "Move the song clock back by the host audio queue, so arrows line up with the "
                    "music you hear rather than with audio still waiting to be played");

REX_EXTERN(__imp__sub_82080928);

namespace {
using Clock = std::chrono::steady_clock;

// Music player object fields.
constexpr uint32_t kVoice = 0x00, kPlaying = 0xB8, kPaused = 0xB9;
constexpr uint32_t kPosRaw = 0xC4, kPosLooped = 0xCC, kRate = 0xF0;

struct State {
  bool valid = false;    // the estimate is tracking
  bool applied = false;  // our values are in the object now
  uint32_t voice = 0, nominal = 0;
  uint32_t raw_c4 = 0, raw_cc = 0, wrote_c4 = 0, wrote_cc = 0;
  double est = 0;     // smoothed position in samples
  double rate = 0;    // samples per host second (measured; follows tempo changes)
  double credit = 0;  // part of the lag shift handed back while the audio stands still
  Clock::time_point last, last_change, window_start;
  uint32_t window_raw = 0;
  Clock::time_point report_start;
  uint32_t frames = 0, updates = 0;
  double max_step_ms = 0;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, State> g_states;

double Seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

// How far the heard music lags the mixed position, in seconds.
double AudioLagSeconds() {
  static double queue_seconds = 8 * 256.0 / 48000.0;
  static uint32_t refresh = 0;
  static double logged = -1.0;
  if (refresh++ % 240 == 0) {
    int frames = std::atoi(rex::cvar::GetFlagByName("audio_maxqframes").c_str());
    if (frames <= 0) frames = 8;
    queue_seconds = std::clamp(frames, 4, 64) * 256.0 / 48000.0;
  }
  const double lag = REXCVAR_GET(bbr_audio_sync) ? queue_seconds : 0.0;
  if (std::fabs(lag - logged) > 0.0005) {
    logged = lag;
    REXLOG_INFO("BBR: song clock moved back {:.1f} ms for the host audio queue", lag * 1000.0);
  }
  return lag;
}
}  // namespace

REX_HOOK_RAW(sub_82080928) {
  const uint32_t player = ctx.r3.u32;
  bool active;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    State& s = g_states[player];
    if (s.applied) {  // give the game its real values back before it refreshes them
      if (REX_LOAD_U32(player + kPosRaw) == s.wrote_c4) REX_STORE_U32(player + kPosRaw, s.raw_c4);
      if (REX_LOAD_U32(player + kPosLooped) == s.wrote_cc) REX_STORE_U32(player + kPosLooped, s.raw_cc);
      s.applied = false;
    }
    active = REX_LOAD_U8(player + kPlaying) && REX_LOAD_U32(player + kVoice) &&
             !REX_LOAD_U8(player + kPaused);
  }

  __imp__sub_82080928(ctx, base);

  std::lock_guard<std::mutex> lock(g_mutex);
  State& s = g_states[player];
  const uint32_t nominal = REX_LOAD_U32(player + kRate);
  const uint32_t voice = REX_LOAD_U32(player + kVoice);
  if (!active || nominal == 0 || nominal > 192000) {
    s.valid = false;
    return;
  }
  const auto now = Clock::now();
  const uint32_t raw_c4 = REX_LOAD_U32(player + kPosRaw);
  const uint32_t raw_cc = REX_LOAD_U32(player + kPosLooped);

  // A new voice or sample rate is a new piece of music: start from its nominal
  // rate. Otherwise a snap keeps the tempo measured so far, because Endurance
  // plays each lap faster and returning to the nominal rate after a pause or a
  // lap loop would leave the clock behind, jumping forward every few frames.
  if (voice != s.voice || nominal != s.nominal) {
    s.voice = voice;
    s.nominal = nominal;
    s.rate = nominal;
    s.valid = false;
  }

  if (s.frames == 0) s.report_start = now;
  ++s.frames;
  if (s.valid && raw_c4 > s.raw_c4) {
    ++s.updates;
    s.max_step_ms = std::max(s.max_step_ms, 1000.0 * (raw_c4 - s.raw_c4) / nominal);
  }
  if (Seconds(now - s.report_start) >= 10.0) {
    REXLOG_INFO("BBR: song clock, last 10 s: {} frames, {} audio position updates, biggest step "
                "{:.1f} ms, smoothing {}, tempo {:.2f}x",
                s.frames, s.updates, s.max_step_ms, REXCVAR_GET(bbr_smooth_song_clock) ? "on" : "off",
                s.rate / nominal);
    s.frames = s.updates = 0;
    s.max_step_ms = 0;
  }

  auto snap = [&](bool restart_window) {
    s.est = raw_c4;
    if (!(s.rate > 0.0)) s.rate = nominal;
    s.valid = true;
    s.last_change = now;
    s.credit = 0;
    if (restart_window) {
      s.window_start = now;
      s.window_raw = raw_c4;
    }
  };
  const double lag_samples = AudioLagSeconds() * nominal;

  if (!s.valid || raw_c4 < s.raw_c4) {  // first frame, after a pause, a seek or a loop
    snap(true);
  } else {
    const double dt = Seconds(now - s.last);
    if (raw_c4 != s.raw_c4) s.last_change = now;
    const bool stalled = Seconds(now - s.last_change) > 0.05;  // audio not advancing
    const double predicted =
        stalled ? std::min(double(raw_c4), s.est + dt * s.rate) : s.est + dt * s.rate;
    if (dt <= 0.25) {
      if (stalled && s.est >= double(raw_c4) - 1.0) {
        // Caught up with a stopped stream: hand the lag shift back at playback speed.
        s.credit = std::min(std::max(lag_samples, 0.0), s.credit + dt * s.rate);
      } else if (!stalled) {
        s.credit = std::max(0.0, s.credit - dt * s.rate);
      }
    }
    const double error = double(raw_c4) - predicted;
    if (dt > 0.25) {
      snap(true);
    } else if (std::fabs(error) > 0.25 * nominal) {
      snap(false);
    } else {
      const double gain = 1.0 - std::exp(-dt / 0.5);  // about 0.5 s time constant
      s.est = std::max(s.est, predicted + error * gain);  // never run backwards
    }
    // Follow tempo changes (music played faster or slower than nominal).
    const double window = Seconds(now - s.window_start);
    if (stalled) {
      s.window_start = now;
      s.window_raw = raw_c4;
    } else if (window >= 2.0 && raw_c4 != s.raw_c4) {
      const double measured = (double(raw_c4) - s.window_raw) / window;
      const double ratio = measured / nominal;
      if (std::fabs(ratio - 1.0) < 0.03) {
        s.rate = nominal;
      } else if (ratio > 0.25 && ratio < 4.0) {
        s.rate = 0.5 * s.rate + 0.5 * measured;
      }
      s.window_start = now;
      s.window_raw = raw_c4;
    }
  }
  s.last = now;
  s.raw_c4 = raw_c4;
  s.raw_cc = raw_cc;
  if (rex::frame_trace::Enabled()) {
    // Song clock audit (Analyze-SongClock.py): mark 6, a = 6 | sample rate << 8,
    // b = raw audio position << 32 | smoothed position, both in samples.
    rex::frame_trace::Record(rex::frame_trace::Event::kMark, 6 | (uint64_t(nominal) << 8),
                             (uint64_t(raw_c4) << 32) | uint32_t(std::llround(s.est)));
  }

  // +0xC4 feeds the frame delta, +0xCC the song time. Smoothing moves both; the
  // lag shift moves only the song time (a constant shift must not change dt).
  const int64_t delta =
      REXCVAR_GET(bbr_smooth_song_clock) ? std::llround(s.est) - int64_t(raw_c4) : 0;
  const int64_t shift = -std::llround(lag_samples - s.credit);
  if (delta == 0 && shift == 0) return;
  const int64_t new_c4 = int64_t(raw_c4) + delta;
  const int64_t new_cc = std::max<int64_t>(0, int64_t(raw_cc) + delta + shift);
  if (new_c4 < 0 || new_c4 > 0xFFFFFFFFll || new_cc > 0xFFFFFFFFll) return;
  s.wrote_c4 = uint32_t(new_c4);
  s.wrote_cc = uint32_t(new_cc);
  REX_STORE_U32(player + kPosRaw, s.wrote_c4);
  REX_STORE_U32(player + kPosLooped, s.wrote_cc);
  s.applied = true;
}
