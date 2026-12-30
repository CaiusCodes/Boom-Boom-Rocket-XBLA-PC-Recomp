// Boom Boom Rocket native renderer: draws, render targets, resolves and
// submission. Textures are in native_textures.cpp.
#include "native_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/util/draw.h>
#include <rex/string/buffer.h>
#include <rex/system/interfaces/graphics.h>

#include "hlsl_shader_translator.h"
#include "native_draw_info.h"
#include "native_low_effects.h"
#include "native_renderer_internal.h"
#include "shader_compiler.h"

namespace bbr::native_gpu {

using namespace rex::graphics;
using plume::RenderFormat;
using plume::RenderTextureLayout;

// ---------------------------------------------------------------------------
// Format and state conversion.

RenderFormat HostColorTargetFormat(xenos::ColorRenderTargetFormat format) {
  switch (format) {
    case xenos::ColorRenderTargetFormat::k_8_8_8_8:
      return RenderFormat::R8G8B8A8_UNORM;
    case xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA:
      // Stored linear with more precision, like the Xenia host render target
      // path; the resolve converts to gamma.
      return RenderFormat::R16G16B16A16_UNORM;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_AS_10_10_10_10:
      return RenderFormat::R16G16B16A16_UNORM;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT_AS_16_16_16_16:
    case xenos::ColorRenderTargetFormat::k_16_16_16_16:
    case xenos::ColorRenderTargetFormat::k_16_16_16_16_FLOAT:
      return RenderFormat::R16G16B16A16_FLOAT;
    case xenos::ColorRenderTargetFormat::k_16_16:
    case xenos::ColorRenderTargetFormat::k_16_16_FLOAT:
      return RenderFormat::R16G16_FLOAT;
    case xenos::ColorRenderTargetFormat::k_32_FLOAT:
      return RenderFormat::R32_FLOAT;
    case xenos::ColorRenderTargetFormat::k_32_32_FLOAT:
      return RenderFormat::R32G32_FLOAT;
    default:
      return RenderFormat::R8G8B8A8_UNORM;
  }
}

namespace {

constexpr RenderFormat kDepthFormat = RenderFormat::D32_FLOAT_S8_UINT;
constexpr uint32_t kPoolSize = 32u << 20;
// The most one draw takes from the pool: DrawInfo and 256 float4 constants for
// each of the two shaders.
constexpr uint32_t kMaxDrawConstants =
    (draw_word::kCount * 4 + kConstantAlignment - 1) / kConstantAlignment * kConstantAlignment +
    2 * 256 * 16;
constexpr uint32_t kStagingChunkSize = 64u << 20;
// Draws whose vertices are worth looking at to clear only what they cover.
constexpr uint32_t kMaxSmallDrawVertices = 12;

plume::RenderComparisonFunction ToHost(xenos::CompareFunction f) {
  switch (f) {
    case xenos::CompareFunction::kNever:
      return plume::RenderComparisonFunction::NEVER;
    case xenos::CompareFunction::kLess:
      return plume::RenderComparisonFunction::LESS;
    case xenos::CompareFunction::kEqual:
      return plume::RenderComparisonFunction::EQUAL;
    case xenos::CompareFunction::kLessEqual:
      return plume::RenderComparisonFunction::LESS_EQUAL;
    case xenos::CompareFunction::kGreater:
      return plume::RenderComparisonFunction::GREATER;
    case xenos::CompareFunction::kNotEqual:
      return plume::RenderComparisonFunction::NOT_EQUAL;
    case xenos::CompareFunction::kGreaterEqual:
      return plume::RenderComparisonFunction::GREATER_EQUAL;
    default:
      return plume::RenderComparisonFunction::ALWAYS;
  }
}

plume::RenderStencilOp ToHost(xenos::StencilOp op) {
  switch (op) {
    case xenos::StencilOp::kKeep:
      return plume::RenderStencilOp::KEEP;
    case xenos::StencilOp::kZero:
      return plume::RenderStencilOp::ZERO;
    case xenos::StencilOp::kReplace:
      return plume::RenderStencilOp::REPLACE;
    case xenos::StencilOp::kIncrementClamp:
      return plume::RenderStencilOp::INCREMENT_AND_CLAMP;
    case xenos::StencilOp::kDecrementClamp:
      return plume::RenderStencilOp::DECREMENT_AND_CLAMP;
    case xenos::StencilOp::kInvert:
      return plume::RenderStencilOp::INVERT;
    case xenos::StencilOp::kIncrementWrap:
      return plume::RenderStencilOp::INCREMENT_AND_WRAP;
    default:
      return plume::RenderStencilOp::DECREMENT_AND_WRAP;
  }
}

// Plume has no blend-constant command, so constant factors fall back to
// one / zero (BBR doesn't use them as far as the recovered shaders show).
plume::RenderBlend ToHostBlend(xenos::BlendFactor f, bool alpha) {
  switch (f) {
    case xenos::BlendFactor::kZero:
      return plume::RenderBlend::ZERO;
    case xenos::BlendFactor::kOne:
      return plume::RenderBlend::ONE;
    case xenos::BlendFactor::kSrcColor:
      return alpha ? plume::RenderBlend::SRC_ALPHA : plume::RenderBlend::SRC_COLOR;
    case xenos::BlendFactor::kOneMinusSrcColor:
      return alpha ? plume::RenderBlend::INV_SRC_ALPHA : plume::RenderBlend::INV_SRC_COLOR;
    case xenos::BlendFactor::kSrcAlpha:
      return plume::RenderBlend::SRC_ALPHA;
    case xenos::BlendFactor::kOneMinusSrcAlpha:
      return plume::RenderBlend::INV_SRC_ALPHA;
    case xenos::BlendFactor::kDstColor:
      return alpha ? plume::RenderBlend::DEST_ALPHA : plume::RenderBlend::DEST_COLOR;
    case xenos::BlendFactor::kOneMinusDstColor:
      return alpha ? plume::RenderBlend::INV_DEST_ALPHA : plume::RenderBlend::INV_DEST_COLOR;
    case xenos::BlendFactor::kDstAlpha:
      return plume::RenderBlend::DEST_ALPHA;
    case xenos::BlendFactor::kOneMinusDstAlpha:
      return plume::RenderBlend::INV_DEST_ALPHA;
    case xenos::BlendFactor::kConstantColor:
    case xenos::BlendFactor::kConstantAlpha:
      return plume::RenderBlend::ONE;
    case xenos::BlendFactor::kOneMinusConstantColor:
    case xenos::BlendFactor::kOneMinusConstantAlpha:
      return plume::RenderBlend::ZERO;
    case xenos::BlendFactor::kSrcAlphaSaturate:
      return plume::RenderBlend::SRC_ALPHA_SAT;
    default:
      return plume::RenderBlend::ZERO;
  }
}

plume::RenderBlendOperation ToHost(xenos::BlendOp op) {
  switch (op) {
    case xenos::BlendOp::kAdd:
      return plume::RenderBlendOperation::ADD;
    case xenos::BlendOp::kSubtract:
      return plume::RenderBlendOperation::SUBTRACT;
    case xenos::BlendOp::kMin:
      return plume::RenderBlendOperation::MIN;
    case xenos::BlendOp::kMax:
      return plume::RenderBlendOperation::MAX;
    default:
      return plume::RenderBlendOperation::REV_SUBTRACT;
  }
}

uint32_t AlignUp(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

bool IsFloatFormat(RenderFormat format) {
  return format == RenderFormat::R16G16B16A16_FLOAT || format == RenderFormat::R16G16_FLOAT ||
         format == RenderFormat::R16_FLOAT || format == RenderFormat::R32G32_FLOAT ||
         format == RenderFormat::R32_FLOAT;
}

void AnalyzeShader(Shader* shader) {
  if (!shader->is_ucode_analyzed()) {
    rex::string::StringBuffer disasm;
    shader->AnalyzeUcode(disasm);
  }
}

void PackFloat(uint32_t* words, uint32_t index, float value) {
  std::memcpy(&words[index], &value, sizeof(float));
}

// Fullscreen-triangle blit used by resolves: copies a rectangle of a render
// target into the resolved texture, applying the exp bias, the red/blue swap
// and the linear to gamma conversion.
const char* kBlitSource = R"HLSL(
#ifdef NATIVE_VK
#define BIND(b, s) [[vk::binding(b, s)]]
#else
#define BIND(b, s)
#endif
BIND(0, 1) Texture2D<float4> g_textures[4096] : register(t0, space1);
#ifdef NATIVE_VK
BIND(1, 0) ByteAddressBuffer g_pool : register(t1, space0);
[[vk::push_constant]]
cbuffer PushConstants : register(b0, space3) {
  uint g_vs_float_offset;
  uint g_ps_float_offset;
  uint g_draw_offset;
  uint g_push_reserved;
};
uint Word(uint i) { return g_pool.Load(g_draw_offset + i * 4u); }
#else
cbuffer BlitConstants : register(b0, space0) {
  uint4 g_words[2];
};
uint Word(uint i) { return g_words[i >> 2u][i & 3u]; }
#endif

#ifdef BLIT_VS
float4 main(uint id : SV_VertexID) : SV_Position {
  float2 uv = float2((id << 1) & 2u, id & 2u);
  return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}
#else
float LinearToGamma(float v) {
  v = saturate(v);
  if (v < 0.0625) return v * 4.0;
  if (v < 0.125) return 0.25 + (v - 0.0625) * 2.0;
  if (v < 0.5) return 0.375 + (v - 0.125);
  return 0.75 + (v - 0.5) * 0.5;
}
float4 main(float4 pos : SV_Position) : SV_Target0 {
  // Words: 0 source texture index, 1 flags (1 swap red/blue, 2 to gamma,
  // 4 4x MSAA source stored twice as wide, 8 fill the half-pixel offset gap),
  // 5 resolution scale (1 below 1x), 2 exp multiplier, 3-4 source offset minus destination
  // offset (int), 6-7 left and top of the resolved area (host pixels).
  uint flags = Word(1u);
  int2 coord = int2(pos.xy);
  if ((flags & 8u) != 0u) {
    // With resolution scaling, the guest's half-pixel offset moves geometry by
    // half a guest pixel, which leaves the first scale/2 host columns and rows
    // of a full-screen draw uncovered. Repeat the first covered host pixel
    // there, as the SDK backends do (resolve_resolution_scale_fill_half_pixel_offset).
    int2 first = int2(int(Word(6u)), int(Word(7u))) + int(Word(5u) / 2u);
    coord = max(coord, first);
  }
  coord += int2(int(Word(3u)), int(Word(4u)));
  float4 c;
  if ((flags & 4u) != 0u) {
    // 4x MSAA source, stored twice as wide: guest pixel X has its two sample
    // columns at host columns 2X*s+i and (2X+1)*s+i (s = resolution scale).
    // Below 1x two host columns also cover one destination column.
    // Average them (the two sample rows are already one host row).
    int s = int(max(Word(5u), 1u));
    int x = coord.x / s;
    int x0 = 2 * x * s + (coord.x - x * s);
    c = (g_textures[Word(0u)].Load(int3(x0, coord.y, 0)) +
         g_textures[Word(0u)].Load(int3(x0 + s, coord.y, 0))) * 0.5;
  } else {
    c = g_textures[Word(0u)].Load(int3(coord, 0));
  }
  if ((flags & 2u) != 0u) {
    c.rgb = float3(LinearToGamma(c.r), LinearToGamma(c.g), LinearToGamma(c.b));
  }
  c *= asfloat(Word(2u));
  if ((flags & 1u) != 0u) {
    c = c.bgra;
  }
  return c;
}
#endif
)HLSL";

}  // namespace

// ---------------------------------------------------------------------------
// Internal types.

size_t NativeRenderer::PipelineKeyHash::operator()(const PipelineKey& key) const {
  const uint32_t* words = reinterpret_cast<const uint32_t*>(&key);
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < sizeof(PipelineKey) / 4; ++i) {
    h = (h ^ words[i]) * 1099511628211ull;
  }
  return size_t(h);
}

// ---------------------------------------------------------------------------

NativeRenderer::NativeRenderer(plume::RenderDevice* device, plume::RenderCommandQueue* queue,
                               ShaderCompiler* compiler, MemoryHost* memory_host,
                               ResolutionScale resolution_scale)
    : device_(device),
      queue_(queue),
      compiler_(compiler),
      memory_host_(memory_host),
      resolution_scale_(resolution_scale) {}

NativeRenderer::~NativeRenderer() { Shutdown(); }

