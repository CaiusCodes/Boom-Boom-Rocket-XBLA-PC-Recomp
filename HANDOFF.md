# Boom Boom Rocket XBLA PC Recomp — developer handoff

Last reviewed: 27 December 2026. Project version: **0.9.3b**. Published GitHub releases are immutable, so small updates ship with a letter; Windows version resources then read 0.9.3.2.
Repository: <https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp>.
Default branch: **main**. This is the current handoff for Claude or another
developer; older local `HANDOVER.md`/investigation notes describe obsolete builds.
They are intentionally private and are not needed to build this repository.

## 1. Goal, status and boundaries

Provide a portable native Windows version of Boom Boom Rocket. Players supply
their own legally obtained Xbox 360 package. Preserve the game's gameplay and
the existing PC input, menus, display, timing, offline profiles and DLC support.
Do not modify other ports. Do not add AE118 tracing.

Working features include single player, keyboard/mouse/controller input, native
menu mouse support, windowed/fullscreen/resolution/VSync/FPS controls, manual
timing calibration, automatic or user-selected rocket labels, optional Rock Pack
DLC, and experimental two-controller local Battle/Endurance. The profile welcome
message and first-play rocket chooser are bypassed without removing profile saves.
Xbox Live, online multiplayer, Marketplace, leaderboard UI and achievement UI
are not implemented as PC services. Two-player hot-plug and long sessions need
more real-hardware testing; do not describe multiplayer as fully validated.

The launcher is complete on `main`. First use imports the base package and
optional DLC, then waits for **Play**; later launches start the game immediately.
The explicit Play gate replaced immediate launch because immediate launch
prevented users choosing optional DLC. Browse Package is disabled after import.
Fullscreen and desktop shortcut extras are unchecked by default. The current
layout has no separate Setup application, no mandatory Game folder, and no
"First Launch" heading. Settings > Run Setup reopens the first-launch window
(`--setup`); repair is also available through `--manage`.

**Release distinction:** the protected `v0.9.1` tag still points to older commit
`43912ba7699b6f7facafb01717dac2b687e8befc`. A prior tag update was rejected by
GitHub (GH013); the public release downloads were left unchanged. Thus the old
release is not a substitute for building current `main`. Do not force/change tag
protection, bump versions or publish new downloads without the owner's decision.
The owner chose **v0.9** (6 November 2026) as the name of the next release, a new
tag beside the untouched `v0.9.1`; Windows version resources read 0.9.0.0.

### Verification record

Fresh regeneration on this handoff run passed all 16 expected generated-file
hashes, including the four patched files. Earlier codegen attempts on this same
machine exited with `0xC0000409`; that intermittent failure has no established
root cause. Do not bypass hash checks or commit translated code as a workaround.
The clean-checkout build/test results are recorded at the end of this document.

**v0.9 (6 November 2026, this machine):** SDK rebuilt with D3D12 and Vulkan
(`Build-Sdk.ps1`, Vulkan submodules fetched by `Get-Sdk.ps1`); fresh
regeneration verified all 16 hashes (no `PENDING`); `bbr_input_tests` 244/244
passed; `Make-Release.ps1 -Version 0.9` produced both ZIPs. Launch checks:
D3D12 auto and forced Vulkan start without errors; Vulkan with
VSync on creates a mailbox swap chain. The section 10 clean-checkout record
below predates 0.9 and was not repeated.

## 2. Architecture and ownership

This is ReXGlue ahead-of-time PowerPC-to-C++ recompilation, **not a stock Xenia
launcher**, and not a rewrite of the entire game. ReXGlue's Xenia-derived runtime
implements Xbox-facing kernel/XAM, memory, content, graphics, audio and input.
The generated native executable still needs the user's original assets and XEX
for guest image/data loading; these are never distributed in source or ZIPs.

```text
Developer's original STFS package
  -> Extract-STFS.ps1 -> private default.xex + assets
  -> pinned ReXGlue codegen -> hash-guarded patches/generated.json
  -> ignored generated/default/*.cpp + src/ + patched SDK -> native runtime

Player's original STFS package
  -> root C# launcher -> validate XEX -> staged asset extraction/text patches
  -> resources/assets + resources/userdata + import-manifest.json
  -> resources/boom_boom_rocket.exe -> ReXGlue runtime + Xenos GPU plugin
```

Recompilation happens at developer build time, not on the player's first launch.
The launcher imports data for the already compiled supported executable layout.

- `src/main.cpp`: registers the ReXGlue app and the `BBR_*` callbacks called by
  deterministic generated-code hooks; bridges settings, timing, input and UI.
- `src/boom_boom_rocket_app.h`: portable paths, startup, native settings, text
  substitutions, DLC launcher handoff, window/title behavior and shutdown.
- `src/keyboard_driver.h`, `keyboard_state.h`, `menu_mouse.h`,
  `native_menu_mouse.h`: keyboard/mouse-to-controller mapping and native UI hit
  regions. Mouse song selection uses paced wheel navigation, not hover scrolling.
- `src/native_help.h`, `profile_welcome.h`: authored Lua UI and fingerprinted
  edits of known guest script streams. Unexpected streams disable these hooks.
- `src/local_multiplayer*`: redirects eight XAM imports to title-local offline
  player-two sign-in/profile behavior, retaining original APIs where appropriate.
- `src/timing_calibration.h`, `rocket_labels.h`, `title_screen*`, `player_names.h`:
  title-specific preferences and state. Timing is a judgement-clock offset,
  not audio resampling or an automatic measurement wizard.
- `setup/launcher/Program.cs`: .NET Framework 4.8 entry point, fast path and CLI.
- `setup/launcher/ImportForm.cs`, `LauncherTheme.cs`: WinForms import/DLC/repair
  interface and project-owned procedural neon artwork.
- `setup/launcher/PortableGame.cs`: validation/discovery, import manifest,
  transactions/recovery, migration, extras and native launch.
- `setup/StfsPackage.cs`, `InstallEngine.cs`, `PlayerNames.cs`: shared STFS
  extraction, required-file/XEX validation, appended text labels and profile names.

