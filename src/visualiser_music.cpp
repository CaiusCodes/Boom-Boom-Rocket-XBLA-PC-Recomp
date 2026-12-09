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
#else
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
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

namespace {

#if defined(_WIN32)
using MusicFile = std::wstring;
#else
using MusicFile = std::string;
#endif

std::atomic<uint32_t> g_callback{0};
std::atomic<bool> g_visualiser{false};  // Hud_Visualiser is the current screen.
std::atomic<bool> g_session{false};     // Music belongs to a Visualiser visit (incl. its pause menu).
std::atomic<bool> g_picker_open{false};
std::atomic<uint16_t> g_pad_buttons{0};  // Pad buttons the game read since the last UI frame.

struct Player {
  std::mutex mutex;
  std::vector<MusicFile> playlist;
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

}  // namespace

#if defined(_WIN32)
namespace {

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

}  // namespace

#else  // Linux
namespace {

constexpr size_t kBlocks = 6;
constexpr size_t kBlockFrames = kSampleRate / 10;  // 100 ms each.

// An external decoder process writing 48 kHz stereo float to a pipe.
class DecoderProcess {
 public:
  DecoderProcess() = default;
  DecoderProcess(const DecoderProcess&) = delete;
  DecoderProcess& operator=(const DecoderProcess&) = delete;
  ~DecoderProcess() { Stop(); }

  // False when the program is missing or could not start.
  bool Start(const std::vector<std::string>& args) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    std::vector<char*> argv;
    for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    const int error = posix_spawnp(&pid_, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (error != 0) {
      close(fds[0]);
      pid_ = -1;
      return false;
    }
    fd_ = fds[0];
    return true;
  }

  // Bytes read; 0 at the end of the stream; -1 when nothing came within timeout_ms.
  ssize_t Read(void* out, size_t bytes, int timeout_ms) {
    if (fd_ < 0) return 0;
    pollfd ready{fd_, POLLIN, 0};
    const int polled = poll(&ready, 1, timeout_ms);
    if (polled == 0 || (polled < 0 && errno == EINTR)) return -1;
    if (polled < 0) return 0;
    const ssize_t got = read(fd_, out, bytes);
    if (got < 0) return (errno == EINTR || errno == EAGAIN) ? -1 : 0;
    return got;
  }

  // After the end of the stream: the program's exit status, or -1 when it did
  // not exit normally (a signal) or was not running.
  int Finish() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
    int status = -1;
    if (pid_ > 0) {
      int raw = 0;
      if (waitpid(pid_, &raw, 0) == pid_ && WIFEXITED(raw)) status = WEXITSTATUS(raw);
      pid_ = -1;
    }
    return status;
  }

  // Closes the pipe and ends the process if it is still decoding ahead.
  void Stop() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
    if (pid_ > 0) {
      if (waitpid(pid_, nullptr, WNOHANG) == 0) {  // Still running.
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
      }
      pid_ = -1;
    }
  }

 private:
  pid_t pid_ = -1;
  int fd_ = -1;
};

// A file:// URI for GStreamer: everything but unreserved characters escaped.
std::string FileUri(const std::string& path) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string uri = "file://";
  for (const unsigned char c : path) {
    const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' ||
                       c == '-' || c == '_' || c == '.' || c == '~';
    if (plain) {
      uri += char(c);
    } else {
      uri += '%';
      uri += kHex[c >> 4];
      uri += kHex[c & 15];
    }
  }
  return uri;
}

struct Decoder {
  const char* name;
  std::vector<std::string> args;
};

// ffmpeg first, then GStreamer: both read about any music format and are on
// SteamOS and most desktop Linux systems. Each writes 48 kHz stereo float.
std::vector<Decoder> DecodersFor(const std::string& file) {
  return {
      {"ffmpeg",
       {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-i", "file:" + file, "-map", "0:a:0", "-f",
        "f32le", "-ac", "2", "-ar", "48000", "pipe:1"}},
      {"GStreamer",
       {"gst-launch-1.0", "-q", "uridecodebin", "uri=" + FileUri(file), "!", "audioconvert", "!", "audioresample",
        "!", "audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved", "!", "fdsink", "fd=1"}},
  };
}

