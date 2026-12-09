// Key latency probe: presses a key in the game's window at random intervals and
// writes the QueryPerformanceCounter time of each press, so the times the game
// handled them (BBR_FRAME_TRACE marks 4 = UI thread got the key, 5 = the game
// polled the new button state) give the input latency.
//
//   keylat <pid> <count> <out.csv> [vk=0x57] [min_ms=180] [max_ms=420]
//
// Stops at once (exit 3) if the game loses focus or the mouse moves, so it only
// presses keys while nobody is using the PC.
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <random>

namespace {
struct Find {
  DWORD pid;
  HWND hwnd;
};
BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lp) {
  auto* f = reinterpret_cast<Find*>(lp);
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == f->pid && IsWindowVisible(hwnd) && !GetWindow(hwnd, GW_OWNER)) {
    f->hwnd = hwnd;
    return FALSE;
  }
  return TRUE;
}
void Send(WORD vk, bool up) {
  INPUT in = {};
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = vk;
  in.ki.wScan = WORD(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
  in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
  SendInput(1, &in, sizeof(in));
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    std::fprintf(stderr, "usage: keylat <pid> <count> <out.csv> [vk] [min_ms] [max_ms]\n");
    return 2;
  }
  Find f = {DWORD(std::strtoul(argv[1], nullptr, 10)), nullptr};
  const int count = std::atoi(argv[2]);
  const WORD vk = WORD(argc > 4 ? std::strtoul(argv[4], nullptr, 0) : 0x57);
  const int min_ms = argc > 5 ? std::atoi(argv[5]) : 180;
  const int max_ms = argc > 6 ? std::atoi(argv[6]) : 420;
  EnumWindows(EnumProc, LPARAM(&f));
  if (!f.hwnd) {
    std::fprintf(stderr, "no window for pid\n");
    return 1;
  }
  FILE* out = std::fopen(argv[3], "w");
  if (!out) return 1;
  LARGE_INTEGER freq;
  QueryPerformanceFrequency(&freq);
  std::fprintf(out, "# keylat ticks_per_second %lld vk %u\nqpc_down,qpc_up\n",
               (long long)freq.QuadPart, unsigned(vk));
  POINT start;
  GetCursorPos(&start);
  std::mt19937 rng(12345);
  std::uniform_int_distribution<int> gap(min_ms, max_ms);
  timeBeginPeriod(1);
  int sent = 0;
  int result = 0;
  for (; sent < count; ++sent) {
    POINT now;
    GetCursorPos(&now);
    if (now.x != start.x || now.y != start.y) {
      std::fprintf(stderr, "mouse moved: stopping\n");
      result = 3;
      break;
    }
    if (GetForegroundWindow() != f.hwnd) {
      std::fprintf(stderr, "game lost focus: stopping\n");
      result = 3;
      break;
    }
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    Send(vk, false);
    Sleep(50);
    QueryPerformanceCounter(&t1);
    Send(vk, true);
    std::fprintf(out, "%lld,%lld\n", (long long)t0.QuadPart, (long long)t1.QuadPart);
    Sleep(DWORD(gap(rng)));
  }
  timeEndPeriod(1);
  std::fclose(out);
  std::printf("sent %d\n", sent);
  return result;
}