**Two kinds of modification:** native source/hooks implement input, services,
menus, authored Lua and runtime text changes; import-time `PatchLabels` appends
PC labels to extracted language files. Do not confuse an asset patch with a
runtime rebuild. Increment `AssetPatchVersion` in `PortableGame.cs` only when
imported patches need upgrading. Existing label IDs must remain stable.

## 3. Repository and installed layout

| Path | Purpose |
|---|---|
| `src/` | Original PC integration C++ and executable resource metadata |
| `setup/launcher/` | Current single-launcher/import UI and transactional importer |
| `setup/tests/`, `tests/` | Managed importer tests and native regression tests |
| `setup/README.txt` | Current end-user README copied into portable builds |
| `tools/` | SDK fetch/build, extraction, regeneration, patching, packaging and tests |
| `patches/generated.json` | Hash-guarded changes to five of 16 generated files |
| `patches/sdk.json` | Hash-guarded changes to 31 files of pinned upstream SDK |
| `generated/rexglue.cmake` | Required tracked build glue; despite its header, contains the project's regeneration target |
| `generated/default/` | Ignored, reproducible translated game source; never commit |
| `packaging/` | Runtime defaults, licence bundle, dependency-source instructions and prepared release notes |
| `docs/` | Launcher notes, documentation screenshots and original social-preview artwork |
| `.github/` | Issue templates and optional funding link |
| `VERSION`, `LICENSE`, `README.md`, `SECURITY.md` | Version, MIT scope, public overview and reporting policy |
| `private/` | Ignored developer-owned game input; never publish |
| `out/` | Ignored fetched SDK, builds, codegen staging, tests, logs and ZIPs |

`setup/Program.cs`, `SetupForm.cs`, old setup tests and `Package-Portable.ps1`
remain historical source. Current packaging uses `Build-Launcher.ps1` and
`Package-Launcher.ps1`. `Build-Setup.ps1` is a compatibility wrapper, not the old
installer path. Do not select an old script merely because its name says Setup.

```text
Boom Boom Rocket/
  Boom Boom Rocket.exe          # user-facing managed launcher
  README.txt
  licenses/
  resources/
    boom_boom_rocket.exe        # internal native runtime
    rexruntime.dll
    rexgpu-xenos.dll            # requires project GPU ABI 2
    rexgpu-native.dll           # Plume; also GPU ABI 2
    defaults.toml
    release-manifest.json      # schema 2; paths relative to launcher directory
    SHA256SUMS.txt
    assets/                    # private, created by import (includes default.xex)
    import-manifest.json       # schema 1, XEX hash, asset patch version, DLC IDs
    boom_boom_rocket.toml       # persistent user settings, created locally
    userdata/                  # saves, DLC, caches; created locally
    logs/                      # native logs; created locally
```

Save paths relative to `resources/userdata/`:
player one `5841086A/profile/User/`, player two `5841086A/profile/Player2/`,
DLC `0000000000000000/5841086A/00000002/`, cache `cache/`.
Do not rename numbered storage directories. Back up the entire portable folder.

## 4. Clean Windows build, starting with only this repository

Supported/tested target: Windows 10/11 x64, SSE4.2/x86-64-v2 CPU (AVX not needed), D3D12 GPU (Vulkan
fallback, see section 7).
Linux/ARM presets exist from the template but this port is Windows-specific and
has not been validated on them. Do not promise cross-platform builds.

Install these tools before starting:

| Tool | Tested version / requirement |
|---|---|
| Git for Windows | 2.55.0.windows.3 |
| LLVM clang/clang++ | 22.1.8, Windows MSVC target; project docs previously listed 18+ but exact reproducibility was tested on 22.1.8 |
| CMake | 4.4.2 tested; project/presets require at least 3.25 |
| Ninja | 1.13.2 |
| Visual Studio C++ tools | VS Community 18.9.12112.369, MSVC 14.51.36231 present on verification host; install Desktop development with C++ |
| Windows SDK | 10.0.26100.0, including resource compiler and import libraries |
| PowerShell | 7.6.5 for the handoff build; Windows PowerShell 5.1.26100.9711 also installed and used by CMake's Windows helper commands |
| .NET Framework | 4.8; launcher compiler is Windows `Microsoft.NET/Framework64/v4.0.30319/csc.exe` |

Use PowerShell 7 on Windows, ideally an x64 Visual Studio developer shell (or PowerShell launched from
the x64 Native Tools prompt). Put LLVM, CMake, Ninja and Git on PATH. `clang
--version` must report the `x86_64-pc-windows-msvc` target. Do not use MinGW GCC.
Internet access is needed for the initial public dependency fetch, not gameplay.
Use a writable checkout with enough space for a full SDK build and private assets.

Run each command from the repository root and stop on any error:

```powershell
git clone https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp.git
cd Boom-Boom-Rocket-XBLA-PC-Recomp

# Fetch the exact public SDK/submodule revisions, apply SDK patches, build/install.
./tools/Setup-Sdk.ps1 -Jobs 4

# Place your own package under private/packages/ first (see section 5).
./tools/Extract-STFS.ps1 -Path './private/packages/base-package' -OutputDir './private/input'
./tools/Regenerate.ps1 -GameDirectory './private/input'

cmake --preset win-amd64-release
cmake --build --preset win-amd64-release --target boom_boom_rocket --parallel 4
./tools/Build-Launcher.ps1
```

The launcher build prints its isolated output folder under
`out/launcher-build/<timestamp>/Boom Boom Rocket`. Run the EXE there and import
your original package. Raw `out/build/win-amd64-release/boom_boom_rocket.exe`
is a developer binary, not a populated portable install.

Alternative regeneration without separately retaining extracted input:
`./tools/Regenerate.ps1 -GamePackage './private/packages/base-package'`.
This extracts into ignored `out/codegen/<timestamp>/input`. If later using the
CMake `boom_boom_rocket_codegen` target, set `BBR_GAME_DIRECTORY` to that extracted
folder (or use `private/input` as above), then rerun CMake configuration after
generation so it discovers the generated source list.

### Dependencies and clean-cache rules

