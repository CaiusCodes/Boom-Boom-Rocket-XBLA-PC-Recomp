// Boom Boom Rocket native renderer: per-draw data shared by the C++ side and
// the generated HLSL. Keep the word indices in sync with
// HlslShaderTranslator::CommonSource().

#pragma once

#include <cstdint>

namespace bbr::native_gpu {

// Bindings (Plume descriptor sets; on Direct3D 12 the set is the register
// space, on Vulkan the descriptor set):
//   set 0: t0 guest memory (ByteAddressBuffer), t1 per-frame constant pool
//          (ByteAddressBuffer)
//   set 1: t0.. bindless Texture2D array
//   set 2: s0.. sampler array
//   set 3: t0.. bindless Texture3D array
//   Direct3D 12: root constant buffers b0 (DrawInfo), b1 (vertex shader float
//          constants) and b2 (pixel shader float constants) in space 0
//   Vulkan (the test bench): push constants with their offsets in the pool
constexpr uint32_t kSetMemory = 0;
constexpr uint32_t kSetTextures = 1;
constexpr uint32_t kSetSamplers = 2;
constexpr uint32_t kSetVolumeTextures = 3;
constexpr uint32_t kSetPushConstants = 3;
constexpr uint32_t kMaxBindlessTextures = 4096;
constexpr uint32_t kMaxVolumeTextures = 256;
constexpr uint32_t kMaxSamplers = 256;

// Texture binding flags (word 3 of a binding in DrawInfo).
constexpr uint32_t kTextureFlagSigned = 1u;  // unsigned biased: * 2 - 1
constexpr uint32_t kTextureFlagGamma = 2u;   // gamma to linear
constexpr uint32_t kTextureFlagValid = 4u;   // a texture is bound
constexpr uint32_t kTextureFlagVolume = 8u;  // the index is in the Texture3D array
// Bits 8-15: host texels per guest texel (the resolution scale for textures
// rendered by the GPU, else 1).

// Byte offsets into the constant pool: push constants on Vulkan, the root
// constant buffers on Direct3D 12.
struct PushConstants {
  uint32_t vs_float_offset;  // packed float constants of the vertex shader
  uint32_t ps_float_offset;  // packed float constants of the pixel shader
  uint32_t draw_offset;      // DrawInfo words
  uint32_t reserved;
};
// Root constant buffers, in the order the pipeline layout adds them.
constexpr uint32_t kRootDrawInfo = 0;
constexpr uint32_t kRootVertexFloats = 1;
constexpr uint32_t kRootPixelFloats = 2;
// Direct3D 12 constant buffer placement.
constexpr uint32_t kConstantAlignment = 256;

// Texture slots: pixel shader bindings use 0-15, vertex shader bindings 16-31.
constexpr uint32_t kTextureSlotsPerStage = 16;

// DrawInfo word indices.
namespace draw_word {
constexpr uint32_t kFlags = 0;
constexpr uint32_t kNdcScale = 1;   // 3 floats
constexpr uint32_t kNdcOffset = 4;  // 3 floats
constexpr uint32_t kAlphaRef = 7;   // float
// bits 0-3 index format (0 auto, 1 16-bit, 2 32-bit), 4-5 endian,
// 8-11 index remap (VertexRemap)
constexpr uint32_t kIndexInfo = 9;
constexpr uint32_t kIndexBase = 10;     // byte address in guest memory
constexpr uint32_t kIndexOffset = 11;   // VGT_INDX_OFFSET (int)
constexpr uint32_t kIndexMin = 12;      // VGT_MIN_VTX_INDX
constexpr uint32_t kIndexMax = 13;      // VGT_MAX_VTX_INDX
constexpr uint32_t kPointSize = 14;     // 2 floats: default diameter x, y (guest pixels)
constexpr uint32_t kPointMinMax = 16;   // 2 floats: min/max diameter
constexpr uint32_t kPointToNdc = 18;    // 2 floats: guest pixel diameter -> NDC radius
constexpr uint32_t kColorExpBias = 20;  // 4 floats: multiplier per render target
constexpr uint32_t kResolutionScale = 25;  // float: host pixels per guest pixel
constexpr uint32_t kBoolConstants = 32;    // 8 words
constexpr uint32_t kLoopConstants = 40;    // 32 words
constexpr uint32_t kVertexFetch = 72;      // 96 constants x 2 words
constexpr uint32_t kTextures = 264;        // 32 slots x 4 words (see kTextureSlotsPerStage)
constexpr uint32_t kCount = 392;
}  // namespace draw_word

// DrawInfo kFlags bits.
namespace draw_flag {
constexpr uint32_t kXYDividedByW = 1u << 0;
constexpr uint32_t kZDividedByW = 1u << 1;
constexpr uint32_t kWNotReciprocal = 1u << 2;
constexpr uint32_t kPrimitivePolygonal = 1u << 3;
constexpr uint32_t kPrimitiveLine = 1u << 4;
constexpr uint32_t kNdcYDown = 1u << 5;  // host NDC +Y points down (Vulkan)
}  // namespace draw_flag

// kIndexInfo remap modes (VertexShaderVariant::kNormal only).
enum class VertexRemap : uint32_t {
  kNone = 0,
  kQuadList = 1,
  kTriangleFan = 2,
};

// Texture binding words (4 per binding):
//   0: bindless texture index (bits 0-15) | sampler index (bits 16-31)
//   1: swizzle, 3 bits per component (0-3 xyzw, 4 zero, 5 one)
//   2: float: exp_adjust multiplier
//   3: flags: bit 0 signed, bit 1 gamma, bit 2 texture is valid
}  // namespace bbr::native_gpu