bool NativeRenderer::Initialize() {
  spirv_ = compiler_->is_spirv();

  // Descriptor set layouts, matching HlslShaderTranslator::CommonSource.
  plume::RenderDescriptorSetBuilder memory_builder;
  memory_builder.begin();
  memory_builder.addByteAddressBuffer(0);
  memory_builder.addByteAddressBuffer(1);
  memory_builder.end();
  plume::RenderDescriptorSetBuilder texture_builder;
  texture_builder.begin();
  texture_builder.addTexture(0, kMaxBindlessTextures);
  texture_builder.end(true, kMaxBindlessTextures);
  plume::RenderDescriptorSetBuilder sampler_builder;
  sampler_builder.begin();
  sampler_builder.addSampler(0, kMaxSamplers);
  sampler_builder.end(true, kMaxSamplers);
  plume::RenderDescriptorSetBuilder volume_builder;
  volume_builder.begin();
  volume_builder.addTexture(0, kMaxVolumeTextures);
  volume_builder.end(true, kMaxVolumeTextures);

  plume::RenderPipelineLayoutBuilder layout_builder;
  layout_builder.begin();
  layout_builder.addDescriptorSet(memory_builder);
  layout_builder.addDescriptorSet(texture_builder);
  layout_builder.addDescriptorSet(sampler_builder);
  layout_builder.addDescriptorSet(volume_builder);
  if (spirv_) {
    layout_builder.addPushConstant(0, kSetPushConstants, sizeof(PushConstants),
                                   plume::RenderShaderStageFlag::VERTEX |
                                       plume::RenderShaderStageFlag::PIXEL);
  } else {
    // In the order of kRootDrawInfo, kRootVertexFloats and kRootPixelFloats.
    for (uint32_t i = 0; i < 3; ++i) {
      layout_builder.addRootDescriptor(i, 0, plume::RenderRootDescriptorType::CONSTANT_BUFFER);
    }
  }
  layout_builder.end();
  pipeline_layout_ = layout_builder.create(device_);
  if (!pipeline_layout_) {
    std::fprintf(stderr, "[native_gpu] pipeline layout creation failed\n");
    return false;
  }

  guest_memory_ = device_->createBuffer(plume::RenderBufferDesc::DefaultBuffer(
      SharedMemorySize(), plume::RenderBufferFlag::STORAGE));
  if (!guest_memory_) {
    std::fprintf(stderr, "[native_gpu] guest memory buffer creation failed\n");
    return false;
  }
  guest_memory_->setName("native_gpu guest memory");

  texture_set_ = texture_builder.create(device_);
  sampler_set_ = sampler_builder.create(device_);
  volume_set_ = volume_builder.create(device_);
  if (!texture_set_ || !sampler_set_ || !volume_set_) {
    return false;
  }

  // Slot 0 of the texture array is a 1x1 black texture, used for anything that
  // isn't available; sampler 0 is a plain linear wrap sampler. The same for 3D
  // textures.
  dummy_texture_ = device_->createTexture(
      plume::RenderTextureDesc::Texture2D(1, 1, 1, RenderFormat::R8G8B8A8_UNORM));
  dummy_volume_texture_ = device_->createTexture(
      plume::RenderTextureDesc::Texture3D(1, 1, 1, 1, RenderFormat::R8G8B8A8_UNORM));
  free_texture_indices_.reserve(kMaxBindlessTextures);
  for (uint32_t i = kMaxBindlessTextures - 1; i >= 1; --i) {
    free_texture_indices_.push_back(i);
  }

  for (uint32_t i = 0; i < kFrameSlots; ++i) {
    auto s = std::make_unique<FrameSlot>();
    s->command_list = queue_->createCommandList();
    s->fence = device_->createCommandFence();
    s->pool = device_->createBuffer(
        plume::RenderBufferDesc::UploadBuffer(
        kPoolSize, plume::RenderBufferFlag::STORAGE | plume::RenderBufferFlag::CONSTANT));
    if (!s->command_list || !s->fence || !s->pool) {
      return false;
    }
    s->pool_mapped = static_cast<uint8_t*>(s->pool->map());
    s->memory_set = memory_builder.create(device_);
    s->memory_set->setBuffer(0, guest_memory_.get(), SharedMemorySize());
    s->memory_set->setBuffer(1, s->pool.get(), kPoolSize);
    slots_[i] = std::move(s);
  }

  // Default sampler in every slot of the sampler array.
  plume::RenderSamplerDesc default_sampler;
  samplers_.push_back(device_->createSampler(default_sampler));
  for (uint32_t i = 0; i < kMaxSamplers; ++i) {
    sampler_set_->setSampler(i, samplers_[0].get());
  }

  // Blit shaders for resolves.
  std::string errors;
  std::string vs_source = std::string("#define BLIT_VS 1\n") + kBlitSource;
  auto vs = compiler_->Compile(vs_source, ShaderStage::kVertex, &errors);
  auto ps = compiler_->Compile(kBlitSource, ShaderStage::kPixel, &errors);
  if (vs.empty() || ps.empty()) {
    std::fprintf(stderr, "[native_gpu] blit shader compilation failed: %s\n", errors.c_str());
    return false;
  }
  auto format = spirv_ ? plume::RenderShaderFormat::SPIRV : plume::RenderShaderFormat::DXIL;
  blit_vs_ = device_->createShader(vs.data(), vs.size(), "main", format);
  blit_ps_ = device_->createShader(ps.data(), ps.size(), "main", format);

  // Upload the dummy texture contents (zero) and put it in slot 0.
  BeginRecording();
  {
    uint32_t zero = 0;
    plume::RenderBuffer* buffer;
    uint64_t offset;
    if (StageUpload(&zero, 4, &buffer, &offset)) {
      auto* cl = slot().command_list.get();
      cl->barriers(plume::RenderBarrierStage::COPY,
                   plume::RenderTextureBarrier(dummy_texture_.get(), RenderTextureLayout::COPY_DEST));
      cl->copyTextureRegion(
          plume::RenderTextureCopyLocation::Subresource(dummy_texture_.get()),
          plume::RenderTextureCopyLocation::PlacedFootprint(buffer, RenderFormat::R8G8B8A8_UNORM,
                                                            1, 1, 1, 64, offset));
      cl->barriers(plume::RenderBarrierStage::GRAPHICS,
                   plume::RenderTextureBarrier(dummy_texture_.get(),
                                               RenderTextureLayout::SHADER_READ));
    }
    if (StageUpload(&zero, 4, &buffer, &offset)) {
      auto* cl = slot().command_list.get();
      cl->barriers(plume::RenderBarrierStage::COPY,
                   plume::RenderTextureBarrier(dummy_volume_texture_.get(),
                                               RenderTextureLayout::COPY_DEST));
      cl->copyTextureRegion(
          plume::RenderTextureCopyLocation::Subresource(dummy_volume_texture_.get()),
          plume::RenderTextureCopyLocation::PlacedFootprint(buffer, RenderFormat::R8G8B8A8_UNORM,
                                                            1, 1, 1, 64, offset));
      cl->barriers(plume::RenderBarrierStage::GRAPHICS,
                   plume::RenderTextureBarrier(dummy_volume_texture_.get(),
                                               RenderTextureLayout::SHADER_READ));
    }
  }
  for (uint32_t i = 0; i < kMaxBindlessTextures; ++i) {
    texture_set_->setTexture(i, dummy_texture_.get(), RenderTextureLayout::SHADER_READ);
  }
  for (uint32_t i = 0; i < kMaxVolumeTextures; ++i) {
    volume_set_->setTexture(i, dummy_volume_texture_.get(), RenderTextureLayout::SHADER_READ);
  }
  Submit(true);
  return true;
}

void NativeRenderer::Shutdown() {
  if (!device_) {
    return;
  }
  if (recording_) {
    Submit(true);
  }
  for (auto& s : slots_) {
    if (s && s->submitted) {
      queue_->waitForCommandFence(s->fence.get());
      s->submitted = false;
    }
  }
  for (auto& [key, t] : textures_) {
    if (t->watch) {
      memory_host_->UnwatchRange(t->watch);
    }
  }
  for (auto& [key, cached] : indices_) {
    if (cached->watched) {
      memory_host_->UnwatchRange(cached->watch);
    }
  }
  for (auto& [key, cached] : bounds_) {
    if (cached->watched) {
      memory_host_->UnwatchRange(cached->watch);
    }
  }
  textures_.clear();
  indices_.clear();
  bounds_.clear();
  resolved_.clear();
  framebuffers_.clear();
  render_targets_.clear();
  pipelines_.clear();
  blit_pipelines_.clear();
  shaders_.clear();
  for (auto& s : slots_) {
    if (s && s->pool_mapped) {
      s->pool->unmap();
    }
    s.reset();
  }
  device_ = nullptr;
}

// ---------------------------------------------------------------------------
// Frames, uploads and the constant pool.

void NativeRenderer::BeginRecording() {
  if (recording_) {
    return;
  }
  FrameSlot& s = slot();
  if (s.submitted) {
    const int64_t wait_start = rex::frame_trace::Enabled() ? rex::frame_trace::Now() : 0;
    queue_->waitForCommandFence(s.fence.get());
    s.submitted = false;
    if (wait_start) {
      const int64_t waited = rex::frame_trace::Now() - wait_start;
      if (waited * 20000 > rex::frame_trace::TicksPerSecond()) {  // > 50 us
        rex::frame_trace::Record(rex::frame_trace::Event::kWait, 1,
                                 uint64_t(waited * 1000000 / rex::frame_trace::TicksPerSecond()));
      }
    }
  }
  // The GPU is done with everything this slot used.
  for (uint32_t index : s.freed_texture_indices) {
    texture_set_->setTexture(index, dummy_texture_.get(), RenderTextureLayout::SHADER_READ);
    free_texture_indices_.push_back(index);
  }
  s.freed_texture_indices.clear();
  s.released_textures.clear();
  s.staging_used = 0;
  s.staging_chunk = 0;
  s.pool_offset = 0;
  s.command_list->begin();
  s.command_list->setGraphicsPipelineLayout(pipeline_layout_.get());
  s.command_list->setGraphicsDescriptorSet(s.memory_set.get(), kSetMemory);
  s.command_list->setGraphicsDescriptorSet(texture_set_.get(), kSetTextures);
  s.command_list->setGraphicsDescriptorSet(sampler_set_.get(), kSetSamplers);
  s.command_list->setGraphicsDescriptorSet(volume_set_.get(), kSetVolumeTextures);
  current_framebuffer_ = nullptr;
  current_pipeline_ = nullptr;
  current_index_format_ = RenderFormat::UNKNOWN;
  recording_ = true;
}

plume::RenderCommandList* NativeRenderer::command_list() {
  BeginRecording();
  return slot().command_list.get();
}

// Frame trace for debugging: NATIVE_GPU_TRACE_FRAME=N prints every draw and
// resolve of frame N (counted in swaps) to stderr. Off unless set.
namespace {
uint32_t g_trace_frame_number = 0;
bool TraceThisFrame() {
  static const int64_t frame = [] {
    const char* value = std::getenv("NATIVE_GPU_TRACE_FRAME");
    return value ? std::strtoll(value, nullptr, 10) : int64_t(-1);
  }();
  return frame >= 0 && uint32_t(frame) == g_trace_frame_number;
}
}  // namespace

void NativeRenderer::Submit(bool wait) {
  if (!wait) {
    ++frame_;
    ++g_trace_frame_number;
    low_effects_ = low_effects::ReadMask();
    skip_next_resolve_copy_ = false;
  }
  if (!recording_) {
    return;
  }
  FlushMemoryUploads();
  FlushIndexUploads();
  FrameSlot& s = slot();
  // Leave resolved textures readable for the presenter and the next frame.
  for (auto& [address, r] : resolved_) {
    TransitionTexture(r->texture.get(), &r->layout, RenderTextureLayout::SHADER_READ);
  }
  s.command_list->end();
  const plume::RenderCommandList* list = s.command_list.get();
  queue_->executeCommandLists(&list, 1, nullptr, 0, nullptr, 0, s.fence.get());
  s.submitted = true;
  recording_ = false;
  if (wait) {
    queue_->waitForCommandFence(s.fence.get());
    s.submitted = false;
  }
  slot_index_ = (slot_index_ + 1) % kFrameSlots;
}

void NativeRenderer::FlushAndWait() {
  // Out of per-frame space: finish what's recorded and start again in the
  // same frame. Slow, only for unusually heavy frames.
  RenderTarget* colors[4];
  std::memcpy(colors, bound_colors_, sizeof(colors));
  Submit(true);
  BeginRecording();
}

uint8_t* NativeRenderer::AllocatePool(uint32_t size, uint32_t* offset_out) {
  BeginRecording();
  // Everything in the pool is read as a constant buffer.
  size = AlignUp(std::max(size, 4u), kConstantAlignment);
  if (slot().pool_offset + size > kPoolSize) {
    FlushAndWait();
  }
  FrameSlot& s = slot();
  *offset_out = s.pool_offset;
  uint8_t* ptr = s.pool_mapped + s.pool_offset;
  s.pool_offset += size;
  return ptr;
}