ReXGlue is pinned to **`3eb9b511b4140d2769e27be63eae57d41bfa2afa`** (0.9.0).
There is **no root submodule** and no shared SDK elsewhere on the developer's PC.
`Get-Sdk.ps1` clones `out/dependencies/rexglue-sdk` and verifies these 15 direct
submodules against that commit's gitlinks: CLI11, libmspack, FFmpeg,
tomlplusplus, simde, xxHash, spdlog, fmt, snappy, utfcpp, ImGui, SDL3, Tracy,
o1heap and inja. Unused nested example/test submodules are not fetched.

`Build-Sdk.ps1` applies `patches/sdk.json` and builds Release with Clang,
`-march=x86-64-v2` (`-March`; recorded in
`share/rexglue/bbr-x86-march.txt`, which CMakeLists.txt checks against
`BBR_X86_MARCH`), D3D12 ON, Vulkan ON (both backends in one `rexgpu-xenos.dll`)
and SDK tests OFF. Source path mappings
avoid embedding checkout paths in assert/file strings. Output goes to
`out/sdk-build`, installed SDK to `out/sdk-install`. These paths are relative
to each checkout; do not point this project at another port's modified SDK.

For separate builds, `Get-Sdk` accepts `-Destination`, `Build-Sdk` accepts
`-SdkDirectory`, `-BuildDirectory`, `-InstallDirectory`, and `Regenerate` accepts
`-SdkPrefix`, `-OutputDirectory`. Native CMake accepts `-DBBR_SDK_PREFIX=...`.
Use a fresh `-B` directory when changing toolchains. CMake rejects cached SDL3,
Snappy, fmt, spdlog or utf8cpp paths outside this SDK. For an existing stale
cache: `cmake -U '*_DIR' --preset win-amd64-release`.

Never run raw codegen on patched output. `Regenerate.ps1` stages privately,
verifies the XEX, generates, applies patches, verifies all 16 hashes/output
names, and only then copies canonical files into `generated/default/`.
`Apply-SourcePatches.ps1` validates every file before writing; it is idempotent.
Do not weaken hashes to hide a changed SDK, wrong game revision or failed patch.

A `generated.json` entry may carry `"patchedSha256": "PENDING"` when its edits
were written without the private raw source (for example from a cloud
session). Its `rawSha256` is still enforced. A normal run stops on it; run
`./tools/Regenerate.ps1 -GameDirectory './private/input' -RecordPendingHashes`
once, check the result builds, and commit the rewritten `patches/generated.json`.
Only the placeholder is replaced. Never commit `PENDING` to `main`.

## 5. Private game input and copyright boundary

Expected base Title ID: **`5841086A`**. Package filename is arbitrary and may
have no extension. The importer accepts Xbox 360 STFS LIVE/PIRS/CON containers;
not ZIP files, ISO files, or a bare XEX. Developer regeneration can use an
extracted directory containing **`default.xex`** directly.

Supported `default.xex` SHA-256:

```text
B1BC45589CEC79E375E23FC48C122FA5902A2DFD6E3C9C765064DCD9E1A8709B
```

Verify with `Get-FileHash ./private/input/default.xex -Algorithm SHA256`.
There is no single required STFS container hash: renamed/repacked containers
are accepted if the embedded executable and content are compatible. Fixed guest
addresses, compressed Lua fingerprints and generated hashes make this revision
check essential. Same Title ID alone is insufficient.

Keep original base/DLC packages outside the checkout or in
`private/packages/`; put extracted developer files in `private/input/`.
Never store extensionless packages at the repository root. `.gitignore`
excludes private/import/runtime trees, XEX, ISO/STFS extension variants, keys,
translated game source, builds and archives. Ignore rules cannot recognize
arbitrarily named extensionless containers outside those trees: inspect staged
files before every publication. No external game/console keys are required by
the documented supported-package workflow; never commit any such keys.

Required base-file sanity checks include `default.xex`, `Content/contents.txt`,
`UI/Text/English.ini`, `Textures/CityTextures.xpr`; import the **whole original
package**, not only those four files. The installer reads the executable before
extraction, revalidates after extraction and patches language labels. DLC uses
the same title with content type 2 and the existing content/header import logic.
The Rock Pack detector uses `CanonInDMajor.xma`; no separate DLC revision hash
is currently maintained. Do not claim arbitrary same-title DLC is supported.

Original game files, extracted graphics/audio/music, private test fixtures,
translated full game source, saves and logs must not enter Git or release ZIPs.
Documentation screenshots are already approved documentation, not runtime asset
distribution. MIT covers authored tooling/integration only, not the original or
translated game. Preserve `packaging/licenses/` and matching dependency source
distribution for LGPL components (FFmpeg/libmspack).

## 6. Run, test and debug

Normal run: open root `Boom Boom Rocket.exe`. First import accepts file browse,
package/folder drop and shallow adjacent discovery. Multiple compatible packages
require a choice. Import progress ends at the explicit Play button. Subsequent
launches require neither the original container nor repeated extraction.

Launcher CLI: `"Boom Boom Rocket.exe" --manage` for repair/reselect;
`--dlc` for optional DLC; `--setup` for the first-launch window on an
installed game (Settings > Run Setup: re-import, DLC, Extras, then Play); a
package/folder path is also accepted, positionally or as `--game <path>` /
`--game=<path>`. That path may also be an unpacked copy: `default.xex` or the
folder holding it with the rest of the game files (`PortableGame.UnpackedFolder`
/ `ImportFolder`, which copy, label-patch and commit like a package import).
`--fullscreen` / `--windowed` start the game in that mode (forwarded to the
runtime as `--fullscreen=true/false`; the in-game Display Mode row still wins
for the rest of the session and saves as usual).
`--prepare --game <path>` (`setup/launcher/Prepare.cs`) is the headless setup
used by RecompLauncher's Easy Setup: it imports the base package, an unpacked
copy, or a folder holding the package (plus any Rock Pack DLC package in it),
with no window or message box. stdout gets `progress <0.00-1.00> <text>` lines
from `progress 0.00 Starting` to `progress 1.00 Game files ready`; exit 0 when
the game is ready, otherwise exit 1 with one line on stderr. It never starts
the game. `recomplauncher.json` (repo root, copied to the top of the release by
`Build-Launcher.ps1`) points RecompLauncher at `--prepare`, `Boom Boom Rocket.exe`,
`resources/userdata` (saves) and `resources/logs`. A custom Save folder is
outside what it backs up.
`--wait-pid=<PID>` is an internal handoff which checks that PID belongs to this
installation's runtime before waiting for exit. Other runtime flags are not
passed through the launcher; it does not forward arbitrary arguments.

