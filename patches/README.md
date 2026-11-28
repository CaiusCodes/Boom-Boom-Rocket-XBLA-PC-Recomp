# Reproducible source hooks

`generated.json` contains insertion/replacement operations, not complete
translated game files. Each operation is guarded by the normalized LF input
SHA256 and checked against the complete expected result. SDK/tool revision and
original XEX fingerprint are fixed. `Apply-SourcePatches.ps1` validates the whole
set before writing and is idempotent; unexpected source is rejected.

An entry whose `patchedSha256` is `"PENDING"` was edited without the private raw
source. Its raw hash is still checked. `tools/Regenerate.ps1 -RecordPendingHashes`
computes the result hash once and writes it into the manifest in place of the
placeholder; commit that change. Without the switch, a pending entry stops the run.

The four original manual-edit locations are:

- `boom_boom_rocket_init.h`: title-local offline two-player import redirects.
- `boom_boom_rocket_recomp.0.cpp`: judgement clock offset, history reseeding and
  session-start hooks for timing calibration.
- `boom_boom_rocket_recomp.1.cpp`: main/pause descriptor filtering; physical-pad
  hints and title prompt; mouse row/popup bounds; settings click-cycle callback.
- `boom_boom_rocket_recomp.2.cpp`: native PC-setting rows (display, graphics, reset on the Graphics page; Run Setup, Check for Updates and Player Name on Settings) and selection bridge;
  calibration and rocket-label persistence; mouse frame handling; title/gameplay/
  song-screen detection; authored help/Lua reader hooks; offline Download Content
  action routing. Existing functional changes are preserved.

Compared with the known-working source, release regeneration removes only old
ofstream tracing and its read-only diagnostic memory scans, and normalizes line
endings. No AE118 tracing is added. Private before/after copies remain in `out/`.

`sdk.json` patches 28 files of pinned ReXGlue: SDL pad press latching and a
1 ms pad poll thread (`hid_sdl_poll_thread`), guest vblank on the display's
refresh when it matches the guest rate (`vblank_display_sync`) with an evener
timer otherwise, `WAIT_REG_MEM` yielding instead of sleeping, graphics context rebuild and guest
FPS count (GPU ABI 2), FPS overlay, config access/TOML escaping, window title and
logical-size fitting, modal input capture, host FP exception masking (MXCSR rewritten only when needed), a pause hint in the critical-section spin loop, standalone
title termination, keyboard keystroke merging when a connected controller is idle,
Windows-safe libmspack source selection, reporting 4:3 (or narrower) guest
video modes as non-widescreen, and presenter aspect control
(integer `present_source_aspect` 0 display/1 frontbuffer/2 auto and
`present_crop_aspect_x`/`_y`, read every frame so 16:9 and 4:3 crop switch live,
with a log line showing the guest frontbuffer size against the reported video
mode; no GPU ABI change), no host tearing while VSync is on, and live graphics options for the Settings rows: spatial CAS/FSR 1
enabled from the prebuilt shader bytecode (`REX_HAS_FIDELITYFX_SDK` defined in
`include/rex/ui/presenter.h`), `Presenter::ReloadGuestOutputPaintConfigFromUIThread`,
and a `swap_post_effect` change callback so FXAA switches without a restart.

Not included from the shared development SDK: network sockets/LIVE/netplay/
leaderboards/party services and clock sync, relative mouse/shooter mappings,
other-game D3D12 occlusion patches, optional host FPS limiter, indirect-call debug
tracing, unrelated profile/button-filter helpers or memory-table fixes.
BBR's keyboard, profile and local multiplayer code is project-owned under `src/`.

The 15 apparent libmspack changes were materializations of symlink targets, not
code changes. Using `libmspack/libmspack/mspack` avoids those copies entirely.
SDK-derived changes retain the SDK's BSD license; no retail game assets or
complete generated/translated source belong in the public repository.
