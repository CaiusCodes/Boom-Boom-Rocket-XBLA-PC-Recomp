# Overnight optimisation and stability audit

Boom Boom Rocket XBLA PC recomp, night of 7 to 8 December 2026. Everything
below was measured on your PC (Ryzen 7 7700X, RTX 4070 Ti, 63 GB RAM,
3440x1440 display measured at 100.2 Hz), Plume native renderer at 3x
(3840x2160 internal), unless a line says otherwise.

Status: final.

## 1. Executive summary

- **Why the frame rate jumped around.** The port wasted about two CPU
  cores spinning while it waited for the GPU and the next vblank, showed
  every frame twice, and ran at normal priority. On an idle PC the old
  build still held 100 FPS at Display, but with other programs keeping
  the CPU busy it fell to 78 FPS with a 1% low of 24, which matches the
  73 to 91 FPS in your log (section 2). That is the most likely cause of
  what you saw; I could not see what was running on your PC at the time.
- **Fixed.** The waits now sleep (CPU 2.1 → 0.3 to 0.9 cores at every
  frame rate), every frame is presented once, and the game runs at
  above-normal priority: under full background load it now holds 100.0
  FPS with a 1% low of 89 (sections 4 and 6).
- **Faster, steadier key input.** Key presses were delayed by the UI
  thread waiting for vblanks. Press to game at Display: 19.8 → 5.3 ms on
  average, with the press-to-press variation halved (section 8).
- **High frame rates.** 60, 90, 100, 120, 144, 165 and 180 FPS are held
  exactly (vsync off above 100 Hz). 240 and Unlimited are limited by the
  GPU at 3x render scale: about 215 FPS on the title screen and 212 in
  songs; 2x reaches 372 and 1x 596 (sections 3 and 7). Added the morning
  after, at your request: with VSync On, a Frame Rate above the display's
  refresh (120 to 240, Unlimited) now turns vsync off while it is chosen,
  so it is reached instead of capped at 100 (section 4, item 9).
- **Timing is unchanged at every frame rate.** The song plays at the same
  speed at 60 and 240 FPS, the smoothed song clock does not drift, and
  the fixes change none of it (section 8).
- **Start-up and hitches.** The frozen screen before the title (3.8 s)
  and the hitches at menu steps and song starts were shader compiles.
  They are now cached on disk: after the first start, the title comes up
  about 2.5 s sooner and those hitches are gone (sections 3 and 4).
- **Stable.** 82 measured runs and a 10-minute session: no crash, no
  error, memory flat (section 9).
- **Not tested**: your monitor went to sleep at 00:42, so the last round
  of fixes was only measured without a display, and fullscreen,
  controllers and whole songs need you (section 15).
- Everything is in local commits on `claude/overnight-audit` (not pushed
  or merged), and a ready-to-run build is in `out/audit/game-fix2`
  (section 17).

## 2. Root causes of the unstable frame rate above 60 FPS

How a frame moves through the port today:

1. The **GPU VSync thread** ticks the guest vblank (on the display's own
   refresh through `DwmFlush`, or on a timer).
2. The vblank interrupt runs guest code, and the **game thread** starts its
   next frame, builds the command buffer and calls `VdSwap`.
3. The **GPU command processor (CP) thread** executes the command buffer. The
   game's D3D puts a wait for the next vblank in front of the swap
   (`WAIT_REG_MEM`), so the CP holds each swap until the vblank after it was
   submitted, like the console.
4. The swap hands the frame to the **presenter**, which paints it from the
   **UI thread** (the thread that also pumps window and keyboard messages).

What was wrong, all measured with the frame trace and the stack sampler:

| # | Cause | Evidence | Effect |
|---|---|---|---|
| A | The game thread **spins** while it waits for the GPU. Its D3D wait helper (`sub_820F78C8`) burns a few hundred cycles and checks again, forever. | Sampler: 63% of the game thread in `sub_820F78C8`, 18.5% in its ring-buffer caller, about 98% of the thread spent waiting. Thread load 1.00 at every frame rate. | One full CPU core used for nothing. |
| B | The CP thread **spins** in `WAIT_REG_MEM` (an earlier BBR patch changed the SDK's sleep into a yield, which on Windows returns at once). | Sampler: 69% of the CP thread in `ZwDelayExecution` via `SwitchToThread`, about 75% of it waiting. Thread load 1.00. | A second full core used for nothing. |
| C | **Every frame was presented twice.** The ImGui drawer is always registered (version label, FPS overlay), so besides the frame itself the UI thread repainted on every display vblank. | Presents: 160/s at 60 FPS, 200/s at 100 FPS, capped at about 203/s with vsync off. | Twice the present/composition work, and the extra paints are what made the UI thread wait (D). |
| D | The **UI thread blocked until the next vblank** before each of those extra paints. It is also the thread that receives keyboard input, so key presses waited too. | Key press to the game window's handler: 12.3 ms on average (should be well under 1 ms). | Higher and uneven input latency, which in a rhythm game is timing noise in the judged hit. |
| E | The vblank **timer** (used for fixed rates the display does not run at, and for vsync off) slept 1 ms at a time and **spun** the last 2 ms of every frame; at Unlimited with vsync off it spun all the time. | GPU VSync thread load 0.15 to 0.26 at 144 to 240 FPS with vsync off, 1.00 at Unlimited with vsync off. | A third core partly or fully busy at high rates. |
| F | At 3x the RTX 4070 Ti runs out of GPU at about 215 FPS. | GPU 3D load 95% at 240 and Unlimited (vsync off); at 1x the same card reaches about 596 FPS. | 240 FPS is not reachable at 3x on this card; it is a GPU limit, not pacing. |
| G | **Other programs' CPU load** takes the game's threads away. The game ran at normal priority, so when every core was busy, each of its many short waits (GPU fences, vblanks, the next frame) could end up queued behind other programs for a whole Windows time slice. | 16 busy background threads: the old build at Display fell to 78 FPS with a 1% low of 24 FPS; at 100 FPS on the timer, old and new code alike fell to 55 FPS. Above-normal priority: 100.0 FPS, 1% low 89. | Large, irregular drops, exactly the "jumps all over the place" picture. |

**What happened in your test** (your log `boom_boom_rocket_069.log`, read
only): at 23:13 you opened the Graphics page, changed settings 12 times in
40 seconds and left Frame Rate on Display. The renderer logs a line every
600 frames, and those lines show 74 and 91 FPS in a 17-second stretch with
no setting change, then 86, 91, 82 and 73 FPS over the last 30 seconds at
Display. So the drop was real, not just the readout.

On an idle PC I could not make the old build do that: with your exact
settings (2560x1440 window, 3x, Show FPS, Display) it held 100.0 FPS on
the title screen (1% low 92), and also in a song in a 1280x720 window.
What did reproduce it was CPU load from other programs (cause G): with
every core busy the old build gave 78 FPS and a 1% low of 24, the same
picture as your log. I can't see what was running on your PC at 23:13, so
this is the most likely explanation, not a proven one. Two smaller things
made it look worse: the FPS readout counted whole frames in a quarter
second, so even a steady 100 jumped between about 96 and 104 (fixed), and
with vsync on, 120 and above ran at the display's 100 Hz (changed the next
morning, section 4, item 9).

