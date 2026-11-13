#pragma once
// Guest-thread half of the Visualiser music bridge (see visualiser_music.h).
// Included only by the generated recomp.2 (through native_menu_mouse.h), which
// declares the recompiled game functions used here.
#include "visualiser_music.h"
#include <cstring>
#include <set>
#include <rex/logging.h>

// The Visualiser's capture callback (registered at 0x8207D2A8). It reads 512
// big-endian floats (256 stereo frames) from r3 and updates its beat state.
inline constexpr uint32_t kBbrVisualiserCaptureCallback = 0x82076F68;
static bool BBR_InPopupList(uint8_t* base, uint32_t object);  // native_menu_mouse.h
static void BBR_VisualiserPauseFrame(uint8_t* base);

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
    BBR_VisualiserPauseFrame(base);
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

// Diagnostics while the Visualiser is open: menu descriptor lists and the text
// IDs drawn, so the pause menu and intro box layout can be checked in the log.
static void BBR_LogMenuItems(uint8_t* base, uint32_t menu, const char* when) {
    const uint32_t items = REX_LOAD_U32(menu + 692), count = REX_LOAD_U32(menu + 696);
    std::string text;
    for (uint32_t i = 0; items && i < count && i < 12; ++i)
        text += fmt::format(" [{:X} v{:X} f{}]", REX_LOAD_U32(items + i * 116), REX_LOAD_U32(items + i * 116 + 4),
                            REX_LOAD_U8(items + i * 116 + 112));
    REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser menu {:08X} {} count {} sel {}:{}", menu, when, count,
                    REX_LOAD_U32(menu + 700), text);
}
static void BBR_LogVisualiserText(uint8_t* base, uint32_t object, uint32_t id) {
    static std::set<uint32_t> seen;
    if (seen.size() > 64 || !seen.insert(id).second) return;
    REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser text {:X} object {:08X} popup {} flag688 {}", id, object,
                    BBR_InPopupList(base, object), REX_LOAD_U8(object + 688));
}

// Pause menu on the Visualiser: Resume, Select Music, Exit Game. The game's own
// list is Resume (0x1F) and Exit Game (0x1D); recomp.1 calls this right after it
// parses a menu's descriptors (r31 = the menu).
inline constexpr uint32_t kBbrSelectMusicText = 0x188;  // IDS_PC_SELECT_MUSIC
inline constexpr uint32_t kBbrSelectMusicValue = 0x7FFF;
static uint32_t g_bbr_visualiser_pause_menu = 0;
static uint32_t g_bbr_visualiser_last_menu = 0;  // Diagnostics only.
// extern "C": recomp.1 declares it inside its generated (C-linkage) function body.
extern "C" void BBR_VisualiserPauseMenu(PPCContext& ctx, uint8_t* base) {
    if (!bbr::music::InVisualiserVisit()) return;
    const uint32_t menu = ctx.r31.u32;
    const uint32_t items = REX_LOAD_U32(menu + 692);
    const uint32_t count = REX_LOAD_U32(menu + 696);
    BBR_LogMenuItems(base, menu, "parsed");
    g_bbr_visualiser_last_menu = menu;
    // The Visualiser shows the game's full pause list (Resume, Restart, Change
    // Song, Leaderboards, Achievements, Help & Options, Exit Game) with all but
    // Resume and Exit hidden; or, on some paths, just those two.
    uint32_t exit_item = 0;
    // Visualiser pause: IDS_VIS_RESUME (0x10F) and IDS_VIS_QUIT (0x110).
    if (items && count == 2 && REX_LOAD_U32(items) == 0x10F && REX_LOAD_U32(items + 116) == 0x110)
        exit_item = items + 116;
    else
    if (items && count == 2 && REX_LOAD_U32(items) == 0x1F && REX_LOAD_U32(items + 116) == 0x1D)
        exit_item = items + 116;
    else if (items && count == 7 && REX_LOAD_U32(items) == 0x1F && REX_LOAD_U32(items + 6 * 116) == 0x1D)
        exit_item = items + 6 * 116;
    if (!exit_item) return;
    const auto saved = ctx;
    ctx.r3.u32 = 3 * 116;
    sub_8215EF98(ctx, base);  // Same allocator the game uses for descriptor lists.
    const uint32_t grown = ctx.r3.u32;
    ctx = saved;
    if (!grown) return;
    const uint32_t from[3] = {items, items, exit_item};  // Select Music copies Resume.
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

// Logs the pause menu once it is on screen (after its script set it up).
static void BBR_VisualiserPauseFrame(uint8_t* base) {
    static uint32_t logged = 0;
    const uint32_t menu = g_bbr_visualiser_last_menu;
    if (!menu || menu == logged || !BBR_LiveUiObject(base, menu)) return;
    logged = menu;
    BBR_LogMenuItems(base, menu, "shown");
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
