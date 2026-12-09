// Crash reports for release builds.
//
// Adapted from Boom Boom Rocket Revolution (BSD 3-Clause; see
// packaging/licenses/LICENSE-BoomBoomRocketRevolution.txt).
//
// Bad guest memory accesses are handled by the runtime's own vectored handler,
// so only real host crashes reach the unhandled exception filter. The dump is
// written from a new thread (the crashed thread's stack may be the problem),
// and the details go to a small text file with plain Win32 writes rather than
// the log, whose lock the crashed thread may be holding.
// bbr_crash_test = true (config only) crashes on purpose after start-up.
//
// Linux: the runtime handles SIGSEGV itself (guest memory and MMIO), so only
// abort() is reported there, as a short text file without a dump.

#include "crash_report.h"

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(bbr_crash_test, false, "BBR/Debug",
                    "Crash on purpose once the game is set up, to check that a crash report is written");

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#pragma comment(lib, "dbghelp.lib")

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>

namespace bbr {
namespace {
constexpr size_t kReportsKept = 5;

std::wstring g_folder;
std::atomic<bool> g_crashing{false};

void KeepNewest(const std::filesystem::path& folder, const std::wstring& prefix,
                const std::wstring& ext, size_t keep) {
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code entry_ec;
    if (!it->is_regular_file(entry_ec)) continue;
    const std::wstring name = it->path().filename().wstring();
    if (name.size() <= prefix.size() + ext.size() || name.compare(0, prefix.size(), prefix) != 0 ||
        name.compare(name.size() - ext.size(), ext.size(), ext) != 0)
      continue;
    found.push_back({it->last_write_time(entry_ec), it->path()});
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (size_t i = keep; i < found.size(); ++i) std::filesystem::remove(found[i].second, ec);
}

std::string Narrow(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(n > 0 ? n : 0), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::string RegistryString(HKEY root, const wchar_t* key, const wchar_t* value) {
  wchar_t buffer[256];
  DWORD size = sizeof(buffer);
  if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) return "?";
  std::wstring w(buffer);
  while (!w.empty() && std::iswspace(w.back())) w.pop_back();
  return Narrow(w);
}

// "boom_boom_rocket.exe+0x1A2B3C" for a code address.
std::string Where(const void* address) {
  HMODULE module = nullptr;
  char text[320];
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(address), &module) ||
      !module) {
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(uintptr_t(address)));
    return text;
  }
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
  std::wstring name(path, n);
  name = name.substr(name.find_last_of(L"\\/") + 1);
  std::snprintf(text, sizeof(text), "%s+0x%llX", Narrow(name).c_str(),
                static_cast<unsigned long long>(uintptr_t(address) - uintptr_t(module)));
  return text;
}

struct DumpRequest {
  EXCEPTION_POINTERS* exception;
  DWORD thread_id;
  std::wstring path;
  bool ok;
};

DWORD WINAPI WriteDumpThread(void* param) {
  auto* request = static_cast<DumpRequest*>(param);
  HANDLE file = CreateFileW(request->path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return 0;
  MINIDUMP_EXCEPTION_INFORMATION info{request->thread_id, request->exception, FALSE};
  const auto type = MINIDUMP_TYPE(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory |
                                  MiniDumpWithUnloadedModules);
  request->ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                  request->exception ? &info : nullptr, nullptr, nullptr) != FALSE;
  CloseHandle(file);
  return 0;
}

std::wstring Stem() {
  SYSTEMTIME t;
  GetLocalTime(&t);
  wchar_t name[64];
  swprintf(name, 64, L"crash_%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour,
           t.wMinute, t.wSecond);
  return g_folder + L"\\" + name;
}

void WriteText(const std::wstring& path, const std::string& text) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(file, text.data(), DWORD(text.size()), &written, nullptr);
  CloseHandle(file);
}

void Report(EXCEPTION_POINTERS* exception, const std::string& what) {
  if (g_folder.empty()) return;
  const std::wstring stem = Stem();
  DumpRequest request{exception, GetCurrentThreadId(), stem + L".dmp", false};
  if (HANDLE thread = CreateThread(nullptr, 0, WriteDumpThread, &request, 0, nullptr)) {
    WaitForSingleObject(thread, 60000);
    CloseHandle(thread);
  }
  std::string text = "Boom Boom Rocket crashed.\r\n" + what + "\r\n";
  text += request.ok ? "Crash dump: " + Narrow(stem) + ".dmp\r\n" : "No crash dump could be written.\r\n";
  text += "Please attach this file, the dump and the newest log in this folder to a bug report.\r\n";
  WriteText(stem + L".txt", text);
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* exception) {
  if (g_crashing.exchange(true)) return EXCEPTION_CONTINUE_SEARCH;
  const EXCEPTION_RECORD* record = exception ? exception->ExceptionRecord : nullptr;
  char what[512];
  std::snprintf(what, sizeof(what), "Exception 0x%08X at %s on thread %lu.",
                record ? unsigned(record->ExceptionCode) : 0u,
                record ? Where(record->ExceptionAddress).c_str() : "?", GetCurrentThreadId());
  std::string text = what;
  if (record && record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
    std::snprintf(what, sizeof(what), " %s of address 0x%llX.",
                  record->ExceptionInformation[0] == 1 ? "Write" : "Read",
                  static_cast<unsigned long long>(record->ExceptionInformation[1]));
    text += what;
  }
  Report(exception, text);
  return EXCEPTION_CONTINUE_SEARCH;
}