bool NativeRenderer::StageUpload(const void* data, uint64_t size, plume::RenderBuffer** buffer_out,
                                 uint64_t* offset_out) {
  BeginRecording();
  if (size > kStagingChunkSize) {
    return false;
  }
  FrameSlot* s = &slot();
  uint64_t offset = (s->staging_used + 511) & ~uint64_t(511);
  if (offset + size > kStagingChunkSize) {
    // Next chunk.
    ++s->staging_chunk;
    offset = 0;
    if (s->staging_chunk >= 8) {
      FlushAndWait();
      s = &slot();
      s->staging_chunk = 0;
    }
  }
  while (s->staging.size() <= s->staging_chunk) {
    FrameSlot::Staging staging;
    staging.buffer = device_->createBuffer(plume::RenderBufferDesc::UploadBuffer(kStagingChunkSize));
    if (!staging.buffer) {
      return false;
    }
    staging.mapped = static_cast<uint8_t*>(staging.buffer->map());
    s->staging.push_back(std::move(staging));
  }
  FrameSlot::Staging& staging = s->staging[s->staging_chunk];
  std::memcpy(staging.mapped + offset, data, size_t(size));
  s->staging_used = offset + size;
  *buffer_out = staging.buffer.get();
  *offset_out = offset;
  stats_.bytes_uploaded += size;
  return true;
}

void NativeRenderer::UploadGuestMemory(uint32_t start, uint32_t length) {
  const uint8_t* physical = memory_host_->physical_memory();
  start &= SharedMemorySize() - 1;
  length = std::min(length, SharedMemorySize() - start);
  while (length) {
    uint32_t chunk = std::min(length, kStagingChunkSize);
    plume::RenderBuffer* buffer;
    uint64_t offset;
    if (!StageUpload(physical + start, chunk, &buffer, &offset)) {
      return;
    }
    pending_memory_copies_.push_back({buffer, offset, start, chunk});
    start += chunk;
    length -= chunk;
  }
}

void NativeRenderer::FlushMemoryUploads() {
  if (pending_memory_copies_.empty()) {
    return;
  }
  auto* cl = slot().command_list.get();
  cl->barriers(plume::RenderBarrierStage::COPY,
               plume::RenderBufferBarrier(guest_memory_.get(), plume::RenderBufferAccess::WRITE));
  for (const PendingCopy& c : pending_memory_copies_) {
    cl->copyBufferRegion(guest_memory_->at(c.dest), c.buffer->at(c.offset), c.size);
  }
  cl->barriers(plume::RenderBarrierStage::GRAPHICS,
               plume::RenderBufferBarrier(guest_memory_.get(), plume::RenderBufferAccess::READ));
  pending_memory_copies_.clear();
}

uint32_t NativeRenderer::AllocateTextureIndex() {
  if (free_texture_indices_.empty()) {
    return 0;
  }
  uint32_t index = free_texture_indices_.back();
  free_texture_indices_.pop_back();
  return index;
}

void NativeRenderer::FreeTextureIndexDeferred(uint32_t index) {
  if (index) {
    slot().freed_texture_indices.push_back(index);
  }
}

void NativeRenderer::SetDrawConstants(const PushConstants& offsets) {
  auto* cl = slot().command_list.get();
  if (spirv_) {
    cl->setGraphicsPushConstants(0, &offsets, 0, sizeof(offsets));
    return;
  }
  const plume::RenderBuffer* pool = slot().pool.get();
  cl->setGraphicsRootDescriptor(pool->at(offsets.draw_offset), kRootDrawInfo);
  cl->setGraphicsRootDescriptor(pool->at(offsets.vs_float_offset), kRootVertexFloats);
  cl->setGraphicsRootDescriptor(pool->at(offsets.ps_float_offset), kRootPixelFloats);
}

// ---------------------------------------------------------------------------
// Shaders and pipelines.

plume::RenderShader* NativeRenderer::GetShader(Shader* shader, uint64_t modification) {
  const uint32_t patch = shader->type() == xenos::ShaderType::kPixel
                             ? low_effects::PatchId(shader->ucode_data_hash(), low_effects_)
                             : 0;
  uint64_t key = shader->ucode_data_hash() ^ (modification * 0x9E3779B97F4A7C15ull) ^
                 (uint64_t(shader->type()) << 63) ^ (uint64_t(patch) * 0xD6E8FEB86659FD93ull);
  auto it = shaders_.find(key);
  if (it != shaders_.end()) {
    return it->second->shader.get();
  }
  auto entry = std::make_unique<ShaderEntry>();
  AnalyzeShader(shader);
  Shader::Translation* translation = shader->GetOrCreateTranslation(modification);
  HlslShaderTranslator translator;
  if (!translation->is_translated()) {
    translator.TranslateAnalyzedShader(*translation);
  }
  if (translation->is_valid()) {
    const auto& bin = translation->translated_binary();
    std::string hlsl(bin.begin(), bin.end());
    if (patch && !low_effects::PatchHlsl(shader->ucode_data_hash(), low_effects_, &hlsl)) {
      std::fprintf(stderr, "[native_gpu] low effects: shader %016llX not changed\n",
                   (unsigned long long)shader->ucode_data_hash());
    }
    if (const char* dump_dir = std::getenv("NATIVE_GPU_DUMP_SHADERS")) {
      char name[512];
      std::snprintf(name, sizeof(name), "%s/%016llX_%llu.%s.hlsl", dump_dir,
                    (unsigned long long)shader->ucode_data_hash(), (unsigned long long)modification,
                    shader->type() == xenos::ShaderType::kVertex ? "vs" : "ps");
      if (FILE* f = std::fopen(name, "wb")) {
        std::fwrite(hlsl.data(), 1, hlsl.size(), f);
        std::fclose(f);
      }
    }
    std::string errors;
    const int64_t compile_start = rex::frame_trace::Enabled() ? rex::frame_trace::Now() : 0;
    auto code = compiler_->Compile(
        hlsl, shader->type() == xenos::ShaderType::kVertex ? ShaderStage::kVertex : ShaderStage::kPixel,
        &errors);
    if (compile_start) {
      // Trace mark 7: a shader compiled on first use, b = microseconds.
      rex::frame_trace::Record(rex::frame_trace::Event::kMark, 7,
                               uint64_t((rex::frame_trace::Now() - compile_start) * 1000000 /
                                        rex::frame_trace::TicksPerSecond()));
    }
    if (!code.empty()) {
      entry->shader = device_->createShader(
          code.data(), code.size(), "main",
          spirv_ ? plume::RenderShaderFormat::SPIRV : plume::RenderShaderFormat::DXIL);
      ++stats_.shaders_compiled;
    } else {
      std::fprintf(stderr, "[native_gpu] shader %016llX compile failed:\n%s\n",
                   (unsigned long long)shader->ucode_data_hash(), errors.c_str());
    }
  } else {
    std::fprintf(stderr, "[native_gpu] shader %016llX translation failed\n",
                 (unsigned long long)shader->ucode_data_hash());
  }
  plume::RenderShader* result = entry->shader.get();
  shaders_.emplace(key, std::move(entry));
  return result;
}

plume::RenderPipeline* NativeRenderer::GetPipeline(const PipelineKey& key) {
  auto it = pipelines_.find(key);
  if (it != pipelines_.end()) {
    return it->second.get();
  }
  plume::RenderGraphicsPipelineDesc desc;
  desc.pipelineLayout = pipeline_layout_.get();
  desc.vertexShader = key.vs;
  desc.pixelShader = key.ps;
  desc.primitiveTopology = plume::RenderPrimitiveTopology(key.topology);
  desc.cullMode = plume::RenderCullMode(key.cull);
  desc.frontFace = key.front_ccw ? plume::RenderFrontFace::COUNTER_CLOCKWISE
                                 : plume::RenderFrontFace::CLOCKWISE;
  desc.depthClipEnabled = key.depth_clip != 0;
  desc.dynamicDepthBiasEnabled = true;
  desc.renderTargetCount = key.rt_count;
  for (uint32_t i = 0; i < key.rt_count; ++i) {
    desc.renderTargetFormat[i] = RenderFormat(key.rt_format[i]);
    const PipelineKey::Blend& b = key.blend[i];
    plume::RenderBlendDesc& bd = desc.renderTargetBlend[i];
    bd.blendEnabled = b.enabled != 0;
    bd.srcBlend = plume::RenderBlend(b.src);
    bd.dstBlend = plume::RenderBlend(b.dst);
    bd.blendOp = plume::RenderBlendOperation(b.op);
    bd.srcBlendAlpha = plume::RenderBlend(b.src_alpha);
    bd.dstBlendAlpha = plume::RenderBlend(b.dst_alpha);
    bd.blendOpAlpha = plume::RenderBlendOperation(b.op_alpha);
    bd.renderTargetWriteMask = uint8_t(b.write_mask);
  }
  if (key.has_depth) {
    desc.depthTargetFormat = kDepthFormat;
    desc.depthEnabled = key.depth_enable != 0;
    desc.depthWriteEnabled = key.depth_write != 0;
    desc.depthFunction = plume::RenderComparisonFunction(key.depth_func);
    desc.stencilEnabled = key.stencil_enable != 0;
    desc.stencilReadMask = key.stencil_read_mask;
    desc.stencilWriteMask = key.stencil_write_mask;
    desc.stencilReference = key.stencil_ref;
    desc.stencilFrontFace.failOp = plume::RenderStencilOp(key.stencil_front[0]);
    desc.stencilFrontFace.depthFailOp = plume::RenderStencilOp(key.stencil_front[1]);
    desc.stencilFrontFace.passOp = plume::RenderStencilOp(key.stencil_front[2]);
    desc.stencilFrontFace.compareFunction = plume::RenderComparisonFunction(key.stencil_front[3]);
    desc.stencilBackFace.failOp = plume::RenderStencilOp(key.stencil_back[0]);
    desc.stencilBackFace.depthFailOp = plume::RenderStencilOp(key.stencil_back[1]);
    desc.stencilBackFace.passOp = plume::RenderStencilOp(key.stencil_back[2]);
    desc.stencilBackFace.compareFunction = plume::RenderComparisonFunction(key.stencil_back[3]);
  }
  const int64_t create_start = rex::frame_trace::Enabled() ? rex::frame_trace::Now() : 0;
  auto pipeline = device_->createGraphicsPipeline(desc);
  if (create_start) {
    // Trace mark 9: a pipeline created on first use, b = microseconds.
    rex::frame_trace::Record(rex::frame_trace::Event::kMark, 9,
                             uint64_t((rex::frame_trace::Now() - create_start) * 1000000 /
                                      rex::frame_trace::TicksPerSecond()));
  }
  ++stats_.pipelines_created;
  plume::RenderPipeline* result = pipeline.get();
  pipelines_.emplace(key, std::move(pipeline));
  return result;
}

// ---------------------------------------------------------------------------
// Render targets.

void NativeRenderer::TransitionTexture(plume::RenderTexture* texture, RenderTextureLayout* current,
                                       RenderTextureLayout layout) {
  if (*current == layout) {
    return;
  }
  auto* cl = slot().command_list.get();
  plume::RenderBarrierStages stages = (layout == RenderTextureLayout::COPY_DEST ||
                                       layout == RenderTextureLayout::COPY_SOURCE)
                                          ? plume::RenderBarrierStage::COPY
                                          : plume::RenderBarrierStage::GRAPHICS;
  cl->barriers(stages, plume::RenderTextureBarrier(texture, layout));
  *current = layout;
  // Anything the framebuffer had bound may now be in another layout.
  current_framebuffer_ = nullptr;
}

