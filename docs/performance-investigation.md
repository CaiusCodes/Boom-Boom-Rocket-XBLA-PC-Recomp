# Performance, aspect ratio and renderer investigation

November 2026. Static analysis of this repository and the pinned ReXGlue SDK
(`3eb9b511`, with `patches/sdk.json` applied). This was done without game
assets, so nothing here has been measured in-game. Each item says what was
verified and what still needs a Windows build with the private package.

## Ranked findings

| # | Finding | Impact | Effort | Status |
|---|---|---|---|---|
| 1 | Recompiled game code is built without the CPU level the SDK already requires | High (CPU) | Trivial | **Done in this branch** |
| 2 | The "1080p" option renders at 2560x1440 internally (scale 2) | High (GPU) on weak GPUs | Small | Proposed |
| 3 | Host presents with sync interval 0 against a 60 Hz software vblank timer | Medium (frame pacing, tearing) | Medium | Tearing fix done locally; vblank sync proposed |
| 4 | 4:3 video modes were reported to the game as widescreen | Enables a 4:3 option | Trivial | **Done in this branch** (needs a test) |
| 5 | Memexport readback is on by default and can stall CPU on GPU | Unknown, possibly high | Config only | Measure first |
| 6 | Guest critical-section spin loop has no `pause` | Low | Trivial (SDK patch) | Done locally (untested) |
| 7 | BBR's FPSCR patch rewrites MXCSR on every `mffs` | Low | Small | Done locally (untested) |
| 8 | Plume renderer port | High benefit, very high cost | Months | Not recommended now |

### 1. Game code CPU level (done)

The SDK builds `rexruntime.dll` and `rexgpu-xenos.dll` with
`-march=x86-64-v3` (`tools/Build-Sdk.ps1`), so the game already needs an
AVX2/FMA/BMI2/MOVBE CPU. The game executable, which holds all the recompiled
PowerPC code, only got `-O3 -msse4.1` (CMake Release defaults plus
`rexglue_apply_target_settings`). Clang 18 output for the exact codegen
patterns (`init_h.inja` memory macros, `floating_point.cpp` builders):

- **`fmadd`/`fmsub`/`fnmadd`/`fnmsub` and their single-precision forms** are
  emitted as `std::fma`. Without `-mfma` that compiles to a `call fma` into the
  CRT, with a stack frame and spills, on every instruction. With x86-64-v3 it
  becomes one `vfmadd213sd`. Game math (transforms, particles, audio) uses these
  a lot, so this is the largest single CPU win found.
- **Every guest load/store** (`REX_LOAD_U32`, `REX_STORE_U32`, etc.) is a
  volatile access plus `bswap`. With MOVBE these fuse into `movbe`.
- `cntlzw` becomes `lzcnt` instead of `bsr`+`xor`, and `rlwinm` rotates
  become `rorx`. VMX128 code through SIMDe gets VEX three-operand forms.

`-ffp-contract=off` is added alongside so the compiler never fuses a separate
multiply and add. Results stay bit-identical: hardware FMA and the CRT `fma()`
are both correctly rounded, and nothing else changes rounding. The CPU
requirement does not change, because the SDK DLLs already need x86-64-v3.
`BBR_HOST_ISA` (CMake cache) can be set empty to restore the old flags.

**Superseded (2026-12):** the AVX2 requirement locked out Pentium/Celeron and
pre-Haswell CPUs (0xC0000142 at launch), so the game, the Plume plugin and the
whole SDK are now built at `x86-64-v2` (`BBR_X86_MARCH`, `Build-Sdk.ps1
-March`). FMA/MOVBE/LZCNT are no longer used; the GoldenEye port measured about
7-12% more CPU time from the same change and still held 60 fps.

**Still needed:** a Windows Release build, then a title-screen smoke test and a
song played through. A useful number to compare is the F4/Show FPS readout or
CPU time of the main guest thread in the same song, before and after.

Not done: `-fno-strict-aliasing` is not applied to the game target, although the
SDK uses it for its own code. The current game build has worked without it, so
it was left alone. It is worth adding if a codegen-related miscompile ever shows
up. LTO is possible, but it would make the already long link much slower.

### 2. Internal render resolution (proposed)

The in-game Resolution row calls `BBR_SetPcResolution(w, h, scale)` with
720p→1, **1080p→2**, 1440p→2 and 4K→3 (see `patches/generated.json`,
`recomp.2`). `resolution_scale` multiplies the game's 1280x720 render targets,
so 1080p renders 2560x1440 and is downsampled. That is 1.78x the pixels of a
native 1080p frame (4x the pixels of 720p, plus a resample). The image is
sharper, but it is the most expensive choice for the most common monitor.

