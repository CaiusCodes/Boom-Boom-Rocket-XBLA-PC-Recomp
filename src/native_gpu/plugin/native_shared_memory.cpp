#include "native_shared_memory.h"

#include <rex/system/xmemory.h>

namespace bbr::native_gpu {

NativeSharedMemory::NativeSharedMemory(rex::memory::Memory& memory) : SharedMemory(memory) {}

NativeSharedMemory::~NativeSharedMemory() { Shutdown(); }

bool NativeSharedMemory::Initialize() {
  InitializeCommon();
  return true;
}

void NativeSharedMemory::Shutdown() { ShutdownCommon(); }

const uint8_t* NativeSharedMemory::physical_memory() const {
  return memory().TranslatePhysical<const uint8_t*>(0);
}

void NativeSharedMemory::RequestRange(uint32_t start, uint32_t length) {
  SharedMemory::RequestRange(start, length);
}

bool NativeSharedMemory::UploadRanges(
    const std::vector<std::pair<uint32_t, uint32_t>>& upload_page_ranges) {
  if (!renderer_) {
    return false;
  }
  for (const auto& range : upload_page_ranges) {
    uint32_t start = range.first << page_size_log2();
    uint32_t length = range.second << page_size_log2();
    // Valid before the copy so a write during the copy isn't missed.
    MakeRangeValid(start, length, false);
    renderer_->UploadGuestMemory(start, length);
  }
  return true;
}

void* NativeSharedMemory::WatchRange(uint32_t start, uint32_t length,
                                     MemoryHost::WatchCallback callback,
                                     void* context, uint64_t argument) {
  auto* watch = new Watch{this, callback, context, argument, nullptr};
  watch->handle = WatchMemoryRange(start, length, WatchTrampoline, this, watch, 0);
  if (!watch->handle) {
    delete watch;
    return nullptr;
  }
  return watch;
}

void NativeSharedMemory::UnwatchRange(void* handle) {
  auto* watch = static_cast<Watch*>(handle);
  if (!watch) {
    return;
  }
  UnwatchMemoryRange(watch->handle);
  delete watch;
}

void NativeSharedMemory::WatchTrampoline(const std::unique_lock<std::recursive_mutex>&,
                                         void* context, void* data, uint64_t,
                                         bool invalidated_by_gpu) {
  // The SDK cancels the watch after calling back.
  auto* watch = static_cast<Watch*>(data);
  watch->callback(watch->context, watch->argument);
  delete watch;
}

}  // namespace bbr::native_gpu