Native gameplay input: WASD/arrows are D-pad directions; Space is right-trigger
Bonus Run during gameplay and Start in menus; Enter is Start; Escape pauses in
gameplay and is B in menus; E/left click A, B/Backspace/right click B, X/Y their
respective buttons. Keyboard is player one only. Use two physical controllers
for local multiplayer. SDL3 is the default controller backend; XInput is an
available runtime alternative. Graphics use Xenos guest translation through the
xenos plugin, D3D12 by default; audio uses SDL3 output with FFmpeg-backed XMA
decoding. `src/graphics_backend.h` picks Vulkan when no hardware D3D12 feature
level 11_0 adapter exists; `bbr_gpu_backend` = `auto`/`d3d12`/`vulkan` (TOML,
developer override) forces one. The log line `BBR: graphics API ...` shows it.

Focused automated checks (run after SDK/codegen/configure):

```powershell
./tools/Test-Launcher.ps1 -AssetsDirectory './private/input'
cmake --build --preset win-amd64-release --target bbr_input_tests bbr_profile_tests bbr_timing_tests bbr_judge_tests bbr_multiplayer_tests --parallel 4
./out/build/win-amd64-release/bbr_input_tests.exe
./out/build/win-amd64-release/bbr_profile_tests.exe
./out/build/win-amd64-release/bbr_timing_tests.exe
./out/build/win-amd64-release/bbr_judge_tests.exe
./out/build/win-amd64-release/bbr_multiplayer_tests.exe ("./out/multiplayer-tests/" + [Guid]::NewGuid().ToString('N'))
```

The managed suite makes private synthetic STFS/DLC fixtures from supplied assets
under `out/launcher-tests/`. It tests invalid/revision inputs, discovery, import,
repeat launch, transaction interruption/rollback, migration, UI event paths, DLC
queue and explicit Play, settings/saves preservation and opt-in extras. A native
launch probe verifies paths; this is not a playable-DLC or full-gameplay test.
Shortcuts in tests go to an isolated fixture directory, not the real desktop.
The multiplayer test requires a NEW directory and refuses an existing one; the
GUID above supplies that. Launcher tests use the same .NET 4.8 target, long-path
switches and Windows manifest as production, including in deep checkouts.
Old `Test-Setup*` scripts target the retired installer, not this release flow.
`title_screen_state_test.cpp` is a small standalone test, not currently a CMake
target. Profile tests optionally accept a private decoded guest image for deeper
script-fingerprint tests; the ordinary run does not require that image.

For a native smoke test, launch the freshly built portable folder after import,
confirm the title renders and audio initializes, close it normally, and verify
the native process exits. Do not claim controller or gameplay coverage from the
launcher launch probe alone.

Diagnostics:

- Native logs: `resources/logs/` (the application prunes older logs). Review
  for personal paths before sharing. Codegen logs: `out/codegen/<timestamp>/`
  (`codegen.log`, `stdout.txt`, `stderr.txt`). Build tools report errors on stdout.
- The launcher reports errors in its UI; it has no general persistent log file.
  Failed transactions retain `.import-journal.json`/staging when recovery cannot
  complete; inspect before deleting anything. Do not erase saves to fix import.
- Close the game before editing `resources/boom_boom_rocket.toml`.
  ReXGlue's function-key overlays/console (F3, F4, F7, Backtick) are never
  dispatched; every player-facing setting belongs in the in-game Settings
  menu. Runtime `log_level`/`log_verbose` can enable more logs.
  Do not restore the removed Desktop/AE118 trace probes.
- Relevant saved flags: `bbr_timing_offset_ms` (clamped -200..200),
  `bbr_rocket_labels` and `bbr_player_two_rocket_labels` (-1 automatic, 0 none,
  1 arrows, 2 ABXY), `bbr_player_one_name`, `bbr_player_two_name`, `fullscreen`,
  `vsync`. VSync defaults on. Names are assigned once, not each launch; player
  1 can change theirs in game (Settings > Player Name, below).
  Graphics options (Settings rows) are listed in section 7; new installs start at
  `bbr_render_scale = 1` and `anisotropic_override = -1` from `defaults.toml`.
- Aspect ratio (Graphics page or config, live): `bbr_aspect_ratio` = `16:9`
  (default), `4:3`, `21:9` or `32:9`. See "Aspect ratio" in section 7.
- `boom_boom_rocket_multiplayer_probe` is an EXCLUDE_FROM_ALL diagnostic target
  using `BBR_MULTIPLAYER_TEST` and synthetic second-pad keys IJKL/U/O/N/M/F6.
  Never package it. `BBR_LEGACY_IMPORT` is off in public builds.
- `Inspect-GuestFunction.ps1`/`Inspect-UiScript.ps1` are private reverse-engineering
  helpers. Their generated input/output remains ignored, not a public asset.

## 7. Fragile areas, fixes and decisions

- Generated edits once existed only in four manual files. They now live in
  `patches/generated.json`: init import redirects; recomp.0 judgement timing;
  recomp.1 menu filtering/hints/mouse; recomp.2 settings/help/input/DLC routing.
  See `patches/README.md`. Preserve these through regeneration.
- Guest-address and Lua-layout assumptions are intentionally title/revision
  specific. Treat changes to title state, spinner memory or script fingerprints
  as high risk; a successful compile is not proof of gameplay correctness.
- Pause achievements/leaderboards could enter unsupported/crashing services.
  Their menu entries are removed; Xbox network features are not implemented.
  Local player two is a narrow offline profile layer, not general Xbox Live.
  Unsupported user indices use the original runtime API; malformed profile
  operations return errors. The SDK still has unsupported service stubs; this
  handoff does not claim an exhaustive audit of every unused XAM function.
