// Sleep instead of spinning while the game waits for the GPU.
//
// The console D3D waits for the GPU (ring buffer space, fences, outstanding
// swaps) in loops that call sub_820F78C8 between checks. That function only
// burns a few hundred cycles (db16cyc) and checks for a GPU hang, so on the PC
// the game's main thread spun a whole host core for most of every frame: the
// command processor holds the ring buffer until the next vblank.
//
// Everything those loops poll is written by the command processor (read
// pointer write-back, event and memory writes) or by the guest interrupt
// callbacks it and the vblank run, and each of those writes advances
// rex::gpu_progress. So before each check, sleep until that count moves
// (or 1 ms passes, as a backstop for anything else) and then run the original
// check, which still sees the same values in the same order.

#include "generated/default/boom_boom_rocket_init.h"

#include <string>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>

#ifdef _WIN32
#include <windows.h>
#endif

REXCVAR_DEFINE_BOOL(bbr_gpu_wait_sleep, true, "BBR/Performance",
                    "Sleep instead of spinning a core while the game waits for the GPU");
REXCVAR_DEFINE_STRING(bbr_process_priority, "above_normal", "BBR/Performance",
                      "Windows priority of the game: above_normal (so programs that keep "
                      "every core busy don't slow it down) or normal")
    .allowed({"normal", "above_normal"});

namespace bbr {
// Called once at startup, after the config is loaded. Measured with 16 busy
// background threads on a 16-thread CPU, 100 FPS: at normal priority the game
// fell to 55 FPS (1% low 18) whether its threads slept or spun while waiting;
// above normal it held 100 FPS (1% low 89). Its threads sleep while they wait,
// so it uses well under one core and above normal takes little from others.
void ApplyProcessPriority() {
#ifdef _WIN32
  if (rex::cvar::GetFlagByName("bbr_process_priority") == "above_normal") {
    const bool ok = SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS) != 0;
    REXLOG_CAT_INFO(rex::log::core(), "BBR: process priority above normal{}",
                    ok ? "" : " (refused)");
  }
#endif
}
}  // namespace bbr

REX_EXTERN(__imp__sub_820F78C8);

REX_HOOK_RAW(sub_820F78C8) {
  if (!REXCVAR_GET(bbr_gpu_wait_sleep)) {
    __imp__sub_820F78C8(ctx, base);
    return;
  }
  const uint64_t seen = rex::gpu_progress::Count();
  if (rex::frame_trace::Enabled()) {
    const int64_t start = rex::frame_trace::Now();
    rex::gpu_progress::WaitForChange(seen, 1);
    const bool timed_out = rex::gpu_progress::Count() == seen;
    rex::frame_trace::Record(
        rex::frame_trace::Event::kMark, 3 | (uint64_t(timed_out) << 8),
        uint64_t((rex::frame_trace::Now() - start) * 1000000 / rex::frame_trace::TicksPerSecond()));
  } else {
    rex::gpu_progress::WaitForChange(seen, 1);
  }
  __imp__sub_820F78C8(ctx, base);
}