// Decodes and plays the playlist on a loop until stopped.
void PlayerMain(std::vector<std::string> playlist) {
  // The runtime's own audio output has SDL audio running already.
  const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, int(kSampleRate)};
  SDL_AudioStream* stream =
      SDL_WasInit(SDL_INIT_AUDIO) ? SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr)
                                  : nullptr;
  if (!stream) {
    REXLOG_CAT_ERROR(rex::log::core(), "BBR: Visualiser music output could not start: {}", SDL_GetError());
  } else {
    std::vector<float> pending;
    uint64_t voice_base;
    uint64_t submitted = 0;  // Frames given to the stream.
    {
      std::lock_guard<std::mutex> lock(g_player.mutex);
      g_player.generation_base = g_player.written;
      g_player.delivered = g_player.played = g_player.written;
      voice_base = g_player.written;
    }
    bool device_paused = true;  // A device stream starts paused.
    auto pump = [&](bool flush) {
      // Queue blocks while fewer than kBlocks-1 are waiting.
      while (!g_player.stop) {
        // Paused game (pause menu): hold the song where it is.
        if (g_player.paused != device_paused) {
          device_paused = g_player.paused;
          if (device_paused) SDL_PauseAudioStreamDevice(stream); else SDL_ResumeAudioStreamDevice(stream);
        }
        if (device_paused) {
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
          continue;
        }
        const int queued_bytes = SDL_GetAudioStreamQueued(stream);
        const uint64_t queued =
            queued_bytes > 0 ? std::min<uint64_t>(uint64_t(queued_bytes) / (2 * sizeof(float)), submitted) : 0;
        {
          std::lock_guard<std::mutex> lock(g_player.mutex);
          g_player.played = voice_base + submitted - queued;
        }
        if (pending.size() < kBlockFrames * 2 && !(flush && !pending.empty())) return;
        if (queued >= (kBlocks - 1) * kBlockFrames) {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
          continue;
        }
        const size_t floats = std::min(pending.size(), kBlockFrames * 2);
        {
          std::lock_guard<std::mutex> lock(g_player.mutex);
          const size_t n = HistoryFrames();
          for (size_t i = 0; i < floats / 2; ++i) {
            const size_t at = size_t((g_player.written + i) % n) * 2;
            g_player.history[at] = pending[i * 2];
            g_player.history[at + 1] = pending[i * 2 + 1];
          }
          g_player.written += floats / 2;
        }
        SDL_PutAudioStreamData(stream, pending.data(), int(floats * sizeof(float)));
        submitted += floats / 2;
        pending.erase(pending.begin(), pending.begin() + floats);
      }
    };
    bool any_played = false;
    std::vector<char> buffer(64 * 1024);
    for (size_t track = 0; !g_player.stop && !playlist.empty(); track = (track + 1) % playlist.size()) {
      const std::string& file = playlist[track];
      bool played = false;
      std::string failures;  // Decoders that ran but gave no audio, with their exit status.
      for (const auto& decoder : DecodersFor(file)) {
        if (g_player.stop || played) break;
        DecoderProcess process;
        if (!process.Start(decoder.args)) continue;  // Not installed.
        size_t carry = 0;  // Bytes of a frame split between reads.
        while (!g_player.stop) {
          const ssize_t got = process.Read(buffer.data() + carry, buffer.size() - carry, 50);
          if (got < 0) {  // Nothing yet: keep the played count and the pause state current.
            pump(false);
            continue;
          }
          if (got == 0) break;
          if (!played) {
            REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser playing track {} ({})", track + 1, decoder.name);
            played = any_played = true;
          }
          const size_t have = carry + size_t(got);
          const size_t whole = have / (2 * sizeof(float)) * (2 * sizeof(float));
          const size_t old = pending.size();
          pending.resize(old + whole / sizeof(float));
          std::memcpy(pending.data() + old, buffer.data(), whole);
          carry = have - whole;
          std::memmove(buffer.data(), buffer.data() + whole, carry);
          pump(false);
        }
        if (!played && !g_player.stop) {
          if (!failures.empty()) failures += ", ";
          failures += std::string(decoder.name) + " exit status " + std::to_string(process.Finish());
        }
      }
      // No decoder program: WAV still plays through SDL.
      if (!played && !g_player.stop) {
        SDL_AudioSpec wav_spec{};
        Uint8* wav = nullptr;
        Uint32 wav_bytes = 0;
        Uint8* converted = nullptr;
        int converted_bytes = 0;
        if (SDL_LoadWAV(file.c_str(), &wav_spec, &wav, &wav_bytes) &&
            SDL_ConvertAudioSamples(&wav_spec, wav, int(wav_bytes), &spec, &converted, &converted_bytes)) {
          REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser playing track {} (WAV)", track + 1);
          played = any_played = true;
          const float* samples = reinterpret_cast<const float*>(converted);
          const size_t count = size_t(converted_bytes) / (2 * sizeof(float)) * 2;
          for (size_t at = 0; at < count && !g_player.stop; at += kBlockFrames * 2) {
            pending.insert(pending.end(), samples + at, samples + std::min(count, at + kBlockFrames * 2));
            pump(false);
          }
        }
        SDL_free(converted);
        SDL_free(wav);
      }
      if (played) {
        pump(true);
      } else if (!g_player.stop) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error)) {
          REXLOG_CAT_WARN(rex::log::core(), "BBR: Visualiser could not open track {}: {}", track + 1, file);
        } else if (!failures.empty()) {
          REXLOG_CAT_WARN(rex::log::core(), "BBR: Visualiser could not decode track {} ({}): {}", track + 1,
                          failures, file);
        } else {
          REXLOG_CAT_WARN(rex::log::core(),
                          "BBR: Visualiser could not decode track {}: install ffmpeg or GStreamer to play it",
                          track + 1);
        }
      }
      if (track + 1 == playlist.size() && !any_played) break;  // Nothing playable.
    }
    SDL_ClearAudioStream(stream);
    SDL_DestroyAudioStream(stream);
  }
  g_player.running = false;
}

}  // namespace
#endif