## 3. Plume and renderer findings

- **Plume itself is not the bottleneck.** On the title screen the native
  renderer's command processor work (translating the game's ~2,000 draws a
  frame into Plume calls) takes about 2.6 ms of one core per frame, and
  `Present` calls take 0.09 ms. Once the spinning was gone, the CPU side
  only becomes the limit at about 600 FPS on this PC (measured at 1x with
  vsync off, where the command processor thread is busy all the time).
- **Render scale is what limits the highest frame rates.** With vsync off
  and no cap, the title screen runs at about 215 FPS at 3x (GPU 96% busy,
  so about 4.5 ms of GPU time a frame), about 372 FPS at 2x (GPU 99% busy), and about 596 FPS
  at 1x, where the GPU is no longer the limit (88% busy) and the command
  processor thread is (it is busy 99% of the time at that rate). A
  warning about reading GPU load: at 60 FPS the GPU looks almost equally
  busy at 1x and 3x (27% versus 32%), only because the card lowers its
  clocks when lightly loaded. I first misread that as "GPU cost does not
  depend on scale"; the full-load runs above show it does. So: 3x is fine
  up to about 200 FPS on an RTX 4070 Ti, and higher rates need a lower
  scale. Weaker GPUs reach their limit sooner, which is the strongest
  argument for a separate render scale setting (section 12).
- **The Classic renderer** (Xenos emulation) needs far more GPU for the same
  picture: 60.7% GPU at 60 FPS versus 32.3% for Plume, 2.6 GB of VRAM versus
  1.7 GB, and it cannot hold 100 FPS at 3x (93 FPS, 454 frame-time spikes a
  minute at Display). The CPU fixes below help Classic too, but its high
  frame rate limit is the GPU.
- **Direct3D 12 versus Vulkan** (Classic, the only renderer with both; new
  build): Vulkan needs more GPU for the same frames on this NVIDIA card
  (82% GPU at 60 FPS versus 63% on D3D12) and reaches only 76.8 FPS at
  Display versus 94.3 on D3D12. "auto" already picks D3D12 on Windows;
  Vulkan stays the choice for Linux and the Steam Deck. Plume is D3D12
  only.
- **Shader compiles are the start-up freeze and the menu hitches.** The
  native renderer compiles each shader with `D3DCompile` the first time a
  draw needs it, on the command processor thread, so the game waits. I
  first thought the hitches were the game's own loading; timing every
  compile showed otherwise. In one start to a song: 29 shaders compiled
  during start-up, 3.8 seconds in total (single shaders took up to 827 ms),
  which is the whole of the frozen screen before the title; then 2
  shaders (60 ms) at the first menu step, 2 (80 ms) at the next, and 5
  (200 ms) on the way into the song, each a visible hitch at the same
  moment. Pipelines are cheap (under 1.1 ms each). Fix: a disk cache of
  compiled shaders (section 4, item 8). Measured with two starts into the
  same song: the first start compiled 38 shaders as before (the
  3.8-second frozen frame, then hitches of 69 and 88 ms at the two menu
  steps and 63 to 90 ms on the way into the song); the second loaded all
  38 from disk in 0.1 to 0.2 ms each. No frozen frame: the title was
  running at 100 FPS about 2 seconds after the first frame instead of
  4.5, and there was no hitch at the menu steps or the song start. The
  one long frame left (about 290 ms, in both starts) is the game loading
  the song itself.
- **Per-draw CPU cost**: `SharedMemory::RequestRanges` copied every
  single-range request into a new heap vector and sorted it. The native
  renderer makes two or three such requests per draw (index buffer and
  every vertex stream), so that was thousands of allocations a frame. It
  now keeps up to 8 ranges on the stack and skips the sort for one range.
  (upstream rexglue made a similar change, e3ad982).
- Upstream rexglue-sdk has 635 commits since our pin, including a large
  restructuring. It is not a drop-in upgrade, so I did not upgrade. I
  read the relevant ones and adopted their ideas where they fitted:
  WAIT_REG_MEM back-off instead of spinning (ecf5692, 4e4396f), a high
  resolution waitable timer with a short spin tail (0dde5ed), and
  RequestRange without a vector (e3ad982).

## 4. Issues found and fixed

Every fix except the FPS readout has a setting, which can be added as a
line to `boom_boom_rocket.toml` (for example `gpu_wait_sleep = false`) to
switch it back for comparison; all are on by default. None changes what the game sees or how it plays: the
game still waits for exactly the same things, it just stops burning CPU
while it waits, gets the CPU when it needs it, and finds its shaders
ready.

1. **Game thread spin (cause A).** `src/gpu_wait.cpp` hooks the game's D3D
   wait helper `sub_820F78C8`: before each check it sleeps until the GPU
   side makes progress (a new SDK counter, `rex::gpu_progress`, advanced
   by every command-processor write the game could be waiting for, every
   vblank interrupt and every register write), with 1 ms as a backstop,
   and then runs the original check. Setting: `bbr_gpu_wait_sleep`.
2. **Command processor spin (cause B).** `WAIT_REG_MEM` now spins for at
   most 200 µs, then sleeps on the same progress counter. Setting:
   `gpu_wait_sleep`.
3. **Double presents and the blocked UI thread (causes C and D).** The UI
   thread no longer waits for a vblank before painting. UI-only repaints
   are requested by the DXGI vblank thread instead, and only when the game
   has not shown a frame for 50 ms (menus with the game paused, loading),
   because otherwise the game's next frame repaints the UI anyway. Result:
   exactly one present per game frame, and the UI thread is free to handle
   input at once. Setting: `ui_repaint_on_vblank_thread`.
