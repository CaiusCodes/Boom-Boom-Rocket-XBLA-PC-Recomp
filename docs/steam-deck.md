# Steam Deck setup

The Steam Deck uses the normal [Linux release](https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases/latest). It runs natively, with no Proton needed.

1. In Desktop Mode, download the Linux release and extract it to a folder you can write to, such as your home folder.
2. Copy your Boom Boom Rocket XBLA package (the extensionless file in `5841086A/000D0000`) to the Deck. A package in the game folder, in Downloads or on the Desktop is found automatically.
3. In Steam, choose **Games → Add a Non-Steam Game to My Library** and add `Boom Boom Rocket.sh`.
4. Run it once from Steam in Desktop Mode to import your package, then play from Game Mode.

To add the Boom Boom Rock Pack DLC, select **Download Content** on the main menu and choose the DLC package (in `5841086A/00000002`). The game closes, imports it and starts again.

## Frame rate

The game runs at 60 FPS by default, which uses the least battery (about 8 W during a song on a Steam Deck OLED). The OLED's screen runs at 90 Hz, so for the smoothest picture either set **Help & Options → Graphics → Frame Rate** to 90, or set the Deck's refresh rate to 60 Hz under **Quick Access → Performance**.

## Proton

The Windows release also runs on the Steam Deck under Proton 10, and its setup can import your package there. Under Proton the game uses the Classic renderer, because Wine's shader compiler can't build Plume's shaders. The native Linux release is the recommended way to play.

## Launch options

`--fullscreen` or `--windowed` starts the game in that window mode, and `--<setting>=<value>` sets a game setting for that run, for example `--frame_rate_limit=90`. Both also work as Steam launch options.
