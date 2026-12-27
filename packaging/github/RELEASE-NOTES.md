# Boom Boom Rocket XBLA PC Recomp v0.9.3b

## Changes since v0.9.3a

- **Faster on built-in graphics, same picture.** Parts of the city that are
  out of view are no longer drawn. On the integrated GPU we test with, the
  graphics chip does about 25-30% less work per frame in songs than in v0.9.3a.
- **New: Graphics > Low Effects** (Off by default). Turns off background blur
  and glow, which roughly halves the graphics chip's work per frame compared
  with v0.9.3a (about a third less than this version with it Off). The picture
  is sharper and fireworks glow less. It works with the Plume renderer only, so
  the row isn't shown with Classic.
- **Fixed: "Perfect" hits counted as misses at low frame rates** (below about
  52 FPS). Nothing changes at higher frame rates.
- **Linux:** uses the Classic renderer, so it gets the "Perfect" fix but not
  the speed-up or Low Effects.

## Install / update

**Windows:** extract the complete portable ZIP into a writable folder and open
**Boom Boom Rocket.exe**. To update, extract it over your existing folder:
imported assets, saves, DLC and your `boom_boom_rocket.toml` are kept.

**Linux:** `tar -xzf Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b-linux-x86_64.tar.gz`,
then run `Boom Boom Rocket.sh`. Needs glibc 2.39 or newer (SteamOS 3.7+,
Ubuntu 24.04+, Fedora 40+), an SSE4.2 CPU, a Vulkan 1.2 driver and Python 3 for
the import. To update, extract it over the same folder.

Users must supply their own legally obtained game package and, optionally, the
Rock Pack DLC. This project does not distribute the original package, XEX,
graphics, sound, music or other game data.

## Validation and limitations

- Windows 11: unit tests and launcher checks passed. Low Effects was switched
  on and off in the menu, during a paused song and between Render Scale changes
  without a crash, and it is kept after a restart. Songs played with it off and on.
- With the game held to about 22 FPS, a whole song had no "Perfect" hits
  counted as misses.
- Steam Deck: the Linux build plays a song at normal speed, presses register,
  and Graphics has no Low Effects row.
- Updating over v0.9.3a kept saves, settings and imported assets on both.
- Not yet tested on Intel graphics.
- Executables are unsigned, so some antivirus programs may still flag them.

## Downloads

- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b.zip`: Windows portable build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b-linux-x86_64.tar.gz`: Linux build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b-Dependency-Source.zip`: matching SDK and
  library source/licences, for developers and licence compliance, not play.

Supplied-file SHA-256 checksums are inside resources/SHA256SUMS.txt.

### Download SHA-256

```text
34F1D31CF82782586985299816E25E2694344AE6E15FC173E38D8BAC8F357E82  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b.zip
080235C0067CABD29CDCF7E183AEFB5FD3E81A6A79182E07F2C5F336D4736B1A  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b-linux-x86_64.tar.gz
932297ECA5C9499BCCBC133EB48D9E3E5DF0FA7681F9C1C28B7FD20A61FD1A0D  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3b-Dependency-Source.zip
```