4. **Vblank timer spin (cause E).** The timer path now sleeps on a high
   resolution waitable timer until 0.5 ms before the vblank and only spins
   that last half millisecond; Unlimited with vsync off (a 1000 Hz tick
   whose exact spacing does not matter) no longer spins at all. Setting:
   `vblank_precise_sleep`.
5. **FPS readout.** The overlay counted whole frames in a quarter second,
   so a steady 100 FPS showed values between about 96 and 104. It still
   updates four times a second, but over the last second.
6. **A core burnt while the monitor sleeps.** Found by accident: at 00:42
   your monitor went to sleep (30 minutes after my last test input) and
   Windows replaced it with a 1024x768 virtual display. In that state
   `WaitForVBlank` returns at once, so the thread that waits for vblanks
   to pace UI repaints spun a whole core, and the UI repainted 2,000 to
   6,000 times a second (old build: 3.5 cores in use at 100 FPS). The
   thread now treats a "vblank" that comes back in under 0.5 ms as not a
   vblank and paces those at about 60 a second, and UI-only repaints
   without any vblank source wait about 16 ms instead of being requested
   at once. Measured in that state: CPU 1.44 → 0.42 cores at 100 FPS,
   1.35 → 0.17 cores at Display (which follows the virtual display's
   15 Hz), presents 2,251 → 30 a second. Part of setting
   `ui_repaint_on_vblank_thread`.
7. **Above-normal process priority (cause G).** The game now asks Windows
   for above-normal priority at startup (`src/gpu_wait.cpp`), so other
   programs that keep every core busy no longer take its frames away:
   100 FPS with a 1% low of 89 under full background load, against 55 FPS
   at normal priority (section 6). Setting: `bbr_process_priority`
   (`above_normal` by default, or `normal`). This is the change most
   likely to fix what you saw; it is also the one a player could notice
   elsewhere (Task Manager shows the game as "Above normal"), so say if
   you would rather have it off by default.
8. **Shader disk cache for the native renderer** (`src/native_gpu/
   shader_disk_cache.h`). Every shader compiled is saved under
   `userdata/cache/shaders/native/5841086A/` and loaded on later starts
   instead of being compiled again. Each file holds the shader's source
   too, and a cached shader is used only if the source matches byte for
   byte, so a renderer update can only cause a recompile, never a wrong
   shader. The folder sits inside the one the startup guard already
   clears after a start that did not finish, so a bad file can't keep
   the game from starting. Deleting the folder is always safe. For the
   first song it holds 38 files, 1.1 MB. Result: the start-up freeze
   (3.8 s) and the shader hitches at menus and song starts happen only on
   the first start after an install or update (section 3). The renderer's
   log line every 600 frames now says how many shaders came from the
   cache. Setting: the SDK's existing `store_shaders`, which already
   switches Classic's shader cache on and off.
9. **VSync off above the display's refresh** (added the next morning, at
   your request). With VSync On, choosing a Frame Rate the display can't
   show (120, 180, 240 or Unlimited on your 100 Hz display) used to cap
   the game at 100. Now vsync is off for as long as such a rate is
   chosen: the game runs at that rate on the timer and presents without
   waiting for the display (so it can tear, unless the display has
   G-Sync or FreeSync). Going back to 60, 90 or Display turns vsync back
   on; the VSync setting itself is not changed. The log says
   "GPU VSync: 120 FPS is above the display's refresh, vsync off while
   chosen". Measured at 2560x1440, 3x, FXAA, VSync On: 120 → 120.0 FPS
   (1% low 114.9), 180 → 180.0 (161.1), 240 → 218.6 and Unlimited →
   224.3 (both GPU-bound at 3x), Display → 100.0. Setting:
   `vsync_off_above_display` (`false` brings back the cap).

## 5. Optimisations

- Fixes 1 to 4 and 6 above (CPU: about 2.1 cores down to 0.3 to 0.9
  cores; one present per frame instead of two).
- Above-normal priority (fix 7): steady frame rate under background load.
- Shader disk cache (fix 8): start-up about 2.5 seconds faster after the
  first start, no shader hitches.
- Stack-only range requests in shared memory (per-draw CPU).
- Diagnostics that cost nothing unless switched on: the frame trace
  (`BBR_FRAME_TRACE`), and trace points for key presses, button polls, the
  song clock, renderer frames and GPU waits.

## 6. Before and after measurements

How these were measured: every run starts a fresh copy of the game with
the frame trace on, waits 25 seconds, then measures 30 to 60 seconds.
"Before" is the original build (or, for the A/B runs, the new build with
the four fixes switched off, which runs the old code paths); "after" is
the new build with its defaults. FPS and lows are game frames (the game's
own `VdSwap` calls), never interpolated or duplicated frames. 1% low is
the FPS of the mean of the slowest 1% of frames. CPU is the whole game
process, in cores (1.00 = one core busy all the time). GPU is the 3D
engine load from Windows' counters. Runs were in a 1280x720 window unless
the case says otherwise.

**Title screen, original build → new build** (Plume at 3x unless the
case says Classic; vsync on unless "novsync"):

