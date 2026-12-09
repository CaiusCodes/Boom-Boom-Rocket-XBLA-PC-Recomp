#pragma once
// Test-only input pipe for driving the game without hands on the machine (used
// for the Steam Deck tests over SSH). Off unless bbr_test_input_file names a
// text file. The game reads new lines from it while it runs; each line is one
// word:
//   A B X Y START BACK UP DOWN LEFT RIGHT LB RB LT RT  a pad press (held ~100 ms,
//                                                     then a gap)
//   WAIT                                              one press-length pause
//   CAPTURE=<name>  the presenter's guest output -> <exe dir>/screenshots/<name>.bmp
//   CVAR=<name>=<value>  change a setting mid-run
//   MARK=<text>     a log line, to line up a test with the log
// Lines are read once, so appending lines drives the game step by step. Presses
// go in through the input system as a second pad-one driver (merged with the
// keyboard and any controller), so they work without window focus.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/input/input_driver.h>
#include <rex/logging.h>
#include <rex/ui/presenter.h>

namespace bbr::test_input {

// Saves a presenter capture as a 24-bit BMP. Returns false when there is no
// guest output yet.
inline bool SaveCapture(rex::ui::Presenter* presenter, const std::filesystem::path& path) {
  rex::ui::RawImage image;
  if (!presenter || !presenter->CaptureGuestOutput(image) || !image.width || !image.height) return false;
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  FILE* f = std::fopen(path.string().c_str(), "wb");
  if (!f) return false;
  const uint32_t w = image.width, h = image.height, line = (w * 3 + 3) & ~3u, size = line * h;
  uint8_t header[54] = {'B', 'M'};
  auto put = [&](int at, uint32_t v) { std::memcpy(header + at, &v, 4); };
  put(2, 54 + size);
  put(10, 54);
  put(14, 40);
  put(18, w);
  put(22, uint32_t(-int32_t(h)));  // Top-down rows.
  header[26] = 1;
  header[28] = 24;
  put(34, size);
  std::fwrite(header, 1, sizeof(header), f);
  std::vector<uint8_t> out(line, 0);
  for (uint32_t y = 0; y < h; ++y) {
    const uint8_t* src = image.data.data() + size_t(y) * image.stride;  // R8 G8 B8 X8
    for (uint32_t x = 0; x < w; ++x) {
      out[x * 3 + 0] = src[x * 4 + 2];
      out[x * 3 + 1] = src[x * 4 + 1];
      out[x * 3 + 2] = src[x * 4 + 0];
    }
    std::fwrite(out.data(), 1, line, f);
  }
  std::fclose(f);
  return true;
}

class Driver final : public rex::input::InputDriver {
 public:
  using X_STATUS = rex::X_STATUS;
  using X_RESULT = rex::X_RESULT;
  using Clock = std::chrono::steady_clock;
  // `capture` saves a screenshot by name (called on the polling thread).
  Driver(std::string path, std::function<void(const std::string&)> capture)
      : InputDriver(nullptr, 0), path_(std::move(path)), capture_(std::move(capture)) {}
  X_STATUS Setup() override { return X_STATUS_SUCCESS; }
  X_RESULT GetCapabilities(uint32_t user, uint32_t, rex::input::X_INPUT_CAPABILITIES* out) override {
    if (user != 0) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (out) {
      *out = {};
      out->type = 1;
      out->sub_type = 1;
      out->gamepad.buttons = 0xF3FF;
      out->gamepad.left_trigger = out->gamepad.right_trigger = 255;
    }
    return X_ERROR_SUCCESS;
  }
  X_RESULT GetState(uint32_t user, rex::input::X_INPUT_STATE* out) override {
    if (user != 0) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard lock(mutex_);
    Update();
    if (out) {
      *out = {};
      out->packet_number = packet_;
      if (holding_) {
        out->gamepad.buttons = current_.buttons;
        out->gamepad.left_trigger = current_.left_trigger;
        out->gamepad.right_trigger = current_.right_trigger;
      }
    }
    return X_ERROR_SUCCESS;
  }
  X_RESULT SetState(uint32_t user, rex::input::X_INPUT_VIBRATION*) override {
    return user == 0 ? X_ERROR_SUCCESS : X_ERROR_DEVICE_NOT_CONNECTED;
  }
  X_RESULT GetKeystroke(uint32_t user, uint32_t, rex::input::X_INPUT_KEYSTROKE* out) override {
    if (user != 0 && user != 255) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard lock(mutex_);
    Update();
    if (keystrokes_.empty()) return X_ERROR_EMPTY;
    const auto [key, down] = keystrokes_.front();
    keystrokes_.pop_front();
    if (out) {
      *out = {};
      out->virtual_key = key;
      out->user_index = 0;
      out->flags = down ? rex::input::X_INPUT_KEYSTROKE_KEYDOWN : rex::input::X_INPUT_KEYSTROKE_KEYUP;
    }
    return X_ERROR_SUCCESS;
  }