Integer scales only allow 720p, 1440p and 2160p internally, so options are:

- Add a separate "Render quality" row (1x / 2x / 3x) and let the window
  resolution be independent. This is the clean fix. It needs a new
  `generated.json` hook next to the existing Resolution row, plus a new label in
  the import-time `PatchLabels` (bump `AssetPatchVersion`).
- Cheaper: keep the rows, but read `resolution_scale` from the TOML if the user
  set it, rather than overwriting it from the preset. Users with weak GPUs can
  then set `resolution_scale = 1` by hand.

### 3. Frame pacing and vsync

- The guest's vblank interrupt comes from a software timer thread
  (`GraphicsSystem` "GPU VSync" worker). It sleeps 1 ms and fires at
  `video_mode_refresh_rate` (60 Hz). SDL3 already calls `timeBeginPeriod(1)` at
  init, so this timer is accurate to about 1 ms. Coarse 15.6 ms Windows timer
  resolution was checked and ruled out.
- The D3D12 presenter always calls `Present(0, ALLOW_TEARING)`. The menu's
  VSync switch only changes the guest's vblank rate (60 Hz versus 1000 Hz). It
  never syncs the swap chain. On a 60 Hz monitor the 60 Hz software clock drifts
  against the real refresh. In exclusive or independent-flip fullscreen, that
  shows up as a moving tear line. On 120/144 Hz monitors you get uneven 2:3
  frame cadence unless VRR is active.
- **First step (done locally, untested):** with VSync on, the presenter no
  longer passes `DXGI_PRESENT_ALLOW_TEARING`. A flip-model `Present(0)`
  without it shows the newest frame at the next refresh and drops older ones.
  That removes tearing without blocking or adding queue latency. VSync off keeps
  tearing/VRR exactly as before. It's a single SDK patch to
  `d3d12_presenter.cpp` and changes nothing in windowed mode (DWM already
  composes without tearing). Check fullscreen on a 60 Hz and a 144 Hz display,
  plus timing calibration, before shipping.
- **Next step (proposed):** derive guest vblank from the real display
  (`IDXGIOutput::WaitForVBlank` / `D3DKMTWaitForVerticalBlankEvent`) when the
  display is ~60 Hz, so the 60 Hz software clock stops drifting against it and
  occasional repeated/dropped frames go away. Measure input-to-photon with the
  existing timing calibration screen after the change, since this is a rhythm
  game.
- Turning VSync off makes the guest see 1000 vblanks a second. Check whether
  game speed or judgement timing depends on vblank count before you advertise
  "VSync off" to players.

### 4. 4:3 and wider aspect ratios

> **Outcome (2026-11-04):** only 16:9 and 4:3 (centre crop) shipped, and both
> switch live. The 4:3 Native, 21:9 and 32:9 experiments were removed: the game
> has no ultrawide support, so they could only stretch or crop. The notes below
> are kept for anyone who attempts real ultrawide guest patches.

**How the display aspect works today.** `VdQueryVideoMode` reports
`video_mode_width`×`video_mode_height` (the chosen window resolution) to the
game. The presenter then shows the guest's 1280x720 frontbuffer at *that*
aspect ratio, letterboxed or pillarboxed into the window
(`d3d12/command_processor.cpp` `IssueSwap` → `RefreshGuestOutput`). On real
hardware, a 4:3 setting has titles draw an anamorphic 4:3 image into the same
1280x720 buffer, and the scaler outputs it at 4:3. The presenter already does
that correctly.

**4:3 (done, untested in-game).** The SDK computed
`is_widescreen = width * 3 >= height * 4`, so an exact 4:3 mode still reported
widescreen and the game would never select its 4:3 layout. This branch makes
the test strict (`>`), so only modes wider than 4:3 are widescreen. Every
existing preset is 16:9, so nothing changes unless a 4:3 mode is configured.
To try it, close the game, then in `resources/boom_boom_rocket.toml` set:

```toml
video_mode_width = 1440
video_mode_height = 1080
```

Rebuild the SDK first (`tools/Build-Sdk.ps1` applies the new patch). Expected
result: the game picks its 4:3 safe-area layout, and the window or fullscreen
image is pillarboxed. If the game ignores the flag, you will see a squeezed
16:9 image, which tells us it needs a guest-code hook instead. If 4:3 works, add
a menu entry the same way the Resolution row was added (Resolution index 4,
`BBR_SetPcResolution(1440, 1080, 2)`).

