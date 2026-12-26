// Boom Boom Rocket native renderer: guest memory for the renderer, built on
// the SDK's SharedMemory (which tracks CPU writes with page protection).
#pragma once

#include <unordered_set>

#include <rex/graphics/shared_memory.h>

#include "../native_renderer.h"

namespace bbr::native_gpu {

class NativeSharedMemory final : public rex::graphics::SharedMemory, public MemoryHost {
 public:
  explicit NativeSharedMemory(rex::memory::Memory& memory);
  ~NativeSharedMemory() override;

  bool Initialize();
  void Shutdown();
  void SetRenderer(NativeRenderer* renderer) { renderer_ = renderer; }

  // MemoryHost
  const uint8_t* physical_memory() const override;
  void RequestRange(uint32_t start, uint32_t length) override;
  void* WatchRange(uint32_t start, uint32_t length, MemoryHost::WatchCallback callback, void* context,
                   uint64_t argument) override;
  void UnwatchRange(void* handle) override;

 protected:
  bool UploadRanges(const std::vector<std::pair<uint32_t, uint32_t>>& upload_page_ranges) override;

 private:
  struct Watch {
    NativeSharedMemory* owner;
    MemoryHost::WatchCallback callback;
    void* context;
    uint64_t argument;
    SharedMemory::WatchHandle handle;
  };
  static void WatchTrampoline(const std::unique_lock<std::recursive_mutex>& global_lock,
                              void* context, void* data, uint64_t argument,
                              bool invalidated_by_gpu);

  NativeRenderer* renderer_ = nullptr;
  // Watches that haven't fired; guarded by the global critical region.
  std::unordered_set<Watch*> watches_;
};

}  // namespace bbr::native_gpu