NativeRenderer::RenderTarget* NativeRenderer::GetRenderTarget(uint32_t edram_base, uint32_t format,
                                                              bool is_depth, uint32_t pitch,
                                                              uint32_t height) {
  uint64_t key = uint64_t(edram_base) | (uint64_t(format) << 12) | (uint64_t(is_depth) << 16) |
                 (uint64_t(pitch) << 17);
  height = AlignUp(std::max(height, 16u), 16);
  // The guest height comes from the scissor, which games often leave at the
  // 8192 maximum: limit it to what fits in EDRAM from this base (2048 tiles of
  // 80x16 samples at 32bpp) and to D3D12's 16384 texture size at this scale.
  {
    bool wide = !is_depth && xenos::IsColorRenderTargetFormat64bpp(
                                 xenos::ColorRenderTargetFormat(format));
    uint32_t tiles_per_row = std::max(1u, (pitch + 79) / 80) * (wide ? 2u : 1u);
    uint32_t free_tiles = 2048u - std::min(edram_base & 0xFFFu, 2047u);
    uint32_t edram_rows = std::max(16u, free_tiles / tiles_per_row * 16u);
    uint32_t host_rows = 16384u * ResolutionScale::kOne / resolution_scale_.quarters & ~15u;
    height = std::min({height, edram_rows, host_rows});
  }
  auto it = render_targets_.find(key);
  if (it != render_targets_.end() && it->second->guest_height >= height) {
    return it->second.get();
  }
  auto rt = std::make_unique<RenderTarget>();
  rt->edram_base = edram_base;
  rt->is_depth = is_depth;
  rt->guest_format = format;
  rt->guest_pitch = pitch;
  rt->guest_height = height;
  rt->width = resolution_scale_.Size(pitch);
  rt->height = resolution_scale_.Size(height);
  rt->format = is_depth ? kDepthFormat
                        : HostColorTargetFormat(xenos::ColorRenderTargetFormat(format));
  if (is_depth) {
    rt->texture = device_->createTexture(
        plume::RenderTextureDesc::DepthTarget(rt->width, rt->height, rt->format));
  } else {
    rt->texture = device_->createTexture(plume::RenderTextureDesc::ColorTarget(
        rt->width, rt->height, rt->format, plume::RenderMultisampling(), nullptr,
        plume::RenderTextureFlag::NONE));
  }
  if (!rt->texture) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      std::fprintf(stderr, "[native_gpu] render target creation failed (%ux%u, format %u)\n",
                   rt->width, rt->height, format);
    }
    return nullptr;
  }
  rt->layout = RenderTextureLayout::UNKNOWN;
  rt->texture_index = AllocateTextureIndex();
  if (rt->texture_index) {
    // Bound for the resolve blit; the layout is set when it's read. Depth is
    // read through a view of its depth plane.
    if (is_depth) {
      rt->view = MakeReplicateView(rt->texture.get(), rt->format);
    }
    texture_set_->setTexture(rt->texture_index, rt->texture.get(),
                             RenderTextureLayout::SHADER_READ, rt->view.get());
  }
  // Growing: keep what was drawn so far.
  if (it != render_targets_.end()) {
    RenderTarget* old = it->second.get();
    rt->pending_clears = std::move(old->pending_clears);
    TransitionTexture(old->texture.get(), &old->layout, RenderTextureLayout::COPY_SOURCE);
    TransitionTexture(rt->texture.get(), &rt->layout, RenderTextureLayout::COPY_DEST);
    if (!is_depth) {
      plume::RenderBox box(0, 0, int32_t(old->width), int32_t(old->height));
      slot().command_list->copyTextureRegion(
          plume::RenderTextureCopyLocation::Subresource(rt->texture.get()),
          plume::RenderTextureCopyLocation::Subresource(old->texture.get()), 0, 0, 0, &box);
    }
    for (auto& [fb_key, fb] : framebuffers_) {
      slot().released_framebuffers.push_back(std::move(fb));
    }
    framebuffers_.clear();
    for (auto& c : bound_colors_) {
      if (c == old) c = nullptr;
    }
    if (bound_depth_ == old) bound_depth_ = nullptr;
    FreeTextureIndexDeferred(old->texture_index);
    slot().released_textures.push_back(std::move(old->texture));
    it->second = std::move(rt);
    return it->second.get();
  }
  RenderTarget* result = rt.get();
  render_targets_.emplace(key, std::move(rt));
  return result;
}

void NativeRenderer::BindFramebuffer(RenderTarget* const* colors, uint32_t color_count,
                                     RenderTarget* depth) {
  for (uint32_t i = 0; i < color_count; ++i) {
    TransitionTexture(colors[i]->texture.get(), &colors[i]->layout, RenderTextureLayout::COLOR_WRITE);
  }
  if (depth) {
    TransitionTexture(depth->texture.get(), &depth->layout, RenderTextureLayout::DEPTH_WRITE);
  }
  std::array<uintptr_t, 5> key = {};
  for (uint32_t i = 0; i < color_count; ++i) {
    key[i] = uintptr_t(colors[i]->texture.get());
  }
  key[4] = depth ? uintptr_t(depth->texture.get()) : 0;
  uint64_t hash = 1469598103934665603ull;
  for (uintptr_t k : key) {
    hash = (hash ^ uint64_t(k)) * 1099511628211ull;
  }
  auto it = framebuffers_.find(hash);
  if (it == framebuffers_.end()) {
    const plume::RenderTexture* attachments[4];
    for (uint32_t i = 0; i < color_count; ++i) {
      attachments[i] = colors[i]->texture.get();
    }
    plume::RenderFramebufferDesc desc(attachments, color_count,
                                      depth ? depth->texture.get() : nullptr);
    it = framebuffers_.emplace(hash, device_->createFramebuffer(desc)).first;
  }
  if (current_framebuffer_ != it->second.get()) {
    slot().command_list->setFramebuffer(it->second.get());
    current_framebuffer_ = it->second.get();
  }
}

// ---------------------------------------------------------------------------
// Draws.

