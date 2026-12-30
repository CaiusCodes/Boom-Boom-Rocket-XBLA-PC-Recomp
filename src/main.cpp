// boom_boom_rocket - ReXGlue Recompiled Project

#include "generated/default/boom_boom_rocket_init.h"

#include "boom_boom_rocket_app.h"
#include "profile_welcome.h"
#include "native_help.h"
#include "timing_calibration.h"
#include "rocket_labels.h"

REXCVAR_DEFINE_INT32(bbr_rocket_labels, -1, "BBR/Gameplay",
                    "Player 1 rocket labels: -1 automatic, 0 none, 1 arrows, 2 ABXY");
REXCVAR_DEFINE_INT32(bbr_player_two_rocket_labels, -1, "BBR/Gameplay",
                    "Player 2 rocket labels: -1 automatic, 0 none, 1 arrows, 2 ABXY");
int32_t BBR_GetRocketLabels(uint32_t slot) {
  const auto text=rex::cvar::GetFlagByName(slot==1?"bbr_player_two_rocket_labels":"bbr_rocket_labels");
  char* end=nullptr;
  const long value=std::strtol(text.c_str(),&end,10);
  const int32_t preference=end!=text.c_str() && *end=='\0' && value>=-1 && value<=2?int32_t(value):-1;
  return bbr::ResolveRocketLabels(preference,bbr::physical_controller_connected.load());
}
void BBR_SaveRocketLabels(uint32_t slot,int32_t value) {
  if(value<0 || value>2) return;
  rex::cvar::SetFlagByName(slot==1?"bbr_player_two_rocket_labels":"bbr_rocket_labels",std::to_string(value));
  BoomBoomRocketApp::SavePcSettings();
}

REXCVAR_DEFINE_STRING(bbr_test_input_file, "", "BBR/Debug",
                      "Test-only: text file of pad presses and screenshot requests to play back "
                      "(src/test_input.h; empty = off)");

REXCVAR_DEFINE_INT32(bbr_test_old_windows, 0, "BBR/Debug",
                     "Test-only: pretend this PC cannot run the native renderer's Direct3D 12 "
                     "device. 1 = act like Windows 10 1809 (build 17763) at the startup check; "
                     "2 = fail only when the renderer takes the device (the restart safety net)")
    .range(0, 2);

#ifdef _WIN32
// The native renderer plugin calls this (found with GetProcAddress on the
// game's own module) when Plume cannot use the Direct3D 12 device. Returns
// only if the game could not be restarted with the classic renderer.
extern "C" __declspec(dllexport) void BBR_NativeRendererFailed(const char* reason) {
  BoomBoomRocketApp::RestartWithClassicRenderer(reason);
}
#endif

REXCVAR_DEFINE_INT32(bbr_timing_offset_ms, 0, "BBR/Gameplay",
                    "Hit timing offset in milliseconds; positive accepts later hits");
REXCVAR_DEFINE_INT32(bbr_audio_sync_offset_reset, 0, "BBR/Gameplay",
                    "1 once the timing offset was reset for the audio-lag correction");

int32_t BBR_GetTimingOffset() {
  const auto value = rex::cvar::GetFlagByName("bbr_timing_offset_ms");
  return bbr::TimingCalibration::Normalize(std::atoi(value.c_str()));
}
void BBR_SetTimingOffset(int32_t value) {
  rex::cvar::SetFlagByName("bbr_timing_offset_ms",
      std::to_string(bbr::TimingCalibration::Normalize(value)));
  BoomBoomRocketApp::SavePcSettings();
}
void BBR_BeginJudgementSession() {
  bbr::timing_calibration.Begin(BBR_GetTimingOffset());
}
double BBR_AdjustJudgementTime(double seconds) {
  return bbr::timing_calibration.Adjust(seconds);
}
void BBR_ClearCustomMenuState(const char* name);
// Settings > Reset Display Settings: the low-end defaults, including the
// graphics rows (windowed 1280x720, 1x render scale, no extra effects).
void BBR_ResetDisplaySettings() {
  BoomBoomRocketApp::SetGraphicsDefaults();
  BoomBoomRocketApp::SetPcFullscreen(false);
  BoomBoomRocketApp::SetPcResolution(1280,720,1);
  BoomBoomRocketApp::SetPcVSync(true);
  BoomBoomRocketApp::SetPcShowFps(false);
}

