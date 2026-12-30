#pragma once
// Graphics rows in the game's Settings screen (PC rows 4-10) and the low-end
// defaults. Pure data and functions, so the mapping from a row choice to a
// runtime setting can be tested without the runtime. The generated Settings
// hook (patches/generated.json, recomp.2) asks for titles, choices and the
// current choice through the BBR_PcRow* functions in main.cpp.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace bbr {

// bbr_render_scale: 1-3, that multiple of the game's 1280x720 frame, or 0.75
// (960x540, for weak graphics chips; Plume only, 1x with Classic). Anything
// else, including 0 (the old Auto choice), is treated as the 1x default.
inline constexpr double kRenderScaleDefault = 1.0;
inline constexpr double kRenderScaleMin = 0.75;
inline constexpr double kRenderScaleMax = 3.0;

inline double NormalizeRenderScale(double preference, bool plume) {
  if (preference == kRenderScaleMin && plume) return preference;
  return preference == 1.0 || preference == 2.0 || preference == 3.0 ? preference
                                                                      : kRenderScaleDefault;
}

// The SDK's resolution_scale, whole multiples only, for a render scale. The
// Plume renderer reads 0.75 from bbr_render_scale itself.
inline int32_t SdkResolutionScale(double render_scale) {
  return render_scale < 1.0 ? 1 : int32_t(render_scale);
}

// Not std::strtod: that follows the locale's decimal separator.
inline bool TryParseNumber(std::string_view text, double& out) {
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
  return !text.empty() && error == std::errc() && end == text.data() + text.size();
}

inline double ParseNumber(std::string_view text, double fallback) {
  double value = 0;
  return TryParseNumber(text, value) ? value : fallback;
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
inline constexpr uint32_t kOn = 0xDD;   // The game's own "On".
inline constexpr uint32_t kRenderScale = 0x16E;
inline constexpr uint32_t kAuto = 0x16F;  // Old Render Scale Auto label; unused.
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
// 0x182 (old 4:3 Native label) is unused but kept in PcStrings.txt so later
// IDs do not move. 0x185 is IDS_PCGRAPH.
inline constexpr uint32_t kAspect21x9 = 0x183;
inline constexpr uint32_t kAspect32x9 = 0x184;
inline constexpr uint32_t kRunSetup = 0x186;
inline constexpr uint32_t kCheckUpdates = 0x187;
inline constexpr uint32_t kSelectMusic = 0x188;  // Visualiser pause menu.
// Frame Rate. 60/120/240 FPS and Unlimited are the old IDS_PC_FRAME_* lines
// from the first Settings prototype (144/165 stay unused); the title, Display,
// 90 and 180 come after the Player Name strings.
inline constexpr uint32_t kFrameUnlimited = 0x127;
inline constexpr uint32_t kFrame60 = 0x128;
inline constexpr uint32_t kFrame120 = 0x129;
inline constexpr uint32_t kFrame144 = 0x12A;
inline constexpr uint32_t kFrame165 = 0x12B;
inline constexpr uint32_t kFrame240 = 0x12C;
inline constexpr uint32_t kFrameRate = 0x1DE;
inline constexpr uint32_t kFrameMonitor = 0x1DF;  // "Display (<Hz>)", set at startup
inline constexpr uint32_t kFrame90 = 0x1E0;
inline constexpr uint32_t kFrame180 = 0x1E1;
// Low Effects (after the Frame Rate labels). The help line is in the string
// table for a help area; the Graphics page has none yet.
inline constexpr uint32_t kLowEffects = 0x1E2;
inline constexpr uint32_t kLowEffectsHelp = 0x1E3;
inline constexpr uint32_t k075x = 0x1E4;  // Render Scale, below 1x (Plume)
}  // namespace text

struct GraphicsChoice {
  uint32_t text_id;   // Shown after the row title.
  const char* value;  // Written to the setting.
};

struct GraphicsRow {
  const char* setting;
  uint32_t title_id;
  uint32_t count;
  std::array<GraphicsChoice, 7> choices;
  uint32_t default_choice = 0;  // Also shown for any value the row does not list.
};

// PC rows 4-10, in Settings order.
inline constexpr uint32_t kFirstGraphicsRow = 4;
inline constexpr std::array<GraphicsRow, 7> kGraphicsRows{{
    // frame_rate_limit (SDK, guest vblank clock): the game draws one frame
    // per guest vblank, so this is its frame rate. 60 is the Xbox 360's rate
    // and the default; -1 follows the display's refresh, 0 is unlimited. With
    // VSync on, unlimited and rates above the display's refresh turn VSync off
    // while chosen, so the game reaches them (SDK vsync_off_above_display).
    {"frame_rate_limit", text::kFrameRate, 7,
     {{{text::kFrame60, "60"},
       {text::kFrame90, "90"},
       {text::kFrame120, "120"},
       {text::kFrame180, "180"},
       {text::kFrame240, "240"},
       {text::kFrameMonitor, "-1"},
       {text::kFrameUnlimited, "0"}}}},
    {"bbr_render_scale", text::kRenderScale, 3,
     {{{text::k1x, "1"}, {text::k2x, "2"}, {text::k3x, "3"}}}},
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
    {"bbr_aspect_ratio", text::kAspectRatio, 4,
     {{{text::kAspect16x9, "16:9"},
       {text::kAspect4x3, "4:3"},
       {text::kAspect21x9, "21:9"},
       {text::kAspect32x9, "32:9"}}}},
    // bbr_low_effects: Plume only (native_gpu/native_low_effects.h); the row is
    // not shown with Classic (GraphicsRowShown).
    {"bbr_low_effects", text::kLowEffects, 2,
     {{{text::kOff, "false"}, {text::kOn, "true"}}}},
}};

