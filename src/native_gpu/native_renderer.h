// Boom Boom Rocket native renderer: draws the guest's Xenos command stream
// with Plume (Direct3D 12 / Vulkan) instead of emulating EDRAM.
//
// Model:
// - Render targets are host textures keyed by their EDRAM base, format and
//   surface pitch. Nothing is stored in an EDRAM buffer, so there is no
//   EDRAM load/store or ownership transfer pass.
// - A resolve (copy out of EDRAM) is a GPU copy into a host texture keyed by
//   the destination guest address. Textures fetched from that address use the
//   host texture directly, at the host resolution scale. Resolved data is not
//   written back to guest memory.
// - The frontbuffer given to IssueSwap is looked up in the same resolved map.
// - Guest memory is one 512 MB buffer that shaders read vertices and indices
//   from. Only ranges a draw uses are uploaded (see MemoryHost).
// - Textures are decoded on the CPU from guest memory (untile, endian swap,
//   format conversion) and uploaded once until the guest writes to them.
//
// This class does not know about the SDK's CommandProcessor so a test bench
// can drive it with a hand-made register file.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/graphics/register_file.h>
#include <rex/graphics/xenos.h>

#include "native_culling.h"
#include "native_draw_info.h"
#include "native_render_scale.h"
#include "plume_render_interface.h"

namespace rex::graphics {
class Shader;
struct ParsedTextureFetchInstruction;
}

namespace bbr::native_gpu {

class ShaderCompiler;

// Supplied by the host (the GPU plugin or the test bench).
class MemoryHost {
 public:
  virtual ~MemoryHost() = default;
  // CPU view of the 512 MB of guest physical memory.
  virtual const uint8_t* physical_memory() const = 0;
  // Makes sure the renderer's GPU copy of the range is current. Implementations
  // call NativeRenderer::UploadGuestMemory for the pages that changed.
  virtual void RequestRange(uint32_t start, uint32_t length) = 0;
  // Calls callback(context, argument) once, the next time the guest writes to
  // the range. Returns a handle for UnwatchRange, or nullptr if watching isn't
  // supported (then the data is assumed to never change).
  typedef void (*WatchCallback)(void* context, uint64_t argument);
  virtual void* WatchRange(uint32_t start, uint32_t length, WatchCallback callback, void* context,
                           uint64_t argument) = 0;
  virtual void UnwatchRange(void* handle) = 0;
};

struct NativeRendererStats {
  uint32_t draws = 0;
  uint32_t draws_skipped = 0;
  uint32_t draws_off_screen = 0;
  uint64_t indices_drawn = 0;       // from index buffers
  uint64_t indices_off_screen = 0;  // the rest of them
  uint32_t bounds_computed = 0;
  uint32_t resolves = 0;
  uint64_t rows_cleared = 0;  // of color targets, on the host
  uint32_t pipelines_created = 0;
  uint32_t shaders_compiled = 0;
  uint32_t textures_uploaded = 0;
  uint32_t index_buffers_converted = 0;
  uint64_t bytes_uploaded = 0;
};

class NativeRenderer {
 public:
  struct IndexInfo {
    rex::graphics::xenos::IndexFormat format;
    rex::graphics::xenos::Endian endianness;
    uint32_t guest_base;  // physical byte address
  };

  NativeRenderer(plume::RenderDevice* device, plume::RenderCommandQueue* queue,
                 ShaderCompiler* compiler, MemoryHost* memory_host,
                 ResolutionScale resolution_scale);
  ~NativeRenderer();

  bool Initialize();
  void Shutdown();

  // Called from MemoryHost::RequestRange: copies guest pages to the GPU.
  void UploadGuestMemory(uint32_t start, uint32_t length);

  // One guest draw. index_info is nullptr for auto-indexed draws.
  bool Draw(const rex::graphics::RegisterFile& regs, rex::graphics::Shader* vertex_shader,
            rex::graphics::Shader* pixel_shader, rex::graphics::xenos::PrimitiveType prim_type,
            uint32_t index_count, const IndexInfo* index_info);

  // A resolve (EDRAM copy and/or clear). Returns false if it couldn't be done.
  bool Resolve(const rex::graphics::RegisterFile& regs);

  // The texture holding the guest frontbuffer at the address, or nullptr.
  // The texture is in the SHADER_READ layout after the next Submit. Size in
  // host pixels (guest size times the resolution scale).
  plume::RenderTexture* GetFrontbuffer(uint32_t guest_address, uint32_t* width_out,
                                       uint32_t* height_out);

  // Ends the frame: submits the recorded commands. If wait, blocks until the
  // GPU has finished them.
  void Submit(bool wait);

  // Copies a host texture into CPU memory (RGBA8), for tests and screenshots.
  bool ReadbackTexture(plume::RenderTexture* texture, uint32_t width, uint32_t height,
                       plume::RenderFormat format, std::vector<uint8_t>& rgba_out);