**Wider than 16:9 (investigate next).** No code change yet, because the outcome
depends on how the game builds its projection. Try it with no rebuild:

```toml
video_mode_width = 2560
video_mode_height = 1080
```

- If the game derives its aspect from `XGetVideoMode`, the 3D scene will be
  rendered for 21:9 into the 16:9 buffer and stretched back out correctly.
  That would make ultrawide mostly "free". HUD/2D elements will then look
  stretched and need per-element guest hooks. Use `draw_resolution_scale_x` /
  `_y` (separate axes already exist) to keep horizontal sharpness.
- If the game hardcodes 16:9 (likely for an XBLA title), true ultrawide needs
  guest-code patches: projection matrix, render-target and viewport size
  (EDRAM budget: 1280x720 colour+depth is ~7 MB of 10 MB, so 2560x1080 needs
  predicated tiling or host-side render targets), and HUD anchoring. That is
  the kind of work UnleashedRecomp did. It is a multi-week task, and most
  natural on a high-level renderer (see 8).

### 5. Memexport readback (measure first)

`readback_memexport` defaults to `true`. After any draw that uses shader
memexport, the D3D12 backend copies the written ranges back and can wait for
the GPU (`IssueDraw_MemexportReadback*`). 360 particle systems often use
memexport, and this game's fireworks may do so too. If logs show memexport
draws, compare frame time with `readback_memexport = false` in the TOML. Keep
it on only if visuals break without it. When the stream constants are unknown,
the backend also invalidates the entire 512 MB shared memory
(`RangeWrittenByGpu(0, kBufferSize)`). Watch for that in a GPU capture.

`render_target_path_d3d12` already picks the fast RTV path on NVIDIA/AMD
(ROV only on Intel). Async shader compilation and persistent shader storage
are on. No change is needed there.

### 6 and 7. Small CPU items (done locally, untested)

- `RtlEnterCriticalSection_entry` spins `absolute * 256` times on a bare CAS.
  The SDK patch to `xboxkrnl_rtl.cpp` now adds `_mm_pause()` to each spin,
  which cuts cache-line thrash and helps the sibling hyper-thread.
- BBR's `FPSCRRegister::loadFromHost` patch calls `InitHostExceptions` plus an
  `ldmxcsr` on every guest `mffs`. That is cheap but serialising. The patch
  now writes MXCSR back only when the mask bits were actually cleared, which
  keeps the same protection.
- Each guest memory access also pays a compare-and-select for the
  `0xE0000000` physical-memory offset. That is an SDK design choice, noted
  for completeness only.

### 8. Should the renderer move to Plume?

[Plume](https://github.com/renderbag/plume) is the D3D12/Vulkan/Metal
abstraction from RT64, used by UnleashedRecomp. A move here would not be a
backend swap. ReXGlue's renderer emulates the Xenos GPU: it parses the guest's
PM4 command stream, emulates EDRAM and translates shader microcode at runtime.
A Plume renderer means the UnleashedRecomp approach instead:

1. Find and hook every function of the statically linked Xbox D3D library in
   this XEX (device creation, state, textures, draws, resolves, presents).
2. Reimplement them on Plume (UnleashedRecomp's `video.cpp` alone runs to
   several thousand lines).
3. Recompile all shaders ahead of time with XenosRecomp.
4. Rebuild every texture/render-target format path, and keep gamma, MSAA and
   resolve behaviour matching.

**What it would buy:** much less CPU and GPU overhead, real host vsync and
high-refresh support, MSAA/arbitrary internal resolution, and the cleanest base
for ultrawide and HUD fixes.

**Why not now:** this is months of work for one title. Without assets in the
loop it cannot be developed here, and it would replace the part of the port
that already works. Boom Boom Rocket is a light XBLA game, so on hardware that
meets the x86-64-v3/D3D12 requirement, items 1 to 3 above probably close most
of the practical gap. The SDK's GPU plugin ABI (`rex_gpu_create`) would let a
high-level renderer ship as a second plugin later without touching the
runtime.

**Recommendation:** ship item 1, test items 4 and 5, fix items 2 and 3. Then
revisit Plume only if real ultrawide (not just pillarboxing) becomes a goal
that the video-mode experiment in item 4 can't reach.