| Case | FPS | 1% low | 0.1% low | p99 frame ms | Presents/s | CPU cores | GPU % | Game thread ms/frame | CP thread ms/frame |
|---|---|---|---|---|---|---|---|---|---|
| native-60 | 60.0 → 60.0 | 58.2 → 58.8 | 58.0 → 58.5 | 17.15 → 16.97 | 160.0 → 60.0 | 2.13 → 0.29 | 32.3 → 32.4 | 16.66 → 0.75 | 16.62 → 2.68 |
| native-90 | 90.0 → 90.0 | 86.2 → 87.0 | 85.0 → 85.7 | 11.52 → 11.43 | 190.0 → 90.0 | 2.18 → 0.44 | 38.8 → 39.4 | 11.09 → 0.74 | 11.08 → 2.66 |
| native-display | 100.0 → 100.0 | 94.4 → 94.4 | 90.0 → 88.3 | 10.44 → 10.41 | 199.9 → 100.0 | 2.10 → 0.45 | 43.7 → 43.8 | 9.98 → 0.69 | 9.95 → 2.60 |
| native-120 | 100.0 → 100.0 | 95.2 → 94.1 | 92.1 → 91.6 | 10.35 → 10.46 | 199.7 → 100.0 | 2.14 → 0.45 | 43.3 → 43.5 | 9.99 → 0.71 | 9.94 → 2.67 |
| native-144 | 100.0 → 100.0 | 96.0 → 93.1 | 94.2 → 85.4 | 10.33 → 10.49 | 199.8 → 100.0 | 2.10 → 0.44 | 43.4 → 43.6 | 9.99 → 0.71 | 9.95 → 2.70 |
| native-unlimited | 100.0 → 100.0 | 93.9 → 95.0 | 87.3 → 90.8 | 10.40 → 10.41 | 199.8 → 100.0 | 2.12 → 0.41 | 43.3 → 43.9 | 9.98 → 0.70 | 9.94 → 2.60 |
| native-120-novsync | 120.0 → 120.0 | 115.3 → 114.9 | 112.8 → 111.0 | 8.54 → 8.65 | 202.9 → 120.0 | 2.23 → 0.53 | 51.7 → 52.2 | 8.32 → 0.70 | 8.32 → 2.65 |
| native-144-novsync | 144.0 → 144.0 | 136.4 → 137.1 | 125.8 → 136.3 | 7.15 → 7.28 | 203.3 → 144.0 | 2.36 → 0.54 | 62.0 → 62.7 | 6.93 → 0.70 | 6.92 → 2.60 |
| native-165-novsync | 165.0 → 165.0 | 154.6 → 153.2 | 146.7 → 139.4 | 6.34 → 6.39 | 203.5 → 165.0 | 2.26 → 0.73 | 71.1 → 71.8 | 6.05 → 0.68 | 6.05 → 2.56 |
| native-180-novsync | 180.0 → 180.0 | 168.5 → 165.0 | 163.9 → 158.7 | 5.81 → 5.93 | 204.1 → 180.0 | 2.28 → 0.71 | 77.4 → 78.3 | 5.55 → 0.66 | 5.54 → 2.50 |
| native-240-novsync | 215.3 → 214.5 | 184.1 → 182.6 | 159.1 → 169.0 | 5.23 → 5.34 | 202.8 → 214.5 | 1.96 → 0.85 | 95.5 → 95.7 | 4.63 → 0.74 | 2.67 → 2.53 |
| native-unl-novsync | 215.6 → 214.0 | 181.4 → 183.9 | 160.7 → 174.8 | 5.23 → 5.32 | 203.4 → 214.0 | 2.66 → 0.92 | 95.7 → 95.7 | 4.63 → 0.74 | 2.61 → 2.73 |
| native-60-fps | 60.0 → 60.0 | 58.6 → 58.6 | 57.9 → 57.2 | 16.88 → 16.96 | 160.0 → 60.0 | 2.17 → 0.43 | 33.0 → 32.1 | 16.65 → 0.76 | 16.62 → 2.61 |
| native-display-fps | 100.0 → 100.0 | 95.2 → 94.2 | 89.0 → 90.5 | 10.36 → 10.44 | 199.7 → 100.0 | 2.17 → 0.43 | 43.4 → 43.6 | 9.98 → 0.70 | 9.94 → 2.60 |
| native-60-scale1 | 60.0 → 60.0 | 59.1 → 58.8 | 58.5 → 58.6 | 16.81 → 16.97 | 160.0 → 60.0 | 2.17 → 0.38 | 26.7 → 27.6 | 16.64 → 0.75 | 16.57 → 2.75 |
| classic-60 | 60.0 → 60.0 | 55.6 → 58.7 | 53.2 → 58.3 | 17.76 → 16.99 | 159.7 → 60.0 | 2.23 → 0.38 | 60.7 → 62.8 | 16.64 → 0.73 | 16.62 → 3.03 |
| classic-display | 93.3 → 96.1 | 52.7 → 83.2 | 49.9 → 81.9 | 18.50 → 11.89 | 128.8 → 96.1 | 1.45 → 0.50 | 88.3 → 96.4 | 10.71 → 0.71 | 3.74 → 3.60 |
| classic-144-novsync | 92.5 → 96.0 | 78.2 → 82.7 | 73.8 → 81.5 | 12.56 → 12.01 | 138.7 → 96.0 | 1.65 → 0.53 | 93.7 → 98.1 | 10.80 → 0.72 | 3.68 → 3.55 |
| classic-unl-novsync | 92.6 → 96.1 | 79.3 → 83.4 | 71.1 → 82.5 | 12.33 → 11.90 | 138.9 → 96.1 | 2.45 → 0.50 | 94.1 → 98.3 | 10.79 → 0.69 | 3.72 → 3.62 |

What the table shows:

- **CPU**: about 2.1 cores → 0.3 to 0.9 cores in every case. The game
  thread's time per frame dropped from the whole frame (it was spinning)
  to about 0.7 ms, and the command processor's from the whole frame to
  about 2.6 ms (its real work).
- **Presents**: two per frame (capped at about 203/s) → exactly one per
  game frame.
- **Frame rate and lows on Plume**: unchanged within run-to-run noise.
  The old build was already holding these rates on an idle PC; the gain
  is the headroom (next section) and the input latency (section 8).
- **Classic**: at Display the old build could not hold 100 FPS (93.3 FPS,
  1% low 52.7, 454 spikes a minute); the new one runs 96.1 FPS with a 1%
  low of 83.2 and no spikes. Classic is still GPU-bound at 3x (96 to 98%
  GPU), so it cannot reach 100 at 3x on this card.
- **Memory**: unchanged (working set about 635 MB, VRAM about 1.7 GB on
  Plume, 2.7 GB on Classic).

**Under background CPU load** (your 2560x1440 window, Display, Show FPS):

| Background load | Build and settings | Pacing | FPS | 1% low | 0.1% low | Game CPU, cores |
|---|---|---|---|---|---|---|
| none | old | Display, 100 Hz | 100.0 | 92.2 | 85.2 | 2.17 |
| none | new | Display, 100 Hz | 100.0 | 93.5 | 85.0 | 0.37 |
| 16 threads | old | Display, 100 Hz | 78.2 | 24.0 | 10.8 | 1.30 |
| 16 threads | spinning waits, new presenter, normal priority | timer, 100 | 55.0 | 21.8 | 7.6 | 1.21 |
| 16 threads | new, normal priority | timer, 100 | 55.0 | 17.5 | 7.5 | 0.28 |
| 16 threads | **new, above-normal priority (the new default)** | timer, 100 | **100.0** | **89.1** | **86.4** | 0.45 |
| 8 threads | new, normal priority | timer, 100 | 100.0 | 96.1 | 94.9 | 1.54 * |
| 8 threads | new, above-normal priority | timer, 100 | 100.0 | 95.4 | 90.0 | 0.41 |