namespace {

void StartPlayer() {
  StopPlayer();
  std::vector<MusicFile> playlist;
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

}  // namespace

#if defined(_WIN32)
namespace {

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

void LaunchPicker() { std::thread(OpenPicker, GameWindow()).detach(); }

}  // namespace

#else  // Linux
namespace {

std::mutex g_ui_mutex;
std::function<void(std::function<void()>)> g_ui_thread_runner;  // Set by the app.
std::string g_last_folder;  // Where the last chosen music was (g_ui_mutex).

// The picker opens where the last music came from, else in ~/Music, else home.
std::string PickerFolder() {
  {
    std::lock_guard<std::mutex> lock(g_ui_mutex);
    if (!g_last_folder.empty()) return g_last_folder;
  }
  const char* home = std::getenv("HOME");
  if (!home || !*home) return {};
  std::error_code error;
  const auto music = std::filesystem::path(home) / "Music";
  return (std::filesystem::is_directory(music, error) ? music : std::filesystem::path(home)).string() + "/";
}

void ShowPicker();

// SDL calls this on the UI thread (portal) or on its own thread (zenity).
void SDLCALL PickerDone(void*, const char* const* files, int) {
  if (!files) {
    REXLOG_CAT_WARN(rex::log::core(), "BBR: Visualiser file picker failed: {}", SDL_GetError());
    // The desktop portal is there but did not answer: try zenity once.
    const char* driver = SDL_GetHint(SDL_HINT_FILE_DIALOG_DRIVER);
    std::function<void(std::function<void()>)> runner;
    {
      std::lock_guard<std::mutex> lock(g_ui_mutex);
      runner = g_ui_thread_runner;
    }
    if ((!driver || !*driver) && runner && SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "zenity")) {
      runner(ShowPicker);
      return;
    }
    g_picker_open = false;
    return;
  }
  std::vector<MusicFile> chosen;
  for (auto file = files; *file; ++file) chosen.emplace_back(*file);
  if (chosen.empty()) {  // Cancelled.
    g_picker_open = false;
    return;
  }
  std::sort(chosen.begin(), chosen.end());  // Track-numbered names play in order.
  {
    std::lock_guard<std::mutex> lock(g_ui_mutex);
    g_last_folder = std::filesystem::path(chosen.front()).parent_path().string() + "/";
  }
  REXLOG_CAT_INFO(rex::log::core(), "BBR: Visualiser music chosen: {} file(s)", chosen.size());
  // Starting the player waits for the old one to end: not on the UI thread.
  std::thread([chosen = std::move(chosen)]() mutable {
    {
      std::lock_guard<std::mutex> lock(g_player.mutex);
      g_player.playlist = std::move(chosen);
    }
    {
      std::lock_guard<std::mutex> control(g_control_mutex);
      StartPlayer();
    }
    g_picker_open = false;
  }).detach();
}

// UI thread: SDL's file dialog, as a modal child of the game window.
void ShowPicker() {
  SDL_Window* window = nullptr;
  int count = 0;
  if (SDL_Window** windows = SDL_GetWindows(&count)) {
    if (count > 0) window = windows[0];
    SDL_free(windows);
  }
  static const SDL_DialogFileFilter kFilters[] = {
      {"Music files", "mp3;flac;ogg;oga;opus;wav;m4a;aac;wma"},
      {"All files", "*"},
  };
  const std::string folder = PickerFolder();
  SDL_ShowOpenFileDialog(PickerDone, nullptr, window, kFilters, int(std::size(kFilters)),
                         folder.empty() ? nullptr : folder.c_str(), true);
}

void LaunchPicker() {
  std::function<void(std::function<void()>)> runner;
  {
    std::lock_guard<std::mutex> lock(g_ui_mutex);
    runner = g_ui_thread_runner;
  }
  if (!runner) {
    g_picker_open = false;
    return;
  }
  runner(ShowPicker);
}

}  // namespace

