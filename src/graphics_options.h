#pragma once
// Graphics rows in the game's Settings screen (PC rows 4-8) and the low-end
// defaults. Pure data and functions, so the mapping from a row choice to a
// runtime setting can be tested without the runtime. The generated Settings
// hook (patches/generated.json, recomp.2) asks for titles, choices and the
// current choice through the BBR_PcRow* functions in main.cpp.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>

namespace bbr {

// bbr_render_scale: 0 follows the Resolution row (the original behaviour:
// 720p 1x, 1080p/1440p 2x, 4K 3x); 1-3 force that multiple of 1280x720.
inline constexpr int32_t kRenderScaleAuto = 0;
inline constexpr int32_t kRenderScaleDefault = 1;
inline constexpr int32_t kRenderScaleMax = 3;

// The scale the Resolution row used to pick for each output height.
inline int32_t AutoRenderScaleForHeight(int32_t height) {
  if (height >= 2160) return 3;
  if (height >= 1080) return 2;
  return 1;
}

inline int32_t NormalizeRenderScale(int32_t preference) {
  return preference >= kRenderScaleAuto && preference <= kRenderScaleMax ? preference
                                                                          : kRenderScaleDefault;
}

// resolution_scale to use for a preference and the Resolution row's own scale.
inline int32_t EffectiveRenderScale(int32_t preference, int32_t automatic_scale) {
  preference = NormalizeRenderScale(preference);
  if (preference != kRenderScaleAuto) return preference;
  return std::clamp(automatic_scale, 1, kRenderScaleMax);
}

inline bool TryParseInt(std::string_view text, int32_t& out) {
  const std::string copy(text);
  char* end = nullptr;
  const long value = std::strtol(copy.c_str(), &end, 10);
  if (copy.empty() || end == copy.c_str() || *end != '\0') return false;
  out = int32_t(value);
  return true;
}

inline int32_t ParseInt(std::string_view text, int32_t fallback) {
  int32_t value = 0;
  return TryParseInt(text, value) ? value : fallback;
}

// Native string IDs. PC labels are appended to the game's language files in
// setup/PcStrings.txt order, starting at 0x11D (IDS_PC_DISPLAY_MODE), so an
// ID is 0x11D + its line number. Never reorder or remove lines.
namespace text {
inline constexpr uint32_t kOff = 0x4A;  // The game's own "Off".
inline constexpr uint32_t kRenderScale = 0x16E;
inline constexpr uint32_t kAuto = 0x16F;
inline constexpr uint32_t k1x = 0x170;
inline constexpr uint32_t k2x = 0x171;
inline constexpr uint32_t k3x = 0x172;
inline constexpr uint32_t kUpscaling = 0x173;
inline constexpr uint32_t kBilinear = 0x174;
inline constexpr uint32_t kFsr = 0x175;
inline constexpr uint32_t kCas = 0x176;
inline constexpr uint32_t kAntiAliasing = 0x177;
inline constexpr uint32_t kFxaa = 0x178;
inline constexpr uint32_t kFxaaHigh = 0x179;
inline constexpr uint32_t kTextureFilter = 0x17A;
inline constexpr uint32_t kDefault = 0x17B;
inline constexpr uint32_t k4x = 0x17C;
inline constexpr uint32_t k8x = 0x17D;
inline constexpr uint32_t k16x = 0x17E;
inline constexpr uint32_t kAspectRatio = 0x17F;
inline constexpr uint32_t kAspect16x9 = 0x180;
inline constexpr uint32_t kAspect4x3 = 0x181;
// 0x182-0x184 (old 4:3 Native, 21:9 and 32:9 labels) are unused but kept in
// PcStrings.txt so later IDs do not move. 0x185 is IDS_PCGRAPH.
inline constexpr uint32_t kRunSetup = 0x186;
}  // namespace text

struct GraphicsChoice {
  uint32_t text_id;   // Shown after the row title.
  const char* value;  // Written to the setting.
};

struct GraphicsRow {
  const char* setting;
  uint32_t title_id;
  uint32_t count;
  std::array<GraphicsChoice, 5> choices;
};

// PC rows 4-8, in Settings order. Choice 0 is the low-end default and is
// shown for any value the row does not list.
inline constexpr uint32_t kFirstGraphicsRow = 4;
inline constexpr std::array<GraphicsRow, 5> kGraphicsRows{{
    {"bbr_render_scale", text::kRenderScale, 4,
     {{{text::k1x, "1"}, {text::k2x, "2"}, {text::k3x, "3"}, {text::kAuto, "0"}}}},
    {"present_effect", text::kUpscaling, 3,
     {{{text::kBilinear, "bilinear"}, {text::kFsr, "fsr"}, {text::kCas, "cas"}}}},
    {"swap_post_effect", text::kAntiAliasing, 3,
     {{{text::kOff, "none"}, {text::kFxaa, "fxaa"}, {text::kFxaaHigh, "fxaa_extreme"}}}},
    {"anisotropic_override", text::kTextureFilter, 5,
     {{{text::kDefault, "-1"},
       {text::k2x, "2"},
       {text::k4x, "3"},
       {text::k8x, "4"},
       {text::k16x, "5"}}}},
    {"bbr_aspect_ratio", text::kAspectRatio, 2,
     {{{text::kAspect16x9, "16:9"}, {text::kAspect4x3, "4:3"}}}},
}};

// Row 4-8 → table entry, or nullptr.
inline const GraphicsRow* GraphicsRowFor(uint32_t pc_row) {
  if (pc_row < kFirstGraphicsRow || pc_row >= kFirstGraphicsRow + kGraphicsRows.size()) {
    return nullptr;
  }
  return &kGraphicsRows[pc_row - kFirstGraphicsRow];
}

// Index of a saved value; numbers compare by value ("4" == "04").
inline uint32_t ChoiceIndex(const GraphicsRow& row, std::string_view value) {
  int32_t number = 0;
  const bool numeric = TryParseInt(value, number);
  for (uint32_t i = 0; i < row.count; ++i) {
    int32_t choice = 0;
    if (numeric ? TryParseInt(row.choices[i].value, choice) && choice == number
                : value == row.choices[i].value) {
      return i;
    }
  }
  return 0;
}

// Vertical position (640x480 menu space) of row `row` on the Graphics page
// (Help & Options > Graphics): Display Mode, Resolution, VSync, Show FPS, the
// five rows above, then Reset Display Settings. It uses the game's own
// Settings spacing (116 + 30 per row), so ten rows end near y 412. These
// numbers live here rather than in the generated patch so they can be tuned
// after an in-game check without new patch hashes.
inline constexpr uint32_t kSettingsRowCount = 10;
inline constexpr float kSettingsFirstRowY = 116.f;
inline constexpr float kSettingsRowSpacing = 30.f;
inline float SettingsRowY(uint32_t row) {
  return kSettingsFirstRowY + kSettingsRowSpacing * float(std::min(row, kSettingsRowCount - 1));
}

// The Settings page's one PC row, Run Setup, sits one row below the game's own
// Help row (the last native row); help_y is that row's position.
inline constexpr float kRunSetupFallbackY = kSettingsFirstRowY + 4 * kSettingsRowSpacing;
inline float RunSetupRowY(float help_y) {
  return help_y > 0.f && help_y < 400.f ? help_y + kSettingsRowSpacing : kRunSetupFallbackY;
}

// The Graphics page reuses the game's Settings script: the Help & Options menu
// opens this name, which the loader redirects to "Options\Options.lua".
inline constexpr std::string_view kGraphicsScreenScript = "Options\\Graphics.lua";
// Its title: the Settings script's "IDS_OPTIONS" constant is swapped for this
// same-length key (setup/PcStrings.txt) while the page loads.
inline constexpr std::string_view kSettingsTitleKey = "IDS_OPTIONS";
inline constexpr std::string_view kGraphicsTitleKey = "IDS_PCGRAPH";
static_assert(kSettingsTitleKey.size() == kGraphicsTitleKey.size());

// Replaces every whole occurrence of `from` in a bytecode chunk with the
// same-length `to`. Returns how many were replaced. (A key split across two
// 512-byte reads is left alone; the result is logged.)
inline uint32_t ReplaceSameLength(std::span<uint8_t> chunk, std::string_view from,
                                  std::string_view to) {
  if (from.empty() || from.size() != to.size() || chunk.size() < from.size()) return 0;
  uint32_t replaced = 0;
  for (size_t i = 0; i + from.size() <= chunk.size();) {
    if (std::equal(from.begin(), from.end(), chunk.begin() + i,
                   [](char a, uint8_t b) { return uint8_t(a) == b; })) {
      std::copy(to.begin(), to.end(), chunk.begin() + i);
      ++replaced;
      i += from.size();
    } else {
      ++i;
    }
  }
  return replaced;
}

// Low-end defaults, used by Reset Display Settings. Values are the runtime
// setting strings.
struct GraphicsDefault {
  const char* name;
  const char* value;
};
inline constexpr std::array<GraphicsDefault, 8> kGraphicsDefaults{{
    {"bbr_render_scale", "1"},
    {"present_effect", "bilinear"},
    {"swap_post_effect", "none"},
    {"anisotropic_override", "-1"},
    {"present_dither", "false"},
    {"present_cas_additional_sharpness", "0"},
    {"present_fsr_sharpness_reduction", "0.2"},
    {"bbr_aspect_ratio", "16:9"},
}};

}  // namespace bbr
