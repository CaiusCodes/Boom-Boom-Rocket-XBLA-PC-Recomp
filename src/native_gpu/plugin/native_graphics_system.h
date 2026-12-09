// Boom Boom Rocket native renderer: the graphics system of the rexgpu-native
// plugin (Direct3D 12 provider and presenter from the SDK, drawing by Plume).
#pragma once

#include <rex/graphics/graphics_system.h>

namespace bbr::native_gpu {

class NativeGraphicsSystem final : public rex::graphics::GraphicsSystem {
 public:
  NativeGraphicsSystem();
  ~NativeGraphicsSystem() override;

  std::string name() const override { return "Native (Plume, Direct3D 12)"; }

 protected:
  void CreateProvider(bool with_presentation) override;
  std::unique_ptr<rex::graphics::CommandProcessor> CreateCommandProcessor() override;
};

}  // namespace bbr::native_gpu
