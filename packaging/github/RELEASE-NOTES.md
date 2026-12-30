# Boom Boom Rocket XBLA PC Recomp v0.9.3c

## Changes since v0.9.3b

- **New: Graphics > Render Scale 0.75x** for weak graphics chips. The game is
  drawn at 960x540 instead of 1280x720, so the picture is a little softer. On
  the integrated GPU we test with, the graphics chip does about 35-40% less work
  per frame in songs at 0.75x than at 1x, or about 30% less with Low Effects
  already on.
- 1x stays the default, and 1x, 2x and 3x look and run as before.
- **Linux:** no changes in the game. 0.75x needs the Plume renderer, which is
  Windows only, so the row still starts at 1x there and with Classic.

## Install / update

**Windows:** extract the complete portable ZIP into a writable folder and open
**Boom Boom Rocket.exe**. To update, extract it over your existing folder:
imported assets, saves, DLC and your `boom_boom_rocket.toml` are kept.

**Linux:** `tar -xzf Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c-linux-x86_64.tar.gz`,
then run `Boom Boom Rocket.sh`. Needs glibc 2.39 or newer (SteamOS 3.7+,
Ubuntu 24.04+, Fedora 40+), an SSE4.2 CPU, a Vulkan 1.2 driver and Python 3 for
the import. To update, extract it over the same folder.

Users must supply their own legally obtained game package and, optionally, the
Rock Pack DLC. This project does not distribute the original package, XEX,
graphics, sound, music or other game data.

## Validation and limitations

- Windows 11: unit tests and launcher checks passed. 0.75x was compared with 1x
  in the menus and two songs, in 16:9, 4:3 and 32:9, with Low Effects off and on.
  It was switched quickly between the other scales without a crash and is kept
  after a restart.
- Steam Deck: the Linux build passes its unit tests, imports a fresh copy, plays
  a song, and Render Scale offers only 1x, 2x and 3x.
- Updating over v0.9.3b kept saves, settings and imported assets on both.
- 0.75x has not yet been tested on Intel graphics.
- Executables are unsigned, so some antivirus programs may still flag them.

## Downloads

- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c.zip`: Windows portable build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c-linux-x86_64.tar.gz`: Linux build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c-Dependency-Source.zip`: matching SDK and
  library source/licences, for developers and licence compliance, not play.

Supplied-file SHA-256 checksums are inside resources/SHA256SUMS.txt.

### Download SHA-256

```text
1f198147c5945261b5bc66f1c1933028c89b1a0edccb438fac54ea98bed4f164  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c.zip
43f3d7121d9307f573bea0d73433d1b9bef9da5a37635141fad541dcff45b1ec  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c-linux-x86_64.tar.gz
63196b784ab6fd1e7b1f90569202a3364d1708221f114af10b07ba0543606bb3  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3c-Dependency-Source.zip
```
