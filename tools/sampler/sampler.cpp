// Minimal sampling profiler for another process on Windows (no admin needed).
//
//   sampler <pid> <seconds> <hz> <out.txt> [tid,tid,...]
//
// Every 1/hz seconds each chosen thread (all threads if none are given) is
// suspended, its stack walked with dbghelp, and resumed. The report lists, per
// thread, the hottest functions (exclusive = on top of the stack, inclusive =
// anywhere on it) and the most common stacks. Symbols come from the modules'
// PDBs (build with -g -gcodeview and link with -g) or their exports.
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")

namespace {

constexpr int kMaxFrames = 32;

struct ThreadInfo {
  DWORD id = 0;
  HANDLE handle = nullptr;
  std::wstring name;
  uint64_t samples = 0;
  std::unordered_map<uint64_t, uint64_t> leaf;                // address -> count
  std::map<std::vector<uint64_t>, uint64_t> stacks;           // full stack -> count
};

std::vector<DWORD> ListThreads(DWORD pid) {
  std::vector<DWORD> ids;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE) return ids;
  THREADENTRY32 te = {sizeof(te)};
  if (Thread32First(snap, &te)) {
    do {
      if (te.th32OwnerProcessID == pid) ids.push_back(te.th32ThreadID);
    } while (Thread32Next(snap, &te));
  }
  CloseHandle(snap);
  return ids;
}

