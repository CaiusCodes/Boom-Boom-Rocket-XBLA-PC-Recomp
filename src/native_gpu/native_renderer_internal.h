// Boom Boom Rocket native renderer: types shared by its source files.
#pragma once

#include <atomic>
#include <cstring>
#include <map>

#include "native_renderer.h"

namespace bbr::native_gpu {

constexpr uint32_t SharedMemorySize() { return 512u << 20; }

plume::RenderFormat HostColorTargetFormat(rex::graphics::xenos::ColorRenderTargetFormat format);
// Host format a resolve to the given guest texture format is stored in.
plume::RenderFormat HostResolveFormat(rex::graphics::xenos::TextureFormat format);
// For a single-component host format, a view that replicates red into all
// components (the Xenos replicates the last component before the swizzle);
// otherwise nullptr.
std::unique_ptr<plume::RenderTextureView> MakeReplicateView(plume::RenderTexture* texture,
                                                            plume::RenderFormat format);
plume::RenderColor ClearColorFor(rex::graphics::xenos::ColorRenderTargetFormat format,
                                 uint64_t value);
float HalfToFloat(uint16_t h);
// Index number `element` of a guest index list, endian-swapped.
uint32_t LoadIndex(const uint8_t* source, uint32_t element,
                   rex::graphics::xenos::IndexFormat format, rex::graphics::xenos::Endian endian);

struct NativeRenderer::RenderTarget {
  uint32_t edram_base = 0;
  bool is_depth = false;
  uint32_t guest_format = 0;
  uint32_t guest_pitch = 0;
  uint32_t guest_height = 0;
  uint32_t width = 0;   // host pixels
  uint32_t height = 0;  // host pixels
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  std::unique_ptr<plume::RenderTexture> texture;
  plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;
  // Color: the texture itself. Depth: its depth plane (R32_FLOAT), for depth
  // resolves.
  uint32_t texture_index = 0;
  std::unique_ptr<plume::RenderTextureView> view;
  bool written = false;
  // Clears that haven't been recorded yet, oldest first. Several surfaces share
  // EDRAM, so most clears of a surface are followed by another one before
  // anything uses it: they are recorded when they are first needed, and only
  // for the rows that are.
  struct PendingClear {
    plume::RenderRect rect;
    plume::RenderColor color;
  };
  std::vector<PendingClear> pending_clears;
};

struct NativeRenderer::ResolvedTexture {
  uint32_t address = 0;
  rex::graphics::xenos::TextureFormat guest_format = rex::graphics::xenos::TextureFormat::k_8_8_8_8;
  plume::RenderFormat host_format = plume::RenderFormat::UNKNOWN;
  uint32_t guest_width = 0;
  uint32_t guest_height = 0;
  uint32_t width = 0;   // host pixels
  uint32_t height = 0;  // host pixels
  std::unique_ptr<plume::RenderTexture> texture;
  plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;
  uint32_t texture_index = 0;
  // Single-component formats (32_FLOAT, depth): a view replicating red, as
  // the Xenos does before the fetch swizzle.
  std::unique_ptr<plume::RenderTextureView> view;
  uint64_t generation = 0;
  std::map<uint32_t, std::unique_ptr<plume::RenderFramebuffer>> framebuffers;
  // Copies at the size a texture fetch asked for, when it differs from the
  // resolve destination (key: guest width | height << 16).
  struct Derived {
    std::unique_ptr<plume::RenderTexture> texture;
    plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;
    uint32_t texture_index = 0;
    std::unique_ptr<plume::RenderTextureView> view;
    uint64_t generation = ~uint64_t(0);
  };
  std::map<uint32_t, Derived> derived;
};

struct NativeRenderer::CachedTexture {
  NativeRenderer* renderer = nullptr;
  uint64_t key = 0;
  rex::graphics::xenos::xe_gpu_texture_fetch_t fetch = {};
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderTextureView> view;
  plume::RenderFormat host_format = plume::RenderFormat::UNKNOWN;
  uint32_t texture_index = 0;
  uint32_t base_address = 0;
  uint32_t base_size = 0;
  uint32_t mip_address = 0;
  uint32_t mip_size = 0;
  void* watch = nullptr;
  bool dirty = true;  // needs (re)decoding from guest memory
  bool failed = false;
  bool signed_data = false;
  bool gamma = false;
  bool volume = false;  // texture_index is in the Texture3D array
};

// A guest index list converted to a range of the host index buffer.
struct NativeRenderer::CachedIndices {
  // Cleared by the memory host (on any thread) when the guest writes to them.
  std::atomic<bool> watched{false};
  void* watch = nullptr;
  uint64_t hash = 0;          // of the guest data
  uint32_t generation = 0;    // of the host index buffer; 0 is never current
  uint32_t offset = 0;        // bytes
  uint32_t size = 0;          // bytes set aside at the offset
  uint32_t first = 0;         // indices
  uint32_t rewrites = 0;
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  bool usable = false;
};

struct NativeRenderer::BoundsKey {
  uint32_t index_base;
  uint32_t index_count;
  uint32_t index_type;  // format and endianness
  int32_t index_offset;
  uint32_t index_min;
  uint32_t index_max;
  uint32_t vertex_base;  // bytes, of the attribute of vertex 0
  uint32_t vertex_type;  // stride, components, format and endianness