- Native settings labels previously showed Invalid String on clean machines.
  Import-time labels and native label assurance must stay aligned (106 current
  PC string entries, also checked by `Build-Launcher.ps1`); do not renumber/remove entries casually.
- GPU plugin mismatch once prevented startup. Ship runtime/plugin from the same
  patched SDK; Build-Launcher checks GPU ABI 2 before packaging.
- Since 2026-11-28 the release ships `resources/gamecontrollerdb.txt`
  (SDL_GameControllerDB, zlib, copied into `packaging/`); `OnPreSetup` points
  `hid_mappings_file` at it. Before that the smoke-test log warned that optional `gamecontrollerdb.txt` was absent; SDL3
  still initializes with its built-in mappings. Unusual controllers may need
  additional mapping work. This was not tested with physical controllers here.
- Guest shutdown can deadlock in runtime teardown. The current app flushes logs
  and calls `std::_Exit(0)` after guest completion. This deliberate workaround
  skips normal C++ destruction; do not remove without investigating shutdown.
- Imports use exclusive locks, same-install staging, durable rename journals,
  rollback and `MoveFileExW` with write-through. `File.Replace` caused trouble
  in testing in a cloud-synced folder. Original packages are read-only and are never deleted.
- Migration copies compatible `Game/resources`/early `Game` installs. Source
  folders remain backups; conflicting destinations are rejected. Defaults never
  overwrite an existing config. Preserve these properties in future updates.
- Old self-extracting setup packaging was replaced by ordinary EXE/DLL files
  to simplify distribution and reduce suspicious packaging patterns. Executables
  are unsigned; no guarantee against antivirus false positives is made.
- DPI-scaled WinForms layout and procedural artwork replaced fixed/cluttered
  setup controls. Optional DLC lives in first setup and main-menu Download Content;
  Settings > Run Setup (2026-11-04, owner request) reopens the first-launch
  window instead of a separate Manage Game Files row.
- Only the listed SDK files are patched, not a copied shared SDK. Shared shooter,
  network/LIVE/netplay, unrelated occlusion/timing hacks were intentionally omitted.
  libmspack uses its real source directory rather than Windows symlink placeholders.

### Aspect ratio

`src/aspect_ratio.h` turns the preference plus the selected resolution height
into guest video mode, window size and presenter settings at startup
(`OnPreSetup`); `SetPcResolution` reuses it. The 16:9 default is unchanged.
The Graphics > Aspect Ratio row offers 16:9, 4:3, 21:9 and 32:9, and all
switch live: the guest video mode stays 16:9 in every case.

- **4:3**: the game still renders 16:9; the presenter shows the centred 4:3
  part, pillarboxed on a wide monitor. The game's menus sit in a centred
  640x480 area, so menus stay whole; some side scenery is lost. Menu mouse
  mapping and the title label use the visible 4:3 box.
- **21:9 / 32:9** (`src/widescreen.cpp`, adapted from Boom Boom Rocket
  Revolution, same XEX): an anamorphic wide view. The game still draws
  1280x720 (times Render Scale). Every camera aspect float that is exactly
  16:9 in .data (0x821A0000-0x822EE000, rescanned every 30 frames from the
  per-frame hook in `frame_step.cpp`, plus the game object camera
  0x821C1420+0x104B4 and right after `sub_8207ECD8`) is set to the wide
  aspect; going back to 16:9/4:3 restores them. The presenter shows the frame
  stretched to that shape (SDK `present_stretch_aspect_x/y`, letterboxed when
  the window is not that shape). The 2D layer is narrowed back by generated
  edits in `sub_820A2D10` (vScale.x at 0x820A2DF4, vOffset.x after 0x820A2E44,
  CPU x scale/offset at 0x820A3054), arrow icons in `sub_8206A600` (9/16 ->
  1/aspect at 0x8206A844) and point sprites by SDK `point_sprite_scale_x`.
  After each UI update (`sub_820A1A98`) quads spanning the whole 16:9 screen
  (dimmers, fades) are widened to the picture edges. Menus and HUD stay
  centred at 16:9; Revolution's edge-anchored HUD layout is not ported.
  Mouse mapping is unchanged (the menu keeps its scale from the picture
  height); the title version label uses the centred 16:9 part.
- **Not offered:** a "native" 4:3 video mode was tried and removed
  (2026-11-04). Its SDK patches (`present_source_aspect`, exact 4:3 modes
  reported as non-widescreen) are kept but unused; the app always sets
  `present_source_aspect = 0`. Other old values fall back to 16:9.

**Player Name (Help & Options > Settings, PC row 12, between Music volume
and Help).** When Help is added, the hook records its y for Player Name and
moves Help down by the native Music-to-Help step (Run Setup and Check for
Updates follow Help). Down from Music and Up from Help light Player Name;
leaving it hands the move back to the menu from the native row its own
selection is still on (`g_bbr_player_name_from_help`). Left/right scrolls the built-in names (`kBuiltInPlayerNames` in
`src/player_name_options.h`, which `tests/player_name_test.cpp` checks against
`setup/PlayerNames.txt` as Setup filters it: 81 usable names) and saves
`bbr_player_one_name` at once. Choice 0 is the typed name: "Type a Name" until
one exists, "Custom Name" for a name typed this run, and the name itself after
a restart (the game loads its text at startup, so `UpdateSavedPlayerNameText`
rewrites the value of `IDS_PC_NAME_SAVED` in each language file from
`OnPostSetup`, after the config loads). A (E on the keyboard) or a click on the row opens a
small ImGui text box (`src/player_name_dialog.h`); `BBR_EditPlayerName` waits
on the guest thread until it closes, so the game takes no input meanwhile.
Enter/OK saves, Escape/Cancel or B/Back on a controller (on release) cancels.
Labels are `setup/PcStrings.txt` lines 109-193 (IDs 0x189-0x1E5): Player Name,
Type a Name, Custom Name, the saved name, then `IDS_PC_NAME_000`... one per
built-in name. Player 2's name is still config-only.

