# Native renderer (Plume)

A second renderer for Boom Boom Rocket that draws the game's frames directly
with [Plume](https://github.com/renderbag/plume) on Direct3D 12, instead of
emulating the Xbox 360 GPU (Xenos) the way the Classic renderer does. The aim is
speed at high Render Scale: Classic emulates the 10 MB EDRAM and every
resolve, which is what costs most at 3x.

Since v0.9.2 it is the default renderer on Windows and ships in the release
(`rexgpu-native.dll`, built with `-DBBR_NATIVE_RENDERER=ON`). Classic is always
built and is used with Vulkan, on Linux, and after three starts in a row with Plume that
did not finish.

## How it fits in

- It is a separate GPU plugin, `rexgpu-native.dll`, beside `rexgpu-xenos.dll`.
  It uses the SDK's own PM4 command processor, register file and guest memory
  tracking (the same sources `rexgpu-xenos` is built from), so packet handling
  and timing are unchanged. Only draws, resolves and swaps go to new code.
- Shaders: `src/native_gpu/hlsl_shader_translator.cpp` turns Xenos microcode
  into HLSL (built on the SDK's `ShaderTranslator` analysis), compiled at run
  time with `d3dcompiler_47.dll` (DXBC, SM 5.1). The Linux test bench compiles
  the same HLSL to SPIR-V with glslang.
- Shader cost matters on small integrated GPUs. Per-draw constants are root
  constant buffers, not buffer loads. State that would add work to every pixel
  (alpha test, `ps_param_gen`, how a fetched texel is swizzled) is compiled
  into the pixel shader (`PixelShaderState`, the shader modification), so one
  guest shader can have several host versions. Vertex shaders write only the
  interpolators the pixel shader has. Shaders use plain multiplications;
  reciprocals and logarithms are limited to finite values instead, so that zero
  times them stays zero as on the Xenos.
- Nine in ten triangles of the game's scenes are out of view. A draw with a host
  index buffer is skipped when the box around its vertices is out of view, if
  its position is a linear function of one vertex attribute
  (`src/native_gpu/native_culling.cpp` works that out from the microcode and the
  shader constants). Larger triangle and quad lists are also split into pieces
  of 192 indices with a box each, and only those in view are drawn: the city
  comes in slabs that reach across the whole map. The boxes are kept, and computed again when the guest
  changes the vertices (`native_draw_area.cpp`).
- No EDRAM: render targets are host textures keyed by EDRAM base and format; a
  resolve is a texture copy to a texture keyed by its guest address, and later
  texture fetches from that address use it directly.
- Surfaces share EDRAM, so clearing one on the Xenos clears the others over the
  same tiles. Those clears are kept per render target and recorded when a draw
  or resolve needs the rows; most are replaced by a later clear before that. For
  draws of a few vertices those are the rows between the vertices.
- Index lists of 48 or more indices become host index buffers
  (`src/native_gpu/native_indices.cpp`), so the GPU shades a shared vertex once.
  They are converted again when the guest changes them. Shorter lists, lists
  rewritten all the time, rectangles and points are read by the vertex shader.
- Render Scale is kept in quarters (`native_render_scale.h`), so it can be 0.75x
  (960x540) as well as a whole multiple. Classic can't go below 1x.
- Guest textures are decoded on the CPU (untiling, endian swap, format
  conversion, BC1-5) and re-uploaded when the game writes to them.
- Plume shares the SDK's D3D12 device and direct queue (patch in
  `patches/plume/`), so the SDK presenter (scaling, FSR/CAS, window) is used
  as is. A full-screen pass copies the frame into the presenter's output.

## Choosing it

`bbr_renderer = "native"` in the game's config file (the default on Windows;
`"classic"` on Linux). It is used only when: the graphics API is Direct3D 12, `rexgpu-native.dll` and
`d3dcompiler_47.dll` are present, and it has not failed to start three times in
a row. `cache/plume-starts.txt` holds the version and that count; a good start
with Plume removes it, a new version ignores it, and the setting itself is never
changed. A start counts as good after 300 frames, after 5 seconds of frames, or
when the player closes the game once it draws (the intro counts). The first start of a version with
`bbr_renderer_reset` sets a saved `"classic"` back to the default once, because
older versions saved it after any unfinished start.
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
triangle strip, additive point sprites, an indexed quad list, the draw state
compiled into pixel shaders, indexed meshes, surfaces sharing EDRAM and draws
out of view, with resolves and clears (`src/native_gpu/tests/renderer_test.cpp`).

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