"16 threads" is 16 busy loops at normal priority on this 16-thread CPU
(every core busy, as during a compile or a shader cache build); "8
threads" leaves half the CPU free. Your monitor went to sleep during the
new build's Display run under load, so the later rows are paced by the
vblank timer at 100 FPS with vsync off instead (with no monitor, Display
follows Windows' virtual display at 15 Hz). (*) includes a thread
spinning a core because the monitor was asleep, which item 6 in section 4
then fixed.

What this shows: with every core busy, sleeping instead of spinning
neither helps nor hurts (55 FPS either way); what decides it is priority.
Above normal, the game holds 100 FPS under full load, and with half the
CPU free it makes no difference. Because the game's threads now sleep
while they wait (under half a core in total), running above normal takes
very little from other programs. It is a setting: `bbr_process_priority =
"normal"` turns it off.

**In a song** (gameplay A/B, same build with the fixes off → on): see
section 7 for frame rates and section 8 for input and the song clock.

## 7. High frame rate results

Kinds of frames, as asked: in this port the game **simulates** one step
per frame it draws (there is no separate fixed-rate simulation), every
game frame is **rendered** once by the command processor, nothing is
**interpolated**, and every rendered frame is **presented** once (before
the fix, every frame was presented twice, the second time as a copy with
only the overlay redrawn). So the FPS figures below are real game frames,
and the game logic speed is checked separately (section 8: song clock and
judging).

Title screen, new build, Plume at 3x, your 100 Hz display:

| Setting | Game FPS | 1% low | 0.1% low | Notes |
|---|---|---|---|---|
| 60 | 60.0 | 58.8 | 58.5 | |
| 90 | 90.0 | 87.0 | 85.7 | timer-paced (the display is 100 Hz) |
| 100 = Display | 100.0 | 94.4 | 88.3 | paced by the display |
| 120, 144, Unlimited with vsync on (overnight) | 100.0 | 93 to 95 | 85 to 92 | capped at the display's 100 Hz; since item 9 they run as with vsync off |
| 120, vsync off | 120.0 | 114.9 | 111.0 | |
| 144, vsync off | 144.0 | 137.1 | 136.3 | |
| 165, vsync off | 165.0 | 153.2 | 139.4 | |
| 180, vsync off | 180.0 | 165.0 | 158.7 | |
| 240, vsync off | 214.5 | 182.6 | 169.0 | GPU-bound at 3x (96% GPU) |
| Unlimited, vsync off | 214.0 at 3x, 372 at 2x, 596 at 1x | | | GPU-bound at 3x and 2x; CPU-bound at 1x |

Every rate from 60 to 180 is held exactly (the average is the target to
0.1 FPS) with the old build and the new one; the lows differ by run-to-run
noise except at 165 and 180 with vsync off, where the new vblank timer
costs about 2% on the 1% low (164.7 versus 168.3 FPS at 180 with only the
timer switched back, frame times 6.07 versus 5.94 ms in the worst 1% of
frames). That timer is what saves 0.2 cores at those rates; switching it
off (`vblank_precise_sleep = false`) brings back the old behaviour.

Why "120" showed 100 for you: with vsync on, the game cannot show more
frames than the display refreshes, so the overnight build ran 120 and
above at 100 on your display. At your request it now turns vsync off
while such a rate is chosen (section 4, item 9), with the usual tearing
unless the display has G-Sync or FreeSync.

**In songs** (first song on Easy, W pressed at random 180 to 420 ms
apart; same build with the fixes off → on; vsync off and paced by the
vblank timer, because your monitor was asleep by then). "In song" is the
stretch of normal playback, about 11 seconds before the random presses
fail the song; the rest of the minute is the fail screen.

| Rate | FPS in song | 1% low in song | Worst frame in song, ms | CPU cores (whole minute) | Presents/s |
|---|---|---|---|---|---|
| 60 | 60.0 → 60.0 | 58.6 → 58.3 | 17.13 → 17.47 | 4.15 → 0.23 | 7,869 → 60 |
| 100 | 100.0 → 100.0 | 95.8 → 96.4 | 10.53 → 10.42 | 4.04 → 0.37 | 5,630 → 100 |
| 120 | 120.0 → 120.0 | 114.5 → 115.1 | 8.88 → 8.83 | 3.95 → 0.33 | 4,828 → 120 |
| 144 | 144.0 → 144.0 | 135.9 → 137.3 | 7.47 → 7.39 | 3.83 → 0.59 | 4,286 → 144 |
| 240 | 208.8 → 212.6 | 180.2 → 177.7 | 5.91 → 6.58 | 2.97 → 0.81 | 694 → 233 |

Every rate up to 144 is held exactly in songs, before and after. 240 is
GPU-bound at 3x (98 to 99.6% GPU), as on the title screen. The "before"
CPU and present figures here are inflated by the monitor being asleep
(item 6 in section 4: the old presenter repainted thousands of times a
second in that state); with a monitor on, the old build used about 2.1
cores (section 6).

## 8. Audio and input findings

**Keyboard latency (biggest gameplay-relevant win).** Measured in a song at
Display (100 Hz) with 136 synthetic presses of W (the Up button) at random
180 to 420 ms intervals, same build, fixes off versus on:

| Key press to... | Before | After |
|---|---|---|
| the game window's key handler | 12.29 ms | 0.25 ms |
| the game reading the button (what judging uses) | 19.76 ms avg, p95 28.07, stdev 5.52 | 5.34 ms avg, p95 9.71, stdev 2.79 |
| the first presented frame that can show it | 29.93 ms | 15.51 ms |

The remaining 5.3 ms is simply waiting for the game's next input poll
(half a frame on average at 100 FPS, so less at higher rates). Before the
fix the UI thread, which receives Windows keyboard messages, sat blocked
waiting for vblanks, which added 12 ms on average and up to two frames of
random delay to every key press. For judging this mattered twice over: the
press registered about 14 ms later than it should, and the delay varied by
up to ±10 ms from press to press, which is noise added to every hit.

Controllers were not affected the same way: the SDK patch from earlier work
already reads pads on their own 1 ms thread.

**Calibration note.** Because presses now register about 14 ms sooner, a
Timing Offset that someone tuned on an older build to compensate for this
lag may now be about one step (10 ms) off. At the default offset of 0 the
new behaviour is closer to the console, where pad input had no such delay.

**Judging and frame rate.** `src/judge_span.cpp` already judges presses
above 60 FPS with the span the game uses at 60, so faster frame rates do
not move hits later or shrink the Perfect window (see that file). Nothing
in this audit changes that.

**Key latency at higher frame rates** (in songs, timer-paced, monitor
asleep): the wait for the game's next input poll is about half a frame,
so it shrinks as the rate goes up: 9.3 ms at 60, 5.3 at 100, 4.1 at 120,
3.4 at 144 and 2.5 at 240 FPS (new build). With the monitor asleep the
old presenter's vblank wait returned at once, so in these runs the old
build lost only 1 to 2.5 ms in the window handler instead of 12; the
display-on test above is the one that shows the real difference.

**Song clock and audio drift.** The song clock hook (`src/song_clock.cpp`)
records, every frame, the raw audio position the game reads and the
smoothed position it hands the game. Over the clean part of each song at
60, 100, 120, 144 and 240 FPS, fixes off and on:

- **Song speed** against the PC clock: 0.99993 to 0.99996 in all ten runs.
  The music plays at the same speed at every frame rate (the 0.005%
  difference from 1 is the sound device's crystal, the same in every
  run), so 120 or 240 FPS does not make the song or the arrows run fast
  or slow.
- **No drift**: the smoothed clock is steered towards the real audio
  position with a 0.5 s time constant. The average gap between the two
  moved by 1.1 to 1.8 ms between the first and last third of each
  stretch, less than one 5 ms audio step, and the same with the fixes
  off and on. (The stretches are only 11 seconds because the synthetic
  presses fail the song; a whole song is on the list in section 15.)
- **Smoothness**: how far each frame's song-clock step differs from the
  real time that passed (what makes arrows judder): 0.04 to 0.17 ms
  (standard deviation) for the smoothed clock against 1.8 to 5.2 ms for
  the raw audio position, at every rate.
- **The fixes change none of this**: the old and new figures match to
  within a few hundredths of a millisecond at each rate.

Audio was not touched by any change tonight, and no log has an audio
warning or error.

## 9. Gameplay and stability results

- **82 measured runs** tonight, each a fresh start of the game: title
  screen and songs; the original and new builds; Plume and Classic;
  Direct3D 12 and Vulkan; 60 FPS to Unlimited, vsync on and off; with
  and without full background CPU load. No crash, no hang and no error
  in any log. The only warnings were Vulkan's usual start-up notes and
  the startup guard doing its job after a run of mine that ended before
  the title (it cleared the shader cache and used Classic for one start,
  as designed).
- **Memory**: in every one-minute song run the game's private memory
  was the same at the end as at the start (within 1 MB; about 2.5 GB
  private, 1.17 GB working set, 1.7 GB VRAM on Plume).
- **10-minute session** (one start, the first song and then its fail
  screen, 100 FPS with vsync off, new defaults, 1,753 key presses):
  100.0 FPS, 1% low 95.9, 0.1% low 94.3; the slowest of 59,999 frames
  took 11.1 ms. CPU 0.37 cores. Private memory 2,502 MB in the first minute and
  2,500 MB in the last, working set at most 1,163 MB, so nothing grows.
  Key press to game poll stayed at 5.1 ms on average. No crash, no
  warning. The shader cache supplied all 38 shaders.
- **Gameplay**: no game code or data that decides what happens in a song
  was changed. The fixes change how the PC side waits (sleeping instead
  of spinning), not what it waits for, and the measurements agree: frame
  rates, frame-time spread and the song clock are the same with the
  fixes off and on (sections 6 to 8), and judging above 60 FPS still goes
  through `src/judge_span.cpp` unchanged.
- **Not covered automatically**: whole songs (the synthetic presses fail
  the song after about 13 seconds), results and unlock screens, local
  multiplayer, controllers, fullscreen. They are on the list in
  section 15.

## 10. Remaining bugs and risks

Risks of the new code, and how they were checked:

- **A missed wake-up would slow the game down by up to 1 ms per wait.** If
  something the game waits for changed without advancing the progress
  counter, the game would only notice at the 1 ms backstop. Checked: the
  delay from each vblank to the game's next swap is unchanged (median
  0.77 ms before and after at 100 FPS, p99 1.0 ms both), so the waits that
  pace frames wake at once. The backstop fires during long legitimate waits
  (the GPU holding a swap for the vblank), which is expected.
