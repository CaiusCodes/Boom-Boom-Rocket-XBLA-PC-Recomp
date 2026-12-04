// Boom Boom Rocket native renderer: draws, render targets, resolves and
// submission. Textures are in native_textures.cpp.
#include "native_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/util/draw.h>
#include <rex/string/buffer.h>

#include "hlsl_shader_translator.h"
#include "native_draw_info.h"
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
constexpr uint32_t kStagingChunkSize = 64u << 20;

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
BIND(0, 0) ByteAddressBuffer g_memory : register(t0, space0);
BIND(1, 0) ByteAddressBuffer g_pool : register(t1, space0);
BIND(0, 1) Texture2D<float4> g_textures[4096] : register(t0, space1);
BIND(0, 2) SamplerState g_samplers[256] : register(s0, space2);
#ifdef NATIVE_VK
[[vk::push_constant]]
#endif
cbuffer PushConstants : register(b0, space3) {
  uint g_vs_float_offset;
  uint g_ps_float_offset;
  uint g_draw_offset;
  uint g_push_reserved;
};
uint Word(uint i) { return g_pool.Load(g_draw_offset + i * 4u); }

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
  // Words: 0 source texture index, 1 flags (1 swap red/blue, 2 to gamma),
  // 2 exp multiplier, 3-4 source offset minus destination offset (int).
  int2 coord = int2(pos.xy) + int2(int(Word(3u)), int(Word(4u)));
  float4 c = g_textures[Word(0u)].Load(int3(coord, 0));
  uint flags = Word(1u);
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
                               uint32_t resolution_scale)
    : device_(device),
      queue_(queue),
      compiler_(compiler),
      memory_host_(memory_host),
      resolution_scale_(std::clamp(resolution_scale, 1u, 4u)) {}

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

  plume::RenderPipelineLayoutBuilder layout_builder;
  layout_builder.begin();
  layout_builder.addDescriptorSet(memory_builder);
  layout_builder.addDescriptorSet(texture_builder);
  layout_builder.addDescriptorSet(sampler_builder);
  layout_builder.addPushConstant(0, kSetPushConstants, sizeof(PushConstants),
                                 plume::RenderShaderStageFlag::VERTEX |
                                     plume::RenderShaderStageFlag::PIXEL);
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
  if (!texture_set_ || !sampler_set_) {
    return false;
  }

  // Slot 0 of the texture array is a 1x1 black texture, used for anything that
  // isn't available; sampler 0 is a plain linear wrap sampler.
  dummy_texture_ = device_->createTexture(
      plume::RenderTextureDesc::Texture2D(1, 1, 1, RenderFormat::R8G8B8A8_UNORM));
  free_texture_indices_.reserve(kMaxBindlessTextures);
  for (uint32_t i = kMaxBindlessTextures - 1; i >= 1; --i) {
    free_texture_indices_.push_back(i);
  }

  for (uint32_t i = 0; i < kFrameSlots; ++i) {
    auto s = std::make_unique<FrameSlot>();
    s->command_list = queue_->createCommandList();
    s->fence = device_->createCommandFence();
    s->pool = device_->createBuffer(
        plume::RenderBufferDesc::UploadBuffer(kPoolSize, plume::RenderBufferFlag::STORAGE));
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
  }
  for (uint32_t i = 0; i < kMaxBindlessTextures; ++i) {
    texture_set_->setTexture(i, dummy_texture_.get(), RenderTextureLayout::SHADER_READ);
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
  textures_.clear();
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
    queue_->waitForCommandFence(s.fence.get());
    s.submitted = false;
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
  current_framebuffer_ = nullptr;
  current_pipeline_ = nullptr;
  recording_ = true;
}

plume::RenderCommandList* NativeRenderer::command_list() {
  BeginRecording();
  return slot().command_list.get();
}