// Render Scale with Plume, which can also draw below 1x.
inline constexpr GraphicsRow kPlumeRenderScaleRow{
    "bbr_render_scale", text::kRenderScale, 4,
    {{{text::k075x, "0.75"}, {text::k1x, "1"}, {text::k2x, "2"}, {text::k3x, "3"}}}, 1};
inline constexpr uint32_t kRenderScaleRow = 5;

// Low Effects is PC row 10, Reset Display Settings row 11.
inline constexpr uint32_t kLowEffectsRow = 10;
inline constexpr uint32_t kGraphicsResetRow = 11;

// Whether a Graphics page row is shown: Low Effects only with Plume.
inline bool GraphicsRowShown(uint32_t pc_row, bool plume) {
  return pc_row != kLowEffectsRow || plume;
}

// Frame Rate's Display label for a refresh rate in Hz ("Display" if unknown).
inline std::string DisplayChoiceText(uint32_t hz) {
  return hz > 1 && hz < 1000 ? "Display (" + std::to_string(hz) + ")" : "Display";
}

// Row 4-10 → table entry for the renderer in use, or nullptr.
inline const GraphicsRow* GraphicsRowFor(uint32_t pc_row, bool plume) {
  if (pc_row == kRenderScaleRow && plume) return &kPlumeRenderScaleRow;
  if (pc_row < kFirstGraphicsRow || pc_row >= kFirstGraphicsRow + kGraphicsRows.size()) {
    return nullptr;
  }
  return &kGraphicsRows[pc_row - kFirstGraphicsRow];
}

// Index of a saved value; numbers compare by value ("4" == "4.000000").
inline uint32_t ChoiceIndex(const GraphicsRow& row, std::string_view value) {
  double number = 0;
  const bool numeric = TryParseNumber(value, number);
  for (uint32_t i = 0; i < row.count; ++i) {
    double choice = 0;
    if (numeric ? TryParseNumber(row.choices[i].value, choice) && choice == number
                : value == row.choices[i].value) {
      return i;
    }
  }
  return row.default_choice;
}

// Vertical position (640x480 menu space) of row `row` on the Graphics page
// (Help & Options > Graphics): Display Mode, Resolution, VSync, Show FPS, the
// seven rows above, then Reset Display Settings. The game's own Settings
// spacing is 30; the Graphics page packs its rows closer so the last still
// ends above the button hints: eleven rows (Classic, no Low Effects row) at
// 116 + 28 per row, twelve at 106 + 27 per row. A row that isn't shown
// leaves no gap. These numbers live here rather than in the generated patch
// so they can be tuned after an in-game check without new patch hashes.
inline constexpr uint32_t kSettingsRowCount = 12;
inline constexpr float kSettingsFirstRowY = 116.f;
inline constexpr float kSettingsRowSpacing = 30.f;  // Settings page (native step)
inline constexpr float kGraphicsRowSpacing = 28.f;
inline constexpr float kGraphicsFirstRowYAll = 106.f;
inline constexpr float kGraphicsRowSpacingAll = 27.f;
inline float SettingsRowY(uint32_t row, bool plume = true) {
  row = std::min(row, kSettingsRowCount - 1);
  if (plume) return kGraphicsFirstRowYAll + kGraphicsRowSpacingAll * float(row);
  if (row > kLowEffectsRow) --row;
  return kSettingsFirstRowY + kGraphicsRowSpacing * float(row);
}

// The Settings page's PC rows: Run Setup sits one row below the game's own
// Help row (the last native row); help_y is that row's position.
inline constexpr float kRunSetupFallbackY = kSettingsFirstRowY + 4 * kSettingsRowSpacing;
inline float RunSetupRowY(float help_y) {
  return help_y > 0.f && help_y < 400.f ? help_y + kSettingsRowSpacing : kRunSetupFallbackY;
}
// Check for Updates sits one row below Run Setup.
inline float CheckUpdatesRowY(float help_y) { return RunSetupRowY(help_y) + kSettingsRowSpacing; }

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
inline constexpr std::array<GraphicsDefault, 10> kGraphicsDefaults{{
    {"frame_rate_limit", "60"},
    {"bbr_render_scale", "1"},
    {"present_effect", "bilinear"},
    {"swap_post_effect", "none"},
    {"anisotropic_override", "-1"},
    {"present_dither", "false"},
    {"present_cas_additional_sharpness", "0"},
    {"present_fsr_sharpness_reduction", "0.2"},
    {"bbr_aspect_ratio", "16:9"},
    {"bbr_low_effects", "false"},
}};

}  // namespace bbr
