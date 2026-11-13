#include "visualiser_music.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <xaudio2.h>
#include <xinput.h>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#endif

#include <rex/logging.h>

namespace bbr::music {

void ResampleToStereo48k(const float* input, size_t frames, uint32_t channels, uint32_t rate,
                         Resampler& state, std::vector<float>& out) {
  if (!input || !frames || !channels || !rate) return;
  auto frame = [&](size_t i, float* lr) {
    const float* f = input + i * channels;
    lr[0] = f[0];
    lr[1] = channels > 1 ? f[1] : f[0];
  };
  if (!state.primed) {
    frame(0, state.last);
    state.primed = true;
  }
  // Positions are measured in input frames; -1 is the previous block's last frame.
  const double step = double(rate) / double(kSampleRate);
  double pos = state.position;
  while (pos < double(frames) - 1.0 + 1e-9 || (pos < double(frames) && frames == 1)) {
    const double base = std::floor(pos);
    const double t = pos - base;
    float a[2], b[2];
    const long long i = (long long)base;
    if (i < 0) {
      a[0] = state.last[0];
      a[1] = state.last[1];
    } else {
      frame(size_t(i), a);
    }
    if (i + 1 < (long long)frames) {
      frame(size_t(i + 1), b);
    } else {
      b[0] = a[0];
      b[1] = a[1];
    }
    out.push_back(float(a[0] + (b[0] - a[0]) * t));
    out.push_back(float(a[1] + (b[1] - a[1]) * t));
    pos += step;
    if (frames == 1) break;
  }
  frame(frames - 1, state.last);
  state.position = pos - double(frames);  // Relative to the next block; >= -1.
}

bool EndsVisualiserVisit(std::string_view screen) {
  return screen.starts_with("Main\\") || screen.starts_with("Options\\") || screen.starts_with("Profile\\") ||
         screen == "Ingame\\Hud.lua" || screen == "Ingame\\Hud_2p.lua" || screen == "Ingame\\Hud_Casual.lua" ||
         screen.starts_with("Ingame\\GetReady");
}

std::vector<std::wstring> ParseMultiSelect(const wchar_t* buffer, size_t length) {
  std::vector<std::wstring> parts;
  size_t start = 0;
  for (size_t i = 0; i < length; ++i) {
    if (buffer[i] != L'\0') continue;
    if (i == start) break;  // Double terminator.
    parts.emplace_back(buffer + start, i - start);
    start = i + 1;
  }
  if (parts.size() <= 1) return parts;
  std::wstring directory = parts[0];
  if (!directory.empty() && directory.back() != L'\\') directory += L'\\';
  std::vector<std::wstring> files;
  for (size_t i = 1; i < parts.size(); ++i) files.push_back(directory + parts[i]);
  return files;
}

#if defined(_WIN32)
namespace {

std::atomic<uint32_t> g_callback{0};
std::atomic<bool> g_visualiser{false};  // Hud_Visualiser is the current screen.
std::atomic<bool> g_session{false};     // Music belongs to a Visualiser visit (incl. its pause menu).
std::atomic<bool> g_picker_open{false};

struct Player {
  std::mutex mutex;
  std::vector<std::wstring> playlist;
  std::thread thread;
  std::atomic<bool> stop{false};
  std::atomic<bool> running{false};
  std::atomic<bool> paused{false};
  // Everything submitted for playback, kept for the capture callback.
  std::vector<float> history = std::vector<float>(size_t(kSampleRate) * 8 * 2);
  uint64_t written = 0;      // Frames written into history.
  uint64_t played = 0;       // Frames heard (XAudio2 SamplesPlayed).
  uint64_t delivered = 0;    // Frames passed to the callback.
  uint64_t generation_base = 0;  // `written` when this playback session started.
};
Player g_player;

size_t HistoryFrames() { return g_player.history.size() / 2; }

void StopPlayer() {
  g_player.stop = true;
  if (g_player.thread.joinable()) g_player.thread.join();
  g_player.running = false;
}

// Decodes and plays the playlist on a loop until stopped.
void PlayerMain(std::vector<std::wstring> playlist) {
  HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
  IXAudio2* xaudio = nullptr;
  IXAudio2MasteringVoice* master = nullptr;
  IXAudio2SourceVoice* voice = nullptr;
  WAVEFORMATEX format{};
  format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
  format.nChannels = 2;
  format.nSamplesPerSec = kSampleRate;
  format.wBitsPerSample = 32;
  format.nBlockAlign = 8;
  format.nAvgBytesPerSec = kSampleRate * 8;
  if (!mf || FAILED(XAudio2Create(&xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR)) ||
      FAILED(xaudio->CreateMasteringVoice(&master)) ||
      FAILED(xaudio->CreateSourceVoice(&voice, &format))) {
    REXLOG_CAT_ERROR(rex::log::core(), "BBR: Visualiser music output could not start");
  } else {
    voice->Start();
    // Submitted buffers must stay alive until played: a small ring of blocks.
    constexpr size_t kBlocks = 6;
    constexpr size_t kBlockFrames = kSampleRate / 10;  // 100 ms each.
    std::vector<float> blocks[kBlocks];
    size_t next_block = 0;
    std::vector<float> pending;
    uint64_t voice_base;
    {
      std::lock_guard<std::mutex> lock(g_player.mutex);
      g_player.generation_base = g_player.written;
      g_player.delivered = g_player.played = g_player.written;
      voice_base = g_player.written;
    }
    bool voice_stopped = false;
    auto pump = [&](bool flush) {
      // Queue blocks while fewer than kBlocks-1 are waiting.
      while (!g_player.stop) {
        // Paused game (pause menu): hold the song where it is.
        if (g_player.paused != voice_stopped) {
          voice_stopped = g_player.paused;
          if (voice_stopped) voice->Stop(); else voice->Start();
        }
        if (voice_stopped) {
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
          continue;
        }
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state, 0);
        {
          std::lock_guard<std::mutex> lock(g_player.mutex);
          g_player.played = voice_base + state.SamplesPlayed;
        }
        if (pending.size() < kBlockFrames * 2 && !(flush && !pending.empty())) return;
        if (state.BuffersQueued >= kBlocks - 1) {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
          continue;
        }
        const size_t floats = std::min(pending.size(), kBlockFrames * 2);
        auto& block = blocks[next_block];
        next_block = (next_block + 1) % kBlocks;
        block.assign(pending.begin(), pending.begin() + floats);
        pending.erase(pending.begin(), pending.begin() + floats);
        {
          std::lock_guard<std::mutex> lock(g_player.mutex);
          const size_t n = HistoryFrames();
          for (size_t i = 0; i < floats / 2; ++i) {
            const size_t at = size_t((g_player.written + i) % n) * 2;
            g_player.history[at] = block[i * 2];
            g_player.history[at + 1] = block[i * 2 + 1];
          }
          g_player.written += floats / 2;
        }
        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes = UINT32(floats * sizeof(float));
        buffer.pAudioData = reinterpret_cast<const BYTE*>(block.data());
        voice->SubmitSourceBuffer(&buffer);
      }
    };
    bool any_played = false;
    for (size_t track = 0; !g_player.stop && !playlist.empty(); track = (track + 1) % playlist.size()) {
      IMFSourceReader* reader = nullptr;
      IMFMediaType* type = nullptr;
      IMFMediaType* actual = nullptr;
      UINT32 channels = 0, rate = 0;
      bool ok = SUCCEEDED(MFCreateSourceReaderFromURL(playlist[track].c_str(), nullptr, &reader)) &&
                SUCCEEDED(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE)) &&
                SUCCEEDED(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)) &&
                SUCCEEDED(MFCreateMediaType(&type)) &&
                SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) &&
                SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float)) &&
                SUCCEEDED(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, type)) &&
                SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actual)) &&
                SUCCEEDED(actual->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels)) &&
                SUCCEEDED(actual->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) && channels && rate;
      if (ok) {
        REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser playing track {} ({} Hz, {} ch)", track + 1, rate,
                        channels);
        any_played = true;
        Resampler resampler;
        while (!g_player.stop) {
          DWORD flags = 0;
          IMFSample* sample = nullptr;
          if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr,
                                        &sample)) ||
              (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
            if (sample) sample->Release();
            break;
          }
          if (!sample) continue;
          IMFMediaBuffer* media = nullptr;
          if (SUCCEEDED(sample->ConvertToContiguousBuffer(&media))) {
            BYTE* data = nullptr;
            DWORD bytes = 0;
            if (SUCCEEDED(media->Lock(&data, nullptr, &bytes))) {
              ResampleToStereo48k(reinterpret_cast<const float*>(data), bytes / (sizeof(float) * channels),
                                  channels, rate, resampler, pending);
              media->Unlock();
            }
            media->Release();
          }
          sample->Release();
          pump(false);
        }
        pump(true);
      } else {
        REXLOG_CAT_WARN(rex::log::core(), "BBR: Visualiser could not decode track {}", track + 1);
      }
      if (actual) actual->Release();
      if (type) type->Release();
      if (reader) reader->Release();
      if (track + 1 == playlist.size() && !any_played) break;  // Nothing playable.
    }
    // Let the last blocks finish only if not stopped; otherwise cut off now.
    voice->Stop();
    voice->FlushSourceBuffers();
  }
  if (voice) voice->DestroyVoice();
  if (master) master->DestroyVoice();
  if (xaudio) xaudio->Release();
  if (mf) MFShutdown();
  if (SUCCEEDED(co)) CoUninitialize();
  g_player.running = false;
}

