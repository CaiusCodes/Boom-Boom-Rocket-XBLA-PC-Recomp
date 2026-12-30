#include "native_command_processor.h"

#include <algorithm>

#include <d3d12.h>
#include <wrl/client.h>
#include <xxhash.h>

#include <rex/cvar.h>
#include <rex/graphics/graphics_system.h>
#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/kernel/xboxkrnl/video.h>
#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/d3d12/d3d12_presenter.h>
#include <rex/ui/d3d12/d3d12_provider.h>

#include "plume_d3d12.h"

REXCVAR_DECLARE(int32_t, resolution_scale);

namespace bbr::native_gpu {

using namespace rex::graphics;

namespace {
// Plume cannot use the presenter's device. The game restarts itself with the
// classic renderer (saved), so the player sees a picture rather than an
// aborted start; if it cannot, SetupContext fails as before.
bool PlumeDeviceFailed(const char* reason) {
  REXLOG_ERROR("Native renderer: {}", reason);
  using FailedFn = void (*)(const char*);
  if (auto failed = reinterpret_cast<FailedFn>(
          GetProcAddress(GetModuleHandleW(nullptr), "BBR_NativeRendererFailed"))) {
    failed(reason);  // Does not return when the restart started.
  }
  return false;
}
}  // namespace

NativeCommandProcessor::NativeCommandProcessor(GraphicsSystem* graphics_system,
                                               rex::system::KernelState* kernel_state)
    : CommandProcessor(graphics_system, kernel_state) {}

NativeCommandProcessor::~NativeCommandProcessor() = default;

bool NativeCommandProcessor::SetupContext() {
  if (!CommandProcessor::SetupContext()) {
    return false;
  }
  auto* provider = static_cast<rex::ui::d3d12::D3D12Provider*>(graphics_system_->provider());
  if (!provider) {
    REXLOG_ERROR("Native renderer: no D3D12 provider");
    return false;
  }
  // Plume works on an ID3D12Device8 (Windows 10 2004, build 19041, and
  // later). The game checks the Windows build before it picks this renderer;
  // this catches whatever that check missed. bbr_test_old_windows = 2
  // pretends the device has no ID3D12Device8.
  {
    Microsoft::WRL::ComPtr<ID3D12Device8> device8;
    const bool test_fail = rex::cvar::GetFlagByName("bbr_test_old_windows") == "2";
    if (test_fail || FAILED(provider->GetDevice()->QueryInterface(IID_PPV_ARGS(&device8)))) {
      return PlumeDeviceFailed(test_fail
                                   ? "the D3D12 device has no ID3D12Device8 (bbr_test_old_windows = 2)"
                                   : "the D3D12 device has no ID3D12Device8 (Windows older than "
                                     "10 version 2004?)");
    }
  }
  // Plume shares the SDK's device and direct queue, so the presenter and the
  // renderer see each other's work in queue order.
  plume_interface_ = plume::CreateD3D12InterfaceForDevice(provider->GetDevice());
  if (!plume_interface_) {
    return PlumeDeviceFailed("Plume could not use the D3D12 device");
  }
  plume_device_ = plume_interface_->createDevice();
  if (!plume_device_) {
    return PlumeDeviceFailed("Plume device creation failed");
  }
  plume_queue_ = plume::WrapD3D12CommandQueue(plume_device_.get(), provider->GetDirectQueue());
  {
    auto compiler = CreateShaderCompiler();
    if (!compiler) {
      REXLOG_ERROR("Native renderer: d3dcompiler_47.dll could not be loaded");
      return false;
    }
    std::lock_guard<std::mutex> lock(shader_storage_mutex_);
    compiler_ = std::make_unique<DiskCachedShaderCompiler>(std::move(compiler));
    compiler_->SetDirectory(shader_storage_directory_);
  }
  shared_memory_ = std::make_unique<NativeSharedMemory>(*memory_);
  if (!shared_memory_->Initialize()) {
    return false;
  }
  // resolution_scale, shared with Classic, takes whole multiples; 0.75x comes
  // from the game's own setting, with resolution_scale at 1.
  ResolutionScale scale =
      ResolutionScale::Quarters(uint32_t(std::clamp(REXCVAR_GET(resolution_scale), 1, 3)) * 4);
  if (scale.whole() == 1 && rex::cvar::Query<double>("bbr_render_scale") == 0.75) {
    scale = ResolutionScale::Quarters(3);
  }
  renderer_ = std::make_unique<NativeRenderer>(plume_device_.get(), plume_queue_.get(),
                                               compiler_.get(), shared_memory_.get(), scale);
  shared_memory_->SetRenderer(renderer_.get());
  if (!renderer_->Initialize()) {
    REXLOG_ERROR("Native renderer: initialization failed");
    return false;
  }
  present_ = std::make_unique<NativePresentD3D12>();
  if (!present_->Initialize(provider->GetDevice(), provider->GetDirectQueue())) {
    REXLOG_ERROR("Native renderer: output pass initialization failed");
    return false;
  }
  REXLOG_INFO("Native renderer (Plume, Direct3D 12) ready at {}x", scale.value());
  return true;
}

void NativeCommandProcessor::ShutdownContext() {
  if (renderer_) {
    renderer_->Submit(true);
  }
  present_.reset();
  if (renderer_) {
    renderer_->Shutdown();
  }
  if (shared_memory_) {
    shared_memory_->SetRenderer(nullptr);
  }
  renderer_.reset();
  shared_memory_.reset();
  {
    std::lock_guard<std::mutex> lock(shader_storage_mutex_);
    compiler_.reset();
  }
  plume_queue_.reset();
  plume_device_.reset();
  plume_interface_.reset();
  // CommandProcessor::ReinitializeContext forgets the active shaders for this.
  shaders_.clear();
  CommandProcessor::ShutdownContext();
}

void NativeCommandProcessor::InitializeShaderStorage(const std::filesystem::path& cache_root,
                                                     uint32_t title_id, bool blocking) {
  (void)blocking;  // Nothing is loaded up front: shaders are read on first use.
  char title[16];
  std::snprintf(title, sizeof(title), "%08X", title_id);
  std::filesystem::path directory = cache_root / "shaders" / "native" / title;
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  if (error) {
    REXLOG_WARN("Native renderer: no shader disk cache ({})", error.message());
    directory.clear();
  }
  std::lock_guard<std::mutex> lock(shader_storage_mutex_);
  shader_storage_directory_ = directory;
  if (compiler_) {
    compiler_->SetDirectory(directory);
  }
}

Shader* NativeCommandProcessor::LoadShader(xenos::ShaderType shader_type, uint32_t guest_address,
                                           const uint32_t* host_address, uint32_t dword_count) {
  uint64_t hash = XXH3_64bits(host_address, dword_count * sizeof(uint32_t));
  auto it = shaders_.find(hash);
  if (it != shaders_.end()) {
    return it->second.get();
  }
  auto shader = std::make_unique<Shader>(shader_type, hash, host_address, dword_count);
  Shader* result = shader.get();
  shaders_.emplace(hash, std::move(shader));
  return result;
}

bool NativeCommandProcessor::IssueDraw(xenos::PrimitiveType prim_type, uint32_t index_count,
                                       IndexBufferInfo* index_buffer_info,
                                       bool major_mode_explicit) {
  if (!renderer_) {
    return false;
  }
  // Like the D3D12/Vulkan backends: a draw in EDRAM copy mode is a resolve.
  if (register_file_->Get<reg::RB_MODECONTROL>().edram_mode == xenos::EdramMode::kCopy) {
    return IssueCopy();
  }
  NativeRenderer::IndexInfo index_info;
  const NativeRenderer::IndexInfo* index_info_ptr = nullptr;
  if (index_buffer_info && index_buffer_info->guest_base) {
    index_info.format = index_buffer_info->format;
    index_info.endianness = index_buffer_info->endianness;
    index_info.guest_base = index_buffer_info->guest_base;
    index_info_ptr = &index_info;
  }
  renderer_->Draw(*register_file_, active_vertex_shader(), active_pixel_shader(), prim_type,
                  index_count, index_info_ptr);
  // A failed draw is skipped (counted in the stats); the frame goes on.
  return true;
}

bool NativeCommandProcessor::IssueCopy() {
  if (!renderer_) {
    return false;
  }
  renderer_->Resolve(*register_file_);
  return true;
}

void NativeCommandProcessor::IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width,
                                       uint32_t frontbuffer_height) {
  if (!renderer_ || !graphics_system_) {
    return;
  }
  rex::ui::Presenter* presenter = graphics_system_->presenter();
  uint32_t width = 0, height = 0;
  plume::RenderTexture* frontbuffer =
      renderer_->GetFrontbuffer(frontbuffer_ptr & 0x1FFFFFFF, &width, &height);
  if (!presenter || !frontbuffer) {
    // Not a resolved image (or headless): finish the frame without output.
    renderer_->Submit(false);
    ++frames_;
    return;
  }
  // The swap packet's size is in guest pixels; the texture may be larger.
  const ResolutionScale scale = renderer_->resolution_scale();
  if (frontbuffer_width) {
    width = std::min(width, scale.Size(frontbuffer_width));
  }
  if (frontbuffer_height) {
    height = std::min(height, scale.Size(frontbuffer_height));
  }

  rex::system::X_VIDEO_MODE video_mode;
  rex::kernel::xboxkrnl::VdQueryVideoMode(&video_mode);
  uint32_t display_width = std::max(uint32_t(1), uint32_t(video_mode.display_width));
  uint32_t display_height = std::max(uint32_t(1), uint32_t(video_mode.display_height));

  // The frontbuffer is fetched through texture fetch constant 0 (as in the
  // SDK's swap); its swizzle undoes the red/blue swap of the resolve.
  const auto& frontbuffer_fetch = register_file_->GetTextureFetch(0);
  uint32_t swizzle = frontbuffer_fetch.swizzle;
  // The 256-entry gamma table is what games set up for 8_8_8_8 output (as in
  // the SDK's swap); the PWL ramp used with 2_10_10_10 isn't applied yet.
  auto frontbuffer_format = xenos::TextureFormat(frontbuffer_fetch.format);
  bool use_pwl = frontbuffer_format == xenos::TextureFormat::k_2_10_10_10 ||
                 frontbuffer_format == xenos::TextureFormat::k_2_10_10_10_AS_16_16_16_16;
  const uint32_t* gamma_ramp =
      use_pwl ? nullptr : reinterpret_cast<const uint32_t*>(gamma_ramp_256_entry_table());
  bool submitted = false;
  presenter->RefreshGuestOutput(
      width, height, display_width, display_height,
      [&](rex::ui::Presenter::GuestOutputRefreshContext& context) -> bool {
        auto& d3d_context =
            static_cast<rex::ui::d3d12::D3D12Presenter::D3D12GuestOutputRefreshContext&>(
                context);
        context.SetIs8bpc(true);
        // Renderer commands first, then the output copy, on the same queue.
        renderer_->Submit(false);
        submitted = true;
        auto* source = static_cast<plume::D3D12Texture*>(frontbuffer);
        return present_->CopyToGuestOutput(source->d3d, source->resourceStates,
                                           d3d_context.resource_uav_capable(), width, height,
                                           swizzle, gamma_ramp);
      });
  if (!submitted) {
    renderer_->Submit(false);
  }
  if (rex::frame_trace::Enabled()) {
    const NativeRendererStats& s = renderer_->stats();
    rex::frame_trace::Record(rex::frame_trace::Event::kRendererFrame, s.draws - trace_draws_,
                             s.bytes_uploaded - trace_bytes_);
    trace_draws_ = s.draws;
    trace_bytes_ = s.bytes_uploaded;
  }
  ++frames_;
  if ((frames_ % 600) == 1) {
    const NativeRendererStats& s = renderer_->stats();
    REXLOG_INFO(
        "Native renderer frame {}: draws {} (skipped {}), off screen {} ({} boxes), "
        "indices {} (off screen {}), resolves {}, "
        "pipelines {}, shaders {} ({} from the disk cache), textures {}",
        frames_, s.draws, s.draws_skipped, s.draws_off_screen, s.bounds_computed,
        s.indices_drawn, s.indices_off_screen,
        s.resolves, s.pipelines_created, s.shaders_compiled,
        compiler_ ? compiler_->hits() : 0, s.textures_uploaded);
  }
}

void NativeCommandProcessor::TracePlaybackWroteMemory(uint32_t base_ptr, uint32_t length) {
  if (shared_memory_) {
    shared_memory_->MemoryInvalidationCallback(base_ptr, length, true);
  }
}

void NativeCommandProcessor::RestoreEdramSnapshot(const void*) {
  // No EDRAM in the native renderer; render targets are host textures.
}

}  // namespace bbr::native_gpu
