<div align="center">

# Boom Boom Rocket XBLA PC Recomp

<img src="docs/screenshots/title-screen.png" alt="Boom Boom Rocket title screen" width="100%">

A native Windows and Linux PC port of **Boom Boom Rocket**, Bizarre Creations' 2007 Xbox Live Arcade rhythm game.

Up to 4K and **240 FPS**, ultrawide, keyboard and mouse, and a Visualiser that sets off fireworks to your own music.

### [Download&nbsp;for&nbsp;Windows](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases/latest) &nbsp;·&nbsp; [Download&nbsp;for&nbsp;Linux](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases/latest)

<em>Requires your own copy of Boom Boom Rocket (XBLA).<br>No original game files or assets are included.</em>

Free and open-source.

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

</div>

## Features

### Graphics & Performance

- **Renderers:** Plume (Direct3D 12) by default on Windows; Classic on Vulkan, Linux and Proton, with an automatic switch to Classic if Plume can't start
- **Resolution:** up to 4K, fullscreen or windowed
- **High frame rates:** 60 (default), 90, 120, 180 or 240 FPS, your display's refresh rate or Unlimited, with the same song speed and hit timing at any rate
- **Display options:** V-Sync and an FPS counter
- **Aspect ratio:** 16:9 (default), 4:3, or ultrawide 21:9 and 32:9, switching live
- **Render scale:** 1x, 2x or 3x, or 0.75x for weak graphics chips (Windows)
- **Image quality:** FSR 1 or CAS upscaling, FXAA anti-aliasing and anisotropic filtering
- **Low-end friendly:** integrated graphics are supported, with light default settings

### Controls & Quality of Life

- **Keyboard and mouse:** full support, with mouse control in menus, message boxes and song lists
- **Controller support:** Xbox controllers and the Steam Deck's own controls
- **Dynamic input prompts:** rocket labels and menu text show keyboard or controller prompts to match how you play
- **PC settings in the game:** Graphics and Settings pages inside the game's own Help & Options
- **Timing Calibration:** match the game to your display and audio latency
- **Update checker:** Check for Updates in the Settings page
- **Portable installation:** game files, saves and settings stay in the game folder, with an optional separate folder for saves

### Music & DLC

- **Visualiser with your own music:** pick music files from your PC and the fireworks follow the song (MP3, WAV, FLAC, WMA, AAC and M4A on Windows; Linux also plays OGG and Opus)
- **Boom Boom Rock Pack DLC:** import it during setup, or later from **Download Content** on the main menu

### Multiplayer

- **Local two-player (experimental):** Battle and Endurance, with two controllers connected before launch; keyboard and mouse control player 1 only

### PC Changes

- **Visualiser:** reads music files from your PC instead of the Xbox 360 music player
- **Profiles:** the profile welcome message and first-play rocket chooser are skipped, and profile saves are kept
- **Download Content:** opens the PC DLC import instead of the Xbox Marketplace

## Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/screenshots/gameplay.png" alt="Single-player gameplay"></td>
    <td width="50%"><img src="docs/screenshots/main-menu.png" alt="Main menu"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/game-mode.png" alt="Game mode selection"></td>
    <td width="50%"><img src="docs/screenshots/help-options.png" alt="Help & Options"></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/screenshots/graphics.png" alt="Graphics page"></td>
    <td width="50%"><img src="docs/screenshots/settings.png" alt="Settings page"></td>
  </tr>
</table>

## Download & Installation

1. Download the [Windows or Linux release](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases/latest) and extract it to a folder you can write to (not Program Files).
2. Run `Boom Boom Rocket.exe` on Windows or `Boom Boom Rocket.sh` on Linux.
3. Select your Boom Boom Rocket XBLA package, the extensionless file in `5841086A/000D0000`. A folder that holds it also works: drop it on the setup window on Windows, or give it to `Boom Boom Rocket.sh` on Linux. On Windows you can add the optional **Boom Boom Rock Pack DLC** here too.
4. Click **Play** on Windows. On Linux the game starts as soon as the import finishes.

The first launch imports the game and only happens once. Your original package is never changed and isn't needed afterwards.

**To reopen setup:** select **Help & Options → Settings → Run Setup**. On Windows it opens the setup window again, where you can re-import the package, add DLC or change extras; `"Boom Boom Rocket.exe" --manage` also works with the game closed. On Linux it opens the file chooser to import the package again (close it to keep your current files); `"./Boom Boom Rocket.sh" --setup` does the same.

