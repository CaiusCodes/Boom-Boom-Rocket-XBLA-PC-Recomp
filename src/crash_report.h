#pragma once
#include <filesystem>

// Crash reports (src/crash_report.cpp). On an unhandled exception or abort a
// minidump crash_<date>_<time>.dmp and a short crash_<date>_<time>.txt are
// written to the logs folder; only the newest five of each are kept.
namespace bbr {
void InstallCrashHandler(const std::filesystem::path& logs_folder);
// First log lines: Windows version, CPU and memory, and where crash reports go.
void LogStartInfo();
}  // namespace bbr