- **Slightly more frame-time jitter at very high rates with vsync off.**
  A thread that sleeps wakes a few tens of microseconds later than one that
  spins. At 165 and 180 FPS the frame-time standard deviation went from
  0.07 to 0.12 ms and the 0.1% low moved by about 3 to 5%; at other rates
  the lows moved both ways within run-to-run noise. Each fix can be turned
  off in the TOML if anyone prefers the old behaviour (section 4).
- **Windows timer resolution.** The 1 ms backstops rely on the 1 ms timer
  resolution SDL requests. Windows 11 may ignore that request for a
  minimised window, so the backstop could stretch to 15.6 ms there; since
  the waits that matter wake on progress, not on the backstop, this should
  not be visible, but it has not been tested minimised.
- **Wine/Proton and Linux.** Nothing was tested off Windows. The new sleep
  uses `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` and falls back to the old
  sleep/yield pattern if Windows or Wine refuses it; the other changes are
  plain C++ (mutex, condition variable). The UI repaint change only applies
  on Windows, where DXGI vblank waits exist.

- **Above-normal priority.** A game at above-normal priority wins the CPU
  over normal programs. Because its threads now sleep while they wait, it
  uses under half a core at 100 FPS, so it takes little from anything
  else; a game that still spun (the old build) would have been a problem
  at this priority, which is why it comes with the spin fixes and not
  before. It is one setting to turn off.