Playing on a Steam Deck? See [Steam Deck setup](docs/steam-deck.md).

### System Requirements

- **Windows:** Windows 10 or 11 (64-bit) with a Direct3D 12 graphics card, with automatic Vulkan fallback when no Direct3D 12 GPU is found. The launcher uses .NET Framework 4.8, included with Windows 10 and 11
- **Linux:** 64-bit (x86-64) with glibc 2.39 or newer, a Vulkan 1.2 driver, Python 3 for the import, and PipeWire or PulseAudio
- **CPU:** 64-bit with SSE4.2 (x86-64-v2), usually 2011 or newer. AVX and AVX2 are not needed.
- Your own Boom Boom Rocket XBLA package (Title ID `5841086A`, supported build only)

## Controls

Select **Help & Options** on the main menu, with the keyboard, mouse or a controller, to find the PC settings on the **Graphics** and **Settings** pages. Controllers use the original console controls. Keys can't be rebound yet.

<details>
<summary><b>Default keyboard and mouse controls</b></summary>

<br>

| Key | Action |
|---|---|
| W, A, S, D or Arrow Keys | Rocket directions / Menu navigation |
| Space | Bonus Run during gameplay / Start in menus |
| Enter | Start / Pause |
| Esc | Pause during gameplay / Back in menus |
| E or Left Click | A / Confirm |
| B, Backspace or Right Click | B / Back |
| X, Y | X and Y buttons |
| Mouse Wheel | Scroll song lists |
| X on the Visualiser | Choose music files from your PC |

</details>

## Updates

Use **Help & Options → Settings → Check for Updates**. On Windows it compares your version with the latest release and offers to open its page; on Linux it opens the releases page in your browser. Nothing is downloaded automatically, and the game keeps running. Extract a new release over your existing folder to update: your game, DLC, saves and settings are kept. See the [releases](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases) for detailed changes.

## Known Limitations

- Local two-player is experimental; controller hot-plugging and long sessions need more testing.
- Plume isn't used on Linux or under Proton, which use the Classic renderer.
- On Linux, kdialog or zenity is needed for the file chooser; without them, give the package on the command line.
- Windows SmartScreen may warn about the unsigned executables.

## Reporting Issues

Close the game, then [open a GitHub Issue](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/issues) and attach the newest log from `resources/logs`, plus the crash dump or crash report there if there is one. Check the log for personal folder paths first, and never attach game files. Say what happened and where in the game.

Setup won't accept your package, or something else isn't working? See [Troubleshooting](docs/troubleshooting.md).

## Building from Source

You need your own game package for either platform; translated game code is never committed. ReXGlue is pinned and patched automatically from verified patches (see [patches/README.md](patches/README.md)).

**Windows:** with Git, CMake, Ninja, Clang and the Visual Studio C++ Build Tools, run `tools/Setup-Sdk.ps1`, `tools/Regenerate.ps1`, the `win-amd64-release` CMake preset and `tools/Build-Launcher.ps1`. `Make Release.bat` builds and packages a release.

**Linux:** build the pinned SDK with `patches/sdk.json` applied, run `tools/regenerate.sh`, build with the `linux-amd64-release` CMake preset (clang 20), then package with `tools/make_linux_release.sh`.

The commands for both are in [docs/BUILDING.md](docs/BUILDING.md). See [HANDOFF.md](HANDOFF.md) for architecture and testing, and [docs/launcher.md](docs/launcher.md) for launcher details.

## Development & Credits

- [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and contributors – Static recompilation framework.
- Extract-STFS – Xbox 360 package extraction.
- FFmpeg, libmspack and the other dependencies listed in [packaging/licenses](packaging/licenses).

The project's own port, launcher and tooling code is released under the [MIT License](LICENSE). Original or translated Boom Boom Rocket code and assets are **not** covered by it. Third-party dependencies keep their own licences; see [packaging/licenses](packaging/licenses). FFmpeg and libmspack are LGPL components, and their source with rebuild instructions ships in the matching `Dependency-Source` ZIP on each release.

---

*Boom Boom Rocket, Bizarre Creations, Xbox and Xbox 360 are trademarks or property of their respective owners. This is an independent fan project and is not affiliated with or endorsed by the rights holders. Screenshots are documentation, not installable game assets.*