void NativeRenderer::Submit(bool wait) {
  if (!recording_) {
    return;
  }
  FlushMemoryUploads();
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
  size = AlignUp(std::max(size, 4u), 16);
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

// ---------------------------------------------------------------------------
// Shaders and pipelines.

plume::RenderShader* NativeRenderer::GetShader(Shader* shader, uint64_t modification) {
  uint64_t key = shader->ucode_data_hash() ^ (modification * 0x9E3779B97F4A7C15ull) ^
                 (uint64_t(shader->type()) << 63);
  auto it = shaders_.find(key);
  if (it != shaders_.end()) {
    return it->second->shader.get();
  }
  auto entry = std::make_unique<ShaderEntry>();
  if (!shader->is_ucode_analyzed()) {
    rex::string::StringBuffer disasm;
    shader->AnalyzeUcode(disasm);
  }
  Shader::Translation* translation = shader->GetOrCreateTranslation(modification);
  HlslShaderTranslator translator;
  if (!translation->is_translated()) {
    translator.TranslateAnalyzedShader(*translation);
  }
  if (translation->is_valid()) {
    const auto& bin = translation->translated_binary();
    std::string hlsl(bin.begin(), bin.end());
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
    auto code = compiler_->Compile(
        hlsl, shader->type() == xenos::ShaderType::kVertex ? ShaderStage::kVertex : ShaderStage::kPixel,
        &errors);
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
  auto pipeline = device_->createGraphicsPipeline(desc);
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
  rt->width = pitch * resolution_scale_;
  rt->height = height * resolution_scale_;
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
  rt->layout = RenderTextureLayout::UNKNOWN;
  if (!is_depth) {
    rt->texture_index = AllocateTextureIndex();
    if (rt->texture_index) {
      // Bound for the resolve blit; the layout is set when it's read.
      texture_set_->setTexture(rt->texture_index, rt->texture.get(),
                               RenderTextureLayout::SHADER_READ);
    }
  }
  // Growing: keep what was drawn so far.
  if (it != render_targets_.end()) {
    RenderTarget* old = it->second.get();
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
    return true;
  }
  auto edram_mode = regs.Get<reg::RB_MODECONTROL>().edram_mode;
  if (edram_mode != xenos::EdramMode::kColorDepth) {
    ++stats_.draws_skipped;
    return true;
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
      return true;
  }
  if (!host_vertex_count) {
    return true;
  }

  bool primitive_polygonal = draw_util::IsPrimitivePolygonal(regs);
  auto pa_su_sc_mode_cntl = regs.Get<reg::PA_SU_SC_MODE_CNTL>();
  if (primitive_polygonal && pa_su_sc_mode_cntl.cull_front && pa_su_sc_mode_cntl.cull_back) {
    ++stats_.draws_skipped;
    return true;
  }
  if (!draw_util::IsRasterizationPotentiallyDone(regs, primitive_polygonal)) {
    ++stats_.draws_skipped;
    return true;
  }

  // Shaders.
  plume::RenderShader* host_vs =
      GetShader(vertex_shader, HlslShaderTranslator::MakeVertexModification(variant));
  plume::RenderShader* host_ps = pixel_shader ? GetShader(pixel_shader, 0) : nullptr;
  if (!host_vs || (pixel_shader && !host_ps)) {
    ++stats_.draws_skipped;
    return false;
  }

  // Render targets.
  auto surface_info = regs.Get<reg::RB_SURFACE_INFO>();
  uint32_t pitch = surface_info.surface_pitch;
  if (!pitch) {
    ++stats_.draws_skipped;
    return true;
  }
  draw_util::Scissor scissor;
  draw_util::GetScissor(regs, scissor);
  uint32_t needed_height = scissor.offset[1] + scissor.extent[1];
  if (!scissor.extent[0] || !scissor.extent[1]) {
    ++stats_.draws_skipped;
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
  if (!color_count && !depth) {
    ++stats_.draws_skipped;
    return true;
  }
  // Pixel shader outputs go to host attachments in order; remap if the guest
  // writes e.g. only RT1. (Shaders writing several targets with gaps are
  // rare; they write to the first color_count attachments.)

  // Draw constants.
  uint32_t draw_offset;
  uint32_t* words =
      reinterpret_cast<uint32_t*>(AllocatePool(draw_word::kCount * 4, &draw_offset));
  std::memset(words, 0, draw_word::kCount * 4);

  draw_util::ViewportInfo viewport_info;
  // Direct3D 12 NDC has +Y up (origin_bottom_left), Vulkan +Y down.
  draw_util::GetHostViewportInfo(regs, resolution_scale_, resolution_scale_, !spirv_, 16384, 16384,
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
  words[draw_word::kAlphaFunc] =
      color_control.alpha_test_enable ? uint32_t(color_control.alpha_func) : 7u;

  uint32_t index_size = 0;
  if (index_info) {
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
    PackFloat(words, draw_word::kPointToNdc + i, float(resolution_scale_) / extent);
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
  words[draw_word::kParamGen] = param_gen_pos;
  PackFloat(words, draw_word::kResolutionScale, float(resolution_scale_));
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
  }

  // Textures.
  auto bind_textures = [&](Shader* shader, uint32_t slot_base) {
    if (!shader) return;
    const auto& bindings = shader->texture_bindings();
    for (size_t i = 0; i < bindings.size() && i < kTextureSlotsPerStage; ++i) {
      const Shader::TextureBinding& b = bindings[i];
      xenos::xe_gpu_texture_fetch_t fetch = regs.GetTextureFetch(b.fetch_constant);
      bool is_signed = false, is_gamma = false;
      uint32_t texture_index = GetTextureForFetch(fetch, b.fetch_constant, &is_signed, &is_gamma);
      uint32_t sampler_index = GetSampler(fetch, b.fetch_instr);
      uint32_t* t = &words[draw_word::kTextures + (slot_base + uint32_t(i)) * 4];
      t[0] = texture_index | (sampler_index << 16);
      // Fetch swizzle: 3 bits per component, same encoding as the shader.
      t[1] = fetch.swizzle;
      PackFloat(t, 2, std::ldexp(1.0f, fetch.exp_adjust));
      t[3] = (is_signed ? 1u : 0u) | (is_gamma ? 2u : 0u) | (texture_index ? 4u : 0u);
    }
  };
  bind_textures(pixel_shader, 0);
  bind_textures(vertex_shader, kTextureSlotsPerStage);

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
    return false;
  }

  // Record.
  FlushMemoryUploads();
  FlushTextureUploads();
  BindFramebuffer(colors, color_count, depth);
  auto* cl = slot().command_list.get();
  if (current_pipeline_ != pipeline) {
    cl->setPipeline(pipeline);
    current_pipeline_ = pipeline;
  }
  plume::RenderViewport viewport(float(viewport_info.xy_offset[0]), float(viewport_info.xy_offset[1]),
                                 float(viewport_info.xy_extent[0]), float(viewport_info.xy_extent[1]),
                                 viewport_info.z_min, viewport_info.z_max);
  if (viewport.isEmpty()) {
    ++stats_.draws_skipped;
    return true;
  }
  cl->setViewports(viewport);
  uint32_t rt_width = colors[0] ? colors[0]->width : depth->width;
  uint32_t rt_height = colors[0] ? colors[0]->height : depth->height;
  plume::RenderRect rect(int32_t(std::min(scissor.offset[0] * resolution_scale_, rt_width)),
                         int32_t(std::min(scissor.offset[1] * resolution_scale_, rt_height)),
                         int32_t(std::min((scissor.offset[0] + scissor.extent[0]) * resolution_scale_, rt_width)),
                         int32_t(std::min((scissor.offset[1] + scissor.extent[1]) * resolution_scale_, rt_height)));
  cl->setScissors(rect);
  float polygon_offset_scale = 0.0f, polygon_offset = 0.0f;
  draw_util::GetPreferredFacePolygonOffset(regs, primitive_polygonal, polygon_offset_scale,
                                           polygon_offset);
  // Depth is D32 on the host: convert the guest 24-bit unorm units.
  cl->setDepthBias(polygon_offset * (1.0f / 16777215.0f) * 8388608.0f, 0.0f,
                   polygon_offset_scale * xenos::kPolygonOffsetScaleSubpixelUnit *
                       float(resolution_scale_));
  cl->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cl->drawInstanced(host_vertex_count, 1, 0, 0);
  for (uint32_t i = 0; i < color_count; ++i) {
    colors[i]->written = true;
  }
  ++stats_.draws;
  return true;
}

// ---------------------------------------------------------------------------
// Resolves.

bool NativeRenderer::Resolve(const RegisterFile& regs) {
  BeginRecording();
  auto copy_control = regs.Get<reg::RB_COPY_CONTROL>();
  auto surface_info = regs.Get<reg::RB_SURFACE_INFO>();
  uint32_t pitch = surface_info.surface_pitch;
  if (!pitch) {
    return false;
  }

  // The rectangle comes from the 3 vertices at fetch constant 0, like
  // draw_util::GetResolveInfo.
  xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(0);
  if (fetch.type != xenos::FetchConstantType::kVertex || fetch.size != 6) {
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
    return true;
  }
  ++stats_.resolves;

  bool is_depth = copy_control.copy_src_select >= 4;
  RenderTarget* source = nullptr;
  bool source_gamma = false;
  if (is_depth) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    source = GetRenderTarget(depth_info.depth_base, uint32_t(depth_info.depth_format), true, pitch,
                             uint32_t(y1));
  } else {
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(
        reg::RB_COLOR_INFO::rt_register_indices[copy_control.copy_src_select & 3]);
    source = GetRenderTarget(color_info.color_base, uint32_t(color_info.color_format), false,
                             pitch, uint32_t(y1));
    source_gamma = color_info.color_format == xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA;
  }

  uint32_t scale = resolution_scale_;
  plume::RenderRect host_rect(x0 * int32_t(scale), y0 * int32_t(scale), x1 * int32_t(scale),
                              y1 * int32_t(scale));

  // Copy.
  if (copy_control.copy_command == xenos::CopyCommand::kRaw ||
      copy_control.copy_command == xenos::CopyCommand::kConvert) {
    auto dest_info = regs.Get<reg::RB_COPY_DEST_INFO>();
    auto dest_pitch = regs.Get<reg::RB_COPY_DEST_PITCH>();
    uint32_t dest_base = regs[XE_GPU_REG_RB_COPY_DEST_BASE] & (SharedMemorySize() - 1);
    xenos::TextureFormat dest_format = xenos::TextureFormat(dest_info.copy_dest_format);
    if (is_depth) {
      // Depth resolves (to sample depth as a texture) aren't supported yet.
      std::fprintf(stderr, "[native_gpu] depth resolve to %08X skipped\n", dest_base);
    } else {
      ResolvedTexture* dest = GetResolvedTexture(dest_base, dest_format,
                                                 std::max(uint32_t(dest_pitch.copy_dest_pitch), uint32_t(x1)),
                                                 std::max(uint32_t(dest_pitch.copy_dest_height), uint32_t(y1)));
      if (dest) {
        uint32_t offset;
        uint32_t* words = reinterpret_cast<uint32_t*>(AllocatePool(16, &offset));
        words[0] = source->texture_index;
        words[1] = (dest_info.copy_dest_swap ? 1u : 0u) | (source_gamma ? 2u : 0u);
        PackFloat(words, 2, std::ldexp(1.0f, dest_info.copy_dest_exp_bias));
        words[3] = 0;
        // (Source and destination coordinates are the same.)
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
  auto* cl = slot().command_list.get();
  if (copy_control.color_clear_enable && !is_depth) {
    auto color_info = regs.Get<reg::RB_COLOR_INFO>(
        reg::RB_COLOR_INFO::rt_register_indices[copy_control.copy_src_select & 3]);
    uint64_t value = regs[XE_GPU_REG_RB_COLOR_CLEAR] |
                     (uint64_t(regs[XE_GPU_REG_RB_COLOR_CLEAR_LO]) << 32);
    plume::RenderColor color = ClearColorFor(xenos::ColorRenderTargetFormat(color_info.color_format), value);
    RenderTarget* rts[1] = {source};
    BindFramebuffer(rts, 1, nullptr);
    cl->clearColor(0, color, &host_rect, 1);
  }
  if (copy_control.depth_clear_enable) {
    auto depth_info = regs.Get<reg::RB_DEPTH_INFO>();
    RenderTarget* depth = GetRenderTarget(depth_info.depth_base, uint32_t(depth_info.depth_format),
                                          true, pitch, uint32_t(y1));
    uint32_t value = regs[XE_GPU_REG_RB_DEPTH_CLEAR];
    float depth_value;
    if (depth_info.depth_format == xenos::DepthRenderTargetFormat::kD24FS8) {
      depth_value = xenos::Float20e4To32(value >> 8) * 0.5f;
    } else {
      depth_value = float(value >> 8) * (1.0f / 16777215.0f);
    }
    BindFramebuffer(nullptr, 0, depth);
    cl->clearDepthStencil(true, true, depth_value, value & 0xFF, &host_rect, 1);
  }
  return true;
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
  r->width = guest_width * resolution_scale_;
  r->height = guest_height * resolution_scale_;
  r->texture = device_->createTexture(plume::RenderTextureDesc::ColorTarget(
      r->width, r->height, host_format, plume::RenderMultisampling(), nullptr,
      plume::RenderTextureFlag::NONE));
  if (!r->texture) {
    return nullptr;
  }
  r->layout = RenderTextureLayout::UNKNOWN;
  r->texture_index = AllocateTextureIndex();
  if (r->texture_index) {
    texture_set_->setTexture(r->texture_index, r->texture.get(), RenderTextureLayout::SHADER_READ);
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
  cl->setGraphicsPushConstants(0, &push, 0, sizeof(push));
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
