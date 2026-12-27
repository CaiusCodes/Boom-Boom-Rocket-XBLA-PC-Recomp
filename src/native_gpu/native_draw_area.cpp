// What of the screen a draw of the native renderer covers: draws that are out
// of view are skipped, and small ones only need the clears of their own rows.
#include <algorithm>
#include <cmath>
#include <cstring>

#include <rex/graphics/registers.h>

#include "native_culling.h"
#include "native_draw_info.h"
#include "native_renderer_internal.h"

namespace bbr::native_gpu {

using namespace rex::graphics;

namespace {

// Vertices that change more often than this in a row aren't followed for a
// while.
constexpr uint32_t kMaxBoundsChanges = 8;
constexpr uint32_t kFramesBetweenChanges = 4;
constexpr uint32_t kBoundsRetryFrames = 600;
constexpr size_t kMaxCachedBounds = 65536;

struct IndexRange {
  int32_t offset;
  uint32_t min;
  uint32_t max;

  explicit IndexRange(const RegisterFile& regs)
      : offset(int32_t(regs.Get<reg::VGT_INDX_OFFSET>().indx_offset)),
        min(regs.Get<reg::VGT_MIN_VTX_INDX>().min_indx),
        max(regs.Get<reg::VGT_MAX_VTX_INDX>().max_indx) {}