 private:
  struct Press {
    uint16_t buttons = 0;
    uint8_t left_trigger = 0, right_trigger = 0;
    uint16_t key = 0;  // VK_PAD_* for keystrokes; 0 for a pause
  };
  static constexpr auto kHold = std::chrono::milliseconds(100);
  static constexpr auto kGap = std::chrono::milliseconds(150);

  void Update() {
    const auto now = Clock::now();
    if (now - last_read_ >= std::chrono::milliseconds(100)) {
      last_read_ = now;
      ReadNewLines();
    }
    if (holding_ && now >= phase_end_) {
      holding_ = false;
      ++packet_;
      if (current_.key) keystrokes_.push_back({current_.key, false});
      phase_end_ = now + kGap;
    }
    if (!holding_ && now >= phase_end_ && !queue_.empty()) {
      current_ = queue_.front();
      queue_.pop_front();
      holding_ = true;
      ++packet_;
      if (current_.key) keystrokes_.push_back({current_.key, true});
      phase_end_ = now + kHold;
    }
  }

  void ReadNewLines() {
    FILE* f = std::fopen(path_.c_str(), "rb");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::string text;
    if (size > 0 && uint64_t(size) > read_position_) {
      text.resize(size_t(uint64_t(size) - read_position_));
      std::fseek(f, long(read_position_), SEEK_SET);
      text.resize(std::fread(text.data(), 1, text.size(), f));
    }
    std::fclose(f);
    const size_t last_newline = text.rfind('\n');
    if (last_newline == std::string::npos) return;  // Complete lines only.
    text.resize(last_newline + 1);
    read_position_ += text.size();
    for (size_t start = 0; start < text.size();) {
      const size_t end = text.find('\n', start);
      std::string word = text.substr(start, end - start);
      start = end + 1;
      while (!word.empty() && (word.back() == '\r' || word.back() == ' ')) word.pop_back();
      if (word.empty()) continue;
      Handle(word);
    }
  }

  void Handle(const std::string& word) {
    REXLOG_INFO("BBR test input: {}", word);
    if (word.rfind("CAPTURE=", 0) == 0) {
      if (capture_) capture_(word.substr(8));
      return;
    }
    if (word.rfind("CVAR=", 0) == 0) {
      const size_t eq = word.find('=', 5);
      if (eq != std::string::npos) rex::cvar::SetFlagByName(word.substr(5, eq - 5), word.substr(eq + 1));
      return;
    }
    if (word.rfind("MARK=", 0) == 0) return;  // Logged above.
    struct Name {
      const char* word;
      uint16_t buttons, key;
    };
    static constexpr Name kNames[] = {
        {"UP", 0x0001, 0x5810},    {"DOWN", 0x0002, 0x5811}, {"LEFT", 0x0004, 0x5812},
        {"RIGHT", 0x0008, 0x5813}, {"START", 0x0010, 0x5814}, {"BACK", 0x0020, 0x5815},
        {"LB", 0x0100, 0x5805},    {"RB", 0x0200, 0x5804},   {"A", 0x1000, 0x5800},
        {"B", 0x2000, 0x5801},     {"X", 0x4000, 0x5802},    {"Y", 0x8000, 0x5803},
    };
    Press press;
    if (word == "LT") {
      press.left_trigger = 255;
      press.key = 0x5806;
    } else if (word == "RT") {
      press.right_trigger = 255;
      press.key = 0x5807;
    } else if (word != "WAIT") {
      const auto* name = std::find_if(std::begin(kNames), std::end(kNames),
                                      [&](const Name& n) { return word == n.word; });
      if (name == std::end(kNames)) {
        REXLOG_WARN("BBR test input: unknown word {}", word);
        return;
      }
      press.buttons = name->buttons;
      press.key = name->key;
    }
    queue_.push_back(press);
  }

  std::string path_;
  std::function<void(const std::string&)> capture_;
  std::mutex mutex_;
  std::deque<Press> queue_;
  std::deque<std::pair<uint16_t, bool>> keystrokes_;
  Press current_;
  bool holding_ = false;
  Clock::time_point phase_end_{};
  Clock::time_point last_read_{};
  uint64_t read_position_ = 0;
  uint32_t packet_ = 1;
};

}  // namespace bbr::test_input