bool NativeRenderer::Draw(const RegisterFile& regs, Shader* vertex_shader, Shader* pixel_shader,
                          xenos::PrimitiveType prim_type, uint32_t index_count,
                          const IndexInfo* index_info) {
  if (!vertex_shader || !index_count) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  auto edram_mode = regs.Get<reg::RB_MODECONTROL>().edram_mode;
  if (edram_mode != xenos::EdramMode::kColorDepth) {
    if (edram_mode == xenos::EdramMode::kDepthOnly) {
      ApplyDepthOnlyDrawToColor(regs, vertex_shader);
    }
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  if (low_effects_ && pixel_shader) {
    const low_effects::DrawAction action =
        low_effects::ForPixelShader(pixel_shader->ucode_data_hash(), low_effects_);
    if (action != low_effects::DrawAction::kDraw) {
      skip_next_resolve_copy_ = action == low_effects::DrawAction::kSkipWithResolveCopy;
      ++stats_.draws_skipped;
      return true;
    }
  }
  BeginRecording();

  // Primitive handling: everything is drawn without a host index buffer, the
  // vertex shader reads indices itself.
  VertexShaderVariant variant = VertexShaderVariant::kNormal;
  VertexRemap remap = VertexRemap::kNone;
  plume::RenderPrimitiveTopology topology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  uint32_t host_vertex_count = index_count;
  switch (prim_type) {
    case xenos::PrimitiveType::kPointList:
      variant = VertexShaderVariant::kPointSprite;
      host_vertex_count = index_count * 6;
      break;
    case xenos::PrimitiveType::kRectangleList:
      variant = VertexShaderVariant::kRectangle;
      host_vertex_count = index_count / 3 * 6;
      break;
    case xenos::PrimitiveType::kTriangleList:
      break;
    case xenos::PrimitiveType::kTriangleStrip:
      topology = plume::RenderPrimitiveTopology::TRIANGLE_STRIP;
      break;
    case xenos::PrimitiveType::kTriangleFan:
      remap = VertexRemap::kTriangleFan;
      host_vertex_count = index_count >= 3 ? (index_count - 2) * 3 : 0;
      break;
    case xenos::PrimitiveType::kQuadList:
      remap = VertexRemap::kQuadList;
      host_vertex_count = index_count / 4 * 6;
      break;
    case xenos::PrimitiveType::kLineList:
      topology = plume::RenderPrimitiveTopology::LINE_LIST;
      break;
    case xenos::PrimitiveType::kLineStrip:
      topology = plume::RenderPrimitiveTopology::LINE_STRIP;
      break;
    default:
      ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
      return true;
  }
  if (!host_vertex_count) {
    return true;
  }

  bool primitive_polygonal = draw_util::IsPrimitivePolygonal(regs);
  auto pa_su_sc_mode_cntl = regs.Get<reg::PA_SU_SC_MODE_CNTL>();
  if (primitive_polygonal && pa_su_sc_mode_cntl.cull_front && pa_su_sc_mode_cntl.cull_back) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  if (!draw_util::IsRasterizationPotentiallyDone(regs, primitive_polygonal)) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }

  // What the shaders read and write; needed below.
  AnalyzeShader(vertex_shader);
  if (pixel_shader) {
    AnalyzeShader(pixel_shader);
  }

  // Render targets.
  auto surface_info = regs.Get<reg::RB_SURFACE_INFO>();
  uint32_t pitch = surface_info.surface_pitch;
  if (!pitch) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  // A 4x MSAA surface covers the same EDRAM samples as a 2x one of twice the
  // pitch (a pixel is 2x2 samples instead of 1x2), and games clear 2x targets
  // through one. Keep 4x surfaces in the 2x layout: twice as wide.
  uint32_t msaa_x = surface_info.msaa_samples == xenos::MsaaSamples::k4X ? 2u : 1u;
  pitch *= msaa_x;
  draw_util::Scissor scissor;
  draw_util::GetScissor(regs, scissor);
  scissor.offset[0] *= msaa_x;
  scissor.extent[0] *= msaa_x;
  uint32_t needed_height = scissor.offset[1] + scissor.extent[1];
  if (!scissor.extent[0] || !scissor.extent[1]) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  uint32_t color_mask = draw_util::GetNormalizedColorMask(
      regs, pixel_shader ? pixel_shader->writes_color_targets() : 0);
  reg::RB_DEPTHCONTROL depth_control = draw_util::GetNormalizedDepthControl(regs);

  RenderTarget* colors[4] = {};
  uint32_t color_slots[4] = {};
  uint32_t color_count = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    if (!((color_mask >> (i * 4)) & 0xF)) {
      continue;
    }
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(reg::RB_COLOR_INFO::rt_register_indices[i]);
    colors[color_count] = GetRenderTarget(color_info.color_base, uint32_t(color_info.color_format),
                                          false, pitch, needed_height);
    color_slots[color_count] = i;
    ++color_count;
  }
  RenderTarget* depth = nullptr;
  if (depth_control.z_enable || depth_control.stencil_enable) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    depth = GetRenderTarget(depth_info.depth_base, uint32_t(depth_info.depth_format), true, pitch,
                            needed_height);
  }
  bool missing_target = (depth_control.z_enable || depth_control.stencil_enable) && !depth;
  for (uint32_t i = 0; i < color_count; ++i) missing_target |= !colors[i];
  if (missing_target || (!color_count && !depth)) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  // Pixel shader outputs go to host attachments in order; remap if the guest
  // writes e.g. only RT1. (Shaders writing several targets with gaps are
  // rare; they write to the first color_count attachments.)

  // Draw constants, copied to the pool once everything that could submit the
  // frame early (uploads of vertices and textures) is done.
  uint32_t words[draw_word::kCount] = {};

  draw_util::ViewportInfo viewport_info;
  // Direct3D 12 NDC has +Y up (origin_bottom_left), Vulkan +Y down.
  // The SDK's viewport takes whole multiples; below 1x it is scaled down after
  // (viewport below), which leaves positions relative to it as they are.
  const uint32_t whole_scale = resolution_scale_.whole();
  draw_util::GetHostViewportInfo(regs, whole_scale * msaa_x, whole_scale, !spirv_,
                                 16384, 16384,
                                 false, depth_control, false, false,
                                 pixel_shader && pixel_shader->writes_depth(), viewport_info);
  uint32_t flags = 0;
  auto vte = regs.Get<reg::PA_CL_VTE_CNTL>();
  if (vte.vtx_xy_fmt) flags |= draw_flag::kXYDividedByW;
  if (vte.vtx_z_fmt) flags |= draw_flag::kZDividedByW;
  if (vte.vtx_w0_fmt) flags |= draw_flag::kWNotReciprocal;
  if (primitive_polygonal) flags |= draw_flag::kPrimitivePolygonal;
  if (draw_util::IsPrimitiveLine(regs)) flags |= draw_flag::kPrimitiveLine;
  if (spirv_) {
    flags |= draw_flag::kNdcYDown;
  }
  words[draw_word::kFlags] = flags;
  for (uint32_t i = 0; i < 3; ++i) {
    PackFloat(words, draw_word::kNdcScale + i, viewport_info.ndc_scale[i]);
    PackFloat(words, draw_word::kNdcOffset + i, viewport_info.ndc_offset[i]);
  }
  auto color_control = regs.Get<reg::RB_COLORCONTROL>();
  std::memcpy(&words[draw_word::kAlphaRef], &regs[XE_GPU_REG_RB_ALPHA_REF], 4);

  uint32_t index_size = 0;
  const CachedIndices* host_indices = nullptr;
  index_ranges_.assign(1, {0, host_vertex_count});
  if (index_info && variant == VertexShaderVariant::kNormal) {
    host_indices = GetHostIndices(*index_info, index_count, remap,
                                  topology == plume::RenderPrimitiveTopology::TRIANGLE_STRIP ||
                                      topology == plume::RenderPrimitiveTopology::LINE_STRIP);
  }
  if (host_indices && !vte.vtx_xy_fmt && !vte.vtx_z_fmt && vte.vtx_w0_fmt) {
    // Most of the game's scenes are out of view. Nothing below is needed for a
    // draw that can't be seen.
    LinearPosition position;
    const CachedBounds* bounds = nullptr;
    if (GetLinearPosition(regs, vertex_shader, &position)) {
      bounds = GetAttributeBounds(regs, *index_info, index_count, *host_indices,
                                  position.attribute);
    }
    if (bounds) {
      const ViewVolume view(position, viewport_info.ndc_scale, viewport_info.ndc_offset,
                            !regs.Get<reg::PA_CL_CLIP_CNTL>().clip_disable);
      bool visible = !view.IsOutside(bounds->bounds);
      if (visible && !bounds->pieces.empty() &&
          topology == plume::RenderPrimitiveTopology::TRIANGLE_LIST &&
          remap != VertexRemap::kTriangleFan) {
        // Keep the pieces in view, in order. Another draw call costs more than
        // a piece, so a single one out of view between others stays.
        const uint32_t piece_size = remap == VertexRemap::kQuadList
                                        ? CachedBounds::kPieceIndices / 4 * 6
                                        : CachedBounds::kPieceIndices;
        index_ranges_.clear();
        for (size_t i = 0; i < bounds->pieces.size(); ++i) {
          const uint32_t first = uint32_t(i) * piece_size;
          if (first >= host_vertex_count || view.IsOutside(bounds->pieces[i])) {
            continue;
          }
          const uint32_t end = std::min(first + piece_size, host_vertex_count);
          if (!index_ranges_.empty() &&
              first - (index_ranges_.back().first + index_ranges_.back().second) <= piece_size) {
            index_ranges_.back().second = end - index_ranges_.back().first;
          } else {
            index_ranges_.push_back({first, end - first});
          }
        }
        visible = !index_ranges_.empty();
      }
      if (!visible) {
        ++stats_.draws_off_screen;
        stats_.indices_off_screen += host_vertex_count;
        return true;
      }
    }
  }
  if (host_indices) {
    // The host reads the indices and does the remap: SV_VertexID is the index.
    words[draw_word::kIndexInfo] = 0;
  } else if (index_info) {
    index_size = index_info->format == xenos::IndexFormat::kInt32 ? 4 : 2;
    words[draw_word::kIndexInfo] = (index_size == 4 ? 2u : 1u) |
                                   (uint32_t(index_info->endianness) << 4) |
                                   (uint32_t(remap) << 8);
    words[draw_word::kIndexBase] = index_info->guest_base & (SharedMemorySize() - 1);
    memory_host_->RequestRange(index_info->guest_base & (SharedMemorySize() - 1),
                               index_count * index_size);
  } else {
    words[draw_word::kIndexInfo] = uint32_t(remap) << 8;
  }
  words[draw_word::kIndexOffset] = regs.Get<reg::VGT_INDX_OFFSET>().indx_offset;
  words[draw_word::kIndexMin] = regs.Get<reg::VGT_MIN_VTX_INDX>().min_indx;
  words[draw_word::kIndexMax] = regs.Get<reg::VGT_MAX_VTX_INDX>().max_indx;

  auto point_size = regs.Get<reg::PA_SU_POINT_SIZE>();
  auto point_minmax = regs.Get<reg::PA_SU_POINT_MINMAX>();
  PackFloat(words, draw_word::kPointSize, float(point_size.width) * (2.0f / 16.0f));
  PackFloat(words, draw_word::kPointSize + 1, float(point_size.height) * (2.0f / 16.0f));
  PackFloat(words, draw_word::kPointMinMax, float(point_minmax.min_size) * (2.0f / 16.0f));
  PackFloat(words, draw_word::kPointMinMax + 1, float(point_minmax.max_size) * (2.0f / 16.0f));
  for (uint32_t i = 0; i < 2; ++i) {
    float extent = float(std::max(viewport_info.xy_extent[i], 1u));
    PackFloat(words, draw_word::kPointToNdc + i,
              float(whole_scale * (i ? 1u : msaa_x)) / extent);
  }
  for (uint32_t i = 0; i < 4; ++i) {
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(reg::RB_COLOR_INFO::rt_register_indices[i]);
    PackFloat(words, draw_word::kColorExpBias + i, std::ldexp(1.0f, color_info.color_exp_bias));
  }
  uint32_t param_gen_pos = UINT32_MAX;
  if (pixel_shader) {
    pixel_shader->GetInterpolatorInputMask(regs.Get<reg::SQ_PROGRAM_CNTL>(),
                                           regs.Get<reg::SQ_CONTEXT_MISC>(), param_gen_pos);
  }
  PackFloat(words, draw_word::kResolutionScale, resolution_scale_.value());
  std::memcpy(&words[draw_word::kBoolConstants], &regs[XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031],
              8 * 4);
  std::memcpy(&words[draw_word::kLoopConstants], &regs[XE_GPU_REG_SHADER_CONSTANT_LOOP_00],
              32 * 4);
  std::memcpy(&words[draw_word::kVertexFetch], &regs[XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0],
              192 * 4);

  // Vertex data the shader reads.
  for (const Shader::VertexBinding& binding : vertex_shader->vertex_bindings()) {
    xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(binding.fetch_constant);
    if (fetch.type != xenos::FetchConstantType::kVertex || !fetch.size) {
      continue;
    }
    memory_host_->RequestRange((fetch.address << 2) & (SharedMemorySize() - 1), fetch.size << 2);
    if (TraceThisFrame()) {
      std::fprintf(stderr,
                   "[native_gpu] trace   vertices fc %u %08X size %u index offset %u min %u max %u"
                   " indexed %d\n",
                   binding.fetch_constant, (fetch.address << 2) & (SharedMemorySize() - 1),
                   uint32_t(fetch.size) << 2, uint32_t(regs.Get<reg::VGT_INDX_OFFSET>().indx_offset),
                   uint32_t(regs.Get<reg::VGT_MIN_VTX_INDX>().min_indx),
                   uint32_t(regs.Get<reg::VGT_MAX_VTX_INDX>().max_indx), index_info ? 1 : 0);
      if (fetch.size && fetch.size < 64) {
        const uint8_t* m = memory_host_->physical_memory() + ((fetch.address << 2) & (SharedMemorySize() - 1));
        std::fprintf(stderr, "[native_gpu] trace   vdata");
        for (uint32_t w = 0; w < fetch.size; ++w) {
          uint32_t v;
          std::memcpy(&v, m + w * 4, 4);
          v = xenos::GpuSwap(v, xenos::Endian(fetch.endian));
          float f;
          std::memcpy(&f, &v, 4);
          if ((w & 7) == 3 || (w & 7) >= 6) {
            std::fprintf(stderr, " #%08X", v);
          } else {
            std::fprintf(stderr, " %g", f);
          }
        }
        std::fprintf(stderr, "\n");
      }
    }
  }

  // Textures.
  PixelShaderState pixel_state;
  auto bind_textures = [&](Shader* shader, uint32_t slot_base) {
    if (!shader) return;
    const auto& bindings = shader->texture_bindings();
    for (size_t i = 0; i < bindings.size() && i < kTextureSlotsPerStage; ++i) {
      const Shader::TextureBinding& b = bindings[i];
      xenos::xe_gpu_texture_fetch_t fetch = regs.GetTextureFetch(b.fetch_constant);
      bool is_signed = false, is_gamma = false, is_volume = false;
      uint32_t texture_index =
          GetTextureForFetch(fetch, b.fetch_constant, &is_signed, &is_gamma, &is_volume);
      uint32_t sampler_index = GetSampler(fetch, b.fetch_instr);
      if (TraceThisFrame()) {
        uint32_t address = fetch.base_address << 12;
        auto r = resolved_.find(address);
        std::fprintf(stderr,
                     "[native_gpu] trace   texture fc %u %08X %ux%u pitch %u tiled %u dim %u fmt %u "
                     "-> %sindex %u%s%s\n",
                     b.fetch_constant, address, fetch.size_2d.width + 1,
                     fetch.size_2d.height + 1, uint32_t(fetch.pitch) * 32, uint32_t(fetch.tiled),
                     uint32_t(fetch.dimension), uint32_t(fetch.format),
                     is_volume ? "3D " : "", texture_index,
                     r != resolved_.end() ? " resolved " : "",
                     r != resolved_.end()
                         ? (std::to_string(r->second->guest_width) + "x" +
                            std::to_string(r->second->guest_height)).c_str()
                         : "");
      }
      uint32_t* t =&words[draw_word::kTextures + (slot_base + uint32_t(i)) * 4];
      t[0] = texture_index | (sampler_index << 16);
      // Fetch swizzle: 3 bits per component, same encoding as the shader.
      t[1] = fetch.swizzle;
      PackFloat(t, 2, std::ldexp(1.0f, fetch.exp_adjust));
      // Bits 8-15: host texels per guest texel, in quarters (textures rendered by the GPU
      // are at the resolution scale), for fetch offsets and unnormalized
      // coordinates, which are in guest texels.
      uint32_t texel_scale = !is_volume && resolved_.count(fetch.base_address << 12)
                                 ? resolution_scale_.quarters
                                 : ResolutionScale::kOne;
      t[3] = (is_signed ? kTextureFlagSigned : 0u) | (is_gamma ? kTextureFlagGamma : 0u) |
             (texture_index ? kTextureFlagValid : 0u) | (is_volume ? kTextureFlagVolume : 0u) |
             (texel_scale << 8);
      if (shader == pixel_shader) {
        pixel_state.textures[i] = GetTextureResult(t[3], t[1], fetch.exp_adjust != 0);
      }
    }
  };
  bind_textures(pixel_shader, 0);
  bind_textures(vertex_shader, kTextureSlotsPerStage);

  // Shaders, for this draw's state.
  uint32_t interpolator_count = 0;
  if (pixel_shader) {
    pixel_state.alpha_func =
        color_control.alpha_test_enable ? uint32_t(color_control.alpha_func) : 7u;
    pixel_state.param_gen_pos = std::min(param_gen_pos, 31u);
    for (uint32_t i = 0; i < color_count; ++i) {
      pixel_state.float_targets |= IsFloatFormat(colors[i]->format);
    }
    interpolator_count = HlslShaderTranslator::InterpolatorCount(*pixel_shader);
  }
  plume::RenderShader* host_vs =
      GetShader(vertex_shader, HlslShaderTranslator::MakeVertexModification(
                                   variant, interpolator_count, param_gen_pos != UINT32_MAX));
  plume::RenderShader* host_ps =
      pixel_shader ? GetShader(pixel_shader, pixel_state.ToModification()) : nullptr;
  if (!host_vs || (pixel_shader && !host_ps)) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return false;
  }

  // An upload above can have run out of space and started a new pool. From here
  // on nothing is uploaded; make room for all of the draw's constants at once.
  if (slot().pool_offset + kMaxDrawConstants > kPoolSize) {
    FlushAndWait();
  }
  uint32_t draw_offset;
  std::memcpy(AllocatePool(sizeof(words), &draw_offset), words, sizeof(words));

  // Float constants, packed like the translator expects.
  auto upload_floats = [&](Shader* shader, uint32_t register_base) -> uint32_t {
    if (!shader) return 0;
    const auto& map = shader->constant_register_map();
    uint32_t count = map.float_dynamic_addressing ? 256 : map.float_count;
    uint32_t offset;
    float* dst = reinterpret_cast<float*>(AllocatePool(std::max(count, 1u) * 16, &offset));
    if (map.float_dynamic_addressing) {
      std::memcpy(dst, &regs[register_base], 256 * 16);
      return offset;
    }
    for (uint32_t i = 0; i < 4; ++i) {
      uint64_t bits = map.float_bitmap[i];
      while (bits) {
        uint32_t bit = uint32_t(__builtin_ctzll(bits));
        bits &= bits - 1;
        std::memcpy(dst, &regs[register_base + (i << 8) + (bit << 2)], 16);
        dst += 4;
      }
    }
    return offset;
  };
  PushConstants push = {};
  push.vs_float_offset = upload_floats(vertex_shader, XE_GPU_REG_SHADER_CONSTANT_000_X);
  push.ps_float_offset = upload_floats(pixel_shader, XE_GPU_REG_SHADER_CONSTANT_256_X);
  push.draw_offset = draw_offset;
  if (TraceThisFrame()) {
    std::fprintf(stderr, "[native_gpu] trace   shaders vs %016llX ps %016llX",
                 (unsigned long long)vertex_shader->ucode_data_hash(),
                 pixel_shader ? (unsigned long long)pixel_shader->ucode_data_hash() : 0ull);
    for (int stage = 0; stage < 2; ++stage) {
      Shader* shader = stage ? pixel_shader : vertex_shader;
      if (!shader) continue;
      uint32_t base = stage ? XE_GPU_REG_SHADER_CONSTANT_256_X : XE_GPU_REG_SHADER_CONSTANT_000_X;
      const auto& map = shader->constant_register_map();
      for (uint32_t i = 0; i < 4; ++i) {
        uint64_t bits = map.float_bitmap[i];
        while (bits) {
          uint32_t bit = uint32_t(__builtin_ctzll(bits));
          bits &= bits - 1;
          const float* c = reinterpret_cast<const float*>(&regs[base + (i << 8) + (bit << 2)]);
          std::fprintf(stderr, " %s%u=(%g %g %g %g)", stage ? "p" : "v", i * 64 + bit, c[0], c[1],
                       c[2], c[3]);
        }
      }
    }
    std::fprintf(stderr, "\n");
  }

  // Pipeline state.
  PipelineKey key = {};
  key.vs = host_vs;
  key.ps = host_ps;
  key.topology = uint32_t(topology);
  if (primitive_polygonal) {
    key.cull = uint32_t(pa_su_sc_mode_cntl.cull_front  ? plume::RenderCullMode::FRONT
                        : pa_su_sc_mode_cntl.cull_back ? plume::RenderCullMode::BACK
                                                       : plume::RenderCullMode::NONE);
    key.front_ccw = pa_su_sc_mode_cntl.face == 0;
  } else {
    key.cull = uint32_t(plume::RenderCullMode::NONE);
  }
  // Point sprites and rectangles are expanded in the vertex shader with a
  // fixed winding; never cull them.
  if (variant != VertexShaderVariant::kNormal) {
    key.cull = uint32_t(plume::RenderCullMode::NONE);
  }
  key.depth_clip = !regs.Get<reg::PA_CL_CLIP_CNTL>().clip_disable;
  key.rt_count = color_count;
  for (uint32_t i = 0; i < color_count; ++i) {
    uint32_t rt = color_slots[i];
    key.rt_format[i] = uint32_t(colors[i]->format);
    PipelineKey::Blend& b = key.blend[i];
    b.write_mask = (color_mask >> (rt * 4)) & 0xF;
    auto blend = regs.Get<reg::RB_BLENDCONTROL>(reg::RB_BLENDCONTROL::rt_register_indices[rt]);
    bool is_copy = blend.color_srcblend == xenos::BlendFactor::kOne &&
                   blend.color_destblend == xenos::BlendFactor::kZero &&
                   blend.color_comb_fcn == xenos::BlendOp::kAdd &&
                   blend.alpha_srcblend == xenos::BlendFactor::kOne &&
                   blend.alpha_destblend == xenos::BlendFactor::kZero &&
                   blend.alpha_comb_fcn == xenos::BlendOp::kAdd;
    b.enabled = !is_copy;
    b.src = uint32_t(ToHostBlend(blend.color_srcblend, false));
    b.dst = uint32_t(ToHostBlend(blend.color_destblend, false));
    b.op = uint32_t(ToHost(blend.color_comb_fcn));
    b.src_alpha = uint32_t(ToHostBlend(blend.alpha_srcblend, true));
    b.dst_alpha = uint32_t(ToHostBlend(blend.alpha_destblend, true));
    b.op_alpha = uint32_t(ToHost(blend.alpha_comb_fcn));
  }
  if (depth) {
    key.has_depth = 1;
    key.depth_enable = depth_control.z_enable;
    key.depth_write = depth_control.z_enable && depth_control.z_write_enable;
    key.depth_func = uint32_t(ToHost(depth_control.zfunc));
    if (depth_control.stencil_enable) {
      key.stencil_enable = 1;
      auto ref_mask = regs.Get<reg::RB_STENCILREFMASK>();
      key.stencil_read_mask = ref_mask.stencilmask;
      key.stencil_write_mask = ref_mask.stencilwritemask;
      key.stencil_ref = ref_mask.stencilref;
      key.stencil_front[0] = uint32_t(ToHost(depth_control.stencilfail));
      key.stencil_front[1] = uint32_t(ToHost(depth_control.stencilzfail));
      key.stencil_front[2] = uint32_t(ToHost(depth_control.stencilzpass));
      key.stencil_front[3] = uint32_t(ToHost(depth_control.stencilfunc));
      if (primitive_polygonal && depth_control.backface_enable) {
        key.stencil_back[0] = uint32_t(ToHost(depth_control.stencilfail_bf));
        key.stencil_back[1] = uint32_t(ToHost(depth_control.stencilzfail_bf));
        key.stencil_back[2] = uint32_t(ToHost(depth_control.stencilzpass_bf));
        key.stencil_back[3] = uint32_t(ToHost(depth_control.stencilfunc_bf));
      } else {
        std::memcpy(key.stencil_back, key.stencil_front, sizeof(key.stencil_back));
      }
    }
  }
  plume::RenderPipeline* pipeline = GetPipeline(key);
  if (!pipeline) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return false;
  }

  // Record.
  FlushMemoryUploads();
  FlushIndexUploads();
  FlushTextureUploads();
  BindFramebuffer(colors, color_count, depth);
  auto* cl = slot().command_list.get();
  if (current_pipeline_ != pipeline) {
    cl->setPipeline(pipeline);
    current_pipeline_ = pipeline;
  }
  const float fraction = resolution_scale_.fraction();
  plume::RenderViewport viewport(float(viewport_info.xy_offset[0]) * fraction,
                                 float(viewport_info.xy_offset[1]) * fraction,
                                 float(viewport_info.xy_extent[0]) * fraction,
                                 float(viewport_info.xy_extent[1]) * fraction,
                                 viewport_info.z_min, viewport_info.z_max);
  if (viewport.isEmpty()) {
    ++stats_.draws_skipped;
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace skip line %d prim %u count %u edram_mode %u\n", __LINE__, uint32_t(prim_type), index_count, uint32_t(regs.Get<reg::RB_MODECONTROL>().edram_mode));
    return true;
  }
  cl->setViewports(viewport);
  uint32_t rt_width = colors[0] ? colors[0]->width : depth->width;
  uint32_t rt_height = colors[0] ? colors[0]->height : depth->height;
  plume::RenderRect rect(int32_t(std::min(resolution_scale_.Round(scissor.offset[0]), rt_width)),
                         int32_t(std::min(resolution_scale_.Round(scissor.offset[1]), rt_height)),
                         int32_t(std::min(resolution_scale_.Round(scissor.offset[0] + scissor.extent[0]), rt_width)),
                         int32_t(std::min(resolution_scale_.Round(scissor.offset[1] + scissor.extent[1]), rt_height)));
  cl->setScissors(rect);
  {
    // Nothing outside the viewport is drawn, and the scissor is often left at
    // the whole surface.
    int32_t top = std::max(rect.top, int32_t(std::floor(viewport.y)));
    int32_t bottom = std::min(rect.bottom, int32_t(std::ceil(viewport.y + viewport.height)));
    bool any_clears = false;
    for (uint32_t i = 0; i < color_count; ++i) {
      any_clears |= !colors[i]->pending_clears.empty();
    }
    // So is the viewport, for rectangles that cover a small part of it.
    LinearPosition position;
    int32_t draw_top, draw_bottom;
    if (any_clears && index_count <= kMaxSmallDrawVertices &&
        (primitive_polygonal || variant == VertexShaderVariant::kRectangle) &&
        GetLinearPosition(regs, vertex_shader, &position) &&
        GetSmallDrawRows(regs, position, index_info, index_count,
                         variant == VertexShaderVariant::kRectangle, words, viewport.y,
                         viewport.height, &draw_top, &draw_bottom)) {
      top = std::max(top, draw_top);
      bottom = std::min(bottom, draw_bottom);
    }
    for (uint32_t i = 0; i < color_count; ++i) {
      FlushClears(colors[i], top, bottom, i);
    }
  }
  if (TraceThisFrame()) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    std::fprintf(stderr,
                 "[native_gpu] trace draw prim %u count %u pitch %u msaa %u colors",
                 uint32_t(prim_type), index_count, pitch, uint32_t(surface_info.msaa_samples));
    for (uint32_t i = 0; i < color_count; ++i) {
      std::fprintf(stderr, " [%u: base %u fmt %u %ux%u]", color_slots[i], colors[i]->edram_base,
                   colors[i]->guest_format, colors[i]->guest_pitch, colors[i]->guest_height);
    }
    std::fprintf(stderr,
                 " depth %s%u scissor %u,%u %ux%u viewport %u,%u %ux%u ndc %.4f,%.4f+%.4f,%.4f"
                 " vte %08X blend %08X const %.3f %.3f %.3f %.3f\n",
                 depth ? "" : "none ", depth ? uint32_t(depth_info.depth_base) : 0u,
                 scissor.offset[0], scissor.offset[1], scissor.extent[0], scissor.extent[1],
                 viewport_info.xy_offset[0], viewport_info.xy_offset[1],
                 viewport_info.xy_extent[0], viewport_info.xy_extent[1],
                 viewport_info.ndc_scale[0], viewport_info.ndc_scale[1],
                 viewport_info.ndc_offset[0], viewport_info.ndc_offset[1],
                 regs[XE_GPU_REG_PA_CL_VTE_CNTL],
                 color_count ? regs[reg::RB_BLENDCONTROL::rt_register_indices[color_slots[0]]] : 0u,
                 regs.Get<float>(XE_GPU_REG_RB_BLEND_RED), regs.Get<float>(XE_GPU_REG_RB_BLEND_GREEN),
                 regs.Get<float>(XE_GPU_REG_RB_BLEND_BLUE),
                 regs.Get<float>(XE_GPU_REG_RB_BLEND_ALPHA));
  }
  float polygon_offset_scale = 0.0f, polygon_offset = 0.0f;
  draw_util::GetPreferredFacePolygonOffset(regs, primitive_polygonal, polygon_offset_scale,
                                           polygon_offset);
  // Depth is D32 on the host: convert the guest 24-bit unorm units.
  cl->setDepthBias(polygon_offset * (1.0f / 16777215.0f) * 8388608.0f, 0.0f,
                   polygon_offset_scale * xenos::kPolygonOffsetScaleSubpixelUnit *
                       resolution_scale_.value());
  SetDrawConstants(push);
  if (host_indices) {
    BindIndexBuffer(host_indices->format);
    stats_.indices_off_screen += host_vertex_count;
    for (const auto& [first, count] : index_ranges_) {
      cl->drawIndexedInstanced(count, 1, host_indices->first + first, 0, 0);
      stats_.indices_drawn += count;
      stats_.indices_off_screen -= count;
    }
  } else {
    cl->drawInstanced(host_vertex_count, 1, 0, 0);
  }
  for (uint32_t i = 0; i < color_count; ++i) {
    colors[i]->written = true;
  }
  ++stats_.draws;
  return true;
}

