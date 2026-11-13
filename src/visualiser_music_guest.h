#pragma once
// Guest-thread half of the Visualiser music bridge (see visualiser_music.h).
// Included only by the generated recomp.2 (through native_menu_mouse.h), which
// declares the recompiled game functions used here.
#include "visualiser_music.h"
#include <cstring>

// The Visualiser's capture callback (registered at 0x8207D2A8). It reads 512
// big-endian floats (256 stereo frames) from r3 and updates its beat state.
inline constexpr uint32_t kBbrVisualiserCaptureCallback = 0x82076F68;

// Screen loads (recomp.2): music plays only while the Visualiser is on screen.
static void BBR_NoteVisualiserScreen(const char* screen) {
    const bool active = screen && bbr::IsVisualiserScreen(screen);
    bbr::visualiser_screen_active.store(active);
    bbr::music::NoteScreen(screen ? screen : "");
}

// Called at the start of every UI manager update (sub_820A38B0) on the guest
// thread: polls the Select music key and feeds played audio to the callback.
static void BBR_VisualiserFrame(PPCContext& ctx, uint8_t* base) {
    bbr::music::PollSelectMusic();
    if (bbr::music::CaptureCallback() != kBbrVisualiserCaptureCallback || !bbr::music::VisualiserActive()) return;
    static float chunks[bbr::music::kMaxChunksPerFrame * bbr::music::kChunkFloats];
    const size_t count = bbr::music::TakePlayedChunks(chunks, bbr::music::kMaxChunksPerFrame);
    if (!count) return;
    const auto saved = ctx;
    // Borrow guest stack below the caller's frame for the sample buffer; the
    // callback builds its own frame below that.
    const uint32_t buffer = (saved.r1.u32 - 2 * 1024 - 256) & ~15u;
    for (size_t chunk = 0; chunk < count; ++chunk) {
        for (uint32_t i = 0; i < bbr::music::kChunkFloats; ++i) {
            uint32_t bits;
            std::memcpy(&bits, &chunks[chunk * bbr::music::kChunkFloats + i], 4);
            REX_STORE_U32(buffer + i * 4, bits);
        }
        ctx.r1.u32 = buffer - 64;
        ctx.r3.u32 = buffer;
        sub_82076F68(ctx, base);
        ctx = saved;
    }
}

// A UI object that is still on screen (main or popup list), so a remembered
// pointer is safe to read.
static bool BBR_LiveUiObject(uint8_t* base, uint32_t object) {
    for (uint32_t offset : {468u, 484u}) {
        const uint32_t head = REX_LOAD_U32(0x821D46D0 + offset + 4);
        if (!head) continue;
        uint32_t node = REX_LOAD_U32(head);
        for (unsigned n = 0; node && node != head && n < 256; ++n) {
            if (REX_LOAD_U32(node + 8) == object) return true;
            node = REX_LOAD_U32(node);
        }
    }
    return false;
}

// Pause menu on the Visualiser: Resume, Select Music, Exit Game. The game's own
// list is Resume (0x1F) and Exit Game (0x1D); recomp.1 calls this right after it
// parses a menu's descriptors (r31 = the menu).
inline constexpr uint32_t kBbrSelectMusicText = 0x188;  // IDS_PC_SELECT_MUSIC
inline constexpr uint32_t kBbrSelectMusicValue = 0x7FFF;
static uint32_t g_bbr_visualiser_pause_menu = 0;
// extern "C": recomp.1 declares it inside its generated (C-linkage) function body.
extern "C" void BBR_VisualiserPauseMenu(PPCContext& ctx, uint8_t* base) {
    if (!bbr::music::InVisualiserVisit()) return;
    const uint32_t menu = ctx.r31.u32;
    const uint32_t items = REX_LOAD_U32(menu + 692);
    if (REX_LOAD_U32(menu + 696) != 2 || !items || REX_LOAD_U32(items) != 0x1F ||
        REX_LOAD_U32(items + 116) != 0x1D) return;
    const auto saved = ctx;
    ctx.r3.u32 = 3 * 116;
    sub_8215EF98(ctx, base);  // Same allocator the game uses for descriptor lists.
    const uint32_t grown = ctx.r3.u32;
    ctx = saved;
    if (!grown) return;
    const uint32_t from[3] = {items, items, items + 116};  // Select Music copies Resume.
    for (uint32_t row = 0; row < 3; ++row)
        for (uint32_t byte = 0; byte < 116; ++byte)
            REX_STORE_U8(grown + row * 116 + byte, REX_LOAD_U8(from[row] + byte));
    REX_STORE_U32(grown + 116, kBbrSelectMusicText);
    REX_STORE_U32(grown + 116 + 4, kBbrSelectMusicValue);
    // The two-item list is left allocated: it is tiny and the game may still
    // hold it while this menu is built.
    REX_STORE_U32(menu + 692, grown);
    REX_STORE_U32(menu + 696, 3);
    g_bbr_visualiser_pause_menu = menu;
}

// A (BUTTON_NEXT) on Select Music opens the file picker instead of resuming.
static bool BBR_VisualiserMenuAction(PPCContext& ctx, uint8_t* base) {
    const uint32_t menu = g_bbr_visualiser_pause_menu;
    if (!menu || ctx.r4.u32 != 0x820049B8) return false;
    if (!bbr::music::InVisualiserVisit() || !BBR_LiveUiObject(base, menu)) {
        g_bbr_visualiser_pause_menu = 0;
        return false;
    }
    const uint32_t items = REX_LOAD_U32(menu + 692);
    if (REX_LOAD_U32(menu + 696) != 3 || !items || REX_LOAD_U32(items + 116) != kBbrSelectMusicText ||
        REX_LOAD_U32(menu + 700) != 1) return false;
    bbr::music::RequestSelectMusic();
    return true;
}
