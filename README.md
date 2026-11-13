# Boom Boom Rocket XBLA PC Recomp

A native Windows PC port of **Boom Boom Rocket**, the Xbox Live Arcade rhythm game by Bizarre Creations, built using [ReXGlue](https://github.com/rexglue/rexglue-sdk) static recompilation.

Play in **windowed or fullscreen up to 4K**, in 16:9 or 4:3, with render scaling, FSR 1 / CAS upscaling, keyboard and mouse controls, the Boom Boom Rock Pack DLC, and a Visualizer that sets off fireworks to **your own music**. No emulator required.

**Free and open-source.**

Like the recomp and want to support future projects? You can
tip me on [Ko-fi](https://ko-fi.com/caiuscodes).

[![Support me on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/caiuscodes)

![Boom Boom Rocket Title Screen](docs/screenshots/title-screen.png)

> **You must provide your own copy of Boom Boom Rocket XBLA.** No original game files or assets are distributed with this project. The launcher imports the required files from your Xbox 360 game package (and the optional Rock Pack DLC) during first-time setup.

## Download & Installation

**[Download the latest release](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases)**

1. Download the latest ZIP and extract the whole folder somewhere writable (not Program Files).
2. Run `Boom Boom Rocket.exe`.
3. Select your Boom Boom Rocket XBLA package using **Browse package**, drag and drop it onto the window, or place it alongside the executable for automatic detection. Packages are often extensionless; don't pick a ZIP or `default.xex`.
4. Optionally add the **Boom Boom Rock Pack DLC** with **Browse DLC (optional)**.
5. Choose your extras: start in fullscreen, create a desktop shortcut, and an optional folder of your own for saves and user data.
6. Click **Play**.

![Setup window](docs/screenshots/setup.png)

After setup, simply run `Boom Boom Rocket.exe` to play. Your original game package is no longer needed and is never modified.

**To reopen setup:** select **Help & Options → Settings → Run Setup**. It closes the game, lets you re-import your package, add DLC or change extras, and **Play** takes you back in. (`"Boom Boom Rocket.exe" --manage` also works.)

The installation is portable, with imported game files, saves, settings and DLC stored inside the game folder under `resources\`. No administrator access or registry changes are needed. Saves and user data can be kept in another folder instead (another drive or a synced folder): tick **Keep saves and user data in another folder** in setup. Your existing saves are copied there and the old folder is kept as a backup.

### System Requirements

- Windows 10 or 11 (64-bit)
- AVX2-capable CPU (Intel 4th-gen Core "Haswell" / AMD Ryzen or newer); the launcher tells you if your CPU is too old
- DirectX 12 graphics card, with automatic Vulkan fallback when no DirectX 12 GPU is found
- Integrated graphics supported, with low-end friendly defaults out of the box
- .NET Framework 4.8 (included with Windows 10 and 11)
- Your own Boom Boom Rocket XBLA package (Title ID `5841086A`, supported build only)

## Features

### Graphics & Performance

- **Native PC Rendering:** DirectX 12 with automatic Vulkan fallback
- **Up to 4K resolution** with fullscreen and windowed modes
- **V-Sync** and optional FPS counter
- **Aspect Ratio:** 16:9 (default) or 4:3, switching live
- **Render Scale:** 1x, 2x or 3x
- **FSR 1 and CAS** upscaling, **FXAA** anti-aliasing and anisotropic texture filtering
- Every option lives on the in-game **Help & Options → Graphics** page and applies without a restart

![Graphics page](docs/screenshots/graphics.png)

![Single-player gameplay](docs/screenshots/gameplay.png)

### Controls & Quality of Life

- Full **keyboard and mouse** support, including mouse selection in menus and mouse-wheel scrolling on song lists
- **Xbox controller** support, with automatic controller or keyboard rocket labels (or pick your own)
- Native PC settings menus inside the game's own Help & Options
- Manual **Timing Calibration** to match your display and audio latency
- **Visualizer with your own music:** pick MP3, WAV, FLAC, WMA or AAC/M4A files from your PC and the fireworks follow the song
- **Boom Boom Rock Pack DLC** import during setup, or later from **Download Content** on the main menu
- Built-in update checker
- Portable installation, with an optional separate folder for saves and user data

![Main menu](docs/screenshots/main-menu.png)

![Game modes](docs/screenshots/game-mode.png)

### Multiplayer

- Experimental **local two-player** Battle and Endurance
- Needs two Xbox-compatible controllers connected before launch
- Keyboard and mouse control player 1 only

## Keyboard & Mouse Controls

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
| X on the Visualizer | Choose music files from your PC |

The full keyboard and gamepad layouts are shown in-game under **Help & Options → Keyboard Controls** and **Gamepad Controls**. Without a controller the title screen says *Press Any Key*, and controller button hints are hidden.

In Settings, left click cycles a value, E or A saves, and right click or Esc goes back.

To change your player name, go to **Help & Options → Settings → Player Name**. Left and right pick a name from the built-in list. Press E or A, or click the row, to type your own (up to 15 letters, numbers, spaces, `-` or `_`). Enter saves it, and Esc or B cancels.

![Help & Options](docs/screenshots/help-options.png)

![Settings](docs/screenshots/settings.png)

## Improvements & Fixes

Alongside the PC enhancements, several console-only features have been reworked for PC:

- The Visualizer reads music files from your PC instead of the Xbox 360 music player.
- The profile welcome message and first-play rocket chooser are skipped, while profile saves are kept.
- Rocket labels and menu text show keyboard or controller prompts to match how you play.
- Message boxes and menus can be used with the mouse.
- Download Content opens the PC DLC import instead of the Xbox Marketplace.

For detailed changes, see the [GitHub Releases](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases).

## Updates

Check for new versions through **Help & Options → Settings → Check for Updates**. It compares your version with the latest release and offers to open the release page; the game keeps running.

To update, download the latest release ZIP and extract it over your existing installation. Your imported game files, DLC, saves and settings are kept.

Older installations using a separate setup executable and `Game` folder are imported automatically when you extract the new ZIP into the same folder; the old folder is left untouched as a backup.

## Known Limitations

- Windows only.
- Only the supported Boom Boom Rocket XBLA build (Title ID `5841086A`) is accepted. The launcher checks the game executable's SHA-256: `B1BC45589CEC79E375E23FC48C122FA5902A2DFD6E3C9C765064DCD9E1A8709B`.
- Xbox Live, online multiplayer, leaderboards, the achievements screen and the Marketplace are unavailable.
- Local two-player is experimental; controller hot-plugging and long sessions need more testing.
- Windows SmartScreen may warn about the unsigned executable.

## Reporting Issues

Found a bug? [Open a GitHub Issue](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/issues) and include your latest log from:

`resources\logs\`

Check the log for personal folder paths before sharing it, and never attach original game files.

## Building from Source

You need Git, CMake 3.25+, Ninja, Clang 18+, Windows PowerShell and the Visual Studio C++ Build Tools with the Windows SDK, plus your own game package. From the project folder:

```powershell
./tools/Setup-Sdk.ps1
./tools/Regenerate.ps1 -GamePackage "PATH_TO_YOUR_ORIGINAL_PACKAGE"
cmake --preset win-amd64-release
cmake --build --preset win-amd64-release --target boom_boom_rocket
./tools/Build-Launcher.ps1
```

ReXGlue is fetched and pinned automatically, project changes are applied as verified patches (see [patches/README.md](patches/README.md)), and translated game code is never committed. `Make Release.bat` builds and packages a release. See [HANDOFF.md](HANDOFF.md) for the full build procedure, architecture and testing, and [docs/launcher.md](docs/launcher.md) for launcher details.

## Development & Credits

This project builds upon the work of:

- [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and contributors – Static recompilation framework.
- Extract-STFS – Xbox 360 package extraction.
- FFmpeg, libmspack and the other dependencies listed in [packaging/licenses](packaging/licenses).

The project's own port, launcher and tooling code is released under the [MIT License](LICENSE). Original or translated Boom Boom Rocket code and assets are **not** covered by it. Third-party dependencies retain their respective licences; see [packaging/licenses](packaging/licenses). FFmpeg and libmspack are LGPL components, and their source with rebuild instructions ships in the matching `Dependency-Source` ZIP on each release.

---

*Boom Boom Rocket, Bizarre Creations, Xbox and Xbox 360 are trademarks or property of their respective owners. This is an independent fan project and is not affiliated with or endorsed by the rights holders. Screenshots are documentation, not installable game assets.*