// A depth-only draw (EDRAM mode kDepthOnly) writes depth / stencil to EDRAM.
// Depth isn't drawn here, but on the Xenos that write also replaces whatever
// a color target sharing the same EDRAM holds, and the color target keeps no
// separate copy as it does here. Boom Boom Rocket relies on this: it draws its
// water normal map at EDRAM base 0, then clears depth at base 0 with a
// depth-only rectangle (D3D Clear), then resolves the color at base 0 as the
// screen distortion map, which must therefore hold the depth clear value, not
// the water. Only clear-like rectangles are handled: depth written with an
// always-passing test, the depth taken from the first vertex.
void NativeRenderer::ApplyDepthOnlyDrawToColor(const RegisterFile& regs, Shader* vertex_shader) {
  reg::RB_DEPTHCONTROL depth_control = draw_util::GetNormalizedDepthControl(regs);
  if (!vertex_shader || !depth_control.z_enable || !depth_control.z_write_enable ||
      depth_control.zfunc != xenos::CompareFunction::kAlways) {
    return;
  }
  auto surface_info = regs.Get<reg::RB_SURFACE_INFO>();
  uint32_t msaa_x = surface_info.msaa_samples == xenos::MsaaSamples::k4X ? 2u : 1u;
  uint32_t pitch = surface_info.surface_pitch * msaa_x;
  auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
  if (!pitch) {
    return;
  }

  // Depth of the first vertex: the first float32x3 or float32x4 attribute.
  AnalyzeShader(vertex_shader);
  bool have_z = false;
  float z = 0.0f;
  for (const Shader::VertexBinding& binding : vertex_shader->vertex_bindings()) {
    xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(binding.fetch_constant);
    if (fetch.type != xenos::FetchConstantType::kVertex || binding.attributes.empty()) {
      continue;
    }
    const auto& attr = binding.attributes[0].fetch_instr.attributes;
    if (attr.data_format != xenos::VertexFormat::k_32_32_32_FLOAT &&
        attr.data_format != xenos::VertexFormat::k_32_32_32_32_FLOAT) {
      break;
    }
    uint32_t word = uint32_t(attr.offset) + 2;
    if (word >= fetch.size) {
      break;
    }
    uint32_t bits;
    std::memcpy(&bits,
                memory_host_->physical_memory() +
                    (((fetch.address + word) << 2) & (SharedMemorySize() - 1)),
                4);
    bits = xenos::GpuSwap(bits, xenos::Endian(fetch.endian));
    std::memcpy(&z, &bits, 4);
    have_z = true;
    break;
  }
  if (!have_z) {
    return;
  }
  z = std::clamp(z, 0.0f, 1.0f);
  uint32_t depth_bits;
  if (depth_info.depth_format == xenos::DepthRenderTargetFormat::kD24FS8) {
    depth_bits = xenos::Float32To20e4(z * 2.0f, true);
  } else {
    depth_bits = uint32_t(z * 16777215.0f + 0.5f);
  }
  uint32_t stencil = 0;
  if (depth_control.stencil_enable &&
      depth_control.stencilzpass == xenos::StencilOp::kReplace) {
    stencil = regs.Get<reg::RB_STENCILREFMASK>().stencilref;
  }
  uint32_t value = (depth_bits << 8) | stencil;

  draw_util::Scissor scissor;
  draw_util::GetScissor(regs, scissor);
  scissor.offset[0] *= msaa_x;
  scissor.extent[0] *= msaa_x;
  for (auto& entry : render_targets_) {
    RenderTarget* rt = entry.second.get();
    if (rt->is_depth || rt->edram_base != depth_info.depth_base || rt->guest_pitch != pitch ||
        xenos::IsColorRenderTargetFormat64bpp(xenos::ColorRenderTargetFormat(rt->guest_format))) {
      continue;
    }
    plume::RenderRect rect(
        int32_t(std::min(resolution_scale_.Round(scissor.offset[0]), rt->width)),
        int32_t(std::min(resolution_scale_.Round(scissor.offset[1]), rt->height)),
        int32_t(std::min(resolution_scale_.Round(scissor.offset[0] + scissor.extent[0]), rt->width)),
        int32_t(std::min(resolution_scale_.Round(scissor.offset[1] + scissor.extent[1]), rt->height)));
    if (TraceThisFrame()) {
      std::fprintf(stderr,
                   "[native_gpu] trace depth-only draw over color base %u fmt %u pitch %u: z %g "
                   "stencil %u value %08X rect %d,%d-%d,%d\n",
                   rt->edram_base, rt->guest_format, pitch, z, stencil, value, rect.left, rect.top,
                   rect.right, rect.bottom);
    }
    if (rect.left >= rect.right || rect.top >= rect.bottom) {
      continue;
    }
    AddClear(rt, rect, ClearColorFor(xenos::ColorRenderTargetFormat(rt->guest_format), value));
  }
}

