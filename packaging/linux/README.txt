BOOM BOOM ROCKET XBLA PC RECOMP - v@VERSION@ for Linux (x86-64)
================================================================

You need your own legally obtained original Boom Boom Rocket XBLA package.
No original Xbox executable, graphics, music, sound or game data is supplied.
Boom Boom Rock Pack DLC is optional and must also be supplied by you.

FIRST LAUNCH
------------
Extract the whole archive to a writable folder, for example:
  tar -xzf Boom-Boom-Rocket-XBLA-PC-Recomp-v@VERSION@-linux-x86_64.tar.gz
and run "Boom Boom Rocket.sh" (double-click it, or start it from a terminal).
The first time, it asks for your Boom Boom Rocket package: the file in
5841086A/000D0000 (its name is 42 letters and digits, with no extension). An
unpacked copy also works: select its default.xex. A package in this folder,
in Downloads or on the Desktop is found automatically. The import takes a few
seconds, then the game starts. Later runs start the game at once. The original
package is only read; you can move or delete it afterwards.

You can also give the package on the command line:
  "./Boom Boom Rocket.sh" <package, a folder holding it, unpacked folder or default.xex>

STEAM DECK / STEAM
------------------
Native: no Proton is needed. In desktop mode, add "Boom Boom Rocket.sh" to
Steam as a non-Steam game (Steam > Games > Add a Non-Steam Game), run it once
there to import your package, then play from Game Mode.
Frame Rate: the game runs at 60 FPS by default. The Steam Deck OLED's screen
runs at 90 Hz, so in Game Mode either set Help & Options > Graphics > Frame Rate
to 90, or set the Deck's refresh rate to 60 Hz (Quick Access > Performance),
for the smoothest picture. 60 FPS uses the least battery: on a Deck OLED a song
took about 8 W at 60 FPS and 13 W at 90 FPS.

DLC / SETUP / UPDATES
---------------------
Download Content on the main menu adds the Boom Boom Rock Pack DLC: select the
DLC package (in 5841086A/00000002); the game closes, imports it and starts
again. From a terminal: "./Boom Boom Rocket.sh" --dlc [DLC package].
Run Setup (Help & Options > Settings) lets you import the game package again;
close the file chooser to keep your current files. Saves and settings stay.
Check for Updates opens the releases page in your browser.
--fullscreen or --windowed starts the game in that window mode.
--<setting>=<value> sets a game setting for that run (also as Steam launch
options), for example --frame_rate_limit=90.
"./Boom Boom Rocket.sh" --prepare --game <path> imports without starting and
without any window (used by RecompLauncher's Easy Setup). It prints
"progress 0.50 Text" lines and exits 0 when the game is ready, or 1 with the
reason.

FOLDER LAYOUT
-------------
Boom Boom Rocket/
  Boom Boom Rocket.sh    Launcher: imports your package, then starts the game
  resources/             The game, its libraries, imported assets, settings, saves
  README.txt
  licenses/
resources/assets is the imported base game; resources/userdata holds saves,
DLC and caches; resources/boom_boom_rocket.toml holds your settings;
resources/logs holds logs and crash reports. Keep the folder together when
moving or backing it up. Extract future updates over the same folder: your
settings, saves and imported files are kept.

GRAPHICS
--------
Linux uses the Vulkan renderer. Help & Options > Graphics has Display Mode,
Resolution, VSync, Show FPS, Frame Rate, Render Scale, Upscaling,
Anti-Aliasing, Texture Filter and Aspect Ratio, as on Windows.

REQUIREMENTS / LIMITATIONS
--------------------------
64-bit Linux with glibc 2.39 or newer (SteamOS 3.7+, Ubuntu 24.04+, Fedora 40+,
Arch), an SSE4.2-capable CPU (x86-64-v2), a Vulkan 1.2 GPU driver (Mesa RADV, ANV or the
NVIDIA driver), Python 3 (for the import) and PipeWire or PulseAudio.
kdialog or zenity shows the file chooser and messages; without them, give the
package on the command line.
Visualiser: press X (or choose Select Music) to play your own music files to
the fireworks. ffmpeg decodes them, or GStreamer when ffmpeg is missing
(SteamOS has both); without either, only WAV files play.
The Windows release also runs under Proton (see its README).
Local multiplayer needs two controllers and remains experimental.
Xbox Live, system achievement UI, Marketplace and online leaderboards are absent.

CONTROLS
--------
WASD or arrows: D-pad directions. Enter: Start. Esc: pause during play/back in menus.
Space: Bonus Run during play, Start in menus. E or left click: A/confirm.
B, Backspace or right click: B/back. X/Y: X/Y buttons.
Controllers (including the Steam Deck's own) work through SDL.

REPORTING PROBLEMS / LICENCES
-----------------------------
If the game crashes, resources/logs holds a crash_<date>_<time>.txt; attach it
with the newest log when reporting it. Do not upload original game packages.
Our tooling/integration code is MIT; the original/translated game and its assets
are not MIT. Third-party notices and licences are in licenses/. This is an
unofficial project.
