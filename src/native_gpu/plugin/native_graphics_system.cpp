#include "native_graphics_system.h"

#include <rex/ui/d3d12/d3d12_provider.h>

#include "native_command_processor.h"

namespace bbr::native_gpu {

NativeGraphicsSystem::NativeGraphicsSystem() = default;
NativeGraphicsSystem::~NativeGraphicsSystem() = default;

void NativeGraphicsSystem::CreateProvider(bool /*with_presentation*/) {
  provider_ = rex::ui::d3d12::D3D12Provider::Create();
}

std::unique_ptr<rex::graphics::CommandProcessor> NativeGraphicsSystem::CreateCommandProcessor() {
  return std::make_unique<NativeCommandProcessor>(this, kernel_state_);
}

}  // namespace bbr::native_gpu