// ---------------------------------------------------------------------------
// Resolves.

bool NativeRenderer::Resolve(const RegisterFile& regs) {
  BeginRecording();
  // Low Effects skipped the draw into this surface: what the copy would write
  // is still in the destination from the copy before.
  const bool skip_copy = std::exchange(skip_next_resolve_copy_, false);
  auto copy_control = regs.Get<reg::RB_COPY_CONTROL>();
  auto surface_info = regs.Get<reg::RB_SURFACE_INFO>();
  uint32_t pitch = surface_info.surface_pitch;
  if (!pitch) {
    return false;
  }
  // 4x MSAA surfaces are kept twice as wide (see Draw).
  uint32_t msaa_x = surface_info.msaa_samples == xenos::MsaaSamples::k4X ? 2u : 1u;

  // The rectangle comes from the 3 vertices at fetch constant 0, like
  // draw_util::GetResolveInfo.
  xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(0);
  if (fetch.type != xenos::FetchConstantType::kVertex || fetch.size != 6) {
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace resolve bad fetch\n");
    return false;
  }
  const uint8_t* physical = memory_host_->physical_memory();
  const uint32_t* vertices =
      reinterpret_cast<const uint32_t*>(physical + ((fetch.address << 2) & (SharedMemorySize() - 1)));
  float v[6];
  for (int i = 0; i < 6; ++i) {
    uint32_t bits = xenos::GpuSwap(vertices[i], xenos::Endian(fetch.endian));
    std::memcpy(&v[i], &bits, 4);
  }
  float half_pixel =
      regs.Get<reg::PA_SU_VTX_CNTL>().pix_center == xenos::PixelCenter::kD3DZero ? 0.5f : 0.0f;
  auto round = [&](float f) { return int32_t(std::floor(f + half_pixel + 0.5f)); };
  int32_t x0 = std::min({round(v[0]), round(v[2]), round(v[4])});
  int32_t y0 = std::min({round(v[1]), round(v[3]), round(v[5])});
  int32_t x1 = std::max({round(v[0]), round(v[2]), round(v[4])});
  int32_t y1 = std::max({round(v[1]), round(v[3]), round(v[5])});
  if (regs.Get<reg::PA_SU_SC_MODE_CNTL>().vtx_window_offset_enable) {
    auto window_offset = regs.Get<reg::PA_SC_WINDOW_OFFSET>();
    x0 += window_offset.window_x_offset;
    x1 += window_offset.window_x_offset;
    y0 += window_offset.window_y_offset;
    y1 += window_offset.window_y_offset;
  }
  draw_util::Scissor scissor;
  draw_util::GetScissor(regs, scissor, false);
  x0 = std::clamp(x0, int32_t(scissor.offset[0]), int32_t(scissor.offset[0] + scissor.extent[0]));
  x1 = std::clamp(x1, int32_t(scissor.offset[0]), int32_t(scissor.offset[0] + scissor.extent[0]));
  y0 = std::clamp(y0, int32_t(scissor.offset[1]), int32_t(scissor.offset[1] + scissor.extent[1]));
  y1 = std::clamp(y1, int32_t(scissor.offset[1]), int32_t(scissor.offset[1] + scissor.extent[1]));
  x0 &= ~7;
  y0 &= ~7;
  x1 = std::min(int32_t(AlignUp(uint32_t(x1), 8)), int32_t(pitch));
  y1 = int32_t(AlignUp(uint32_t(y1), 8));
  if (x0 >= x1 || y0 >= y1) {
    if (TraceThisFrame()) std::fprintf(stderr, "[native_gpu] trace resolve empty rect %d,%d-%d,%d cmd %u clear %u\n", x0, y0, x1, y1, uint32_t(copy_control.copy_command), uint32_t(copy_control.color_clear_enable));
    return true;
  }
  ++stats_.resolves;

  bool is_depth = copy_control.copy_src_select >= 4;
  RenderTarget* source = nullptr;
  bool source_gamma = false;
  if (is_depth) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    source = GetRenderTarget(depth_info.depth_base, uint32_t(depth_info.depth_format), true,
                             pitch * msaa_x, uint32_t(y1));
  } else {
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(
        reg::RB_COLOR_INFO::rt_register_indices[copy_control.copy_src_select & 3]);
    source = GetRenderTarget(color_info.color_base, uint32_t(color_info.color_format), false,
                             pitch * msaa_x, uint32_t(y1));
    source_gamma = color_info.color_format == xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA;
  }

  if (!source) {
    return true;
  }
  if (TraceThisFrame()) {
    auto dest_info = regs.Get<reg::RB_COPY_DEST_INFO>();
    std::fprintf(stderr,
                 "[native_gpu] trace resolve src %s base %u fmt %u pitch %u msaa %u rect %d,%d-%d,%d "
                 "cmd %u dest %08X fmt %u clear color %u depth %u value %08X%08X dest pitch %u "
                 "height %u\n",
                 is_depth ? "depth" : "color", source->edram_base, source->guest_format, pitch,
                 uint32_t(surface_info.msaa_samples), x0, y0, x1, y1,
                 uint32_t(copy_control.copy_command), regs[XE_GPU_REG_RB_COPY_DEST_BASE],
                 uint32_t(dest_info.copy_dest_format), uint32_t(copy_control.color_clear_enable),
                 uint32_t(copy_control.depth_clear_enable), regs[XE_GPU_REG_RB_COLOR_CLEAR],
                 regs[XE_GPU_REG_RB_COLOR_CLEAR_LO],
                 uint32_t(regs.Get<reg::RB_COPY_DEST_PITCH>().copy_dest_pitch),
                 uint32_t(regs.Get<reg::RB_COPY_DEST_PITCH>().copy_dest_height));
  }
  const uint32_t scale = resolution_scale_.whole();
  plume::RenderRect host_rect(
      int32_t(resolution_scale_.Round(uint32_t(x0))), int32_t(resolution_scale_.Round(uint32_t(y0))),
      int32_t(resolution_scale_.Round(uint32_t(x1))), int32_t(resolution_scale_.Round(uint32_t(y1))));
  // The same rectangle in the source render target.
  plume::RenderRect source_rect(host_rect.left * int32_t(msaa_x), host_rect.top,
                                host_rect.right * int32_t(msaa_x), host_rect.bottom);

  // Copy.
  if (copy_control.copy_command == xenos::CopyCommand::kRaw ||
      copy_control.copy_command == xenos::CopyCommand::kConvert) {
    auto dest_info = regs.Get<reg::RB_COPY_DEST_INFO>();
    auto dest_pitch = regs.Get<reg::RB_COPY_DEST_PITCH>();
    uint32_t dest_base = regs[XE_GPU_REG_RB_COPY_DEST_BASE] & (SharedMemorySize() - 1);
    xenos::TextureFormat dest_format = xenos::TextureFormat(dest_info.copy_dest_format);
    if (is_depth) {
      // Depth is sampled as k_24_8 / k_24_8_FLOAT: the resolved texture holds
      // the depth value in red. Host depth for the 20e4 format is half the
      // guest value (see the depth clear below).
      dest_format = regs.Get<reg::RB_DEPTH_INFO>().depth_format ==
                            xenos::DepthRenderTargetFormat::kD24FS8
                        ? xenos::TextureFormat::k_24_8_FLOAT
                        : xenos::TextureFormat::k_24_8;
    }
    {
      ResolvedTexture* dest = GetResolvedTexture(dest_base, dest_format,
                                                 std::max(uint32_t(dest_pitch.copy_dest_pitch), uint32_t(x1)),
                                                 std::max(uint32_t(dest_pitch.copy_dest_height), uint32_t(y1)));
      if (dest && !skip_copy) {
        uint32_t offset;
        uint32_t* words = reinterpret_cast<uint32_t*>(AllocatePool(32, &offset));
        std::memset(words, 0, 32);
        words[0] = source->texture_index;
        if (is_depth) {
          words[1] = 0;
          PackFloat(words, 2, dest_format == xenos::TextureFormat::k_24_8_FLOAT ? 2.0f : 1.0f);
        } else {
          words[1] = (dest_info.copy_dest_swap ? 1u : 0u) | (source_gamma ? 2u : 0u);
          PackFloat(words, 2, std::ldexp(1.0f, dest_info.copy_dest_exp_bias));
        }
        if (msaa_x == 2) {
          words[1] |= 4u;
        }
        words[5] = scale;
        if (scale > 1 &&
            regs.Get<reg::PA_SU_VTX_CNTL>().pix_center == xenos::PixelCenter::kD3DZero) {
          words[1] |= 8u;
          words[6] = uint32_t(host_rect.left);
          words[7] = uint32_t(host_rect.top);
        }
        // (Source and destination coordinates are the same, apart from the
        // 4x MSAA width; words 3-4, the offset, stay 0.)
        if (!source->pending_clears.empty()) {
          BindFramebuffer(&source, 1, nullptr);
          FlushClears(source, source_rect.top, source_rect.bottom, 0);
        }
        TransitionTexture(source->texture.get(), &source->layout, RenderTextureLayout::SHADER_READ);
        TransitionTexture(dest->texture.get(), &dest->layout, RenderTextureLayout::COLOR_WRITE);
        BlitResolve(dest, host_rect, offset);
        ++dest->generation;
        // The guest memory range now holds data the CPU doesn't have; any
        // CPU-decoded texture at this address is stale.
        InvalidateTexturesAt(dest_base);
      }
    }
  }

  // Clear.
  if (copy_control.color_clear_enable && !is_depth) {
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(
        reg::RB_COLOR_INFO::rt_register_indices[copy_control.copy_src_select & 3]);
    uint64_t value = regs[XE_GPU_REG_RB_COLOR_CLEAR] |
                     (uint64_t(regs[XE_GPU_REG_RB_COLOR_CLEAR_LO]) << 32);
    plume::RenderColor color = ClearColorFor(xenos::ColorRenderTargetFormat(color_info.color_format), value);
    AddClear(source, source_rect, color);
    if (x0 == 0 && uint32_t(x1) >= pitch) {
      ClearAliasedColorTargets(source, uint32_t(y0), uint32_t(y1), surface_info.msaa_samples,
                               value);
    }
  }
  if (copy_control.depth_clear_enable) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    RenderTarget* depth = GetRenderTarget(depth_info.depth_base, uint32_t(depth_info.depth_format),
                                          true, pitch * msaa_x, uint32_t(y1));
    if (!depth) {
      return true;
    }
    uint32_t value = regs[XE_GPU_REG_RB_DEPTH_CLEAR];
    float depth_value;
    if (depth_info.depth_format == xenos::DepthRenderTargetFormat::kD24FS8) {
      depth_value = xenos::Float20e4To32(value >> 8) * 0.5f;
    } else {
      depth_value = float(value >> 8) * (1.0f / 16777215.0f);
    }
    BindFramebuffer(nullptr, 0, depth);
    slot().command_list->clearDepthStencil(true, true, depth_value, value & 0xFF, &source_rect, 1);
  }
  return true;
}