void StartPlayer() {
  StopPlayer();
  std::vector<std::wstring> playlist;
  {
    std::lock_guard<std::mutex> lock(g_player.mutex);
    playlist = g_player.playlist;
  }
  if (playlist.empty() || !g_session) return;
  g_player.stop = false;
  g_player.paused = !g_visualiser;
  g_player.running = true;
  g_player.thread = std::thread(PlayerMain, std::move(playlist));
}

std::mutex g_control_mutex;  // Serialises Start/Stop from the guest and picker threads.

void OpenPicker(HWND owner) {
  const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  std::vector<wchar_t> buffer(64 * 1024, L'\0');
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = owner;
  dialog.lpstrFilter =
      L"Music files (MP3, WAV, FLAC, WMA, AAC, M4A)\0*.mp3;*.wav;*.flac;*.wma;*.aac;*.m4a\0All files\0*.*\0";
  dialog.lpstrFile = buffer.data();
  dialog.nMaxFile = DWORD(buffer.size());
  dialog.lpstrTitle = L"Choose music for the Visualiser";
  dialog.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                 OFN_HIDEREADONLY;
  if (GetOpenFileNameW(&dialog)) {
    auto files = ParseMultiSelect(buffer.data(), buffer.size());
    std::sort(files.begin(), files.end());  // Track-numbered names play in order.
    REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser music chosen: {} file(s)", files.size());
    {
      std::lock_guard<std::mutex> lock(g_player.mutex);
      g_player.playlist = std::move(files);
    }
    std::lock_guard<std::mutex> control(g_control_mutex);
    StartPlayer();
  }
  if (owner) SetForegroundWindow(owner);
  if (SUCCEEDED(co)) CoUninitialize();
  g_picker_open = false;
}