  bool operator==(const BoundsKey& other) const {
    return std::memcmp(this, &other, sizeof(BoundsKey)) == 0;
  }
};

struct NativeRenderer::CachedBounds {
  // Cleared by the memory host (on any thread) when the guest writes to the
  // vertices.
  std::atomic<bool> watched{false};
  void* watch = nullptr;
  uint64_t index_hash = 0;
  uint32_t frame = 0;    // of the last computation
  uint32_t changes = 0;  // in a row
  bool valid = false;
  AttributeBounds bounds;
  // Of every kPieceIndices guest indices, for larger draws. The city is drawn
  // in slabs of up to 20,000 triangles that reach from one end to the other.
  std::vector<AttributeBounds> pieces;

  // Whole triangles and whole quads.
  static constexpr uint32_t kPieceIndices = 384;
};

struct NativeRenderer::FrameSlot {
  std::unique_ptr<plume::RenderCommandList> command_list;
  std::unique_ptr<plume::RenderCommandFence> fence;
  bool submitted = false;
  std::unique_ptr<plume::RenderBuffer> pool;
  uint8_t* pool_mapped = nullptr;
  uint32_t pool_offset = 0;
  std::unique_ptr<plume::RenderDescriptorSet> memory_set;
  struct Staging {
    std::unique_ptr<plume::RenderBuffer> buffer;
    uint8_t* mapped = nullptr;
  };
  std::vector<Staging> staging;
  uint32_t staging_chunk = 0;
  uint64_t staging_used = 0;
  // Freed once the GPU has finished this slot's commands.
  std::vector<uint32_t> freed_texture_indices;
  std::vector<std::unique_ptr<plume::RenderTexture>> released_textures;
  std::vector<std::unique_ptr<plume::RenderFramebuffer>> released_framebuffers;
};

struct NativeRenderer::ShaderEntry {
  std::unique_ptr<plume::RenderShader> shader;
};

struct NativeRenderer::PipelineKey {
  plume::RenderShader* vs;
  plume::RenderShader* ps;
  uint32_t topology;
  uint32_t cull;
  uint32_t front_ccw;
  uint32_t depth_clip;
  uint32_t rt_count;
  uint32_t rt_format[4];
  struct Blend {
    uint32_t enabled;
    uint32_t src, dst, op;
    uint32_t src_alpha, dst_alpha, op_alpha;
    uint32_t write_mask;
  } blend[4];
  uint32_t has_depth;
  uint32_t depth_enable;
  uint32_t depth_write;
  uint32_t depth_func;
  uint32_t stencil_enable;
  uint32_t stencil_read_mask;
  uint32_t stencil_write_mask;
  uint32_t stencil_ref;
  uint32_t stencil_front[4];
  uint32_t stencil_back[4];
  uint32_t padding;

  bool operator==(const PipelineKey& other) const {
    return std::memcmp(this, &other, sizeof(PipelineKey)) == 0;
  }
};

}  // namespace bbr::native_gpu
