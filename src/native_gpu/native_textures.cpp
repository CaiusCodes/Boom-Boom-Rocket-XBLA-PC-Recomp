// Boom Boom Rocket native renderer: textures and samplers.
//
// Guest textures are decoded on the CPU (untiling, endian swap, conversion of
// formats the host doesn't have) and uploaded once. A guest write to the
// memory marks the texture dirty through MemoryHost::WatchRange. Textures at
// an address the GPU resolved to come from the resolved host texture instead.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/graphics/pipeline/texture/info.h>
#include <rex/graphics/pipeline/texture/util.h>

#include "native_draw_info.h"
#include "native_renderer_internal.h"

namespace bbr::native_gpu {

using namespace rex::graphics;
using plume::RenderFormat;
using plume::RenderTextureLayout;

namespace {

// How a guest format is stored on the host.
struct HostTextureFormat {
  RenderFormat format = RenderFormat::UNKNOWN;
  RenderFormat snorm_format = RenderFormat::UNKNOWN;
  uint32_t block_size = 1;       // texels per block side (4 for BCn)
  uint32_t guest_block_bytes = 0;
  uint32_t host_block_bytes = 0;
  // Conversion of one guest block (already endian-swapped) to host bytes;
  // nullptr = copy.
  void (*convert)(const uint8_t* src, uint8_t* dst) = nullptr;
  // Number of components, for replicating the last one like the Xenos.
  uint32_t components = 4;
};

void Convert1555(const uint8_t* s, uint8_t* d) {
  uint16_t v;
  std::memcpy(&v, s, 2);
  d[0] = uint8_t(((v >> 0) & 31) * 255 / 31);
  d[1] = uint8_t(((v >> 5) & 31) * 255 / 31);
  d[2] = uint8_t(((v >> 10) & 31) * 255 / 31);
  d[3] = (v >> 15) ? 255 : 0;
}

void Convert565(const uint8_t* s, uint8_t* d) {
  uint16_t v;
  std::memcpy(&v, s, 2);
  d[0] = uint8_t(((v >> 0) & 31) * 255 / 31);
  d[1] = uint8_t(((v >> 5) & 63) * 255 / 63);
  d[2] = uint8_t(((v >> 11) & 31) * 255 / 31);
  d[3] = 255;
}

void Convert655(const uint8_t* s, uint8_t* d) {
  uint16_t v;
  std::memcpy(&v, s, 2);
  d[0] = uint8_t(((v >> 0) & 63) * 255 / 63);
  d[1] = uint8_t(((v >> 6) & 31) * 255 / 31);
  d[2] = uint8_t(((v >> 11) & 31) * 255 / 31);
  d[3] = 255;
}

void Convert4444(const uint8_t* s, uint8_t* d) {
  uint16_t v;
  std::memcpy(&v, s, 2);
  for (int i = 0; i < 4; ++i) {
    d[i] = uint8_t(((v >> (i * 4)) & 15) * 17);
  }
}

void Convert2101010(const uint8_t* s, uint8_t* d) {
  uint32_t v;
  std::memcpy(&v, s, 4);
  uint16_t o[4];
  for (int i = 0; i < 3; ++i) {
    o[i] = uint16_t(((v >> (i * 10)) & 1023) * 65535 / 1023);
  }
  o[3] = uint16_t((v >> 30) * 65535 / 3);
  std::memcpy(d, o, 8);
}

HostTextureFormat GetHostTextureFormat(xenos::TextureFormat format) {
  HostTextureFormat f;
  auto set = [&](RenderFormat host, RenderFormat snorm, uint32_t bytes, uint32_t components) {
    f.format = host;
    f.snorm_format = snorm;
    f.guest_block_bytes = bytes;
    f.host_block_bytes = bytes;
    f.components = components;
  };
  switch (format) {
    case xenos::TextureFormat::k_8:
    case xenos::TextureFormat::k_8_A:
    case xenos::TextureFormat::k_8_B:
      set(RenderFormat::R8_UNORM, RenderFormat::R8_SNORM, 1, 1);
      break;
    case xenos::TextureFormat::k_8_8:
      set(RenderFormat::R8G8_UNORM, RenderFormat::R8G8_SNORM, 2, 2);
      break;
    case xenos::TextureFormat::k_8_8_8_8:
    case xenos::TextureFormat::k_8_8_8_8_A:
      set(RenderFormat::R8G8B8A8_UNORM, RenderFormat::R8G8B8A8_SNORM, 4, 4);
      break;
    case xenos::TextureFormat::k_1_5_5_5:
      set(RenderFormat::R8G8B8A8_UNORM, RenderFormat::UNKNOWN, 2, 4);
      f.host_block_bytes = 4;
      f.convert = Convert1555;
      break;
    case xenos::TextureFormat::k_5_6_5:
      set(RenderFormat::R8G8B8A8_UNORM, RenderFormat::UNKNOWN, 2, 3);
      f.host_block_bytes = 4;
      f.convert = Convert565;
      break;
    case xenos::TextureFormat::k_6_5_5:
      set(RenderFormat::R8G8B8A8_UNORM, RenderFormat::UNKNOWN, 2, 3);
      f.host_block_bytes = 4;
      f.convert = Convert655;
      break;
    case xenos::TextureFormat::k_4_4_4_4:
      set(RenderFormat::R8G8B8A8_UNORM, RenderFormat::UNKNOWN, 2, 4);
      f.host_block_bytes = 4;
      f.convert = Convert4444;
      break;
    case xenos::TextureFormat::k_2_10_10_10:
      set(RenderFormat::R16G16B16A16_UNORM, RenderFormat::UNKNOWN, 4, 4);
      f.host_block_bytes = 8;
      f.convert = Convert2101010;
      break;
    case xenos::TextureFormat::k_16:
      set(RenderFormat::R16_UNORM, RenderFormat::R16_SNORM, 2, 1);
      break;
    case xenos::TextureFormat::k_16_16:
      set(RenderFormat::R16G16_UNORM, RenderFormat::R16G16_SNORM, 4, 2);
      break;
    case xenos::TextureFormat::k_16_16_16_16:
      set(RenderFormat::R16G16B16A16_UNORM, RenderFormat::R16G16B16A16_SNORM, 8, 4);
      break;
    case xenos::TextureFormat::k_16_FLOAT:
      set(RenderFormat::R16_FLOAT, RenderFormat::UNKNOWN, 2, 1);
      break;
    case xenos::TextureFormat::k_16_16_FLOAT:
      set(RenderFormat::R16G16_FLOAT, RenderFormat::UNKNOWN, 4, 2);
      break;
    case xenos::TextureFormat::k_16_16_16_16_FLOAT:
      set(RenderFormat::R16G16B16A16_FLOAT, RenderFormat::UNKNOWN, 8, 4);
      break;
    case xenos::TextureFormat::k_32_FLOAT:
      set(RenderFormat::R32_FLOAT, RenderFormat::UNKNOWN, 4, 1);
      break;
    case xenos::TextureFormat::k_32_32_FLOAT:
      set(RenderFormat::R32G32_FLOAT, RenderFormat::UNKNOWN, 8, 2);
      break;
    case xenos::TextureFormat::k_32_32_32_32_FLOAT:
      set(RenderFormat::R32G32B32A32_FLOAT, RenderFormat::UNKNOWN, 16, 4);
      break;
    case xenos::TextureFormat::k_DXT1:
      set(RenderFormat::BC1_UNORM, RenderFormat::UNKNOWN, 8, 4);
      f.block_size = 4;
      break;
    case xenos::TextureFormat::k_DXT2_3:
      set(RenderFormat::BC2_UNORM, RenderFormat::UNKNOWN, 16, 4);
      f.block_size = 4;
      break;
    case xenos::TextureFormat::k_DXT4_5:
      set(RenderFormat::BC3_UNORM, RenderFormat::UNKNOWN, 16, 4);
      f.block_size = 4;
      break;
    case xenos::TextureFormat::k_DXT5A:
      set(RenderFormat::BC4_UNORM, RenderFormat::BC4_SNORM, 8, 1);
      f.block_size = 4;
      break;
    case xenos::TextureFormat::k_DXN:
      set(RenderFormat::BC5_UNORM, RenderFormat::BC5_SNORM, 16, 2);
      f.block_size = 4;
      break;
    default:
      break;
  }
  return f;
}

void SwapEndian(uint8_t* data, size_t size, xenos::Endian endian) {
  switch (endian) {
    case xenos::Endian::k8in16:
      for (size_t i = 0; i + 1 < size; i += 2) std::swap(data[i], data[i + 1]);
      break;
    case xenos::Endian::k8in32:
      for (size_t i = 0; i + 3 < size; i += 4) {
        std::swap(data[i], data[i + 3]);
        std::swap(data[i + 1], data[i + 2]);
      }
      break;
    case xenos::Endian::k16in32:
      for (size_t i = 0; i + 3 < size; i += 4) {
        std::swap(data[i], data[i + 2]);
        std::swap(data[i + 1], data[i + 3]);
      }
      break;
    default:
      break;
  }
}

uint32_t Log2Floor(uint32_t v) { return v ? 31 - uint32_t(__builtin_clz(v)) : 0; }

plume::RenderTextureAddressMode ToHost(xenos::ClampMode mode) {
  switch (mode) {
    case xenos::ClampMode::kRepeat:
      return plume::RenderTextureAddressMode::WRAP;
    case xenos::ClampMode::kMirroredRepeat:
      return plume::RenderTextureAddressMode::MIRROR;
    case xenos::ClampMode::kClampToEdge:
    case xenos::ClampMode::kClampToHalfway:
      return plume::RenderTextureAddressMode::CLAMP;
    case xenos::ClampMode::kMirrorClampToEdge:
    case xenos::ClampMode::kMirrorClampToHalfway:
      return plume::RenderTextureAddressMode::MIRROR_ONCE;
    default:
      return plume::RenderTextureAddressMode::BORDER;
  }
}

}  // namespace

std::unique_ptr<plume::RenderTextureView> MakeReplicateView(plume::RenderTexture* texture,
                                                            RenderFormat format) {
  if (format != RenderFormat::R32_FLOAT && format != RenderFormat::R8_UNORM &&
      format != RenderFormat::D32_FLOAT_S8_UINT) {
    return nullptr;
  }
  plume::RenderTextureViewDesc desc = plume::RenderTextureViewDesc::Texture2D(format);
  desc.componentMapping =
      plume::RenderComponentMapping(plume::RenderSwizzle::R, plume::RenderSwizzle::R,
                                    plume::RenderSwizzle::R, plume::RenderSwizzle::R);
  return texture->createTextureView(desc);
}

RenderFormat HostResolveFormat(xenos::TextureFormat format) {
  switch (format) {
    case xenos::TextureFormat::k_24_8:
    case xenos::TextureFormat::k_24_8_FLOAT:
      // Depth resolves: the depth value in red, like the SDK texture cache.
      return RenderFormat::R32_FLOAT;
    case xenos::TextureFormat::k_2_10_10_10:
    case xenos::TextureFormat::k_16_16_16_16:
      return RenderFormat::R16G16B16A16_UNORM;
    case xenos::TextureFormat::k_16_16_16_16_FLOAT:
      return RenderFormat::R16G16B16A16_FLOAT;
    case xenos::TextureFormat::k_16_16:
      return RenderFormat::R16G16_UNORM;
    case xenos::TextureFormat::k_16_16_FLOAT:
      return RenderFormat::R16G16_FLOAT;
    case xenos::TextureFormat::k_32_FLOAT:
      return RenderFormat::R32_FLOAT;
    case xenos::TextureFormat::k_32_32_FLOAT:
      return RenderFormat::R32G32_FLOAT;
    case xenos::TextureFormat::k_8:
    case xenos::TextureFormat::k_8_A:
    case xenos::TextureFormat::k_8_B:
      return RenderFormat::R8_UNORM;
    case xenos::TextureFormat::k_8_8:
      return RenderFormat::R8G8_UNORM;
    default:
      return RenderFormat::R8G8B8A8_UNORM;
  }
}

void NativeRenderer::TextureWatchCallback(void* context, uint64_t argument) {
  // Called by the memory host when the guest writes to a watched texture.
  auto* texture = static_cast<CachedTexture*>(context);
  texture->dirty = true;
  texture->watch = nullptr;  // watches fire once
}

void NativeRenderer::InvalidateTexturesAt(uint32_t address) {
  for (auto& [key, t] : textures_) {
    if (t->base_address == address) {
      t->dirty = true;
    }
  }
}

void NativeRenderer::FlushTextureUploads() {}

uint32_t NativeRenderer::GetTextureForFetch(const xenos::xe_gpu_texture_fetch_t& fetch,
                                            uint32_t fetch_index, bool* signed_out,
                                            bool* gamma_out, bool* volume_out) {
  *volume_out = false;
  if (fetch.type != xenos::FetchConstantType::kTexture) {
    return 0;
  }
  xenos::TextureSign signs[4] = {fetch.sign_x, fetch.sign_y, fetch.sign_z, fetch.sign_w};
  bool any_signed = false;
  for (auto s : signs) {
    if (s == xenos::TextureSign::kUnsignedBiased) *signed_out = true;
    if (s == xenos::TextureSign::kGamma) *gamma_out = true;
    if (s == xenos::TextureSign::kSigned) any_signed = true;
  }

  uint32_t width_minus_1, height_minus_1, depth_minus_1, base_page, mip_page, mip_min, mip_max;
  texture_util::GetSubresourcesFromFetchConstant(fetch, &width_minus_1, &height_minus_1,
                                                 &depth_minus_1, &base_page, &mip_page, &mip_min,
                                                 &mip_max);
  uint32_t width = width_minus_1 + 1;
  uint32_t height = height_minus_1 + 1;
  uint32_t base_address = base_page << 12;

  // Rendered by the GPU earlier?
  auto resolved_it = resolved_.find(base_address);
  if (resolved_it != resolved_.end()) {
    ResolvedTexture* r = resolved_it->second.get();
    if (r->guest_width == width && r->guest_height == height) {
      TransitionTexture(r->texture.get(), &r->layout, RenderTextureLayout::SHADER_READ);
      return r->texture_index;
    }
    // A texture of a different size over the resolved data: copy the part it
    // covers into a texture of its own size.
    uint32_t key = width | (height << 16);
    ResolvedTexture::Derived& d = r->derived[key];
    if (!d.texture) {
      d.texture = device_->createTexture(plume::RenderTextureDesc::Texture2D(
          resolution_scale_.Size(width), resolution_scale_.Size(height), 1, r->host_format));
      d.texture_index = AllocateTextureIndex();
      if (d.texture_index) {
        d.view = MakeReplicateView(d.texture.get(), r->host_format);
        texture_set_->setTexture(d.texture_index, d.texture.get(), RenderTextureLayout::SHADER_READ,
                                 d.view.get());
      }
    }
    if (d.generation != r->generation) {
      TransitionTexture(r->texture.get(), &r->layout, RenderTextureLayout::COPY_SOURCE);
      TransitionTexture(d.texture.get(), &d.layout, RenderTextureLayout::COPY_DEST);
      plume::RenderBox box(0, 0, int32_t(std::min(resolution_scale_.Size(width), r->width)),
                           int32_t(std::min(resolution_scale_.Size(height), r->height)));
      slot().command_list->copyTextureRegion(
          plume::RenderTextureCopyLocation::Subresource(d.texture.get()),
          plume::RenderTextureCopyLocation::Subresource(r->texture.get()), 0, 0, 0, &box);
      d.generation = r->generation;
    }
    TransitionTexture(d.texture.get(), &d.layout, RenderTextureLayout::SHADER_READ);
    return d.texture_index;
  }

  bool volume = fetch.dimension == xenos::DataDimension::k3D;
  if (!volume && fetch.dimension != xenos::DataDimension::k2DOrStacked &&
      fetch.dimension != xenos::DataDimension::k1D) {
    return 0;  // cube textures: not yet
  }
  if (!volume && depth_minus_1 != 0) {
    return 0;  // texture arrays: not yet
  }

  // Cache key: everything that changes the decoded data.
  uint64_t key = 1469598103934665603ull;
  auto mix = [&](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
  mix(fetch.dword_0 & 0xFFC00000u);  // pitch, tiled
  mix(fetch.dword_1 & ~0xF00u);      // format, endian, base address
  mix(fetch.dword_2);                // size
  mix((fetch.dword_4 >> 6) & 0xF);   // mip_max_level
  mix(fetch.dword_5 & ~0x1FFu);      // dimension, packed mips, mip address
  mix(any_signed ? 1 : 0);

  auto it = textures_.find(key);
  CachedTexture* t;
  if (it == textures_.end()) {
    auto entry = std::make_unique<CachedTexture>();
    entry->renderer = this;
    entry->key = key;
    entry->fetch = fetch;
    entry->signed_data = any_signed;
    t = entry.get();
    textures_.emplace(key, std::move(entry));
  } else {
    t = it->second.get();
  }
  if (t->failed) {
    return 0;
  }
  *volume_out = volume;
  if (!t->dirty) {
    return t->texture_index;
  }
  if (volume) {
    return DecodeVolumeTexture(t, width, height, depth_minus_1 + 1, base_address);
  }

  // Decode.
  xenos::TextureFormat format = fetch.format;
  HostTextureFormat host = GetHostTextureFormat(format);
  if (host.format == RenderFormat::UNKNOWN) {
    std::fprintf(stderr, "[native_gpu] texture format %u not supported yet\n", uint32_t(format));
    t->failed = true;
    return 0;
  }
  RenderFormat host_format =
      (any_signed && host.snorm_format != RenderFormat::UNKNOWN) ? host.snorm_format : host.format;
  bool is_tiled = fetch.tiled != 0;
  bool packed = fetch.packed_mips != 0;
  uint32_t max_level = std::min(mip_max, Log2Floor(std::max(width, height)));
  if (!mip_page) {
    max_level = 0;
  }
  if (host.block_size > 1 && ((width | height) & 3)) {
    // Block-compressed textures need multiple-of-4 sizes on the host.
    max_level = 0;
  }
  texture_util::TextureGuestLayout layout = texture_util::GetGuestTextureLayout(
      fetch.dimension, fetch.pitch, width, height, 1, is_tiled, format, packed, base_page != 0,
      max_level);
  const FormatInfo* format_info = FormatInfo::Get(format);
  uint32_t guest_block_bytes = format_info->bytes_per_block();
  uint32_t block_w = format_info->block_width;
  uint32_t block_h = format_info->block_height;
  uint32_t bpb_log2 = Log2Floor(guest_block_bytes);
  const uint8_t* physical = memory_host_->physical_memory();

  uint32_t host_width = width, host_height = height;
  if (host.block_size > 1) {
    host_width = (width + 3) & ~3u;
    host_height = (height + 3) & ~3u;
  }
  auto texture = device_->createTexture(
      plume::RenderTextureDesc::Texture2D(host_width, host_height, max_level + 1, host_format));
  if (!texture) {
    t->failed = true;
    return 0;
  }
  auto* cl = slot().command_list.get();
  cl->barriers(plume::RenderBarrierStage::COPY,
               plume::RenderTextureBarrier(texture.get(), RenderTextureLayout::COPY_DEST));
  current_framebuffer_ = nullptr;

  std::vector<uint8_t> level_data;
  uint32_t total_guest_bytes = 0;
  for (uint32_t level = 0; level <= max_level; ++level) {
    uint32_t level_width = std::max(host_width >> level, 1u);
    uint32_t level_height = std::max(host_height >> level, 1u);
    uint32_t blocks_x = (level_width + block_w - 1) / block_w;
    uint32_t blocks_y = (level_height + block_h - 1) / block_h;
    // Where the level is stored.
    uint32_t region;
    const texture_util::TextureGuestLayout::Level* level_layout;
    uint32_t stored_level;
    if (level == 0) {
      region = base_address;
      level_layout = &layout.base;
      stored_level = 0;
    } else {
      stored_level = std::min(level, layout.packed_level);
      region = (mip_page << 12) + layout.mip_offsets_bytes[stored_level];
      level_layout = &layout.mips[stored_level];
    }
    uint32_t offset_x = 0, offset_y = 0, offset_z = 0;
    if (level >= layout.packed_level) {
      texture_util::GetPackedMipOffset(width, height, 1, format, level, offset_x, offset_y,
                                       offset_z);
    }
    uint32_t row_pitch_bytes = level_layout->row_pitch_bytes;
    uint32_t pitch_blocks = guest_block_bytes ? row_pitch_bytes / guest_block_bytes : 0;
    if (!pitch_blocks) {
      break;
    }
    // Host rows: 256-byte aligned for Direct3D 12.
    uint32_t host_row_bytes = (blocks_x * host.host_block_bytes + 255) & ~255u;
    level_data.assign(size_t(host_row_bytes) * blocks_y, 0);
    uint8_t block[16];
    for (uint32_t by = 0; by < blocks_y; ++by) {
      for (uint32_t bx = 0; bx < blocks_x; ++bx) {
        uint32_t x = bx + offset_x, y = by + offset_y;
        uint32_t offset;
        if (is_tiled) {
          offset = uint32_t(texture_util::GetTiledOffset2D(int32_t(x), int32_t(y), pitch_blocks,
                                                           bpb_log2));
        } else {
          offset = y * row_pitch_bytes + x * guest_block_bytes;
        }
        uint32_t address = (region + offset) & (SharedMemorySize() - 1);
        if (address + guest_block_bytes > SharedMemorySize()) {
          continue;
        }
        total_guest_bytes = std::max(total_guest_bytes, address + guest_block_bytes - region);
        std::memcpy(block, physical + address, guest_block_bytes);
        SwapEndian(block, guest_block_bytes, fetch.endianness);
        uint8_t* dst = &level_data[size_t(by) * host_row_bytes + size_t(bx) * host.host_block_bytes];
        if (host.convert) {
          host.convert(block, dst);
        } else {
          std::memcpy(dst, block, host.host_block_bytes);
        }
      }
    }
    plume::RenderBuffer* buffer;
    uint64_t offset;
    if (!StageUpload(level_data.data(), level_data.size(), &buffer, &offset)) {
      break;
    }
    cl = slot().command_list.get();
    uint32_t row_width_texels = host_row_bytes / host.host_block_bytes * host.block_size;
    cl->copyTextureRegion(
        plume::RenderTextureCopyLocation::Subresource(texture.get(), level),
        plume::RenderTextureCopyLocation::PlacedFootprint(
            buffer, host_format, blocks_x * host.block_size, blocks_y * host.block_size, 1,
            row_width_texels, offset));
  }
  cl->barriers(plume::RenderBarrierStage::GRAPHICS,
               plume::RenderTextureBarrier(texture.get(), RenderTextureLayout::SHADER_READ));

  // Replace the previous version (the GPU may still use it this frame).
  if (t->texture) {
    slot().released_textures.push_back(std::move(t->texture));
  }
  if (!t->texture_index) {
    t->texture_index = AllocateTextureIndex();
  }
  t->texture = std::move(texture);
  t->host_format = host_format;
  t->base_address = base_address;
  if (t->texture_index) {
    // Single and two component formats: replicate the last component like the
    // Xenos does before applying the fetch swizzle.
    plume::RenderTextureView* view = nullptr;
    if (host.components < 3) {
      plume::RenderTextureViewDesc view_desc = plume::RenderTextureViewDesc::Texture2D(host_format);
      view_desc.mipLevels = max_level + 1;
      plume::RenderSwizzle last =
          host.components == 1 ? plume::RenderSwizzle::R : plume::RenderSwizzle::G;
      view_desc.componentMapping =
          plume::RenderComponentMapping(plume::RenderSwizzle::R,
                                        host.components == 1 ? plume::RenderSwizzle::R
                                                             : plume::RenderSwizzle::G,
                                        last, last);
      t->view = t->texture->createTextureView(view_desc);
      view = t->view.get();
    }
    texture_set_->setTexture(t->texture_index, t->texture.get(), RenderTextureLayout::SHADER_READ,
                             view);
  }
  t->dirty = false;
  ++stats_.textures_uploaded;
  if (!t->watch && total_guest_bytes) {
    t->watch = memory_host_->WatchRange(base_address, total_guest_bytes, TextureWatchCallback, t, 0);
  }
  return t->texture_index;
}

// 3D textures: the base level only, in the Texture3D array.
uint32_t NativeRenderer::DecodeVolumeTexture(CachedTexture* t, uint32_t width, uint32_t height,
                                             uint32_t depth, uint32_t base_address) {
  const xenos::xe_gpu_texture_fetch_t& fetch = t->fetch;
  xenos::TextureFormat format = fetch.format;
  HostTextureFormat host = GetHostTextureFormat(format);
  if (host.format == RenderFormat::UNKNOWN) {
    std::fprintf(stderr, "[native_gpu] texture format %u not supported yet\n", uint32_t(format));
    t->failed = true;
    return 0;
  }
  if (!t->texture_index) {
    if (next_volume_index_ >= kMaxVolumeTextures) {
      t->failed = true;
      return 0;
    }
    t->texture_index = next_volume_index_++;
  }
  RenderFormat host_format = (t->signed_data && host.snorm_format != RenderFormat::UNKNOWN)
                                 ? host.snorm_format
                                 : host.format;
  bool is_tiled = fetch.tiled != 0;
  texture_util::TextureGuestLayout layout = texture_util::GetGuestTextureLayout(
      fetch.dimension, fetch.pitch, width, height, depth, is_tiled, format,
      fetch.packed_mips != 0, true, 0);
  const FormatInfo* format_info = FormatInfo::Get(format);
  uint32_t guest_block_bytes = format_info->bytes_per_block();
  uint32_t block_w = format_info->block_width;
  uint32_t block_h = format_info->block_height;
  uint32_t bpb_log2 = Log2Floor(guest_block_bytes);
  uint32_t row_pitch_bytes = layout.base.row_pitch_bytes;
  uint32_t pitch_blocks = guest_block_bytes ? row_pitch_bytes / guest_block_bytes : 0;
  uint32_t slice_rows = layout.base.z_slice_stride_block_rows;
  if (!pitch_blocks || !slice_rows) {
    t->failed = true;
    return 0;
  }

  uint32_t host_width = width, host_height = height;
  if (host.block_size > 1) {
    host_width = (width + 3) & ~3u;
    host_height = (height + 3) & ~3u;
  }
  uint32_t blocks_x = (host_width + block_w - 1) / block_w;
  uint32_t blocks_y = (host_height + block_h - 1) / block_h;
  uint32_t host_row_bytes = (blocks_x * host.host_block_bytes + 255) & ~255u;
  std::vector<uint8_t> data(size_t(host_row_bytes) * blocks_y * depth, 0);
  const uint8_t* physical = memory_host_->physical_memory();
  uint32_t total_guest_bytes = 0;
  uint8_t block[16];
  for (uint32_t z = 0; z < depth; ++z) {
    for (uint32_t by = 0; by < blocks_y; ++by) {
      for (uint32_t bx = 0; bx < blocks_x; ++bx) {
        uint32_t offset;
        if (is_tiled) {
          offset = uint32_t(texture_util::GetTiledOffset3D(int32_t(bx), int32_t(by), int32_t(z),
                                                           pitch_blocks, slice_rows, bpb_log2));
        } else {
          offset = (z * slice_rows + by) * row_pitch_bytes + bx * guest_block_bytes;
        }
        uint32_t address = (base_address + offset) & (SharedMemorySize() - 1);
        if (address + guest_block_bytes > SharedMemorySize()) {
          continue;
        }
        total_guest_bytes = std::max(total_guest_bytes, offset + guest_block_bytes);
        std::memcpy(block, physical + address, guest_block_bytes);
        SwapEndian(block, guest_block_bytes, fetch.endianness);
        uint8_t* dst = &data[(size_t(z) * blocks_y + by) * host_row_bytes +
                             size_t(bx) * host.host_block_bytes];
        if (host.convert) {
          host.convert(block, dst);
        } else {
          std::memcpy(dst, block, host.host_block_bytes);
        }
      }
    }
  }

  auto texture = device_->createTexture(
      plume::RenderTextureDesc::Texture3D(host_width, host_height, depth, 1, host_format));
  plume::RenderBuffer* buffer;
  uint64_t offset;
  if (!texture || !StageUpload(data.data(), data.size(), &buffer, &offset)) {
    t->failed = true;
    return 0;
  }
  auto* cl = slot().command_list.get();
  cl->barriers(plume::RenderBarrierStage::COPY,
               plume::RenderTextureBarrier(texture.get(), RenderTextureLayout::COPY_DEST));
  current_framebuffer_ = nullptr;
  uint32_t row_width_texels = host_row_bytes / host.host_block_bytes * host.block_size;
  cl->copyTextureRegion(plume::RenderTextureCopyLocation::Subresource(texture.get(), 0),
                        plume::RenderTextureCopyLocation::PlacedFootprint(
                            buffer, host_format, blocks_x * host.block_size,
                            blocks_y * host.block_size, depth, row_width_texels, offset));
  cl->barriers(plume::RenderBarrierStage::GRAPHICS,
               plume::RenderTextureBarrier(texture.get(), RenderTextureLayout::SHADER_READ));

  if (t->texture) {
    slot().released_textures.push_back(std::move(t->texture));
  }
  t->texture = std::move(texture);
  t->host_format = host_format;
  t->base_address = base_address;
  t->volume = true;
  plume::RenderTextureView* view = nullptr;
  if (host.components < 3) {
    // Replicate the last component, as for 2D textures.
    plume::RenderTextureViewDesc view_desc = plume::RenderTextureViewDesc::Texture3D(host_format);
    view_desc.mipLevels = 1;
    plume::RenderSwizzle last =
        host.components == 1 ? plume::RenderSwizzle::R : plume::RenderSwizzle::G;
    view_desc.componentMapping = plume::RenderComponentMapping(
        plume::RenderSwizzle::R, host.components == 1 ? plume::RenderSwizzle::R : plume::RenderSwizzle::G,
        last, last);
    t->view = t->texture->createTextureView(view_desc);
    view = t->view.get();
  }
  volume_set_->setTexture(t->texture_index, t->texture.get(), RenderTextureLayout::SHADER_READ,
                          view);
  t->dirty = false;
  ++stats_.textures_uploaded;
  if (!t->watch && total_guest_bytes) {
    t->watch = memory_host_->WatchRange(base_address, total_guest_bytes, TextureWatchCallback, t, 0);
  }
  return t->texture_index;
}

uint32_t NativeRenderer::GetSampler(const xenos::xe_gpu_texture_fetch_t& fetch,
                                    const ParsedTextureFetchInstruction& instr) {
  auto pick = [](xenos::TextureFilter instr_filter, xenos::TextureFilter fetch_filter) {
    return instr_filter == xenos::TextureFilter::kUseFetchConst ? fetch_filter : instr_filter;
  };
  xenos::TextureFilter mag = pick(instr.attributes.mag_filter, fetch.mag_filter);
  xenos::TextureFilter min = pick(instr.attributes.min_filter, fetch.min_filter);
  xenos::TextureFilter mip = pick(instr.attributes.mip_filter, fetch.mip_filter);
  xenos::AnisoFilter aniso = instr.attributes.aniso_filter == xenos::AnisoFilter::kUseFetchConst
                                 ? fetch.aniso_filter
                                 : instr.attributes.aniso_filter;
  xenos::ClampMode clamp_x, clamp_y, clamp_z;
  texture_util::GetClampModesForDimension(fetch, clamp_x, clamp_y, clamp_z);
  uint64_t key = uint64_t(mag) | (uint64_t(min) << 2) | (uint64_t(mip) << 4) |
                 (uint64_t(aniso) << 6) | (uint64_t(clamp_x) << 9) | (uint64_t(clamp_y) << 12) |
                 (uint64_t(clamp_z) << 15) | (uint64_t(fetch.border_color) << 18) |
                 (uint64_t(uint32_t(fetch.lod_bias) & 0x3FF) << 20) |
                 (uint64_t(fetch.mip_min_level) << 30) | (uint64_t(fetch.mip_max_level) << 34);
  auto it = sampler_map_.find(key);
  if (it != sampler_map_.end()) {
    return it->second;
  }
  if (samplers_.size() >= kMaxSamplers) {
    return 0;
  }
  plume::RenderSamplerDesc desc;
  desc.magFilter = mag == xenos::TextureFilter::kLinear ? plume::RenderFilter::LINEAR
                                                        : plume::RenderFilter::NEAREST;
  desc.minFilter = min == xenos::TextureFilter::kLinear ? plume::RenderFilter::LINEAR
                                                        : plume::RenderFilter::NEAREST;
  desc.mipmapMode = mip == xenos::TextureFilter::kLinear ? plume::RenderMipmapMode::LINEAR
                                                         : plume::RenderMipmapMode::NEAREST;
  desc.addressU = ToHost(clamp_x);
  desc.addressV = ToHost(clamp_y);
  desc.addressW = ToHost(clamp_z);
  desc.mipLODBias = float(fetch.lod_bias) * (1.0f / 32.0f);
  desc.minLOD = float(fetch.mip_min_level);
  desc.maxLOD = mip == xenos::TextureFilter::kBaseMap ? 0.0f : float(fetch.mip_max_level);
  if (aniso != xenos::AnisoFilter::kDisabled && aniso != xenos::AnisoFilter::kUseFetchConst) {
    desc.anisotropyEnabled = true;
    desc.maxAnisotropy = 1u << (uint32_t(aniso) - 1);
  }
  desc.borderColor = fetch.border_color == xenos::BorderColor::k_ABGR_White
                         ? plume::RenderBorderColor::OPAQUE_WHITE
                         : plume::RenderBorderColor::TRANSPARENT_BLACK;
  uint32_t index = uint32_t(samplers_.size());
  samplers_.push_back(device_->createSampler(desc));
  sampler_set_->setSampler(index, samplers_.back().get());
  sampler_map_.emplace(key, index);
  return index;
}

}  // namespace bbr::native_gpu