HWND GameWindow() {
  HWND window = GetForegroundWindow();
  DWORD process = 0;
  if (window) GetWindowThreadProcessId(window, &process);
  return process == GetCurrentProcessId() ? window : nullptr;
}

}  // namespace

void SetCapture(uint32_t callback, bool enable) {
  REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser capture {:08X} {}", callback, enable ? "on" : "off");
  g_callback = enable ? callback : 0;
}
uint32_t CaptureCallback() { return g_callback; }

void NoteScreen(std::string_view screen) {
  const bool visualiser = screen == "Ingame\\Hud_Visualiser.lua";
  if (g_session || visualiser) REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser screen change: {}", screen);
  g_visualiser = visualiser;
  std::lock_guard<std::mutex> control(g_control_mutex);
  if (visualiser) {
    if (!g_session.exchange(true)) StartPlayer();  // Replays the last chosen music, if any.
    g_player.paused = false;
  } else if (g_session) {
    // Menus and the title end the visit; anything else (the pause menu) only pauses.
    if (EndsVisualiserVisit(screen)) {
      g_session = false;
      StopPlayer();
    } else {
      g_player.paused = true;
    }
  }
}
bool VisualiserActive() { return g_visualiser; }

void PollSelectMusic() {
  static bool was_down = false;
  if (!g_visualiser) {
    was_down = false;
    return;
  }
  HWND window = GameWindow();
  bool down = window && (GetAsyncKeyState('X') & 0x8000);
  for (DWORD pad = 0; pad < XUSER_MAX_COUNT && !down; ++pad) {
    XINPUT_STATE state{};
    if (XInputGetState(pad, &state) == ERROR_SUCCESS && (state.Gamepad.wButtons & XINPUT_GAMEPAD_X)) down = true;
  }
  const bool pressed = down && !was_down;
  was_down = down;
  if (!pressed || g_picker_open.exchange(true)) return;
  std::thread(OpenPicker, window).detach();
}

void RequestSelectMusic() {
  if (!g_session || g_picker_open.exchange(true)) return;
  std::thread(OpenPicker, GameWindow()).detach();
}
bool InVisualiserVisit() { return g_session; }

size_t TakePlayedChunks(float* out, size_t max_chunks) {
  std::lock_guard<std::mutex> lock(g_player.mutex);
  if (!g_player.running) return 0;
  const uint64_t available = std::min(g_player.played, g_player.written);
  const uint64_t window = uint64_t(max_chunks) * kChunkFrames;
  if (available > g_player.delivered + window) g_player.delivered = available - window;  // Skip a stall.
  const size_t n = HistoryFrames();
  size_t chunks = 0;
  while (chunks < max_chunks && g_player.delivered + kChunkFrames <= available) {
    for (uint32_t i = 0; i < kChunkFrames; ++i) {
      const size_t at = size_t((g_player.delivered + i) % n) * 2;
      out[chunks * kChunkFloats + i * 2] = g_player.history[at];
      out[chunks * kChunkFloats + i * 2 + 1] = g_player.history[at + 1];
    }
    g_player.delivered += kChunkFrames;
    ++chunks;
  }
  return chunks;
}

#else
void SetCapture(uint32_t, bool) {}
uint32_t CaptureCallback() { return 0; }
void NoteScreen(std::string_view) {}
void RequestSelectMusic() {}
bool InVisualiserVisit() { return false; }
bool VisualiserActive() { return false; }
void PollSelectMusic() {}
size_t TakePlayedChunks(float*, size_t) { return 0; }
#endif

}  // namespace bbr::music

// recomp.8: the game's XMPCaptureOutput(callback, context, enable, overlapped).
bool BBR_XmpCaptureOutput(uint32_t callback, uint32_t context, uint32_t enable) {
  (void)context;
  bbr::music::SetCapture(callback, enable != 0 && callback != 0);
  return true;  // Handled: report success to the game.
}
