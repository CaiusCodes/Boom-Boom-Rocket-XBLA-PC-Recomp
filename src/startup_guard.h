#pragma once
// Shader cache guard. A crash while shaders are being translated can leave
// garbage in the saved shader cache, after which every start fails while the
// cache loads. A marker file is written at each start and removed once the
// game has been running for a few seconds. If the marker is still there at
// the next start, the last start never got that far: the saved shaders are
// deleted (the runtime rebuilds them).
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace bbr {
inline std::mutex boot_marker_mutex;
inline std::filesystem::path boot_marker;
inline std::atomic<bool> boot_completed{false};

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

// Called from the game's frame loop once start-up is clearly over.
inline void CompleteStartupGuard() {
  if (boot_completed.exchange(true)) return;
  std::lock_guard<std::mutex> lock(boot_marker_mutex);
  std::error_code error;
  if (!boot_marker.empty()) std::filesystem::remove(boot_marker, error);
}
}  // namespace bbr
