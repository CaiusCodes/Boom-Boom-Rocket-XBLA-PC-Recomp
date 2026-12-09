# Native renderer (Plume)

A second renderer for Boom Boom Rocket that draws the game's frames directly
with [Plume](https://github.com/renderbag/plume) on Direct3D 12, instead of
emulating the Xbox 360 GPU (Xenos) the way the Classic renderer does. The aim is
speed at high Render Scale: Classic emulates the 10 MB EDRAM and every
resolve, which is what costs most at 3x.

Since v0.9.2 it is the default renderer on Windows and ships in the release
(`rexgpu-native.dll`, built with `-DBBR_NATIVE_RENDERER=ON`). Classic is always
built and is used with Vulkan, on Linux, and after a start with Plume that did
not finish.

## How it fits in

- It is a separate GPU plugin, `rexgpu-native.dll`, beside `rexgpu-xenos.dll`.
  It uses the SDK's own PM4 command processor, register file and guest memory
  tracking (the same sources `rexgpu-xenos` is built from), so packet handling
  and timing are unchanged. Only draws, resolves and swaps go to new code.
- Shaders: `src/native_gpu/hlsl_shader_translator.cpp` turns Xenos microcode
  into HLSL (built on the SDK's `ShaderTranslator` analysis), compiled at run
  time with `d3dcompiler_47.dll` (DXBC, SM 5.1). The Linux test bench compiles
  the same HLSL to SPIR-V with glslang.
- No EDRAM: render targets are host textures keyed by EDRAM base and format; a
  resolve is a texture copy to a texture keyed by its guest address, and later
  texture fetches from that address use it directly.
- Guest textures are decoded on the CPU (untiling, endian swap, format
  conversion, BC1-5) and re-uploaded when the game writes to them.
- Plume shares the SDK's D3D12 device and direct queue (patch in
  `patches/plume/`), so the SDK presenter (scaling, FSR/CAS, window) is used
  as is. A small compute pass copies the frame into the presenter's output.

## Choosing it

`bbr_renderer = "native"` in the game's config file (the default on Windows;
`"classic"` on Linux). It is used only when: the graphics API is Direct3D 12, `rexgpu-native.dll` and
`d3dcompiler_47.dll` are present, and the last start finished. A start that
did not finish switches the setting back to `"classic"` and saves it.
A Graphics menu row is planned once the Frame Rate row work has landed (both
edit the same menu table).

## Building

```
tools/Setup-Sdk.ps1          # as usual
tools/Get-Plume.ps1          # Plume at a pinned commit + BBR's patch
cmake --preset win-amd64-release -DBBR_NATIVE_RENDERER=ON
```

## Status

Works (tested in the cloud on Linux, software Vulkan, at 1x and 3x):
hand-built frames with a triangle, a tiled checkerboard texture on a
triangle strip, additive point sprites and an indexed quad list, with
resolves and clears (`src/native_gpu/tests/renderer_test.cpp`).

Untested: everything on Windows/Direct3D 12 and the real game. The Windows
files were compile-checked only.

Not done yet:
- depth resolves, 3D/cube/array textures, blend constants
- resolved images are not written back to guest memory (only matters if the
  game reads them with the CPU)
- the gamma ramp is not applied at present
- a frontbuffer the CPU wrote (not a resolve) shows nothing
- texture dirty flags are set from the CPU thread without atomics
- shaders compile on the GPU thread the first time they are seen (stutter on
  first sight; no disk cache)
