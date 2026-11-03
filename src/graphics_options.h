#pragma once
// Graphics option tables for the in-game Graphics menu. Pure data and
// functions, so the mapping from menu choices to runtime settings can be
// tested without the runtime.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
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

inline int32_t ParseInt(std::string_view text, int32_t fallback) {
  const std::string copy(text);
  char* end = nullptr;
  const long value = std::strtol(copy.c_str(), &end, 10);
  return end != copy.c_str() && *end == '\0' ? int32_t(value) : fallback;
}

inline double ParseDouble(std::string_view text, double fallback) {
  const std::string copy(text);
  char* end = nullptr;
  const double value = std::strtod(copy.c_str(), &end);
  return end != copy.c_str() && value == value ? value : fallback;
}

// A choice shown in the menu and the setting value it writes.
struct GraphicsChoice {
  const char* value;
  const char* label;
};

// present_effect: how the rendered picture is scaled to the window.
inline constexpr std::array<GraphicsChoice, 3> kUpscaleChoices{{
    {"bilinear", "Bilinear (fastest)"},
    {"cas", "AMD FidelityFX CAS (sharpen)"},
    {"fsr", "AMD FidelityFX FSR 1 (upscale + sharpen)"},
}};

// swap_post_effect: post-process anti-aliasing on the game's frame.
inline constexpr std::array<GraphicsChoice, 3> kAntiAliasingChoices{{
    {"none", "Off"},
    {"fxaa", "FXAA"},
    {"fxaa_extreme", "FXAA (high quality)"},
}};

// anisotropic_override: -1 keeps whatever the game asks for.
inline constexpr std::array<GraphicsChoice, 5> kTextureFilterChoices{{
    {"-1", "Game default"},
    {"2", "Anisotropic 2x"},
    {"3", "Anisotropic 4x"},
    {"4", "Anisotropic 8x"},
    {"5", "Anisotropic 16x"},
}};

inline constexpr std::array<GraphicsChoice, 4> kRenderScaleChoices{{
    {"0", "Auto (follow Resolution)"},
    {"1", "1x (1280x720)"},
    {"2", "2x (2560x1440)"},
    {"3", "3x (3840x2160)"},
}};

inline constexpr std::array<GraphicsChoice, 4> kAspectChoices{{
    {"16:9", "16:9 (original)"},
    {"4:3", "4:3"},
    {"21:9", "21:9 (experimental)"},
    {"32:9", "32:9 (experimental)"},
}};

inline constexpr std::array<GraphicsChoice, 2> kAspectMethodChoices{{
    {"crop", "Crop the 16:9 picture"},
    {"native", "Ask the game for 4:3"},
}};

// Index of a saved value in a choice table; the first entry when unknown.
template <size_t N>
inline size_t ChoiceIndex(const std::array<GraphicsChoice, N>& choices, std::string_view value) {
  for (size_t i = 0; i < N; ++i) {
    if (value == choices[i].value) return i;
  }
  return 0;
}

// Integer-valued tables (texture filtering) also accept equivalent spellings.
template <size_t N>
inline size_t IntChoiceIndex(const std::array<GraphicsChoice, N>& choices, std::string_view value,
                             int32_t fallback) {
  const int32_t parsed = ParseInt(value, fallback);
  for (size_t i = 0; i < N; ++i) {
    if (ParseInt(choices[i].value, fallback - 1) == parsed) return i;
  }
  for (size_t i = 0; i < N; ++i) {
    if (ParseInt(choices[i].value, fallback - 1) == fallback) return i;
  }
  return 0;
}

// Sharpness shown as 0-100 %. CAS adds sharpness (0..1); FSR's RCAS takes a
// reduction in stops (0 is sharpest, 2 is softest).
inline float CasSharpnessToPercent(double additional) {
  return float(std::clamp(additional, 0.0, 1.0) * 100.0);
}
inline double PercentToCasSharpness(float percent) {
  return std::clamp(double(percent), 0.0, 100.0) / 100.0;
}
inline float FsrReductionToPercent(double reduction) {
  return float((1.0 - std::clamp(reduction, 0.0, 2.0) / 2.0) * 100.0);
}
inline double PercentToFsrReduction(float percent) {
  return (1.0 - std::clamp(double(percent), 0.0, 100.0) / 100.0) * 2.0;
}

// Low-end defaults, also used by Reset Display Settings and the menu's
// Defaults button. Values are the runtime setting strings.
struct GraphicsDefault {
  const char* name;
  const char* value;
};
inline constexpr std::array<GraphicsDefault, 7> kGraphicsDefaults{{
    {"bbr_render_scale", "1"},
    {"present_effect", "bilinear"},
    {"swap_post_effect", "none"},
    {"anisotropic_override", "-1"},
    {"present_dither", "false"},
    {"present_cas_additional_sharpness", "0"},
    {"present_fsr_sharpness_reduction", "0.2"},
}};

}  // namespace bbr