**Graphics page (Help & Options > Graphics).** Every display option is a row
on its own Graphics page; no hotkey opens a menu (the SDK's F3/F4/F7/Backtick
overlays are never dispatched, see `src/runtime_shortcuts.h`). Settings keeps
the game's own four rows (Rocket Labels, Sound FX, Music, Help) at their
original positions, plus one PC row below Help: **Run Setup** (PC row 10,
`BBR_RunSetup` → `BoomBoomRocketApp::OpenSetup`, which starts the root launcher
with `--setup --wait-pid` and closes the game like Download Content). The authored Help & Options menu (`src/native_help.h`)
opens `Options\Graphics.lua`; generated edit 16 (recomp.2) redirects the
loader to the stock `Options\Options.lua` using a guest copy of that name, and
`BBR_ClearCustomMenuState` sets `g_bbr_graphics_screen` from the original
name. On that page the four native rows are moved off screen (y -1000) and
`BBR_KeepGraphicsSelection` keeps the selection on the PC rows, which are
created only there. The page title swaps the script's `IDS_OPTIONS` constant
for the same-length `IDS_PCGRAPH` while it loads (`BBR_PatchUiScriptChunk`;
the log line "Graphics page title key replaced N time(s)" should show 1 or
more). Rows: Display Mode, Resolution, VSync, Show FPS, then Frame Rate,
Render Scale, Upscaling, Anti-Aliasing, Texture Filter, Aspect Ratio and Low
Effects, then Reset Display Settings (PC row 11; Run Setup, Check for Updates
and Player Name are rows 12-14). Low Effects (row 10) works only in Plume:
with Classic (also Linux and Proton) `BBR_PcRowShown` leaves it out, the
generated hook doesn't create it, the rows below close up and Up/Down skip
it. The generated hook builds rows 4-10 generically: it asks `main.cpp` for the title (`BBR_PcRowTitle`), the
choices (`BBR_PcRowChoiceCount`/`BBR_PcRowChoiceText`), the current choice
(`BBR_PcRowChoice`) and the row's y (`BBR_SettingsRowY`), and reports a change
through `BBR_SetPcRowChoice`. The table of rows, their choices and their
labels is `src/graphics_options.h`; labels are lines in
`setup/PcStrings.txt`. So choices, labels and row spacing can change in `src/`
without new generated-patch hashes. Every row applies live:

| Row | Setting | Applies |
|---|---|---|
| Frame Rate 60/90/120/180/240/Display/Unlimited | `frame_rate_limit` (SDK cvar, default 60; -1 display, 0 unlimited) | Read by the guest vblank clock every tick; above the display refresh it suspends VSync |
| Render Scale 0.75x (Plume only)/1x/2x/3x | `bbr_render_scale` (default 1) → `resolution_scale` (whole multiples; 1 at 0.75x, which Plume reads from `bbr_render_scale`) | `ReinitializeContext` on the guest thread, like Resolution |
| Upscaling Bilinear/FSR 1/CAS | `present_effect` | `Presenter::ReloadGuestOutputPaintConfigFromUIThread`, posted to the UI thread |
| Anti-Aliasing Off/FXAA/FXAA High | `swap_post_effect` | Change callback in `GraphicsSystem` |
| Texture Filter Default/2x-16x | `anisotropic_override` (-1 game default) | Samplers are chosen per draw |
| Aspect Ratio 16:9/4:3/21:9/32:9 | `bbr_aspect_ratio` | Live (presenter crop or stretch + window size; wide view hooks) |
| Low Effects Off/On (Plume only) | `bbr_low_effects` (default false) | Read by the renderer every frame (`src/native_gpu/native_low_effects.*`: skips the depth-of-field and glow passes by pixel shader hash) |

`present_dither`, `present_cas_additional_sharpness` and
`present_fsr_sharpness_reduction` stay config-only; Reset restores them too.
The Graphics rows use `SettingsRowY` in 640x480 menu space: twelve rows
(Plume) at 106 + 27 per row, eleven (Classic) at 116 + 28 as before (the
native Settings step is 30; the closer step keeps the last row above the
button hints). The Low Effects help line (`IDS_PC_LOW_EFFECTS_HELP`) is in
the string table, but the Graphics page has no help area to show it yet.

**Frame Rate (2026-12-04, GitHub issue #5, untested).** The game draws one
frame per guest vblank, and VSync Off used to fire 1000 vblanks a second, so a
fast GPU ran far above the display's refresh. The SDK vblank worker
(`src/graphics/graphics_system.cpp`) now takes its rate from
`frame_rate_limit` (the old `WAIT_REG_MEM` vsync branch was already gone): 60
(default) to 1000 frames a second, -1 ("Display") every display
refresh, 0 unlimited (the old 1000 Hz). VSync decides host tearing, but
Unlimited and rates more than 4% above the measured display refresh suspend
it: the worker calls `Presenter::SetVsyncSuspendedAboveDisplay`, and the D3D12
presenter then presents as with VSync off (`DXGI_PRESENT_ALLOW_TEARING`). A
boot test on a 100 Hz display (2026-12-04) gave an uneven 94-128 FPS for 240
and ~100 for Unlimited with VSync on, because the no-tearing presenter cannot
take more. A first fix capped those rates at the display; the owner chose
instead (2026-12-07) that VSync switch itself off above the display's
refresh. Vulkan's presenter ignores the VSync setting (it prefers immediate
or mailbox present modes). The first 31 `DwmFlush` returns measure the display; a
fixed rate then ticks on `DwmFlush` when the display runs at it (within 4%),
else on an evenly spaced timer. Display always ticks on the display
(timer at the measured rate, else 60, when DWM can't be used). The four new
labels (`IDS_PC_FRAME_RATE`, `IDS_PC_FRAME_MONITOR`, `IDS_PC_FRAME_90`,
`IDS_PC_FRAME_180`, 0x1DE-0x1E1) come after the Player Name strings; 60, 120
and 240 FPS and Unlimited reuse the old `IDS_PC_FRAME_*` lines (0x127-0x12C;
144 and 165 are unused). At startup `UpdateDisplayRefreshText` rewrites
`IDS_PC_FRAME_MONITOR` in every language file to "Display (<Hz>)" from
`EnumDisplaySettingsW` (main display), like the saved player name. The choices
(60 default, 90, 120, 180, 240, Display, Unlimited) are the owner's list
(2026-12-07).

Boot test, 2026-12-04, owner's PC (100 Hz display, windowed, in the
background while the PC was busy): all unit tests passed; 60 and 120 FPS
held exactly; Monitor Refresh (now Display) held 100; VSync off gave 240 then 155 for a
240 limit and 344 then 288 unlimited (the busier title scene; a rate close to
what the PC can draw misses vblanks and drops). Not yet checked in play:
the Graphics page layout, hit feel at 120/240, firework and menu animation
speed, and a 144/240 Hz display.