REXCVAR_DEFINE_STRING(bbr_aspect_ratio, "16:9", "BBR/Display",
                      "Picture shape: 16:9, 4:3 (the centre of the 16:9 picture), or the "
                      "ultrawide 21:9 / 32:9 wide view")
    .allowed({"16:9", "4:3", "21:9", "32:9"})
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_STRING(bbr_gpu_backend, "auto", "BBR/Display",
                      "Graphics API: auto (D3D12, or Vulkan when no D3D12 GPU is found), d3d12 "
                      "or vulkan")
    .allowed({"auto", "d3d12", "vulkan"})
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// BBR_DEFAULT_RENDERER: src/graphics_backend.h.
REXCVAR_DEFINE_STRING(bbr_renderer, BBR_DEFAULT_RENDERER, "BBR/Display",
                      "Renderer: native (Plume, Direct3D 12 only; the default on Windows) or "
                      "classic (Xenos emulation; always used with Vulkan, under Proton and on Linux)")
    .allowed({"classic", "native"})
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(bbr_renderer_reset, 0, "BBR/Display",
                     "1 once a saved classic renderer was set back to the default");

REXCVAR_DEFINE_DOUBLE(bbr_render_scale, bbr::kRenderScaleDefault, "BBR/Display",
                      "Render scale: 1, 2 or 3 renders at that multiple of 1280x720; 0.75 "
                      "(Plume renderer only) at 960x540, faster on weak graphics chips")
    .range(0, bbr::kRenderScaleMax);
REXCVAR_DEFINE_BOOL(bbr_low_effects, false, "BBR/Display",
                    "Graphics > Low Effects: turns off background blur and glow, faster on "
                    "weak graphics chips (Plume renderer only)");

// Set while the Graphics page loads the Settings script, so its title key is
// swapped (see BBR_PatchUiScriptChunk). Guest UI thread only.
static bool g_bbr_graphics_title_patch = false;
static uint32_t g_bbr_graphics_title_replaced = 0;

uint32_t BBR_BeginUiScript(const char* name, uint8_t* base) {
  auto& reader = bbr::profile_welcome_reader;
  reader.active = false;
  bbr::native_help_reader.End();
  BBR_ClearCustomMenuState(name);
  g_bbr_graphics_title_patch = name && std::string_view(name) == bbr::kGraphicsScreenScript;
  g_bbr_graphics_title_replaced = 0;
  if (!name) return 0;
  if (std::string_view(name) == "Main\\FirstTimePlay.lua") {
    bbr::native_help_reader.BeginFirstTimePlay(name, {base+0x822FE935u,2818});
    return 0;
  }
  if (std::string_view(name) == "Options\\Main.lua" ||
      std::string_view(name) == "Options\\Keyboard.lua" ||
      std::string_view(name) == "Options\\Calibration.lua") {
    return bbr::native_help_reader.Begin(name, {base+0x82305099u,1115},
                                       {base+0x823042A2u,1479});
  }
  if (std::string_view(name) != "Profile\\Load.lua") return 0;
  // This embedded stream belongs to the supported recompiled XEX. A different
  // stream fails the fingerprint and retains the original working save flow.
  reader.Begin(name, {base + 0x82307007u, 2000});
  return 0;
}

void BBR_OpenDlcImporter() { BoomBoomRocketApp::OpenDlcImporter(); }
void BBR_RunSetup() { BoomBoomRocketApp::OpenSetup(); }
void BBR_CheckForUpdates() { BoomBoomRocketApp::OpenUpdateCheck(); }

bool BBR_ReadNativeHelp(uint8_t* data, uint32_t& size) {
  return bbr::native_help_reader.Read({data,512},size);
}

void BBR_PatchUiScriptChunk(uint8_t* data, uint32_t size) {
  bbr::profile_welcome_reader.Patch({data, size});
  if (g_bbr_graphics_title_patch) {
    g_bbr_graphics_title_replaced +=
        bbr::ReplaceSameLength({data, size}, bbr::kSettingsTitleKey, bbr::kGraphicsTitleKey);
  }
}

void BBR_EndUiScript() {
  if (g_bbr_graphics_title_patch) {
    REXLOG_CAT_INFO(rex::log::core(), "BBR: Graphics page title key replaced {} time(s)",
                    g_bbr_graphics_title_replaced);
  }
  g_bbr_graphics_title_patch = false;
  bbr::profile_welcome_reader.active = false;
  bbr::native_help_reader.End();
}

bool BBR_IsTitleScreen(const char* screen) {
  return screen && bbr::IsTitleScreen(screen);
}

void BBR_SetTitleScreenActive(bool active) {
  bbr::title_screen_active.store(active, std::memory_order_relaxed);
}
bool BBR_IsGameplayScreen(const char* screen) {
  return screen && bbr::IsGameplayScreen(screen);
}
void BBR_SetGameplayScreenActive(bool active) {
  bbr::gameplay_screen_active.store(active, std::memory_order_relaxed);
}

