# Troubleshooting

## Setup won't accept my package

- Select the **base game package**: the extensionless file in `5841086A/000D0000`, not a ZIP, the DLC or a `default.xex` from another game. An unpacked copy also works: choose its `default.xex` or its folder.
- Only the supported Boom Boom Rocket XBLA build (Title ID `5841086A`) is accepted. Setup checks the game executable's SHA-256:

  `B1BC45589CEC79E375E23FC48C122FA5902A2DFD6E3C9C765064DCD9E1A8709B`

- Extract the release to a folder you can write to. Program Files and other protected folders don't work.
- On Linux, the file chooser needs kdialog or zenity. Without them, give the package on the command line: `"./Boom Boom Rocket.sh" <package or folder>`. The import also needs Python 3.

## Updating from an older install

Older installs used a separate setup executable and a `Game` folder. Extract the new release into the same folder and run it: your game files, saves and settings are imported automatically. The old folder is copied, not moved, so it stays as a backup; delete it yourself once you've checked the new copy.

## The game won't start (0xc0000142 or 0xc000001d)

- Versions up to v0.9.2 need a processor with AVX2. On older or budget CPUs (Pentium and Celeron, Core 2nd and 3rd generation, AMD FX) Windows stops the game with **0xc0000142** or **0xc000001d**. Newer versions need only SSE4.2, which nearly every 64-bit CPU from 2011 on has.
- Install the latest Microsoft Visual C++ Redistributable (x64) from Microsoft and restart the PC.

## Graphics

- On Windows the game uses the **Plume** renderer (Direct3D 12). If a start with Plume doesn't finish, the next start tries it again; after three in a row, this version of the game uses **Classic**, which is much slower on a weak graphics chip. To make it try Plume again, delete `resources/userdata/cache/plume-starts.txt`. To always use Classic, set `bbr_renderer = "classic"` in `resources/boom_boom_rocket.toml`.
- Without a Direct3D 12 GPU, Windows switches to Vulkan by itself. Linux and Proton always use Classic.
- If the game runs slowly, lower **Render Scale** to 1x or turn off anti-aliasing under **Help & Options → Graphics**. On a weak graphics chip with Windows, turn on **Low Effects** too, then try **Render Scale** 0.75x, which is a little softer.
- With V-Sync on, a Frame Rate above your display's refresh rate turns V-Sync off so the game can reach it.

## Visualiser music on Linux

Your own music is decoded with ffmpeg, or with GStreamer when ffmpeg is missing. SteamOS has both. Without either, only WAV files play.

## Two-player

Local two-player needs two controllers connected before the game starts. Keyboard and mouse control player 1 only.

## Logs and crash reports

Logs, crash dumps and crash reports are in `resources/logs`. When you [open an issue](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/issues), attach the newest log and any crash file, after checking them for personal folder paths. Never attach game files.