  // As GuestVertexIndex in the vertex shader.
  uint32_t Apply(uint32_t index) const {
    return std::min(std::max(index + uint32_t(offset), min), max);
  }
};

void LoadAttribute(const uint8_t* source, const PositionAttribute& attribute, xenos::Endian endian,
                   float value_out[4]) {
  uint32_t words[4] = {};
  for (uint32_t i = 0; i < attribute.size(); ++i) {
    std::memcpy(&words[i], source + i * 4, 4);
    words[i] = xenos::GpuSwap(words[i], endian);
  }
  for (uint32_t i = 0; i < 4; ++i) {
    if (i >= attribute.components) {
      value_out[i] = 0.0f;
    } else if (attribute.half_floats) {
      value_out[i] = HalfToFloat(uint16_t(words[i / 2] >> (i % 2 * 16)));
    } else {
      std::memcpy(&value_out[i], &words[i], 4);
    }
  }
}

}  // namespace

size_t NativeRenderer::BoundsKeyHash::operator()(const BoundsKey& key) const {
  uint32_t words[sizeof(BoundsKey) / 4];
  std::memcpy(words, &key, sizeof(words));
  uint64_t hash = 1469598103934665603ull;
  for (uint32_t word : words) hash = (hash ^ word) * 1099511628211ull;
  return size_t(hash ^ (hash >> 32));
}

bool NativeRenderer::GetLinearPosition(const RegisterFile& regs, Shader* vertex_shader,
                                       LinearPosition* out) {
  auto& program = position_programs_[vertex_shader->ucode_data_hash()];
  if (!program) {
    program = std::make_unique<PositionProgram>(*vertex_shader);
  }
  return program->Evaluate(regs, out);
}

void NativeRenderer::BoundsWatchCallback(void* context, uint64_t) {
  // On the guest's thread. The watch is over once it has fired.
  static_cast<CachedBounds*>(context)->watched.store(false, std::memory_order_release);
}

const NativeRenderer::CachedBounds* NativeRenderer::GetAttributeBounds(
    const RegisterFile& regs, const IndexInfo& index_info, uint32_t index_count,
    const CachedIndices& indices, const PositionAttribute& attribute) {
  const xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(attribute.fetch_constant);
  if (fetch.type != xenos::FetchConstantType::kVertex) {
    return nullptr;
  }
  const IndexRange range(regs);
  BoundsKey key = {};
  key.index_base = index_info.guest_base & (SharedMemorySize() - 1);
  key.index_count = index_count;
  key.index_type = uint32_t(index_info.format) | (uint32_t(index_info.endianness) << 1);
  key.index_offset = range.offset;
  key.index_min = range.min;
  key.index_max = range.max;
  key.vertex_base = (uint32_t(fetch.address) + uint32_t(attribute.offset)) << 2;
  key.vertex_type = attribute.stride | (attribute.components << 16) |
                    (uint32_t(attribute.half_floats) << 20) | (uint32_t(fetch.endian) << 21);
  auto it = bounds_.find(key);
  if (it == bounds_.end()) {
    if (bounds_.size() >= kMaxCachedBounds) {
      return nullptr;
    }
    it = bounds_.emplace(key, std::make_unique<CachedBounds>()).first;
  }
  CachedBounds* cached = it->second.get();
  if (cached->watched.load(std::memory_order_acquire) && cached->index_hash == indices.hash) {
    return cached->valid ? cached : nullptr;
  }

  // New or changed.
  const uint32_t frames = frame_ - cached->frame;
  if (cached->changes > kMaxBoundsChanges && frames < kBoundsRetryFrames) {
    return nullptr;
  }
  cached->changes = frames <= kFramesBetweenChanges ? cached->changes + 1 : 0;
  cached->frame = frame_;
  cached->index_hash = indices.hash;
  cached->valid = false;
  ++stats_.bounds_computed;

  const uint8_t* physical = memory_host_->physical_memory();
  uint32_t first = UINT32_MAX, last = 0;
  index_scratch_.resize(index_count);
  for (uint32_t i = 0; i < index_count; ++i) {
    const uint32_t index = range.Apply(LoadIndex(physical + key.index_base, i, index_info.format,
                                                 index_info.endianness));
    index_scratch_[i] = index;
    first = std::min(first, index);
    last = std::max(last, index);
  }
  const uint64_t stride = uint64_t(attribute.stride) * 4;
  const uint64_t start = key.vertex_base + first * stride;
  const uint64_t end = key.vertex_base + last * stride + attribute.size() * 4;
  if (end > SharedMemorySize()) {
    return nullptr;
  }
  if (!cached->watched.load(std::memory_order_acquire)) {
    // Watch before reading, as for the indices.
    cached->watched.store(true, std::memory_order_release);
    cached->watch = memory_host_->WatchRange(uint32_t(start), uint32_t(end - start),
                                             BoundsWatchCallback, cached, 0);
    if (!cached->watch) {
      cached->watched.store(false, std::memory_order_release);
    }
    memory_host_->RequestRange(uint32_t(start), uint32_t(end - start));
  }
  AttributeBounds empty;
  std::fill(empty.min, empty.min + 4, INFINITY);
  std::fill(empty.max, empty.max + 4, -INFINITY);
  constexpr uint32_t kPieceIndices = CachedBounds::kPieceIndices;
  cached->pieces.assign((index_count + kPieceIndices - 1) / kPieceIndices, empty);
  bool finite = true;
  for (uint32_t i = 0; i < index_count; ++i) {
    float value[4];
    LoadAttribute(physical + key.vertex_base + index_scratch_[i] * stride, attribute, fetch.endian,
                  value);
    AttributeBounds& piece = cached->pieces[i / kPieceIndices];
    for (uint32_t j = 0; j < 4; ++j) {
      finite &= std::isfinite(value[j]);
      piece.min[j] = std::min(piece.min[j], value[j]);
      piece.max[j] = std::max(piece.max[j], value[j]);
    }
  }
  if (!finite) {
    return nullptr;
  }
  cached->bounds = empty;
  for (const AttributeBounds& piece : cached->pieces) {
    for (uint32_t j = 0; j < 4; ++j) {
      cached->bounds.min[j] = std::min(cached->bounds.min[j], piece.min[j]);
      cached->bounds.max[j] = std::max(cached->bounds.max[j], piece.max[j]);
    }
  }
  if (cached->pieces.size() < 2) {
    cached->pieces.clear();
  }
  cached->valid = true;
  return cached;
}

bool NativeRenderer::GetSmallDrawRows(const RegisterFile& regs, const LinearPosition& position,
                                      const IndexInfo* index_info, uint32_t index_count,
                                      bool is_rectangle_list, const uint32_t* draw_words,
                                      float viewport_top, float viewport_height, int32_t* top_out,
                                      int32_t* bottom_out) {
  const PositionAttribute& attribute = position.attribute;
  const xenos::xe_gpu_vertex_fetch_t fetch = regs.GetVertexFetch(attribute.fetch_constant);
  if (fetch.type != xenos::FetchConstantType::kVertex) {
    return false;
  }
  const IndexRange range(regs);
  const uint8_t* physical = memory_host_->physical_memory();
  const uint32_t flags = draw_words[draw_word::kFlags];
  float scale, offset;
  std::memcpy(&scale, &draw_words[draw_word::kNdcScale + 1], 4);
  std::memcpy(&offset, &draw_words[draw_word::kNdcOffset + 1], 4);

  float top = INFINITY, bottom = -INFINITY;
  bool known = true;
  auto add = [&](float y, float w) {
    const float ndc = y / w;
    if (!(w > 0.0f) || !std::isfinite(ndc)) {
      known = false;
      return;
    }
    const float half = (flags & draw_flag::kNdcYDown) ? 0.5f : -0.5f;
    const float row = viewport_top + viewport_height * (0.5f + ndc * half);
    top = std::min(top, row);
    bottom = std::max(bottom, row);
  };
  float corners[3][2];
  for (uint32_t i = 0; i < index_count; ++i) {
    uint32_t index = i;
    if (index_info) {
      const uint32_t base = index_info->guest_base & (SharedMemorySize() - 1);
      if (base + uint64_t(index_count) * 4 > SharedMemorySize()) return false;
      index = LoadIndex(physical + base, i, index_info->format, index_info->endianness);
    }
    const uint64_t address = ((uint64_t(uint32_t(fetch.address) + uint32_t(attribute.offset))
                               << 2) & 0xFFFFFFFFu) +
                             uint64_t(range.Apply(index)) * attribute.stride * 4;
    if (address + attribute.size() * 4 > SharedMemorySize()) return false;
    float value[4], guest[4];
    LoadAttribute(physical + address, attribute, fetch.endian, value);
    position.Transform(value, guest);
    // As HostPosition in the vertex shader.
    const float w = (flags & draw_flag::kWNotReciprocal) ? guest[3] : 1.0f / guest[3];
    const float y =
        ((flags & draw_flag::kXYDividedByW) ? guest[1] * w : guest[1]) * scale + offset * w;
    add(y, w);
    if (is_rectangle_list) {
      corners[i % 3][0] = y;
      corners[i % 3][1] = w;
      if (i % 3 == 2) {
        // The fourth corner is opposite one of the three: allow for any.
        for (uint32_t j = 0; j < 3; ++j) {
          const float* a = corners[j];
          const float* b = corners[(j + 1) % 3];
          const float* c = corners[(j + 2) % 3];
          add(b[0] + c[0] - a[0], b[1] + c[1] - a[1]);
        }
      }
    }
  }
  if (!known) {
    return false;
  }
  // A row more on each side for rounding.
  *top_out = int32_t(std::clamp(std::floor(top) - 1.0f, 0.0f, 65536.0f));
  *bottom_out = int32_t(std::clamp(std::ceil(bottom) + 1.0f, 0.0f, 65536.0f));
  return true;
}

}  // namespace bbr::native_gpu
