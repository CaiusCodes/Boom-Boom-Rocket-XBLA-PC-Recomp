# Building from Source

Both platforms need your own Boom Boom Rocket XBLA package to regenerate the translated game code, which is never committed. ReXGlue is pinned to the commit in `patches/sdk.json` and patched from verified, hash-guarded manifests; see [patches/README.md](../patches/README.md). [HANDOFF.md](../HANDOFF.md) has the full procedure, tested tool versions, architecture and tests.

## Windows

You need Git, CMake 3.25+, Ninja, Clang 18+, PowerShell and the Visual Studio C++ Build Tools with the Windows SDK. From the project folder:

```powershell
./tools/Setup-Sdk.ps1
./tools/Regenerate.ps1 -GamePackage "PATH_TO_YOUR_ORIGINAL_PACKAGE"
cmake --preset win-amd64-release
cmake --build --preset win-amd64-release --target boom_boom_rocket
./tools/Build-Launcher.ps1
```

`Make Release.bat` builds and packages a Windows release. Launcher details are in [launcher.md](launcher.md).

## Linux

You need Git, CMake 3.25+, Ninja, clang 20, Python 3 and patchelf.

1. Check out ReXGlue at the commit in `patches/sdk.json` with its submodules, apply the SDK patches with `python3 tools/apply_source_patches.py <sdk folder> patches/sdk.json`, then build and install it into `out/sdk-install` with `tools/build_sdk.sh <sdk folder>` (clang, Vulkan, no Direct3D 12, x86-64-v2).
2. Regenerate the game code from your own extracted game folder (one holding `default.xex`, such as an imported install's `resources/assets`):

   ```sh
   tools/regenerate.sh <game folder>
   ```

3. Build and package:

   ```sh
   cmake --preset linux-amd64-release
   cmake --build out/build/linux-amd64-release --target boom_boom_rocket
   tools/make_linux_release.sh
   ```

The Linux build uses the Classic renderer on Vulkan. `make_linux_release.sh` writes the release archive to `out/release` and checks that no game data or build-machine paths are packed.
