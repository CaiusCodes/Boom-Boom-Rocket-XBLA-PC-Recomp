BOOM BOOM ROCKET XBLA PC RECOMP - v0.9.3b
=======================================

You need your own legally obtained original Boom Boom Rocket XBLA package.
No original Xbox executable, graphics, music, sound or game data is supplied.
Boom Boom Rock Pack DLC is optional and must also be supplied by you.

FIRST LAUNCH
------------
Extract the whole ZIP to a writable folder and open Boom Boom Rocket.exe.
Select your original package, or drag a package or its folder into the window.
Import starts immediately. Add optional DLC if wanted, then click Play.
First setup stays open until you choose to play. Packages can have no extension; do not select a ZIP or
default.xex. One supported package beside the launcher is detected automatically.
Multiple compatible packages are shown for you to choose. No whole-PC scan occurs.

Browse Package is greyed out after a successful import. Optional Extras:
- Start in fullscreen: saves fullscreen in the portable game settings.
- Create desktop shortcut: points to the root launcher. Recreate it if you move
  the game folder. Existing shortcuts are not overwritten.
- Keep saves and user data in another folder: off by default, so saves,
  achievements and DLC stay in resources/userdata. Tick it or click Choose
  folder to pick another folder; they are copied there when you click Play.
  The old folder is kept, and a folder that already has Boom Boom Rocket
  saves is used as it is. Settings stay in resources. Change it via Run Setup.
All Extras are off by default and are applied when you click Play.