Why rates above 60 are safe (static analysis plus the Revolution port's
findings on the same XEX, which shipped 60-240 FPS and was played through at
120 Hz): song time comes from the music, menu time from the CPU clock, the
camera and the rocket launch/burst points follow splines by song time, and
the only frame-locked steps (fade, fail slow-down) are fixed in
`frame_step.cpp`. Hit judging was the one thing that changed with the frame
rate: `sub_82066700` judges a press against the span of the frame before last
(`0x821BE9D0`-`0x821BE9CC`), 16.7 ms wide at 60 FPS but 4.2 ms at 240, so hits
landed ~19 ms later and Perfects got harder. `src/judge_span.cpp` replaces a
span narrower than 0.85/60 s with the 60 FPS one, `[now - 2/60, now - 1/60]`
(`0x821BE9C8` = this frame), for the call only, so judging and Timing Offset
feel the same at any rate. Note selection (`64EA8`) still uses the game's own
span.

Below ~52 FPS (a slow PC; issue #6's Intel HD 610 runs songs at 23-25) the
same code went wrong three ways (2026-12-26, `src/judge_timing.h`, unit test
`bbr_judge_tests`): presses were graded a whole frame early; the rocket update
`sub_82081C18` (counts each rocket's time left `+0x40` down by the frame time,
grades it through `66700` at 0, a miss while `+11` is still 2) ran out a rocket
before a press made in time but read on the next frame could take it; and that
miss was graded against the two-frame-old span, which at 23 FPS often still
holds T, so the game showed "Perfect" (and counted a Perfect) for a rocket it
scored as missed. Also, press matching (`64EA8`, f1 = the previous frame's
song time, must be inside the rocket's window) dropped presses made early in
the window but read a frame later. Now, below ~52 FPS only: presses are
matched at the middle of their frame, 1/120 back (the previous frame's time at
60), kept inside the window's end; a pressed rocket is graded against a
1/60 s span on the middle of its press frame, 1/60 back (exactly the game's
span at 60); an unpressed rocket gets one more frame while its window was still
open 1/60 s after the last frame (as at 60); a miss is graded a whole target
width away, so it shows Missed. Between ~52 and ~70 FPS the game's own code
runs. Checked in play with a test-only trace and autoplayer (not committed) at
60, 30, 23 and 15 FPS (Hard): no Perfect misses, the late end of the window
back at T + W/2 - 1/60, no early presses dropped, grades by press time as at
60. Still to check in play: firework particles and menu animations at 120
and 240.

The Resolution row's own scale (720p 1x, 1080p/1440p 2x, 4K 3x) is now used
only when Render Scale is Auto. Configs that saved a non-default
`resolution_scale` before this option are migrated to Auto, so their picture
does not change. Reset Display Settings also restores the graphics defaults.
CAS and FSR 1 use the SDK's prebuilt shader bytecode; the SDK patch defines
`REX_HAS_FIDELITYFX_SDK` in `include/rex/ui/presenter.h` so every module sees
the same paint-config layout. No FidelityFX download or GPU ABI change is
involved. Temporal FSR 2/3 is not offered. With VSync on, the D3D12 presenter
no longer presents with `ALLOW_TEARING` (no tearing in fullscreen). On Vulkan the
app clears `vulkan_allow_present_mode_immediate` while VSync is on (mailbox/FIFO,
no tearing; applies when the swap chain is next created); guest
vblank is still a 60 Hz software timer, see `docs/performance-investigation.md`.

### Timing, input and start-up fixes (2026-11-28, untested)

Written in the cloud: compile-checked against the SDK headers, never run.
Test on a PC before a release. The BSD notice for the adapted code is in
`packaging/licenses/` (owner's choice: no other credit).

- `src/song_clock.cpp` (`sub_82080928`): smoothed song clock (fixes arrow
  judder from the ~5 ms audio position steps) and, with `bbr_audio_sync`
  (default on), the song time moved back by the host audio queue
  (`audio_maxqframes` x 5.33 ms, 42.7 ms by default). At the end of a song or
  in the fail slow-down the shift is handed back so the song still finishes.
  Endurance keeps its measured tempo across laps and pauses. On first start
  `OnPostSetup` resets a non-zero `bbr_timing_offset_ms` to 0 once
  (`bbr_audio_sync_offset_reset = 1` records it). `bbr_smooth_song_clock` and
  `bbr_audio_sync` are config-only switches for A/B tests.
- `src/frame_step.cpp` (`sub_82077100`): the fade step (`0x821D4330`, set once
  to 1/60 by the game) and the fail slow-down step (`0x821A0794`, 0.01 per
  frame) follow the real frame time, so VSync off or a slow PC no longer
  changes them. After 300 frames (5 seconds on a
  slow PC) it ends the startup guard.
- `src/startup_guard.h`: `cache/starting.txt` is written at each start; if it
  is still there next time, `cache/shaders` is deleted (a crash during shader
  translation can save garbage that kills every later start).
  `cache/plume-starts.txt` counts unfinished starts with Plume in a row; at
  three, this version uses Classic without changing `bbr_renderer`.
- `cmake/version_info.cmake`: company, product and version details for the DLLs
  (`Build-Sdk.ps1` hands it to the SDK). Its version must match `src/game.rc`.
- SDK patches from a player's logs (Pentium 4417U, HD 610, 2026-12-24):
  `CommandProcessor::ReinitializeContext` forgets the active shaders, which a
  Render Scale change has just deleted (0xC0000005 in rexgpu-native.dll);
  `timer_queue.cpp` sleeps until the next timer instead of spinning (a quarter
  of a core there); the "too few processor cores" warning is logged once, not
  for every vblank.
- `src/intro_skip.cpp` (`sub_820A3FB0`, `sub_820A3DA8`): the UI clock runs 16x
  until the title screen is requested (safety stop after 45 s). Off by
  default and hidden (no menu row) since 2026-11-29 at the owner's request;
  `bbr_skip_intro = true` in the config turns it on for testing.
- `src/crash_report.cpp`: unhandled exceptions and aborts write
  `logs/crash_<date>_<time>.dmp` and `.txt` (newest five kept). The log starts
  with Windows/CPU/memory. `bbr_crash_test = true` crashes on purpose.
- SDK (`patches/sdk.json`): the SDL driver latches each button press until the
  game has read it (at least 25 ms) and reads pads every 1 ms on a thread
  (`hid_sdl_poll_thread`); the guest vblank ticks on `DwmFlush` when VSync is
  on and the measured display rate is within 4% of the guest rate (else an
  evener timer; `vblank_display_sync`); `WAIT_REG_MEM` yields instead of
  sleeping. `Apply-SourcePatches.ps1` now restores a file from git when an
  older manifest had patched it, so an existing `out/dependencies` checkout
  can be patched again; run `tools/Build-Sdk.ps1`.

## 8. Prioritized next work

1. Resolve release strategy with the owner: current `main` versus protected old
   `v0.9.1` release. Prefer a newly authorized version over silently moving tags.
2. If codegen crash `0xC0000409` recurs, capture the isolated staging logs and
   toolchain details, reproduce on the pinned SDK, investigate the crash instead
   of relaxing hashes. Fresh regeneration must remain a release requirement.
3. Wider real-controller two-player/hot-plug, high-DPI, timing/audio and long-run
   testing; preserve existing single-player behavior.
4. Improve targeted regression coverage for any future changes to guest menu
   hooks, import transactions or save migration. Do not expand into other games.
5. Consider signing/notarizing Windows distribution through an owner-approved
   signing process; keep private signing keys outside Git. No security bypasses.

## 9. Packaging, references and handoff policy

`tools/Make-Release.ps1` (or `Make Release.bat`) builds/packages the launcher and
matching dependency-source ZIP. Lower-level commands are `Build-Launcher.ps1`,
`Package-Launcher.ps1 -PortableFolder ...` and
`Package-DependencySource.ps1 -Destination ...`. The portable packager uses an
allowlist; never ZIP an imported installation. SHA-256 manifests/sidecars are
produced. A separate project Source.zip is unnecessary: GitHub's tagged source
archive suffices **only when the tag matches the actual binaries**.

Release names at the current version:
`Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.zip` and
`Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9-Dependency-Source.zip`.
Version is currently duplicated in `VERSION`, native resource/title constants,
managed assembly metadata and packaging defaults; update consistently only with
owner approval. This handoff does not create/move a tag or change release assets.

References and attribution:

- [Pinned ReXGlue source](https://github.com/rexglue/rexglue-sdk/tree/3eb9b511b4140d2769e27be63eae57d41bfa2afa)
  and its fetched `docs/`, `.gitmodules`, CMake dependency definitions.
- [Performance/aspect-ratio/renderer investigation](docs/performance-investigation.md).
- [Launcher notes](docs/launcher.md), [patch notes](patches/README.md),
  [runtime dependency-source/relink instructions](packaging/DEPENDENCY-SOURCE.txt).
- [Velocity](https://github.com/hetelek/Velocity) and Free60 STFS format research
  informed extraction; preserve `LICENSE-Extract-STFS.txt` attribution.
- [Third-party notices](packaging/licenses/THIRD_PARTY_NOTICES.txt), root
  [LICENSE](LICENSE) and [security policy](SECURITY.md).

Before handing new work back: review `git diff`/staged names, keep private input
and translated code ignored, run tests appropriate to the change, report actual
verification limits. Do not trust stale ignored build output as a clean build.

## 10. Clean-checkout verification for this handoff

Verified on 3 November 2026 in a separate Git clone, with the pending handoff
tooling changes applied. No existing SDK install, compiled output or generated
game source was copied into it. Dependencies were fetched from their public
upstreams rather than reused from a local modified SDK.

| Check | Result |
|---|---|
| Public dependency fetch | Pinned SDK and all 15 required submodules verified; 21 SDK patches applied |
| SDK build/install | PASS, new build/cache/install directories; upstream compiler warnings remain |
| STFS extraction | PASS using a private synthetic STFS container made from locally owned extracted game data; not a new retail-container acquisition |
| Fresh generation | PASS with freshly built SDK, all 16 hashes verified; four deterministic patches applied |
| Compare with prior working source | All 16 generated files match byte-for-byte |
| Native Release build | PASS from the new generated source and SDK |
| Managed launcher build | PASS, .NET 4.8 executable and GPU ABI 2 check |
| Managed regression suite | 89 checks passed |
| Native tests | Input, profile/welcome, timing and offline multiplayer programs passed |
| Runtime smoke test | Fresh import completed, Play launched native title screen; log confirmed GPU/input/audio initialization and normal window-close exit |
| Repeat launch without package | Package moved outside the portable folder; second runtime log confirmed successful initialization, cached shaders and normal exit (no second visual capture) |
| Portable packaging | Allowlist-based clean ZIP built before importing any assets |
| Personal-path scan | Clean portable payload passed `Test-PublicFiles.ps1` before importing |
| Ignore boundaries | Private extensionless package, XEX, ISO, keys, resources, generated code and build paths are ignored |

The deeper clone initially exposed a path-length failure in migration tests.
The test executable lacked the production .NET target/long-path switches and
Windows manifest. It now uses the same settings; the full suite passed in the
same deep checkout. No production gameplay behavior was changed for the handoff.
The documented multiplayer test invocation was also corrected to supply a new
fixture directory.

This is a build/launcher/title-screen check, not exhaustive gameplay or
real-controller testing, an antivirus certification, or proof that every possible
game container works. Local build logs, fixtures and imported assets remain in
ignored `out/`/`private/`, not in GitHub. No tag or release download was changed.
