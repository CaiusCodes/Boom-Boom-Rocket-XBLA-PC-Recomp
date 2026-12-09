#pragma once
// Visualiser music on PC.
//
// On the Xbox 360 the player picked songs in the console's music player and the
// Visualiser registered a callback with XMPCaptureOutput (XMP message 0x7003D)
// to receive what the console was playing: 256 interleaved stereo float frames
// (512 big-endian floats) per call. The runtime has no system music player, so:
//  - the game's XMPCaptureOutput wrapper (sub_8215EFA0, recomp.8) hands the
//    callback to BBR_XmpCaptureOutput instead of the unimplemented XMP message;
//  - X on the keyboard or a controller opens a file picker while the
//    Visualiser is on screen, and the chosen files play on the PC at 48 kHz
//    stereo. Windows: its file picker, Media Foundation decode, XAudio2 output.
//    Linux: SDL's file dialog (xdg-desktop-portal, else zenity), ffmpeg or
//    GStreamer decode (WAV also through SDL), SDL audio output;
//  - every UI frame, BBR_VisualiserFrame (guest thread) passes the frames that
//    have actually been heard to the callback, so the fireworks follow the song.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace bbr::music {

inline constexpr uint32_t kChunkFrames = 256;        // Stereo frames per callback.
inline constexpr uint32_t kChunkFloats = kChunkFrames * 2;
inline constexpr uint32_t kSampleRate = 48000;
inline constexpr uint32_t kMaxChunksPerFrame = 16;  // Catch up at most ~85 ms a frame.

// Game side (any thread).
void SetCapture(uint32_t callback, bool enable);
uint32_t CaptureCallback();
// Every screen load. Music plays on the Visualiser, pauses on its pause menu
// and stops when the player goes back to the menus.
void NoteScreen(std::string_view screen);
bool VisualiserActive();       // The Visualiser itself is on screen.
bool InVisualiserVisit();     // On the Visualiser or its pause menu.
// Pause menu Select Music, the intro prompt, or X: opens the file picker.
void RequestSelectMusic();
// X pressed on the Visualiser: opens the file picker (once at a time).
void PollSelectMusic();
// The buttons of every pad state the game read (XamInputGetState). Linux takes
// X from here: polling the input drivers again would use up the quick taps
// they keep for the game.
void NotePadButtons(uint16_t buttons);
#if !defined(_WIN32)
// Linux: runs a function on the UI (SDL event) thread, where SDL's file dialog
// has to open. Set once by the app.
void SetUiThreadRunner(std::function<void(std::function<void()>)> runner);
#endif
// Up to max_chunks chunks of kChunkFloats host-endian floats that have been played.
size_t TakePlayedChunks(float* out, size_t max_chunks);

// Pure helpers (tested in keyboard_driver_test.cpp).
// Converts interleaved float audio at any rate/channel count to 48 kHz stereo.
// `position` carries the fractional read position between calls; `last` holds
// the previous call's final stereo frame so blocks join without clicks.
struct Resampler {
  double position = 0.0;
  float last[2] = {0.f, 0.f};
  bool primed = false;
};
void ResampleToStereo48k(const float* input, size_t frames, uint32_t channels, uint32_t rate,
                         Resampler& state, std::vector<float>& out);
// Splits an OFN_ALLOWMULTISELECT result: "dir\0file1\0file2\0\0" or "path\0\0".
std::vector<std::wstring> ParseMultiSelect(const wchar_t* buffer, size_t length);
// Screens that end a Visualiser visit (menus, title, other game modes).
bool EndsVisualiserVisit(std::string_view screen);

}  // namespace bbr::music