GRAPHICS
--------
The game starts with settings for low-end PCs: a 1280x720 window, 1x render
scale and no extra effects. Raise them in Help & Options > Graphics, which
also has Display Mode, Resolution, VSync and Show FPS:
  Frame Rate      60 (default, the Xbox 360's rate), 90, 120, 180 or 240
                  FPS, Display (one frame per refresh of your display,
                  shown as e.g. Display (144)) or Unlimited. Songs play
                  at the same speed and hits are judged the same at any
                  rate. A rate your PC can always reach plays more
                  smoothly than a higher, uneven one. VSync On stops
                  tearing up to your display's refresh rate; for
                  Unlimited or a rate above it, VSync switches itself off
                  so the game can reach that rate (it may tear).
  Render Scale    1x, 2x or 3x the original 1280x720, or Auto (follow
                  Resolution). Higher is much sharper and much heavier.
  Upscaling       Bilinear, FSR 1 (AMD upscale and sharpen) or CAS (AMD
                  sharpen).
  Anti-Aliasing   Off, FXAA or FXAA High.
  Texture Filter  Default (the game's own) or anisotropic 2x to 16x.
  Aspect Ratio    16:9, 4:3, 21:9 or 32:9 (see below).
  Low Effects     Off (default) or On: turns off background blur and
                  glow. Faster on weak graphics chips. Plume only, so the
                  row isn't shown with Classic.
Every change applies immediately. Reset Display Settings restores all of
these defaults. No keyboard shortcut opens a menu.

RENDERER
--------
With Direct3D 12 the game draws with Plume, a renderer that draws the game's
frames directly instead of emulating the Xbox 360's GPU. It needs much less
of your GPU, above all at Render Scale 2x and 3x. Classic (the Xbox 360 GPU
emulation) is used with Vulkan and under Proton/Wine (whose own shader
compiler cannot build Plume's shaders), and by itself when three starts with
Plume in a row do not finish; the next version tries Plume again. Classic is
much slower on a weak graphics chip. To choose it yourself, set this in resources/boom_boom_rocket.toml:
  bbr_renderer = "classic"     ("native", Plume, is the default)

ASPECT RATIO
------------
Choose it in Help & Options > Graphics; every choice switches at once. 4:3
shows the centre of the 16:9 picture, which keeps all menus. 21:9 and 32:9
widen the view of the city for ultrawide screens; menus and the HUD stay in
the middle at their usual 16:9 shape. On a 16:9 screen they show as a wide
band with bars above and below. The wide view is drawn from the game's own
picture, so Render Scale 2x or 3x keeps it sharp. It is stored in
resources/boom_boom_rocket.toml as:
  bbr_aspect_ratio = "21:9"     (16:9 default; also "4:3", "32:9")
The width follows the chosen shape at the resolution picked in Graphics.

EVERY SUBSEQUENT LAUNCH
----------------------
Open Boom Boom Rocket.exe to play immediately. The original package can be moved
or removed afterwards; the launcher never changes or deletes it automatically.

FOLDER LAYOUT
-------------
Boom Boom Rocket/
  Boom Boom Rocket.exe
  resources/             Internal runtime, imported assets, settings and saves
  README.txt
  licenses/

Keep the complete folder together when moving or backing up the game.
resources/assets is the imported base game; resources/userdata holds saves,
DLC and caches (unless you chose another Save folder in setup, whose path is
stored in resources/userdata-location.txt). Do not rename numbered userdata folders or redistribute imported
game content. resources/import-manifest.json tracks the import, while the release
manifest and SHA256SUMS.txt describe the immutable supplied files.

DLC / REPAIR / UPDATES
---------------------
For DLC on first launch, use Browse DLC (optional) before or after choosing the
game package, then click Play. Skip DLC clears a queued optional selection.
Alternatively, select Download Content on the main menu to import the optional Rock Pack DLC.
It closes the game before importing and returns to play afterwards. When the
pack is present, the side description says Boom Boom Rock Pack DLC is already installed.
Choose Browse DLC package to import your Boom Boom Rock Pack package.
To run setup again (re-import game assets, add DLC or choose Extras), select
Run Setup in Help & Options > Settings. It closes the game and opens the setup
window; click Play to return. Saves and display settings are preserved.
"Boom Boom Rocket.exe" --manage from a terminal also still works.
DLC never blocks first launch.

COMMAND LINE / RECOMPLAUNCHER
-----------------------------
"Boom Boom Rocket.exe" --game <path> opens setup with that copy. The path can
be your game package, a folder holding it, or an unpacked copy (default.xex or
the folder it is in). --fullscreen or --windowed starts the game in that mode.
"Boom Boom Rocket.exe" --prepare --game <path> checks and imports the game with
no window (used by RecompLauncher). It prints "progress 0.50 Text" lines and
exits 0 when the game is ready, or 1 with the reason ("wrong-input game
<reason>" when the copy is not one it can use).

Extract future updates over the same folder: resources/defaults.toml does not
replace your resources/boom_boom_rocket.toml settings. Native code updates reuse
imported assets. Asset patch updates are applied only when required.

For older Setup/Game releases, extract this build beside the old setup executable
or select the old portable folder in the first-launch window. Compatible assets,
settings, saves and DLC are copied from Game/resources; old files are not deleted.
Conflicting save/config destinations are rejected instead of overwritten.

REQUIREMENTS / LIMITATIONS
-------------------------
Windows 10/11 x64, SSE4.2-capable CPU (x86-64-v2; AVX/AVX2 not needed), a Direct3D 12 or Vulkan GPU (Vulkan is used
automatically when no Direct3D 12 GPU is found) and .NET Framework 4.8.
One tested original executable revision is supported; renamed/repacked containers
are accepted if their executable matches. Unsupported revisions are rejected.
Local multiplayer needs two Xbox-compatible controllers and remains experimental.
Xbox Live, system achievement UI, Marketplace and online leaderboards are absent.
Steam Deck / Linux: this Windows build also runs under Proton (tested with
Proton 10.0 on a Steam Deck: Direct3D 12 through vkd3d-proton, Classic
renderer, 60 FPS). The
native Linux build needs less CPU there and no Proton.

CONTROLS
--------
WASD or arrows: D-pad directions. Enter: Start. Esc: pause during play/back in menus.
Space: Bonus Run during play, Start in menus. E or left click: A/confirm.
B, Backspace or right click: B/back. X/Y: X/Y buttons.
Mouse wheel changes songs; left click confirms the highlighted song.
Graphics/audio/timing options and Gamepad/Keyboard Controls are in Help & Options.

SECURITY / LICENCES
-------------------
No admin privileges, system installation, packer or executable self-extraction.
Executables are unsigned and may still trigger antivirus false positives. Do not
disable antivirus protection. Check download origin and supplied SHA-256 checksums.
If the game crashes, resources\logs holds a crash_<date>_<time>.txt and .dmp;
attach them with the newest log when reporting it.
Do not upload original game packages when reporting issues; redact local log paths.
Our tooling/integration code is MIT; the original/translated game and its assets
are not MIT. Third-party notices and licences are in licenses/. Matching dependency
source accompanies public runtime releases. This is an unofficial project.