void OnAbort(int) {
  if (g_crashing.exchange(true)) return;
  char what[128];
  std::snprintf(what, sizeof(what), "The game stopped itself (abort) on thread %lu.", GetCurrentThreadId());
  Report(nullptr, what);
}
}  // namespace

void InstallCrashHandler(const std::filesystem::path& logs_folder) {
  std::error_code ec;
  std::filesystem::create_directories(logs_folder, ec);
  g_folder = logs_folder.wstring();
  KeepNewest(logs_folder, L"crash_", L".dmp", kReportsKept - 1);
  KeepNewest(logs_folder, L"crash_", L".txt", kReportsKept - 1);
  SetUnhandledExceptionFilter(OnUnhandledException);
  std::signal(SIGABRT, OnAbort);
}

void LogStartInfo() {
  // Windows version straight from ntdll (GetVersionEx reports old versions).
  RTL_OSVERSIONINFOW os{};
  os.dwOSVersionInfoSize = sizeof(os);
  using RtlGetVersionFn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
  if (auto get = reinterpret_cast<RtlGetVersionFn>(
          reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) {
    get(&os);
  }
  MEMORYSTATUSEX memory{};
  memory.dwLength = sizeof(memory);
  GlobalMemoryStatusEx(&memory);
  SYSTEM_INFO system{};
  GetNativeSystemInfo(&system);
  REXLOG_INFO("BBR: Windows {}.{} build {} ({}); CPU {} ({} logical cores); {:.1f} GB memory",
              os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber,
              RegistryString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
                             L"DisplayVersion"),
              RegistryString(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                             L"ProcessorNameString"),
              system.dwNumberOfProcessors, double(memory.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0));
  REXLOG_INFO("BBR: crash reports go to {}", Narrow(g_folder));
  if (REXCVAR_GET(bbr_crash_test)) {
    REXLOG_WARN("BBR: bbr_crash_test is on, crashing on purpose");
    *static_cast<volatile int*>(nullptr) = 0;
  }
}
}  // namespace bbr
#else  // !_WIN32

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace bbr {
namespace {
constexpr size_t kReportsKept = 5;
std::string g_folder;
std::atomic<bool> g_crashing{false};

void KeepNewest(const std::filesystem::path& folder, const std::string& prefix, const std::string& ext,
                size_t keep) {
  std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> found;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code entry_ec;
    if (!it->is_regular_file(entry_ec)) continue;
    const std::string name = it->path().filename().string();
    if (name.size() <= prefix.size() + ext.size() || name.compare(0, prefix.size(), prefix) != 0 ||
        name.compare(name.size() - ext.size(), ext.size(), ext) != 0)
      continue;
    found.push_back({it->last_write_time(entry_ec), it->path()});
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  for (size_t i = keep; i < found.size(); ++i) std::filesystem::remove(found[i].second, ec);
}

// First line of `path` that starts with `key`, without the key; empty if none.
std::string ReadField(const char* path, const std::string& key) {
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (line.compare(0, key.size(), key) == 0) {
      std::string value = line.substr(key.size());
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        value = value.substr(1, value.size() - 2);
      return value;
    }
  }
  return {};
}

void OnAbort(int) {
  if (g_crashing.exchange(true) || g_folder.empty()) return;
  // Plain POSIX writes only: the crashed thread may hold the log's lock.
  char name[96];
  const std::time_t now = std::time(nullptr);
  std::tm t{};
  localtime_r(&now, &t);
  std::snprintf(name, sizeof(name), "/crash_%04d%02d%02d_%02d%02d%02d.txt", t.tm_year + 1900,
                t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  const std::string path = g_folder + name;
  if (FILE* f = std::fopen(path.c_str(), "w")) {
    std::fprintf(f,
                 "Boom Boom Rocket crashed.\nThe game stopped itself (abort).\n"
                 "Please attach this file and the newest log in this folder to a bug report.\n");
    std::fclose(f);
  }
}
}  // namespace

void InstallCrashHandler(const std::filesystem::path& logs_folder) {
  std::error_code ec;
  std::filesystem::create_directories(logs_folder, ec);
  g_folder = logs_folder.string();
  KeepNewest(logs_folder, "crash_", ".txt", kReportsKept - 1);
  std::signal(SIGABRT, OnAbort);
}

void LogStartInfo() {
  std::string os = ReadField("/etc/os-release", "PRETTY_NAME=");
  const std::string version = ReadField("/etc/os-release", "VERSION_ID=");
  if (!version.empty() && os.find(version) == std::string::npos) os += " " + version;
  std::string cpu = ReadField("/proc/cpuinfo", "model name	: ");
  const long pages = sysconf(_SC_PHYS_PAGES), page_size = sysconf(_SC_PAGE_SIZE);
  REXLOG_INFO("BBR: Linux, {}; CPU {} ({} logical cores); {:.1f} GB memory",
              os.empty() ? std::string("unknown distribution") : os, cpu.empty() ? "?" : cpu,
              std::thread::hardware_concurrency(),
              pages > 0 && page_size > 0 ? double(pages) * double(page_size) / (1024.0 * 1024.0 * 1024.0)
                                         : 0.0);
  REXLOG_INFO("BBR: crash reports go to {}", g_folder);
  if (REXCVAR_GET(bbr_crash_test)) {
    REXLOG_WARN("BBR: bbr_crash_test is on, stopping on purpose");
    std::abort();
  }
}
}  // namespace bbr
#endif  // _WIN32
