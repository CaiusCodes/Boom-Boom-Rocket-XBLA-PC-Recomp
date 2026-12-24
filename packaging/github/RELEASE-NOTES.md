# Boom Boom Rocket XBLA PC Recomp v0.9.3

## Changes since v0.9.2

- **Runs on processors without AVX2.** Earlier versions stopped at launch with
  error 0xc0000142 or 0xc000001d on Pentium and Celeron PCs, 2nd and 3rd
  generation Intel Core and AMD FX. The game now needs only SSE4.2, on Windows
  and Linux.
- **Windows 10 before version 2004** uses the Classic renderer. Plume needs a
  newer Direct3D 12 there and could not start. If Plume fails to start on any
  other PC, the game switches to Classic and restarts once.
- **Clearer start errors**: when Windows cannot start the game, the launcher
  says why.

## v0.9a: changes since v0.9

- **Player Name** in Help & Options > Settings, under Music volume: pick one of
  the built-in names with left/right, or press A (E on the keyboard) or click
  the row to type your own (up to 15 letters, numbers, spaces, - or _).
- Check for Updates treats a letter revision such as 0.9a as newer than 0.9.

## v0.9: changes since v0.9.1 — November 2026

- New **Help & Options > Graphics** page with every display option as a row,
  all applied while the game runs:
  - **Render Scale** 1x / 2x / 3x (1x by default, the lightest setting).
  - **Upscaling** Bilinear, **FSR 1** or **CAS** sharpening.
  - **Anti-Aliasing** Off, FXAA or FXAA High.
  - **Texture Filter** game default or anisotropic 2x to 16x.
  - **Aspect Ratio** 16:9 (default) or **4:3** (centre of the picture,
    pillarboxed), switching live.
  - Display Mode, Resolution, VSync, Show FPS and Reset Display Settings.
- **VSync without tearing**: with VSync on, fullscreen no longer tears.
- **Run Setup** in Help & Options > Settings reopens the setup window
  (re-import the game package, add DLC, choose Extras) and Play returns to the
  game. Saves and settings are kept.
- **Vulkan support**: the graphics plugin now contains Direct3D 12 and Vulkan.
  Direct3D 12 stays the default; PCs without a Direct3D 12 GPU use Vulkan
  automatically.
- **Older CPU check**: on a processor without AVX2 the launcher now says so
  clearly instead of the game silently not opening.
- Low-end friendly defaults out of the box (1x render scale, bilinear, no AA).

## Install / update

Extract the complete portable ZIP into a writable folder and open
**Boom Boom Rocket.exe**. Users must supply their own legally obtained game
package and, optionally, the Rock Pack DLC. This project does not distribute the
original package, XEX, graphics, sound, music or other game data.

```text
Boom Boom Rocket/
├── Boom Boom Rocket.exe
├── resources/
├── README.txt
└── licenses/
```

The internal native runtime, imported assets, configuration, DLC and saves live
under `resources/`. Move or back up the complete folder together. A desktop
shortcut must be recreated if the portable folder is relocated.

For existing single-launcher copies, replace the supplied files, including the
runtime files under resources; retain imported assets, userdata and your saved
`boom_boom_rocket.toml`. Defaults do not overwrite saved settings.
Older Setup/Game copies can migrate compatible assets, settings and saves from
`Game/resources` when the new ZIP is extracted into the same portable root.
Old directories remain untouched; conflicting user-data destinations are rejected
rather than silently overwritten.

## Preserved features

- Native Windows recompilation using pinned ReXGlue, not an Xenia launcher.
- Keyboard, mouse and controller support; Space is Bonus Run during gameplay,
  Enter starts and Escape pauses/resumes during gameplay or goes back in menus.
- Native display settings, VSync on by default, optional FPS display and manual
  timing calibration. Automatic rocket labels retain user-saved preferences.
- Experimental local two-controller multiplayer, with separate offline profiles.
- Original menu improvements, including removal of unsupported achievement and
  leaderboard entries, first-play chooser bypass and clean desktop exit.
- MIT-licensed project integration/tooling, preserved third-party notices and
  matching dependency sources. MIT does not license the original game or assets.

## Validation and limitations

- 244 automated input/settings checks passed, including graphics API choice,
  aspect ratio, Graphics page rows, Run Setup row and PC string IDs. Fresh
  regeneration was verified against the recorded patched hashes.
- Launched locally on Windows 11 with both Direct3D 12 (automatic) and forced
  Vulkan: no errors; Vulkan uses a no-tearing present mode with
  VSync on. The Graphics page, 4:3 and Run Setup were tested in game on D3D12.
- Vulkan is a fallback for PCs without a Direct3D 12 GPU. It has had less
  in-game testing than Direct3D 12; please report any Vulkan-only problems.
- The game needs an AVX2 (x86-64-v3) CPU. Older CPUs now get a clear message.
- Packages are validated against the supported executable revision, not Title ID
  alone. Other executable revisions require compatibility testing.
- Executables remain unsigned, with no packer, self-extraction or administrator
  rights. SmartScreen may warn on a new download; do not disable Windows security.

## Downloads

- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9a.zip` — portable tool, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9a-Dependency-Source.zip` — matching SDK and
  library source/licences. This is for developers and licence compliance, not play.
- GitHub's tagged source archive contains the project integration, tooling and
  deterministic patches; no separate project Source.zip is needed.

Immutable supplied-file SHA-256 checksums are inside resources/SHA256SUMS.txt.

### Download SHA-256

```text
8679ECFAFCDB43C266CBA3051B780DE3DF14E55EC096F249EE73973BB5EB58ED  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9a.zip
80ED89D3930ABFC1F5C49F28BD5A9108637CD03B9EE7FB6CFA9E533DB858F35D  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9a-Dependency-Source.zip
```
