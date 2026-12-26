#include "native_shared_memory.h"

#include <rex/system/xmemory.h>
#include <rex/thread/mutex.h>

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
  // The watch can fire on a guest thread as soon as it exists.
  auto global_lock = rex::thread::global_critical_region::AcquireDirect();
  auto* watch = new Watch{this, callback, context, argument, nullptr};
  watch->handle = WatchMemoryRange(start, length, WatchTrampoline, this, watch, 0);
  if (!watch->handle) {
    delete watch;
    return nullptr;
  }
  watches_.insert(watch);
  return watch;
}

void NativeSharedMemory::UnwatchRange(void* handle) {
  auto* watch = static_cast<Watch*>(handle);
  auto global_lock = rex::thread::global_critical_region::AcquireDirect();
  if (!watches_.erase(watch)) {
    return;  // Fired already.
  }
  UnwatchMemoryRange(watch->handle);
  delete watch;
}

void NativeSharedMemory::WatchTrampoline(const std::unique_lock<std::recursive_mutex>&,
                                         void* context, void* data, uint64_t,
                                         bool invalidated_by_gpu) {
  // The SDK cancels the watch after calling back.
  auto* watch = static_cast<Watch*>(data);
  watch->owner->watches_.erase(watch);
  watch->callback(watch->context, watch->argument);
  delete watch;
}

}  // namespace bbr::native_gpu
