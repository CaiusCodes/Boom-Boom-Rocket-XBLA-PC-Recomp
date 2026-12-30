// Boom Boom Rocket native renderer: the resolution scale (Render Scale).
#pragma once

#include <algorithm>
#include <cstdint>

namespace bbr::native_gpu {

// Host pixels per guest pixel, in quarters: 3 is 0.75x, 4 is 1x, 12 is 3x.
//
// Below 1x a guest edge can fall between two host pixels. Round() gives the
// first host pixel whose centre is at or past it, as rasterization does, so
// rectangles that share an edge never overlap and never leave a gap. Render
// target pitches and resolved rectangles are multiples of 8 guest pixels, so
// those are exact.
struct ResolutionScale {
  static constexpr uint32_t kOne = 4;
  uint32_t quarters = kOne;

  static constexpr ResolutionScale Quarters(uint32_t quarters) {
    // 0.75x, or a whole multiple.
    return {quarters < kOne ? 3u : std::min(quarters / kOne, 4u) * kOne};
  }
  constexpr float value() const { return float(quarters) * (1.0f / kOne); }
  // For code that takes whole multiples only: 1 below 1x.
  constexpr uint32_t whole() const { return std::max(quarters / kOne, 1u); }
  // What is left to multiply by after whole().
  constexpr float fraction() const { return quarters < kOne ? value() : 1.0f; }
  constexpr uint32_t Round(uint32_t guest) const { return uint32_t((uint64_t(guest) * quarters + 1) / kOne); }
  // A texture size: never 0.
  constexpr uint32_t Size(uint32_t guest) const { return std::max(Round(guest), 1u); }
};

static_assert(ResolutionScale::Quarters(12).Round(7) == 21);
static_assert(ResolutionScale::Quarters(3).Round(8) == 6 &&
              ResolutionScale::Quarters(3).Round(2) == 1 &&
              ResolutionScale::Quarters(3).Round(1) == 1);

}  // namespace bbr::native_gpu