- **Shader disk cache.** A damaged or stale file can only cause a
  recompile (size, version and the whole shader source are checked), and
  the startup guard deletes the folder after a start that did not get to
  the title. The folder is never pruned: a renderer update that changes
  the generated shaders leaves the old files behind (about 1 MB per full
  set). Writing a file costs well under a millisecond next to the
  10 to 800 ms compile it saves.
- **Tested with the monitor asleep only**: the round of fixes made after
  00:42 (item 6 and 7 in section 4, and the shader cache) was measured
  with your monitor asleep, so with a real display it has only been
  checked by reading the code: with a working vblank the repaint pacing
  in item 6 never triggers, and the rest does not depend on the display.

Bugs or rough edges seen but not fixed:

- **First start after an update still compiles shaders**: the same
  freeze of about 4 seconds before the title and hitches of 50 to 200 ms
  at the first menu steps and the way into the first song, once. Compiling
  in the background (skipping the draws that need the shader for a frame
  or two) would remove that too, but changes what is drawn, so it was left
  for later.
- **With the monitor asleep, Display follows Windows' 15 Hz virtual
  display**, so a game left running at Display while the screen is off
  runs at 15 FPS until the monitor wakes. That is Windows behaviour and
  harmless: the game speeds back up when the monitor wakes.

## 11. Rejected or deferred experiments

- **Upgrading the SDK to upstream HEAD**: rejected for now. 635 commits
  including a large restructuring; our 31 patched files would need porting
  and the whole game re-testing. The ideas that mattered were adopted
  instead (section 3).
- **Presenting a frame as soon as the game submits it** instead of at the
  next vblank: deferred. The game's D3D asks the GPU to hold each swap for
  the vblank after it was submitted (like the console), and the PC then
  waits for its own next vblank to show it, so a frame reaches the screen
  about one refresh later than it could. Skipping the hold would cut about
  one frame of input-to-screen latency (10 ms at 100 Hz), but it changes
  console behaviour the game may rely on for pacing, so it needs its own
  careful test, not an overnight change.
- **Frame interpolation or uncapping**: not used, as asked. Every frame
  counted here is a real game frame.
- **A longer spin before each timed vblank** to win back the small loss in
  lows at 165 and 180 FPS with vsync off: not done. At 180 FPS with only
  the timer switched back, the 1% low was 168.3 FPS versus 164.7 with the
  new timer (vblank spacing spread 0.035 versus 0.073 ms), and the old
  timer cost 0.19 more cores. Spinning 1 ms instead of 0.5 ms would cost
  about as much CPU as the old timer for a difference of about 0.1 ms in
  the slowest 1% of frames, which nobody can see. The setting
  `vblank_precise_sleep = false` brings back the old timer for anyone who
  wants it.

## 12. Suggested features

- **Profile the GPU at 3x** with PIX or Nsight (needs an admin install) to
  see which passes cost the most at high resolution; that is what limits
  240 FPS at 3x. Not done tonight: no admin rights, and a GPU capture
  needs the game in the foreground for a while.
- **Low-latency present mode** (see section 11): an option, off by default,
  after testing that the game's pacing does not depend on the hold.
- **Frame-time readout**: let Show FPS also show the frame time and a 1%
  low, which makes "the FPS jumps around" reports measurable.
- **Render scale separate from window resolution** (from the earlier
  performance notes): the 1440p preset renders at 3x here; on weaker GPUs
  a separate quality row would help more than any CPU change.
- **Steam Deck / Proton test pass**: the CPU savings matter most there
  (4 cores, battery), and the new sleeps have a fallback for Wine.
- **Re-check Timing Offset guidance** after the input fix (section 8).

## 13. Modified files and local commits

Branch `claude/overnight-audit` in the worktree
`out/worktrees/overnight-audit`, based on your `claude/test-native-plus-hover`
(4be7333). Not pushed, not merged.

| Commit | What |
|---|---|
| 18d08d5 | Audit tools: frame benchmarks, gameplay A/B, key latency probe, stack sampler, SDK patch capture |
| 3daebb0 | Stop spinning while waiting for the GPU; one present per frame; faster key input |
| 05c7e69 | Audit tools: song clock analysis, before/after tables, compile timing |
| 2eb4fcb | Pace UI repaints when there is no real vblank; above-normal process priority |
| a754173 | Native renderer: keep compiled shaders on disk; song clock analysis split |
| c8fd6d6 | This report |
| (morning) | VSync off above the display's refresh (section 4, item 9) |

Game code changed:

- `src/gpu_wait.cpp` (new): the hook on the game's GPU wait helper, the
  process priority setting.
- `src/boom_boom_rocket_app.h`, `CMakeLists.txt`: wiring for the above.
- `src/native_gpu/shader_disk_cache.h` (new),
  `src/native_gpu/plugin/native_command_processor.cpp/.h`: the shader disk
  cache.
- `src/native_gpu/native_renderer.cpp`, `src/native_gpu/plugin/native_present_d3d12.cpp`,
  `src/song_clock.cpp`, `src/keyboard_driver.h`: trace points only (off
  unless `BBR_FRAME_TRACE` is set) and shader compile timing.
- `HANDOFF.md`: one line.

SDK changes, all in `patches/sdk.json` (regenerated with
`tools/Update-SdkPatches.ps1`, which applies every record again to check
it, so a fresh SDK checkout at the pinned commit plus the patch file gives
exactly the SDK that was tested):

- `src/graphics/command_processor.cpp`: `WAIT_REG_MEM` spins at most
  200 µs, then sleeps on `rex::gpu_progress`.
- `src/graphics/graphics_system.cpp`: high resolution vblank timer with a
  0.5 ms spin tail; progress counter advanced on each vblank.
- `src/ui/presenter.cpp`, `include/rex/ui/presenter.h`: UI repaints moved
  to the DXGI vblank thread, misfiring vblanks paced.
- `src/ui/rex_app.cpp`: FPS readout over the last second.
- `src/graphics/shared_memory.cpp`: range requests without a heap vector.
- `include/rex/system/interfaces/graphics.h`,
  `src/kernel/xboxkrnl/xboxkrnl_video.cpp`,
  `src/ui/d3d12/d3d12_presenter.cpp`: the progress counter, the frame
  trace and its trace points (off unless `BBR_FRAME_TRACE` is set).

Tools added under `tools/` (section 14).

## 14. Tools installed or built

Nothing was installed system-wide. The PC has no admin rights for this
session, so PresentMon and Windows Performance Recorder could not be used.
Instead I built small tools that need no rights; all of them are in the repo:

- **Frame trace** (`BBR_FRAME_TRACE=<file>`): SDK and game hooks record guest
  swaps, CP swaps, vblanks, presents, renderer frames, blocking waits and
  key/button events with QueryPerformanceCounter times and per-thread CPU
  cycles. Off unless the environment variable is set.
  `tools/Analyze-FrameTrace.py` summarises it (FPS, 1%/0.1% lows, frame-time
  spread, thread busy time, present rate, vblank pacing, waits).
- **Stack sampler** (`tools/sampler/sampler.cpp`): suspends a thread at a
  fixed rate, walks its stack with DbgHelp and reports exclusive/inclusive
  hot spots. Used with debug-info builds (`tools/Run-Profile.ps1`).
- **Key latency probe** (`tools/keylat/keylat.cpp`) and
  `tools/Analyze-KeyLatency.py`: presses a key with SendInput at random
  intervals and matches each press against the trace (window handler, game
  poll, swap, present).
- **Benchmarks**: `Run-FrameBench.ps1` / `Run-FrameMatrix.ps1` (title screen,
  background, no input), `Run-SongBench.ps1` / `Run-GameplayAB.ps1` (start a
  song with synthetic keys, A/B the fixes on one build, with key latency).
  The gameplay scripts only start when the PC has had no input for 10
  minutes and stop the moment the mouse moves or the game loses focus.
- **`tools/Update-SdkPatches.ps1`**: turns a patched SDK copy back into
  `patches/sdk.json`, verifying every record by applying it again.
- **`tools/Analyze-SongClock.py`**: song speed, drift and per-frame
  smoothness from the song clock trace points.
- **`tools/Burn-Cpu.py`**: background CPU load (N busy processes for S
  seconds) for the load tests in section 6.
- A clone of upstream rexglue-sdk (`out/audit/upstream-sdk`) for reading
  the 635 commits since our pin (read only).

## 15. Manual testing for you

Things I could not test from here, in rough order of importance:

1. **Play a few songs at your usual settings** (1440p window, Display,
   Show FPS) with the new build and say whether it feels as good or better,
   in particular hit timing. If hits now feel early, try Timing Offset one
   step later and tell me (section 8). Your monitor slept from 00:42, so
   after that I could only test songs on the timer (vsync off); songs at
   Display with vsync were last tested before the later fixes.
2. **Repeat your 23:13 test**: Graphics page, Frame Rate on Display, with
   whatever you normally have open. The FPS should stay at 100. If it
   still drops, open Task Manager at that moment and note what else is
   using the CPU.
3. **Start-up time**: the dev build already has the first song's shaders
   cached from my runs, so it should reach the title about 2.5 seconds
   sooner than before, and the menu steps and the way into that song
   should not hitch. Other songs and modes compile their new shaders
   once, then are cached too. To see a first start again, delete
   `resources\userdata\cache\shaders`.
4. **A controller**: menus and a song. Pads were not touched by the fixes,
   but they share the presenter changes.
5. **Fullscreen**, if you use it, and alt-tabbing in and out during a song
   (not tested tonight).
6. **Minimise the game during a song** and restore it: the game should
   carry on normally (section 10, timer resolution).
7. **A high refresh or VRR display**, if you have one: 120/144/165 with
   vsync on, and any rate with vsync off on G-Sync/FreeSync.
8. **A whole song, and local multiplayer**: my automated runs press only
   one button at random, so the song fails after about 13 seconds and the
   rest of each run is the fail screen (section 9).
9. Optional: set any of the settings in section 4 back (`false`, or
   `bbr_process_priority = "normal"`) to get the old behaviour if
   something seems off, and tell me which one fixed it.

## 16. Release readiness

**Ready for your testing, not yet for a release.** The changes are small,
each is measured, each can be switched off, and nothing tonight crashed
or regressed beyond run-to-run noise (the one measured cost is about 2%
on the 1% low at 165 and 180 FPS with vsync off, section 7). Before a
release I would want:

1. Your pass through section 15, especially items 1 to 3 with the
   monitor on: the last round of fixes (repaint pacing, priority, shader
   cache) has not run with a real display yet.
2. A decision on above-normal priority by default (section 4, item 7).
3. The branch merged the usual way. It sits on top of
   `claude/test-native-plus-hover` (19 commits that are not in `main`,
   including the Plume renderer), so it belongs after that branch. The
   seven audit commits are separate; the spin, present, input and
   priority fixes do not depend on the native renderer, the shader
   cache does. The version number was not changed.

The SDK side is reproducible: `patches/sdk.json` holds every SDK change,
checked by applying it again to a clean copy of the pinned SDK.

## 17. Completion status

Finished at about 01:40 on 8 December; the PC was then shut down with
`shutdown /s /t 60` (not forced).

**Done**: profiling and root causes (sections 2 and 3), the fixes and the
shader cache (section 4), before and after at every frame rate asked for
on the title screen and in songs (sections 6 and 7), input latency, song
clock and drift (section 8), stability and a 10-minute session (section
9), this report.

**Left to do**, in order of value:

1. Your display-on checks in section 15 (the monitor slept from 00:42).
2. Fullscreen, controllers, whole songs and multiplayer by hand.
3. GPU profile at 3x with PIX or Nsight (needs an install with admin
   rights), the low-latency present option and background shader
   compiles (sections 11 and 12).
4. Linux and Steam Deck runs of the new waits.

**Where things are**:

- Code: branch `claude/overnight-audit` in `out/worktrees/overnight-audit`,
  seven local commits, nothing pushed or merged; `main`, your other
  branches and worktrees, your install and its saves were not changed
  (your log was only read).
- Dev build: `out/audit/game-fix2` (run `resources\boom_boom_rocket.exe`),
  set to your usual settings: 2560x1440 window, Plume at 3x, Display,
  vsync on, Show FPS. Its save and settings are its own, separate from
  your install. Built from the branch head; a final incremental build of
  the SDK and the game had nothing left to do and the deployed files are
  identical to the build output.
- The original build used for "before" is `out/audit/game`, the
  round-three binaries without the shader cache are in `out/audit/bin-fix3`,
  every run's trace, log and summary is in `out/audit/results`, and the
  patched SDK is `out/audit/rexglue-sdk` (built in `out/audit/sdk-build`,
  installed to `out/audit/sdk-install`).
