// Boom Boom Rocket native renderer: the SDK command processor (PM4 packets,
// registers, guest memory tracking) with draws, resolves and swaps sent to
// NativeRenderer (Plume) instead of the Xenos emulation.
#pragma once

#include <memory>
#include <unordered_map>

#include <rex/graphics/command_processor.h>

#include "../native_renderer.h"
#include "../shader_compiler.h"
#include "native_present_d3d12.h"
#include "native_shared_memory.h"

namespace plume {
class RenderInterface;
class RenderDevice;
class RenderCommandQueue;
}  // namespace plume

namespace bbr::native_gpu {

class NativeCommandProcessor final : public rex::graphics::CommandProcessor {
 public:
  NativeCommandProcessor(rex::graphics::GraphicsSystem* graphics_system,
                         rex::system::KernelState* kernel_state);
  ~NativeCommandProcessor() override;

  void IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width,
                 uint32_t frontbuffer_height) override;
  void TracePlaybackWroteMemory(uint32_t base_ptr, uint32_t length) override;
  void RestoreEdramSnapshot(const void* snapshot) override;

  const NativeRendererStats* stats() const { return renderer_ ? &renderer_->stats() : nullptr; }

 protected:
  bool SetupContext() override;
  void ShutdownContext() override;

  rex::graphics::Shader* LoadShader(rex::graphics::xenos::ShaderType shader_type,
                                    uint32_t guest_address, const uint32_t* host_address,
                                    uint32_t dword_count) override;
  bool IssueDraw(rex::graphics::xenos::PrimitiveType prim_type, uint32_t index_count,
                 IndexBufferInfo* index_buffer_info, bool major_mode_explicit) override;
  bool IssueCopy() override;

 private:
  std::unique_ptr<plume::RenderInterface> plume_interface_;
  std::unique_ptr<plume::RenderDevice> plume_device_;
  std::unique_ptr<plume::RenderCommandQueue> plume_queue_;
  std::unique_ptr<ShaderCompiler> compiler_;
  std::unique_ptr<NativeSharedMemory> shared_memory_;
  std::unique_ptr<NativeRenderer> renderer_;
  std::unique_ptr<NativePresentD3D12> present_;
  std::unordered_map<uint64_t, std::unique_ptr<rex::graphics::Shader>> shaders_;
  uint64_t frames_ = 0;
};

}  // namespace bbr::native_gpu
