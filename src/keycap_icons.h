#pragma once
// Keyboard keycaps for the in-song button cluster. With no controller
// connected, the A, B, X and Y balls of ui.xpr's xbox360_buttons sheet are
// redrawn in guest memory as arrow keycaps in the same colours: the keyboard
// arrows play the notes (Up = Y, Left = X, Right = B, Down = A). The original
// cells come back for pause menus and message boxes (whose prompts use the
// same sheet), outside songs, and as soon as a controller is connected.
//
// The swap edits the guest's own texture, so both renderers draw it, and the
// game's own pop-up, glow and press animations are unchanged.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string_view>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdio>
#include <utility>
#endif

namespace bbr {

#include "keycap_icons.inc"

// ui.xpr, set by the app at startup.
inline std::filesystem::path button_sheet_file;

namespace keycaps {

inline constexpr uint32_t kSheetBlocks = 128;  // 512 px / 4, DXT5 blocks per row
inline constexpr uint32_t kCellBlocks = 16;    // 64 px cells
inline constexpr uint32_t kCellRow = 112;      // bottom row of cells (y 448)
inline constexpr uint32_t kFirstCellColumn = 64;  // A, B, X, Y at x 256, 320, 384, 448

// Byte offset of DXT block (x, y) in the tiled 2D sheet (Xenos tiling, 16-byte
// elements); the SDK's GetTiledOffset2D for a 128-block-wide surface.
inline uint32_t TiledBlockOffset(uint32_t x, uint32_t y) {
  constexpr uint32_t bpb = 4, pitch = kSheetBlocks;
  const uint32_t macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (bpb + 7);
  const uint32_t micro = ((x & 7) + ((y & 0xE) << 2)) << bpb;
  const uint32_t off = macro + ((micro & ~0xFu) << 1) + (micro & 0xF) + ((y & 1) << 4);
  return ((off & ~0x1FFu) << 3) + ((y & 16) << 7) + ((off & 0x1C0) << 2) +
         (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (off & 0x3F);
}
inline uint32_t CellBlockOffset(uint32_t cell, uint32_t block) {
  return TiledBlockOffset(kFirstCellColumn + cell * kCellBlocks + block % kCellBlocks,
                          kCellRow + block / kCellBlocks);
}

struct State {
  bool loaded = false, load_failed = false;
  // Original cells from ui.xpr, same layout as kKeycapIconBlocks.
  std::array<std::array<std::array<uint8_t, 16>, 256>, 4> original{};
  uint8_t* sheet = nullptr;  // host pointer to the sheet in guest memory
  bool showing = false;
  bool searched_this_song = false;
};
inline State state;

inline uint32_t ReadBe32(const std::vector<uint8_t>& d, size_t at) {
  return at + 4 <= d.size() ? uint32_t(d[at]) << 24 | uint32_t(d[at + 1]) << 16 |
                                  uint32_t(d[at + 2]) << 8 | d[at + 3]
                            : 0;
}

// Reads the four original cells out of ui.xpr (XPR2: resource table of
// {type, offset, size, name offset}, texture headers carrying the Xenos fetch
// constant, data after the header).
inline bool LoadOriginal() {
  std::ifstream file(button_sheet_file, std::ios::binary);
  if (!file) return false;
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(file)), {});
  if (d.size() < 16 || std::memcmp(d.data(), "XPR2", 4) != 0) return false;
  const uint32_t header_size = ReadBe32(d, 4), count = ReadBe32(d, 12);
  for (uint32_t i = 0; i < count && i < 256; ++i) {
    const size_t entry = 16 + size_t(i) * 16;
    if (std::memcmp(d.data() + (std::min)(entry, d.size() - 4), "TX2D", 4) != 0) continue;
    const size_t name = 12 + size_t(ReadBe32(d, entry + 12));
    if (name >= d.size()) continue;
    const std::string_view wanted = "xbox360_buttons";
    if (d.size() - name <= wanted.size() ||
        std::string_view(reinterpret_cast<const char*>(d.data() + name), wanted.size()) != wanted ||
        d[name + wanted.size()] != 0)
      continue;
    const size_t header = 12 + size_t(ReadBe32(d, entry + 4));
    const uint32_t fetch1 = ReadBe32(d, header + 0x1C + 4), fetch2 = ReadBe32(d, header + 0x1C + 8);
    // 512x512 DXT4/5 (format 0x14), tiled.
    if ((fetch1 & 0x3F) != 0x14 || (fetch2 & 0x1FFF) != 511 || ((fetch2 >> 13) & 0x1FFF) != 511)
      return false;
    const size_t data = 12 + size_t(header_size) + (fetch1 & ~0xFFFu);
    if (data + kSheetBlocks * kSheetBlocks * 16 > d.size()) return false;
    for (uint32_t cell = 0; cell < 4; ++cell)
      for (uint32_t block = 0; block < 256; ++block)
        std::memcpy(state.original[cell][block].data(), d.data() + data + CellBlockOffset(cell, block), 16);
    return true;
  }
  return false;
}

inline bool CellsMatch(const uint8_t* sheet, bool keycaps_shown) {
  for (uint32_t cell = 0; cell < 4; ++cell)
    for (uint32_t block = 0; block < 256; ++block) {
      const uint8_t* want = keycaps_shown ? kKeycapIconBlocks[cell][block] : state.original[cell][block].data();
      if (std::memcmp(sheet + CellBlockOffset(cell, block), want, 16) != 0) return false;
    }
  return true;
}

// Readable host ranges overlapping [begin, end): committed, not guard or
// no-access pages (Windows VirtualQuery; Linux /proc/self/maps).
inline std::vector<std::pair<uint8_t*, uint8_t*>> ReadableRanges(uint8_t* begin, uint8_t* end) {
  std::vector<std::pair<uint8_t*, uint8_t*>> ranges;
#ifdef _WIN32
  for (uint8_t* p = begin; p < end;) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(p, &info, sizeof(info))) break;
    uint8_t* const region_end = (std::min)(end, static_cast<uint8_t*>(info.BaseAddress) + info.RegionSize);
    const DWORD protect = info.Protect & 0xFF;
    const bool readable = info.State == MEM_COMMIT && !(info.Protect & PAGE_GUARD) &&
                          (protect == PAGE_READONLY || protect == PAGE_READWRITE ||
                           protect == PAGE_WRITECOPY || protect == PAGE_EXECUTE_READ ||
                           protect == PAGE_EXECUTE_READWRITE);
    if (readable) ranges.push_back({p, region_end});
    p = region_end;
  }
