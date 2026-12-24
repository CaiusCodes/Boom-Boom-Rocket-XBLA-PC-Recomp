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

The game uses a little more processor time than v0.9.2.

## Install / update

**Windows:** extract the complete portable ZIP into a writable folder and open
**Boom Boom Rocket.exe**. To update, extract it over your existing folder:
imported assets, saves, DLC and your `boom_boom_rocket.toml` are kept.

**Linux:** `tar -xzf Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3-linux-x86_64.tar.gz`,
then run `Boom Boom Rocket.sh`. Needs glibc 2.39 or newer (SteamOS 3.7+,
Ubuntu 24.04+, Fedora 40+), an SSE4.2 CPU, a Vulkan 1.2 driver and Python 3 for
the import. To update, extract it over the same folder.

Users must supply their own legally obtained game package and, optionally, the
Rock Pack DLC. This project does not distribute the original package, XEX,
graphics, sound, music or other game data.

## Validation and limitations

- The crash was reproduced with v0.9.2 on an emulated CPU without AVX. All
  v0.9.3 game libraries load there.
- Windows 11: unit tests and launcher checks passed. Plume, Classic and the
  older-Windows fallback (simulated) reach the title and exit cleanly.
- Steam Deck: the native Linux build reaches the title screen. On the emulated
  CPU it starts, where v0.9.2 crashed at once.
- Not yet tested on a real PC without AVX2 or on a real older Windows 10.
- Executables are unsigned.

## Downloads

- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3.zip`: Windows portable build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3-linux-x86_64.tar.gz`: Linux build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3-Dependency-Source.zip`: matching SDK and
  library source/licences, for developers and licence compliance, not play.

Supplied-file SHA-256 checksums are inside resources/SHA256SUMS.txt.
