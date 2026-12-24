#pragma once
// Shader cache guard. A crash while shaders are being translated can leave
// garbage in the saved shader cache, after which every start fails while the
// cache loads. A marker file is written at each start and removed once the
// game has been running for a few seconds. If the marker is still there at
// the next start, the last start never got that far: the saved shaders are
// deleted (the runtime rebuilds them).
//
// It also counts unfinished starts with the Plume renderer in a row, so that
// one bad start (or closing a slow PC's first start) does not move the player
// to the much slower Classic renderer; see NativeStartsFailed.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>

namespace bbr {
inline std::mutex boot_marker_mutex;
inline std::filesystem::path boot_marker;
inline std::atomic<bool> boot_completed{false};
inline std::atomic<uint64_t> boot_frames{0};       // Frames the game has run.
// Frames the window has drawn (the UI overlay, which also draws during the
// intro, before the game's own frame loop runs) and when the first was drawn.
inline std::atomic<uint64_t> boot_window_frames{0};
inline std::atomic<int64_t> boot_first_window_frame_ms{0};
inline std::atomic<bool> boot_native{false};       // This start uses Plume.

// After this many unfinished starts with Plume in a row, this version of the
// game uses Classic. A new version tries Plume again.
constexpr int kMaxNativeStartFailures = 3;

inline std::filesystem::path NativeStartsPath() {
  return boot_marker.empty() ? std::filesystem::path()
                             : boot_marker.parent_path() / "plume-starts.txt";
}

// The number of starts with Plume in a row, by this version of the game, that
// never got going.
inline int NativeStartsFailed(std::string_view version) {
  std::lock_guard<std::mutex> lock(boot_marker_mutex);
  std::ifstream file(NativeStartsPath());
  std::string saved_version;
  int count = 0;
  if (!(file >> saved_version >> count) || saved_version != version) return 0;
  return std::clamp(count, 0, kMaxNativeStartFailures);
}

// Written before a start with Plume, as if it will fail; CompleteStartupGuard
// removes it. kMaxNativeStartFailures: Plume cannot run on this PC.
inline void SetNativeStartsFailed(std::string_view version, int count) {
  std::lock_guard<std::mutex> lock(boot_marker_mutex);
  if (boot_marker.empty()) return;
  std::ofstream(NativeStartsPath(), std::ios::trunc) << version << ' ' << count << '\n';
}

// Called once the cache folder is known (before the runtime opens it).
// Returns the number of files removed, or -1 when nothing was cleared.
inline std::intmax_t BeginStartupGuard(const std::filesystem::path& cache_root) {
  std::lock_guard<std::mutex> lock(boot_marker_mutex);
  std::error_code error;
  boot_marker = cache_root / "starting.txt";
  std::intmax_t removed = -1;
  if (std::filesystem::exists(boot_marker, error)) {
    removed = std::intmax_t(std::filesystem::remove_all(cache_root / "shaders", error));
    if (error) removed = 0;
  }
  std::filesystem::create_directories(cache_root, error);
  std::ofstream(boot_marker, std::ios::trunc)
      << "Boom Boom Rocket is starting. This file is removed once it is running.\n";
  return removed;
}

// Called from the game's frame loop once start-up is clearly over, and when the
// player closes the game before that (CompleteStartupGuardOnExit). If this
// start used Plume, its count of failed starts goes back to 0.
inline void CompleteStartupGuard() {
  if (boot_completed.exchange(true)) return;
  std::lock_guard<std::mutex> lock(boot_marker_mutex);
  std::error_code error;
  if (boot_marker.empty()) return;
  std::filesystem::remove(boot_marker, error);
  if (boot_native.load()) std::filesystem::remove(NativeStartsPath(), error);
}

// Start-up is over after 300 frames, or after 5 seconds of frames on a PC too
// slow to draw those in that time (25 seconds at 12 FPS).
inline bool StartupIsOver(uint64_t frames, double seconds_since_first_frame) {
  return frames >= 300 || (frames >= 30 && seconds_since_first_frame >= 5.0);
}

// Called for every frame the window draws.
inline void CountWindowFrame(int64_t now_ms) {
  if (boot_window_frames.fetch_add(1, std::memory_order_relaxed) == 0) {
    boot_first_window_frame_ms.store(now_ms, std::memory_order_relaxed);
  }
}

// The player closed the game. Once it was drawing, that is an ordinary exit and
// not a failed start; closing a window that never drew still counts as one.
// The game's frame loop only starts after the intro, so frames the window drew
// for 2 seconds count too.
inline void CompleteStartupGuardOnExit(int64_t now_ms) {
  const bool window_drew = boot_window_frames.load() >= 30 &&
                           now_ms - boot_first_window_frame_ms.load() >= 2000;
  if (boot_frames.load() >= 30 || window_drew) CompleteStartupGuard();
}
}  // namespace bbr