void SetUiThreadRunner(std::function<void(std::function<void()>)> runner) {
  std::lock_guard<std::mutex> lock(g_ui_mutex);
  g_ui_thread_runner = std::move(runner);
}
#endif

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

void NotePadButtons(uint16_t buttons) { g_pad_buttons.fetch_or(buttons); }

#if defined(_WIN32)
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
  LaunchPicker();
}
#else
// X as the game read it on any pad: keyboard X, a controller's X, or a test press.
void PollSelectMusic() {
  static bool was_down = false;
  const bool down = (g_pad_buttons.exchange(0) & 0x4000) != 0;  // X_INPUT_GAMEPAD_X
  if (!g_visualiser) {
    was_down = false;
    return;
  }
  const bool pressed = down && !was_down;
  was_down = down;
  if (!pressed || g_picker_open.exchange(true)) return;
  LaunchPicker();
}
#endif

void RequestSelectMusic() {
  if (!g_session || g_picker_open.exchange(true)) return;
  LaunchPicker();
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

}  // namespace bbr::music

// recomp.8: the game's XMPCaptureOutput(callback, context, enable, overlapped).
bool BBR_XmpCaptureOutput(uint32_t callback, uint32_t context, uint32_t enable) {
  (void)context;
  bbr::music::SetCapture(callback, enable != 0 && callback != 0);
  return true;  // Handled: report success to the game.
}