std::string Narrow(const std::wstring& w) {
  std::string s;
  for (wchar_t c : w) s.push_back(c < 128 ? char(c) : '?');
  return s;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: sampler <pid> <seconds> <hz> <out.txt> [tid,...]\n");
    return 2;
  }
  DWORD pid = DWORD(std::strtoul(argv[1], nullptr, 10));
  double seconds = std::atof(argv[2]);
  int hz = std::max(1, std::atoi(argv[3]));
  const char* out_path = argv[4];
  std::set<DWORD> wanted;
  if (argc > 5) {
    std::string list = argv[5];
    size_t pos = 0;
    while (pos < list.size()) {
      size_t comma = list.find(',', pos);
      wanted.insert(DWORD(std::strtoul(list.substr(pos, comma - pos).c_str(), nullptr, 10)));
      if (comma == std::string::npos) break;
      pos = comma + 1;
    }
  }

  HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
  if (!process) {
    std::fprintf(stderr, "OpenProcess failed: %lu\n", GetLastError());
    return 1;
  }
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
  if (!SymInitialize(process, nullptr, TRUE)) {
    std::fprintf(stderr, "SymInitialize failed: %lu\n", GetLastError());
  }

  std::vector<ThreadInfo> threads;
  auto refresh_threads = [&]() {
    for (DWORD id : ListThreads(pid)) {
      if (!wanted.empty() && !wanted.count(id)) continue;
      bool known = false;
      for (auto& t : threads) known |= t.id == id;
      if (known) continue;
      ThreadInfo t;
      t.id = id;
      t.handle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                            FALSE, id);
      if (!t.handle) continue;
      PWSTR desc = nullptr;
      if (SUCCEEDED(GetThreadDescription(t.handle, &desc)) && desc) {
        t.name = desc;
        LocalFree(desc);
      }
      threads.push_back(std::move(t));
    }
  };
  refresh_threads();

  timeBeginPeriod(1);
  LARGE_INTEGER freq, start, now;
  QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&start);
  const double period = 1.0 / hz;
  double next = 0.0;
  uint64_t rounds = 0;
  for (;;) {
    QueryPerformanceCounter(&now);
    double t = double(now.QuadPart - start.QuadPart) / double(freq.QuadPart);
    if (t >= seconds) break;
    if (t < next) {
      DWORD ms = DWORD((next - t) * 1000.0);
      Sleep(ms ? ms : 0);
      continue;
    }
    next += period;
    if (next < t) next = t + period;
    if ((++rounds % (uint64_t(hz) * 2)) == 0) refresh_threads();
    for (auto& th : threads) {
      if (SuspendThread(th.handle) == DWORD(-1)) continue;
      CONTEXT ctx = {};
      ctx.ContextFlags = CONTEXT_FULL;
      std::vector<uint64_t> stack;
      if (GetThreadContext(th.handle, &ctx)) {
        STACKFRAME64 frame = {};
        frame.AddrPC.Offset = ctx.Rip;
        frame.AddrPC.Mode = AddrModeFlat;
        frame.AddrFrame.Offset = ctx.Rbp;
        frame.AddrFrame.Mode = AddrModeFlat;
        frame.AddrStack.Offset = ctx.Rsp;
        frame.AddrStack.Mode = AddrModeFlat;
        for (int i = 0; i < kMaxFrames; ++i) {
          if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, th.handle, &frame, &ctx, nullptr,
                           SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
            break;
          }
          if (!frame.AddrPC.Offset) break;
          stack.push_back(frame.AddrPC.Offset);
        }
      }
      ResumeThread(th.handle);
      if (stack.empty()) continue;
      ++th.samples;
      ++th.leaf[stack[0]];
      ++th.stacks[stack];
    }
  }
  timeEndPeriod(1);

  // Symbolize.
  std::unordered_map<uint64_t, std::string> names;
  auto name_of = [&](uint64_t address) -> const std::string& {
    auto it = names.find(address);
    if (it != names.end()) return it->second;
    char buffer[sizeof(SYMBOL_INFO) + 512] = {};
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 511;
    DWORD64 displacement = 0;
    std::string result;
    IMAGEHLP_MODULE64 module = {};
    module.SizeOfStruct = sizeof(module);
    std::string module_name = "?";
    if (SymGetModuleInfo64(process, address, &module)) module_name = module.ModuleName;
    if (SymFromAddr(process, address, &displacement, symbol)) {
      result = module_name + "!" + symbol->Name;
    } else {
      char tmp[64];
      std::snprintf(tmp, sizeof(tmp), "!0x%llx", (unsigned long long)(address - module.BaseOfImage));
      result = module_name + tmp;
    }
    return names.emplace(address, result).first->second;
  };

  FILE* out = std::fopen(out_path, "w");
  if (!out) return 1;
  std::sort(threads.begin(), threads.end(),
            [](const ThreadInfo& a, const ThreadInfo& b) { return a.samples > b.samples; });
  for (auto& th : threads) {
    if (!th.samples) continue;
    std::fprintf(out, "=== thread %lu '%s': %llu samples\n", th.id, Narrow(th.name).c_str(),
                 (unsigned long long)th.samples);
    std::unordered_map<std::string, uint64_t> exclusive, inclusive;
    for (auto& [address, count] : th.leaf) exclusive[name_of(address)] += count;
    for (auto& [stack, count] : th.stacks) {
      std::set<std::string> seen;
      for (uint64_t a : stack) seen.insert(name_of(a));
      for (auto& n : seen) inclusive[n] += count;
    }
    auto print_top = [&](const char* title, std::unordered_map<std::string, uint64_t>& m, size_t n) {
      std::vector<std::pair<std::string, uint64_t>> v(m.begin(), m.end());
      std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
      std::fprintf(out, "  -- %s\n", title);
      for (size_t i = 0; i < v.size() && i < n; ++i) {
        std::fprintf(out, "  %6.2f%%  %s\n", 100.0 * v[i].second / th.samples, v[i].first.c_str());
      }
    };
    print_top("exclusive", exclusive, 40);
    print_top("inclusive", inclusive, 60);
    // Most common stacks, as function names (consecutive duplicates folded).
    std::map<std::vector<std::string>, uint64_t> named;
    for (auto& [stack, count] : th.stacks) {
      std::vector<std::string> s;
      for (uint64_t a : stack) {
        const std::string& n = name_of(a);
        if (s.empty() || s.back() != n) s.push_back(n);
      }
      named[s] += count;
    }
    std::vector<std::pair<std::vector<std::string>, uint64_t>> v(named.begin(), named.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::fprintf(out, "  -- stacks\n");
    for (size_t i = 0; i < v.size() && i < 25; ++i) {
      std::fprintf(out, "  %6.2f%%", 100.0 * v[i].second / th.samples);
      for (size_t j = 0; j < v[i].first.size() && j < 14; ++j) {
        std::fprintf(out, "%s %s", j ? " <" : "", v[i].first[j].c_str());
      }
      std::fprintf(out, "\n");
    }
  }
  std::fclose(out);
  for (auto& th : threads) CloseHandle(th.handle);
  SymCleanup(process);
  CloseHandle(process);
  return 0;
}