  // Commands that run after the recorded ones in the same submission, for the
  // presenter. Valid between draws and Submit.
  plume::RenderCommandList* command_list();

  const NativeRendererStats& stats() const { return stats_; }
  void ResetStats() { stats_ = {}; }
  ResolutionScale resolution_scale() const { return resolution_scale_; }

  // Implementation types, public so the .cpp helpers can use them.
  struct RenderTarget;
  struct ResolvedTexture;
  struct CachedTexture;
  struct CachedIndices;
  struct CachedBounds;
  struct BoundsKey;
  struct BoundsKeyHash {
    size_t operator()(const BoundsKey& key) const;
  };
  struct FrameSlot;
  struct ShaderEntry;
  struct PipelineKey;
  struct PipelineKeyHash {
    size_t operator()(const PipelineKey& key) const;
  };

 private:
  struct PendingCopy {
    plume::RenderBuffer* buffer;
    uint64_t offset;
    uint32_t dest;
    uint32_t size;
  };

  FrameSlot& slot() { return *slots_[slot_index_]; }
  void BeginRecording();
  void FlushAndWait();
  void FlushMemoryUploads();
  uint32_t AllocateTextureIndex();
  void FreeTextureIndexDeferred(uint32_t index);
  uint8_t* AllocatePool(uint32_t size, uint32_t* offset_out);
  // Points the shaders at the constants of a draw in the current pool.
  void SetDrawConstants(const PushConstants& offsets);
  bool StageUpload(const void* data, uint64_t size, plume::RenderBuffer** buffer_out,
                   uint64_t* offset_out);

  plume::RenderShader* GetShader(rex::graphics::Shader* shader, uint64_t modification);
  plume::RenderPipeline* GetPipeline(const PipelineKey& key);

  RenderTarget* GetRenderTarget(uint32_t edram_base, uint32_t format, bool is_depth,
                                uint32_t pitch, uint32_t height);
  void TransitionTexture(plume::RenderTexture* texture, plume::RenderTextureLayout* current,
                         plume::RenderTextureLayout layout);
  void BindFramebuffer(RenderTarget* const* colors, uint32_t color_count, RenderTarget* depth);

  ResolvedTexture* GetResolvedTexture(uint32_t address, rex::graphics::xenos::TextureFormat format,
                                      uint32_t guest_width, uint32_t guest_height);
  void BlitResolve(ResolvedTexture* dest, const plume::RenderRect& rect, uint32_t constants_offset);
  void ApplyDepthOnlyDrawToColor(const rex::graphics::RegisterFile& regs,
                                 rex::graphics::Shader* vertex_shader);
  // Clears of color targets, recorded when something needs the result.
  void AddClear(RenderTarget* target, const plume::RenderRect& rect,
                const plume::RenderColor& color);
  // Records the clears of rows [top, bottom) of a target that is bound as the
  // given attachment.
  void FlushClears(RenderTarget* target, int32_t top, int32_t bottom, uint32_t attachment);
  void ClearAliasedColorTargets(RenderTarget* source, uint32_t y0, uint32_t y1,
                                rex::graphics::xenos::MsaaSamples msaa, uint64_t value);

  // Index buffers (native_indices.cpp).
  // The host index buffer for a guest index list, expanded to what the vertex
  // remap asks for, or nullptr if the vertex shader has to read the indices.
  const CachedIndices* GetHostIndices(const IndexInfo& info, uint32_t index_count,
                                      VertexRemap remap, bool is_strip);
  void FlushIndexUploads();
  void BindIndexBuffer(plume::RenderFormat format);
  static void IndexWatchCallback(void* context, uint64_t argument);

  // What of the screen a draw covers (native_draw_area.cpp).
  // Whether the position of the draw's vertices is a linear function of an
  // attribute, and which.
  bool GetLinearPosition(const rex::graphics::RegisterFile& regs,
                         rex::graphics::Shader* vertex_shader, LinearPosition* out);
  // The boxes around the positions of an indexed draw, or nullptr if the guest
  // keeps changing them.
  const CachedBounds* GetAttributeBounds(const rex::graphics::RegisterFile& regs,
                                            const IndexInfo& index_info, uint32_t index_count,
                                            const CachedIndices& indices,
                                            const PositionAttribute& attribute);
  // The host rows a draw of a few vertices covers. False if it can't tell.
  bool GetSmallDrawRows(const rex::graphics::RegisterFile& regs, const LinearPosition& position,
                        const IndexInfo* index_info, uint32_t index_count, bool is_rectangle_list,
                        const uint32_t* draw_words, float viewport_top, float viewport_height,
                        int32_t* top_out, int32_t* bottom_out);
  static void BoundsWatchCallback(void* context, uint64_t argument);

