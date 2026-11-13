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
    bbr::music::SetVisualiserActive(active);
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
