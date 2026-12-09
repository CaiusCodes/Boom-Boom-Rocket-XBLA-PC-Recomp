// Keycap icon swap: tiling, the cells of a real ui.xpr (path as the first
// argument, optional) and the swap/restore on a sheet in memory.
#include <cstdio>
#include <vector>

#include "../src/keycap_icons.h"

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main(int argc, char** argv) {
  using namespace bbr::keycaps;
  // Reference offsets from the SDK's GetTiledOffset2D (128 blocks, 16-byte blocks).
  struct { uint32_t x, y, offset; } ref[] = {
      {0, 0, 0u}, {1, 0, 32u}, {0, 1, 16u}, {7, 7, 5936u}, {8, 0, 64u}, {31, 31, 16240u},
      {32, 0, 16384u}, {0, 32, 65536u}, {64, 112, 231424u}, {127, 127, 262000u}, {72, 120, 239808u}};
  for (const auto& r : ref) CHECK(TiledBlockOffset(r.x, r.y) == r.offset);
  // The four cells are distinct blocks inside the 256 KB sheet.
  std::vector<int> seen(128 * 128, 0);
  for (uint32_t cell = 0; cell < 4; ++cell)
    for (uint32_t block = 0; block < 256; ++block) {
      const uint32_t offset = CellBlockOffset(cell, block);
      CHECK(offset % 16 == 0 && offset < 128 * 128 * 16);
      if (offset < 128 * 128 * 16) ++seen[offset / 16];
    }
  int used = 0;
  for (int n : seen) { CHECK(n <= 1); used += n; }
  CHECK(used == 1024);

  if (argc > 1) {
    bbr::button_sheet_file = argv[1];
    CHECK(LoadOriginal());
    // The ball cells are not empty, and differ from the keycaps.
    bool any_opaque = false;
    for (const auto& block : state.original[0]) any_opaque |= block[0] != 0 || block[1] != 0;
    CHECK(any_opaque);
    // Swap and restore on a copy of the sheet.
    std::vector<uint8_t> sheet(128 * 128 * 16, 0xCD);
    state.sheet = sheet.data();
    Write(false);
    CHECK(CellsMatch(sheet.data(), false) && !CellsMatch(sheet.data(), true));
    Write(true);
    CHECK(CellsMatch(sheet.data(), true) && state.showing);
    Write(false);
    CHECK(CellsMatch(sheet.data(), false) && !state.showing);
    // Bytes outside the cells are untouched.
    CHECK(sheet[0] == 0xCD);
    state.sheet = nullptr;
  }
  if (failures) return 1;
  std::printf("SUCCESS: keycap icon checks passed%s\n", argc > 1 ? " (with ui.xpr)" : "");
  return 0;
}