// Render targets are separate host textures, but on the Xenos every surface
// is a view of the same EDRAM: a resolve clear of whole rows also clears what
// other color surfaces over those tiles read (games rely on it, for instance
// for the parts of a surface they never draw). Those surfaces are assumed to
// be single-sampled.
void NativeRenderer::ClearAliasedColorTargets(RenderTarget* source, uint32_t y0, uint32_t y1,
                                              xenos::MsaaSamples msaa, uint64_t value) {
  auto tiles_per_row = [](const RenderTarget* rt) {
    bool wide = xenos::IsColorRenderTargetFormat64bpp(xenos::ColorRenderTargetFormat(rt->guest_format));
    return std::max(1u, (rt->guest_pitch + 79) / 80) * (wide ? 2u : 1u);
  };
  uint32_t source_rows_per_tile = msaa >= xenos::MsaaSamples::k2X ? 8u : 16u;
  uint32_t source_tpr = tiles_per_row(source);
  uint32_t first = source->edram_base + y0 / source_rows_per_tile * source_tpr;
  uint32_t end = source->edram_base +
                 (y1 + source_rows_per_tile - 1) / source_rows_per_tile * source_tpr;
  for (auto& [key, other_ptr] : render_targets_) {
    RenderTarget* other = other_ptr.get();
    if (other == source || other->is_depth || !other->texture) {
      continue;
    }
    uint32_t tpr = tiles_per_row(other);
    uint32_t other_end = other->edram_base + (other->guest_height + 15) / 16 * tpr;
    uint32_t overlap_first = std::max(first, other->edram_base);
    uint32_t overlap_end = std::min(end, other_end);
    if (overlap_first >= overlap_end) {
      continue;
    }
    uint32_t row0 = (overlap_first - other->edram_base) / tpr * 16;
    uint32_t row1 = std::min((overlap_end - other->edram_base + tpr - 1) / tpr * 16,
                             other->guest_height);
    if (row0 >= row1) {
      continue;
    }
    plume::RenderRect rect(0, int32_t(resolution_scale_.Round(row0)), int32_t(other->width),
                           int32_t(resolution_scale_.Round(row1)));
    AddClear(other, rect, ClearColorFor(xenos::ColorRenderTargetFormat(other->guest_format), value));
  }
}

void NativeRenderer::AddClear(RenderTarget* target, const plume::RenderRect& rect,
                              const plume::RenderColor& color) {
  auto& clears = target->pending_clears;
  // What this one covers never has to be recorded.
  std::erase_if(clears, [&](const RenderTarget::PendingClear& c) {
    return c.rect.left >= rect.left && c.rect.right <= rect.right && c.rect.top >= rect.top &&
           c.rect.bottom <= rect.bottom;
  });
  constexpr size_t kMaxPendingClears = 32;
  if (clears.size() >= kMaxPendingClears) {
    BeginRecording();
    BindFramebuffer(&target, 1, nullptr);
    FlushClears(target, 0, int32_t(target->height), 0);
  }
  clears.push_back({rect, color});
}

void NativeRenderer::FlushClears(RenderTarget* target, int32_t top, int32_t bottom,
                                 uint32_t attachment) {
  if (target->pending_clears.empty() || top >= bottom) {
    return;
  }
  // Every clear is split at the same rows, so the order still holds for what
  // stays behind.
  std::vector<RenderTarget::PendingClear> rest;
  for (const RenderTarget::PendingClear& c : target->pending_clears) {
    plume::RenderRect rect = c.rect;
    rect.top = std::max(rect.top, top);
    rect.bottom = std::min(rect.bottom, bottom);
    if (rect.top >= rect.bottom) {
      rest.push_back(c);
      continue;
    }
    slot().command_list->clearColor(attachment, c.color, &rect, 1);
    stats_.rows_cleared += uint32_t(rect.bottom - rect.top);
    if (c.rect.top < rect.top) {
      rest.push_back({plume::RenderRect(c.rect.left, c.rect.top, c.rect.right, rect.top), c.color});
    }
    if (c.rect.bottom > rect.bottom) {
      rest.push_back(
          {plume::RenderRect(c.rect.left, rect.bottom, c.rect.right, c.rect.bottom), c.color});
    }
  }
  target->pending_clears = std::move(rest);
}

plume::RenderColor ClearColorFor(xenos::ColorRenderTargetFormat format, uint64_t value) {
  float c[4] = {};
  switch (format) {
    case xenos::ColorRenderTargetFormat::k_8_8_8_8:
    case xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA:
      for (uint32_t j = 0; j < 4; ++j) c[j] = float((value >> (j * 8)) & 0xFF) / 255.0f;
      if (format == xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA) {
        for (uint32_t j = 0; j < 3; ++j) c[j] = xenos::PWLGammaToLinear(c[j]);
      }
      break;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_AS_10_10_10_10:
      for (uint32_t j = 0; j < 3; ++j) c[j] = float((value >> (j * 10)) & 0x3FF) / 1023.0f;
      c[3] = float((value >> 30) & 3) / 3.0f;
      break;
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT:
    case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT_AS_16_16_16_16:
      for (uint32_t j = 0; j < 3; ++j) c[j] = xenos::Float7e3To32(uint32_t(value >> (j * 10)) & 0x3FF);
      c[3] = float((value >> 30) & 3) / 3.0f;
      break;
    case xenos::ColorRenderTargetFormat::k_32_FLOAT: {
      uint32_t bits = uint32_t(value);
      std::memcpy(&c[0], &bits, 4);
    } break;
    default:
      // Half-float formats: the clear value is raw halves, almost always 0.
      for (uint32_t j = 0; j < 4; ++j) c[j] = ((value >> (j * 16)) & 0xFFFF) ? 1.0f : 0.0f;
      break;
  }
  return plume::RenderColor(c[0], c[1], c[2], c[3]);
}

NativeRenderer::ResolvedTexture* NativeRenderer::GetResolvedTexture(uint32_t address,
                                                                    xenos::TextureFormat format,
                                                                    uint32_t guest_width,
                                                                    uint32_t guest_height) {
  RenderFormat host_format = HostResolveFormat(format);
  auto it = resolved_.find(address);
  if (it != resolved_.end()) {
    ResolvedTexture* r = it->second.get();
    if (r->host_format == host_format && r->guest_width >= guest_width &&
        r->guest_height >= guest_height) {
      r->guest_format = format;
      return r;
    }
    // Different shape: replace (the old contents are lost, like on hardware
    // when a differently laid out resolve overwrites the memory).
    FreeTextureIndexDeferred(r->texture_index);
    slot().released_textures.push_back(std::move(r->texture));
    for (auto& [k, d] : r->derived) {
      FreeTextureIndexDeferred(d.texture_index);
      slot().released_textures.push_back(std::move(d.texture));
    }
    for (auto& [fb_key, fb] : r->framebuffers) {
      slot().released_framebuffers.push_back(std::move(fb));
    }
    resolved_.erase(it);
  }
  auto r = std::make_unique<ResolvedTexture>();
  r->address = address;
  r->guest_format = format;
  r->host_format = host_format;
  r->guest_width = guest_width;
  r->guest_height = guest_height;
  r->width = resolution_scale_.Size(guest_width);
  r->height = resolution_scale_.Size(guest_height);
  r->texture = device_->createTexture(plume::RenderTextureDesc::ColorTarget(
      r->width, r->height, host_format, plume::RenderMultisampling(), nullptr,
      plume::RenderTextureFlag::NONE));
  if (!r->texture) {
    return nullptr;
  }
  r->layout = RenderTextureLayout::UNKNOWN;
  r->texture_index = AllocateTextureIndex();
  if (r->texture_index) {
    r->view = MakeReplicateView(r->texture.get(), host_format);
    texture_set_->setTexture(r->texture_index, r->texture.get(), RenderTextureLayout::SHADER_READ,
                             r->view.get());
  }
  ResolvedTexture* result = r.get();
  resolved_.emplace(address, std::move(r));
  return result;
}

void NativeRenderer::BlitResolve(ResolvedTexture* dest, const plume::RenderRect& rect,
                                 uint32_t constants_offset) {
  auto* cl = slot().command_list.get();
  auto& pipeline = blit_pipelines_[uint32_t(dest->host_format)];
  if (!pipeline) {
    plume::RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = pipeline_layout_.get();
    desc.vertexShader = blit_vs_.get();
    desc.pixelShader = blit_ps_.get();
    desc.renderTargetCount = 1;
    desc.renderTargetFormat[0] = dest->host_format;
    desc.renderTargetBlend[0] = plume::RenderBlendDesc::Copy();
    pipeline = device_->createGraphicsPipeline(desc);
  }
  auto fb_it = dest->framebuffers.find(0);
  if (fb_it == dest->framebuffers.end()) {
    const plume::RenderTexture* attachments[1] = {dest->texture.get()};
    fb_it = dest->framebuffers
                .emplace(0, device_->createFramebuffer(plume::RenderFramebufferDesc(attachments, 1)))
                .first;
  }
  cl->setFramebuffer(fb_it->second.get());
  current_framebuffer_ = fb_it->second.get();
  cl->setPipeline(pipeline.get());
  current_pipeline_ = pipeline.get();
  cl->setViewports(plume::RenderViewport(0.0f, 0.0f, float(dest->width), float(dest->height)));
  cl->setScissors(rect);
  PushConstants push = {};
  push.draw_offset = constants_offset;
  SetDrawConstants(push);
  cl->drawInstanced(3, 1, 0, 0);
}

plume::RenderTexture* NativeRenderer::GetFrontbuffer(uint32_t guest_address, uint32_t* width_out,
                                                     uint32_t* height_out) {
  auto it = resolved_.find(guest_address & (SharedMemorySize() - 1));
  if (it == resolved_.end()) {
    return nullptr;
  }
  if (width_out) *width_out = it->second->width;
  if (height_out) *height_out = it->second->height;
  return it->second->texture.get();
}

// ---------------------------------------------------------------------------
// Readback (tests, screenshots).

bool NativeRenderer::ReadbackTexture(plume::RenderTexture* texture, uint32_t width, uint32_t height,
                                     RenderFormat format, std::vector<uint8_t>& rgba_out) {
  uint32_t bpp = format == RenderFormat::R8G8B8A8_UNORM ? 4 : 8;
  if (format != RenderFormat::R8G8B8A8_UNORM && format != RenderFormat::R16G16B16A16_UNORM &&
      format != RenderFormat::R16G16B16A16_FLOAT) {
    return false;
  }
  uint32_t row_width = AlignUp(width, 256 / bpp);
  auto buffer = device_->createBuffer(
      plume::RenderBufferDesc::ReadbackBuffer(uint64_t(row_width) * bpp * height));
  BeginRecording();
  auto* cl = slot().command_list.get();
  RenderTextureLayout layout = RenderTextureLayout::UNKNOWN;
  // Find the tracked layout so it stays consistent.
  RenderTextureLayout* tracked = &layout;
  for (auto& [a, r] : resolved_) {
    if (r->texture.get() == texture) tracked = &r->layout;
  }
  for (auto& [k, rt] : render_targets_) {
    if (rt->texture.get() == texture) tracked = &rt->layout;
  }
  TransitionTexture(texture, tracked, RenderTextureLayout::COPY_SOURCE);
  cl->copyTextureRegion(
      plume::RenderTextureCopyLocation::PlacedFootprint(buffer.get(), format, width, height, 1,
                                                        row_width, 0),
      plume::RenderTextureCopyLocation::Subresource(texture));
  Submit(true);
  const uint8_t* data = static_cast<const uint8_t*>(buffer->map());
  rgba_out.resize(size_t(width) * height * 4);
  for (uint32_t y = 0; y < height; ++y) {
    const uint8_t* row = data + size_t(y) * row_width * bpp;
    for (uint32_t x = 0; x < width; ++x) {
      uint8_t* o = &rgba_out[(size_t(y) * width + x) * 4];
      if (bpp == 4) {
        std::memcpy(o, row + x * 4, 4);
      } else {
        const uint16_t* p = reinterpret_cast<const uint16_t*>(row + x * 8);
        for (int c = 0; c < 4; ++c) {
          float f = format == RenderFormat::R16G16B16A16_UNORM ? p[c] / 65535.0f
                                                                : HalfToFloat(p[c]);
          o[c] = uint8_t(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
      }
    }
  }
  buffer->unmap();
  return true;
}

float HalfToFloat(uint16_t h) {
  uint32_t sign = uint32_t(h >> 15) << 31;
  uint32_t exponent = (h >> 10) & 0x1F;
  uint32_t mantissa = h & 0x3FF;
  uint32_t bits;
  if (exponent == 0) {
    if (mantissa == 0) {
      bits = sign;
    } else {
      float f = std::ldexp(float(mantissa), -24);
      std::memcpy(&bits, &f, 4);
      bits |= sign;
    }
  } else if (exponent == 31) {
    bits = sign | 0x7F800000u | (mantissa << 13);
  } else {
    bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

}  // namespace bbr::native_gpu