int32_t BBR_GetPcResolutionIndex() {
  return BoomBoomRocketApp::GetPcResolutionIndex();
}
bool BBR_GetPcFullscreen() {
  return BoomBoomRocketApp::GetPcFullscreen();
}

bool BBR_GetPcVSync() {
  return BoomBoomRocketApp::GetPcVSync();
}

void BBR_SetPcVSync(bool enabled) {
  BoomBoomRocketApp::SetPcVSync(enabled);
}

bool BBR_GetPcShowFps() {
  return BoomBoomRocketApp::GetPcShowFps();
}

void BBR_SetPcShowFps(bool enabled) {
  BoomBoomRocketApp::SetPcShowFps(enabled);
}

void BBR_SetPcFullscreen(bool fullscreen) {
  BoomBoomRocketApp::SetPcFullscreen(fullscreen);
}

void BBR_SetPcResolution(
    int32_t width,
    int32_t height,
    int32_t scale) {
  BoomBoomRocketApp::SetPcResolution(
      width,
      height,
      scale);
}

// PC rows built by the generated hook (recomp.2): 0-11 on the Graphics page
// (see graphics_options.h for 4-10; 10 is Low Effects, shown only with Plume,
// 11 is Reset), 12 (Run Setup), 13 (Check for Updates) and 14 (Player Name,
// between Music and Help; see player_name_options.h) on the Settings page.
static constexpr uint32_t kRunSetupRow = 12, kCheckUpdatesRow = 13, kPlayerNameRow = 14;
static_assert(bbr::kGraphicsResetRow + 1 == kRunSetupRow);
bool BBR_PcRowShown(uint32_t row) { return bbr::GraphicsRowShown(row, bbr::boot_native.load()); }
float BBR_SettingsRowY(uint32_t row) { return bbr::SettingsRowY(row, bbr::boot_native.load()); }
float BBR_RunSetupRowY(float help_y) { return bbr::RunSetupRowY(help_y); }
float BBR_CheckUpdatesRowY(float help_y) { return bbr::CheckUpdatesRowY(help_y); }
// Player Name normally takes Help's original y (the hook moves Help down);
// this is the fallback when that step can't be measured.
float BBR_PlayerNameRowY(float help_y) {
  return bbr::CheckUpdatesRowY(help_y) + bbr::kSettingsRowSpacing;
}
bool BBR_EditPlayerName() { return BoomBoomRocketApp::EditPlayerName(); }
uint32_t BBR_PcRowTitle(uint32_t row) {
  if (row == kRunSetupRow) return bbr::text::kRunSetup;
  if (row == kCheckUpdatesRow) return bbr::text::kCheckUpdates;
  if (row == kPlayerNameRow) return bbr::text::kPlayerName;
  const auto* graphics = bbr::GraphicsRowFor(row, bbr::boot_native.load());
  return graphics ? graphics->title_id : 1;  // IDS_NOWT
}
uint32_t BBR_PcRowChoiceCount(uint32_t row) {
  if (row == kPlayerNameRow) return bbr::kPlayerNameChoiceCount;
  const auto* graphics = bbr::GraphicsRowFor(row, bbr::boot_native.load());
  return graphics ? graphics->count : 0;
}
uint32_t BBR_PcRowChoiceText(uint32_t row, uint32_t choice) {
  if (row == kPlayerNameRow) {
    return bbr::PlayerNameChoiceText(choice, BoomBoomRocketApp::TypedPlayerName(),
                                     BoomBoomRocketApp::LaunchSavedPlayerName());
  }
  const auto* graphics = bbr::GraphicsRowFor(row, bbr::boot_native.load());
  return graphics && choice < graphics->count ? graphics->choices[choice].text_id : 1;
}
uint32_t BBR_PcRowChoice(uint32_t row) {
  if (row == kPlayerNameRow) return bbr::PlayerNameChoice(bbr::PlayerName(0));
  return BoomBoomRocketApp::GetPcGraphicsChoice(row);
}
void BBR_SetPcRowChoice(uint32_t row, uint32_t choice) {
  if (row == kPlayerNameRow) {
    if (auto name = bbr::PlayerNameForChoice(choice, BoomBoomRocketApp::TypedPlayerName()))
      BoomBoomRocketApp::SetPlayerName(*name);
    return;
  }
  BoomBoomRocketApp::SetPcGraphicsChoice(row, choice);
}

REX_DEFINE_APP(boom_boom_rocket, BoomBoomRocketApp::Create)
