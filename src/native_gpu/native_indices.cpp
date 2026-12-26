// Index buffers of the native renderer. The vertex shader can read the guest's
// indices from the guest memory buffer itself, but then the GPU doesn't know
// that two vertices are the same one and runs the vertex shader for every
// index. Boom Boom Rocket's scenes have over a million indices a frame, so
// larger index lists are converted once (endian swap, quads and fans to
// triangles) and drawn as host index buffers. They are converted again only if
// the guest memory they came from has changed.
#include <algorithm>
#include <cstring>

#include <xxhash.h>

#include "native_draw_info.h"
#include "native_renderer_internal.h"

namespace bbr::native_gpu {

using namespace rex::graphics;

namespace {

constexpr uint32_t kIndexBufferSize = 32u << 20;
// Shorter lists gain less than looking them up costs.
constexpr uint32_t kMinIndexCount = 48;
constexpr size_t kMaxCachedIndices = 32768;
// Lists the guest keeps rewriting are left to the shader.
constexpr uint32_t kMaxIndexRewrites = 16;
constexpr uint32_t kGuestMemorySize = 512u << 20;

uint32_t LoadIndex(const uint8_t* source, uint32_t element, xenos::IndexFormat format,
                   xenos::Endian endian) {
  if (format == xenos::IndexFormat::kInt32) {
    uint32_t value;
    std::memcpy(&value, source + size_t(element) * 4, 4);
    return xenos::GpuSwap(value, endian);
  }
  uint16_t value;
  std::memcpy(&value, source + size_t(element) * 2, 2);
  // As GuestVertexIndex in the vertex shader.
  if (endian == xenos::Endian::k8in16 || endian == xenos::Endian::k8in32) {
    value = uint16_t((value << 8) | (value >> 8));
  }
  return value;
}

}  // namespace

void NativeRenderer::IndexWatchCallback(void* context, uint64_t) {
  // On the guest's thread. The watch is over once it has fired.
  auto* indices = static_cast<CachedIndices*>(context);
  indices->watched.store(false, std::memory_order_release);
}

const NativeRenderer::CachedIndices* NativeRenderer::GetHostIndices(const IndexInfo& info,
                                                                    uint32_t index_count,
                                                                    VertexRemap remap,
                                                                    bool is_strip) {
  const uint32_t index_size = info.format == xenos::IndexFormat::kInt32 ? 4 : 2;
  const uint32_t base = info.guest_base & (kGuestMemorySize - 1);
  const uint64_t guest_size = uint64_t(index_count) * index_size;
  if (index_count < kMinIndexCount || index_count >= (1u << 24) ||
      guest_size > kGuestMemorySize - base) {
    return nullptr;
  }
  const uint64_t key = uint64_t(base) | (uint64_t(index_count) << 29) |
                       (uint64_t(index_size == 4) << 53) | (uint64_t(info.endianness) << 54) |
                       (uint64_t(remap) << 56) | (uint64_t(is_strip) << 60);
  auto it = indices_.find(key);
  if (it == indices_.end()) {
    if (indices_.size() >= kMaxCachedIndices) {
      return nullptr;
    }
    it = indices_.emplace(key, std::make_unique<CachedIndices>()).first;
  }
  CachedIndices* cached = it->second.get();
  if (cached->rewrites > kMaxIndexRewrites) {
    return nullptr;
  }
  const bool current = cached->watched.load(std::memory_order_acquire);
  if (current && cached->generation == index_generation_) {
    return cached->usable ? cached : nullptr;
  }

  // Watch before reading, so that a write during the conversion isn't missed;
  // RequestRange is what makes the memory host notice writes to the range.
  if (!current) {
    cached->watched.store(true, std::memory_order_release);
    cached->watch = memory_host_->WatchRange(base, uint32_t(guest_size), IndexWatchCallback,
                                             cached, 0);
    if (!cached->watch) {
      // Can't tell when they change: compare them every time.
      cached->watched.store(false, std::memory_order_release);
    }
    memory_host_->RequestRange(base, uint32_t(guest_size));
  }
  const uint8_t* source = memory_host_->physical_memory() + base;
  const uint64_t hash = XXH3_64bits(source, size_t(guest_size));
  if (cached->generation == index_generation_) {
    if (cached->hash == hash) {
      return cached->usable ? cached : nullptr;
    }
    ++cached->rewrites;
  }
  cached->hash = hash;

  // Convert. 32-bit indices that fit become 16-bit; 0xFFFF is left out because
  // Plume's strip pipelines end a strip there (the shader path doesn't).
  uint32_t host_count = index_count;
  if (remap == VertexRemap::kQuadList) {
    host_count = index_count / 4 * 6;
  } else if (remap == VertexRemap::kTriangleFan) {
    host_count = (index_count - 2) * 3;
  }
  uint32_t max_index = 0;
  index_scratch_.resize(host_count);
  auto load = [&](uint32_t element) {
    return LoadIndex(source, element, info.format, info.endianness);
  };
  for (uint32_t i = 0; i < host_count; ++i) {
    static constexpr uint32_t kQuad[6] = {0, 1, 2, 0, 2, 3};
    uint32_t element = i;
    if (remap == VertexRemap::kQuadList) {
      element = i / 6 * 4 + kQuad[i % 6];
    } else if (remap == VertexRemap::kTriangleFan) {
      element = i % 3 ? i / 3 + i % 3 : 0;
    }
    index_scratch_[i] = load(element);
    max_index = std::max(max_index, index_scratch_[i]);
  }
  const bool wide = max_index >= (index_size == 4 ? 0xFFFFu : 0x10000u);
  const bool cut = is_strip && max_index >= 0xFFFFu;
  if (!wide) {
    // In place: every 16-bit element is at or before its 32-bit source.
    auto* narrow = reinterpret_cast<uint8_t*>(index_scratch_.data());
    for (uint32_t i = 0; i < host_count; ++i) {
      const uint16_t value = uint16_t(index_scratch_[i]);
      std::memcpy(narrow + size_t(i) * 2, &value, 2);
    }
  }

  const uint32_t host_size = host_count * (wide ? 4 : 2);
  if (cached->generation != index_generation_ || cached->size < host_size) {
    cached->size = 0;
    uint32_t offset = (index_buffer_used_ + 3) & ~3u;
    if (host_size > kIndexBufferSize) {
      cached->usable = false;
      cached->generation = index_generation_;
      return nullptr;
    }
    if (offset + host_size > kIndexBufferSize) {
      // Full: start again. The copies are ordered with the draws on the GPU, so
      // what earlier draws use isn't overwritten too early.
      FlushIndexUploads();
      ++index_generation_;
      offset = 0;
    }
    cached->offset = offset;
    cached->size = host_size;
    index_buffer_used_ = offset + host_size;
  }
  cached->generation = index_generation_;
  cached->format = wide ? plume::RenderFormat::R32_UINT : plume::RenderFormat::R16_UINT;
  cached->first = cached->offset / (wide ? 4 : 2);
  cached->usable = false;
  if (cut) {
    return nullptr;
  }
  if (!index_buffer_) {
    index_buffer_ = device_->createBuffer(plume::RenderBufferDesc::DefaultBuffer(
        kIndexBufferSize, plume::RenderBufferFlag::INDEX));
    if (!index_buffer_) {
      return nullptr;
    }
    index_buffer_->setName("native_gpu indices");
  }
  plume::RenderBuffer* buffer;
  uint64_t offset;
  if (!StageUpload(index_scratch_.data(), host_size, &buffer, &offset)) {
    return nullptr;
  }
  pending_index_copies_.push_back({buffer, offset, cached->offset, host_size});
  cached->usable = true;
  ++stats_.index_buffers_converted;
  return cached;
}

void NativeRenderer::FlushIndexUploads() {
  if (pending_index_copies_.empty()) {
    return;
  }
  auto* cl = slot().command_list.get();
  cl->barriers(plume::RenderBarrierStage::COPY,
               plume::RenderBufferBarrier(index_buffer_.get(), plume::RenderBufferAccess::WRITE));
  for (const PendingCopy& c : pending_index_copies_) {
    cl->copyBufferRegion(index_buffer_->at(c.dest), c.buffer->at(c.offset), c.size);
  }
  cl->barriers(plume::RenderBarrierStage::GRAPHICS,
               plume::RenderBufferBarrier(index_buffer_.get(), plume::RenderBufferAccess::READ));
  pending_index_copies_.clear();
}

void NativeRenderer::BindIndexBuffer(plume::RenderFormat format) {
  if (current_index_format_ == format) {
    return;
  }
  const plume::RenderIndexBufferView view(index_buffer_->at(0), kIndexBufferSize, format);
  slot().command_list->setIndexBuffer(&view);
  current_index_format_ = format;
}

}  // namespace bbr::native_gpu
