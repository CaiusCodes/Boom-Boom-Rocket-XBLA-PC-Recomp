# Boom Boom Rocket XBLA PC Recomp v0.9.3a

## Changes since v0.9.3

- **Much faster on built-in graphics.** The Plume renderer made the graphics
  chip do far more work per pixel than it needed to. On the integrated GPU we
  test with, frame rates are about 1.8 times higher in the menus and in songs,
  with the same picture. The first start also compiles its shaders about four
  times faster.
- **Fixed a crash after changing Render Scale.** It could happen a moment after
  switching between 1x, 2x and 3x.
- **Less work for slow processors.** A background timer no longer keeps a
  processor core busy while it waits.
- **Plume is used wherever it works.** If it fails to start, the game uses
  Classic for that start and tries Plume again next time. After three failures
  in a row it stays on Classic until the next version. If your settings say
  Classic, this version switches them back to Plume once; you can choose
  Classic again in the settings file.
- **Fewer reasons for antivirus false alarms.** The game's DLLs now carry
  version details, and a library that was never used is gone. If you update over
  an older version, you can delete the leftover `TracyClient.dll`.

## Install / update

**Windows:** extract the complete portable ZIP into a writable folder and open
**Boom Boom Rocket.exe**. To update, extract it over your existing folder:
imported assets, saves, DLC and your `boom_boom_rocket.toml` are kept.

**Linux:** `tar -xzf Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a-linux-x86_64.tar.gz`,
then run `Boom Boom Rocket.sh`. Needs glibc 2.39 or newer (SteamOS 3.7+,
Ubuntu 24.04+, Fedora 40+), an SSE4.2 CPU, a Vulkan 1.2 driver and Python 3 for
the import. To update, extract it over the same folder. The Linux build uses the
Classic renderer, so the Plume changes above don't apply to it.

Users must supply their own legally obtained game package and, optionally, the
Rock Pack DLC. This project does not distribute the original package, XEX,
graphics, sound, music or other game data.

## Validation and limitations

- Windows 11: unit tests and launcher checks passed. Render Scale was changed
  quickly dozens of times with both renderers without a crash.
- Steam Deck: the native Linux build plays a song at normal speed, and changing
  Render Scale quickly didn't crash it.
- Updating over v0.9.3 kept saves, settings and imported assets on both.
- Not yet tested on Intel graphics.
- Executables are unsigned, so some antivirus programs may still flag them.

## Downloads

- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a.zip`: Windows portable build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a-linux-x86_64.tar.gz`: Linux build, without game data.
- `Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a-Dependency-Source.zip`: matching SDK and
  library source/licences, for developers and licence compliance, not play.

Supplied-file SHA-256 checksums are inside resources/SHA256SUMS.txt.

### Download SHA-256

```text
17020E3DA0320F86340C7F81B905A991EE7F71B745744ACF395AE35C7647185C  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a.zip
D4C6DEC80015762801AD7775F30483A5DEF81E1A23CB7D7DDC1DB54012FF80D7  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a-linux-x86_64.tar.gz
CA10861FBEBDC9CFD3A1CAD47A860402AE08B2123F2E3B2144B782BBAD033A01  Boom-Boom-Rocket-XBLA-PC-Recomp-v0.9.3a-Dependency-Source.zip
```