#else
  if (FILE* maps = std::fopen("/proc/self/maps", "r")) {
    char line[512];
    while (std::fgets(line, sizeof(line), maps)) {
      unsigned long long lo = 0, hi = 0;
      char perms[8] = {};
      if (std::sscanf(line, "%llx-%llx %7s", &lo, &hi, perms) != 3 || perms[0] != 'r') continue;
      uint8_t* const a = (std::max)(begin, reinterpret_cast<uint8_t*>(uintptr_t(lo)));
      uint8_t* const b = (std::min)(end, reinterpret_cast<uint8_t*>(uintptr_t(hi)));
      if (a < b) {
        if (!ranges.empty() && ranges.back().second == a) {
          ranges.back().second = b;  // Adjacent mappings: a sheet may span them.
        } else {
          ranges.push_back({a, b});
        }
      }
    }
    std::fclose(maps);
  }
#endif
  return ranges;
}

// Finds the sheet in guest physical memory (the 0xA0000000 view): looks for one
// block of the A ball, then checks all four cells at the sheet base it implies.
inline uint8_t* FindSheet(uint8_t* base) {
  // A block from the middle of the A ball (opaque, not shared with other cells).
  constexpr uint32_t probe_block = 8 * kCellBlocks + 8;
  const auto& probe = state.original[0][probe_block];
  const uint32_t probe_offset = CellBlockOffset(0, probe_block);
  const std::boyer_moore_horspool_searcher searcher(probe.begin(), probe.end());
  uint8_t* const begin = base + 0xA0000000ull;
  uint8_t* const end = base + 0xC0000000ull;
  for (const auto& [p, region_end] : ReadableRanges(begin, end)) {
    {
      for (uint8_t* hit = p; (hit = std::search(hit, region_end, searcher)) != region_end; ++hit) {
        if (hit - begin < ptrdiff_t(probe_offset)) continue;
        uint8_t* sheet = hit - probe_offset;
        // The sheet is 256 KB from a 4 KB-aligned address; it may span regions.
        if ((reinterpret_cast<uintptr_t>(sheet) & 0xFFF) != 0 ||
            sheet + kSheetBlocks * kSheetBlocks * 16 > end)
          continue;
        if (CellsMatch(sheet, false) || CellsMatch(sheet, true)) return sheet;
      }
    }
  }
  return nullptr;
}

inline void Write(bool keycaps_shown) {
  for (uint32_t cell = 0; cell < 4; ++cell)
    for (uint32_t block = 0; block < 256; ++block)
      std::memcpy(state.sheet + CellBlockOffset(cell, block),
                  keycaps_shown ? kKeycapIconBlocks[cell][block] : state.original[cell][block].data(), 16);
  state.showing = keycaps_shown;
}

// Guest UI thread, every UI frame. want: a song is on screen with no
// controller connected and no pause menu or message box over it.
inline void Frame(uint8_t* base, bool want, bool in_song) {
  if (!in_song) state.searched_this_song = false;
  if (want == state.showing) return;
  if (!state.loaded) {
    if (state.load_failed) return;
    state.loaded = LoadOriginal();
    state.load_failed = !state.loaded;
    if (!state.loaded) return;
  }
  // The sheet must still be where it was, holding what was last written.
  if (state.sheet && !CellsMatch(state.sheet, state.showing)) {
    state.sheet = nullptr;
    state.showing = false;
  }
  if (!state.sheet) {
    if (!want || state.searched_this_song) return;
    state.searched_this_song = true;
    state.sheet = FindSheet(base);
    if (!state.sheet) return;
    state.showing = CellsMatch(state.sheet, true);
    if (want == state.showing) return;
  }
  Write(want);
}

}  // namespace keycaps
}  // namespace bbr