  // Textures (native_textures.cpp).
  // Returns an index in the Texture2D array, or with *volume_out set, in the
  // Texture3D array; 0 if unavailable.
  uint32_t GetTextureForFetch(const rex::graphics::xenos::xe_gpu_texture_fetch_t& fetch,
                              uint32_t fetch_index, bool* signed_out, bool* gamma_out,
                              bool* volume_out);
  uint32_t DecodeVolumeTexture(CachedTexture* t, uint32_t width, uint32_t height, uint32_t depth,
                               uint32_t base_address);
  uint32_t GetSampler(const rex::graphics::xenos::xe_gpu_texture_fetch_t& fetch,
                      const rex::graphics::ParsedTextureFetchInstruction& instr);
  void FlushTextureUploads();
  void InvalidateTexturesAt(uint32_t address);
  static void TextureWatchCallback(void* context, uint64_t argument);

  plume::RenderDevice* device_;
  plume::RenderCommandQueue* queue_;
  ShaderCompiler* compiler_;
  MemoryHost* memory_host_;
  ResolutionScale resolution_scale_;
  bool spirv_ = false;

  std::unique_ptr<plume::RenderPipelineLayout> pipeline_layout_;
  std::unique_ptr<plume::RenderBuffer> guest_memory_;
  std::unique_ptr<plume::RenderDescriptorSet> texture_set_;
  std::unique_ptr<plume::RenderDescriptorSet> sampler_set_;
  std::vector<uint32_t> free_texture_indices_;
  std::vector<std::unique_ptr<plume::RenderSampler>> samplers_;
  std::unordered_map<uint64_t, uint32_t> sampler_map_;
  std::unique_ptr<plume::RenderTexture> dummy_texture_;
  std::unique_ptr<plume::RenderDescriptorSet> volume_set_;
  std::unique_ptr<plume::RenderTexture> dummy_volume_texture_;
  // Texture3D array slots are never freed (cached textures keep theirs).
  uint32_t next_volume_index_ = 1;

  static constexpr uint32_t kFrameSlots = 2;
  std::array<std::unique_ptr<FrameSlot>, kFrameSlots> slots_;
  uint32_t slot_index_ = 0;
  bool recording_ = false;
  std::vector<PendingCopy> pending_memory_copies_;

  std::unordered_map<uint64_t, std::unique_ptr<ShaderEntry>> shaders_;
  std::unordered_map<PipelineKey, std::unique_ptr<plume::RenderPipeline>, PipelineKeyHash>
      pipelines_;
  const plume::RenderPipeline* current_pipeline_ = nullptr;

  std::unordered_map<uint64_t, std::unique_ptr<RenderTarget>> render_targets_;
  std::unordered_map<uint64_t, std::unique_ptr<plume::RenderFramebuffer>> framebuffers_;
  const plume::RenderFramebuffer* current_framebuffer_ = nullptr;
  RenderTarget* bound_colors_[4] = {};
  RenderTarget* bound_depth_ = nullptr;

  std::unordered_map<uint32_t, std::unique_ptr<ResolvedTexture>> resolved_;
  std::unordered_map<uint64_t, std::unique_ptr<CachedTexture>> textures_;
  std::vector<CachedTexture*> textures_to_upload_;

  std::unique_ptr<plume::RenderBuffer> index_buffer_;
  uint32_t index_buffer_used_ = 0;
  uint32_t index_generation_ = 1;  // counts how often the buffer was full
  plume::RenderFormat current_index_format_ = plume::RenderFormat::UNKNOWN;
  std::unordered_map<uint64_t, std::unique_ptr<CachedIndices>> indices_;
  std::vector<PendingCopy> pending_index_copies_;
  std::vector<uint32_t> index_scratch_;
  std::unordered_map<BoundsKey, std::unique_ptr<CachedBounds>, BoundsKeyHash> bounds_;
  std::unordered_map<uint64_t, std::unique_ptr<PositionProgram>> position_programs_;
  uint32_t frame_ = 0;
  // Effects left out (low_effects::k*), read each frame; and whether the
  // next resolve's copy is skipped with the draw before it.
  uint32_t low_effects_ = 0;
  bool skip_next_resolve_copy_ = false;
  // What to draw of the host indices of a draw: first and count.
  std::vector<std::pair<uint32_t, uint32_t>> index_ranges_;

  // Resolve blit (format conversion and exp bias), native_renderer.cpp.
  std::unique_ptr<plume::RenderShader> blit_vs_;
  std::unique_ptr<plume::RenderShader> blit_ps_;
  std::unordered_map<uint32_t, std::unique_ptr<plume::RenderPipeline>> blit_pipelines_;

  NativeRendererStats stats_;
};

}  // namespace bbr::native_gpu
