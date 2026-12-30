// boom_boom_rocket - ReXGlue Recompiled Project

#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#else
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_video.h>
#include <spawn.h>
#include <unistd.h>
#endif

#include "platform_util.h"

#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/cvar.h>
#include <rex/ui/window.h>
#include <rex/ui/window_sdl.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>
#include <rex/logging.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/presenter.h>
#include <rex/system/gpu_plugin.h>
#include "aspect_ratio.h"
#include "graphics_backend.h"
#include "graphics_options.h"
#include "keycap_icons.h"
#include "title_screen_version.h"
#include "player_name_dialog.h"
#include "player_names.h"
#include "user_data_location.h"
#include "keyboard_driver.h"
#include "visualiser_music.h"
#include "runtime_shortcuts.h"
#include "local_multiplayer.h"
#include "crash_report.h"
#include "startup_guard.h"
#include "config_keep.h"
#include "test_input.h"
#include <rex/input/input_system.h>
#include <rex/thread.h>

#ifdef _WIN32
#pragma comment(lib, "Comdlg32.lib")
#pragma comment(lib, "Shell32.lib")
#endif

namespace bbr {
void ApplyProcessPriority();  // src/gpu_wait.cpp (bbr_process_priority)
}

class BoomBoomRocketApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  std::string GetWindowTitle() const override {
    return "Boom Boom Rocket";
  }

  inline static BoomBoomRocketApp* current_instance_ = nullptr;
  inline static bool dlc_installed_ = false;
  // Player Name: IDS_PC_NAME_SAVED's text this run, and the last typed name.
  inline static std::string launch_saved_player_name_;
  inline static std::string typed_player_name_;
  inline static std::mutex player_name_mutex_;
  // Opens the portable root launcher with these arguments, then closes the game
  // normally; the launcher waits for this process to exit before it imports.
  // With keep_open the game stays running and the launcher closes it only once
  // there is something to import, so cancelling returns straight to the game.
  // ASCII arguments and caption.
  static void OpenLauncher(const char* arguments_prefix_text, const char* caption_text, bool keep_open = false) {
    auto* app = current_instance_;
    if (!app || !app->window()) return;
#ifndef _WIN32
    // Linux: the release's launcher script beside resources/ handles --dlc,
    // --setup and --updates with its own dialogs.
    const auto launcher = bbr::ExecutablePath().parent_path().parent_path() / "Boom Boom Rocket.sh";
    std::error_code exists_error;
    if (!std::filesystem::is_regular_file(launcher, exists_error)) {
      bbr::ShowMessage(caption_text, "Use the complete Linux release folder for this option.");
      return;
    }
    const std::string script = launcher.string();
    const std::string pid_argument =
        std::string(keep_open ? "--game-pid=" : "--wait-pid=") + std::to_string(getpid());
    char* argv[] = {const_cast<char*>(script.c_str()), const_cast<char*>(arguments_prefix_text),
                    const_cast<char*>(pid_argument.c_str()), nullptr};
    pid_t child = 0;
    if (posix_spawn(&child, script.c_str(), nullptr, nullptr, argv, environ) != 0) {
      bbr::ShowMessage(caption_text, "Could not open the launcher script.", true);
      return;
    }
    REXLOG_CAT_INFO(rex::log::core(), "BBR: launcher {} started (pid {})", arguments_prefix_text, child);
    if (!keep_open) {
      // Normal runtime shutdown; the launcher waits for this process to exit.
      app->app_context().CallInUIThreadDeferred([app] {
        if (app->window()) app->window()->RequestClose();
      });
    }
#else
    const std::wstring arguments_prefix(arguments_prefix_text,
                                        arguments_prefix_text + std::strlen(arguments_prefix_text));
    const std::wstring caption_string(caption_text, caption_text + std::strlen(caption_text));
    const wchar_t* caption = caption_string.c_str();
    wchar_t module[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr,module,MAX_PATH)) return;
    const auto launcher = std::filesystem::path(module).parent_path().parent_path() / L"Boom Boom Rocket.exe";
    const auto hwnd = static_cast<HWND>(app->window()->GetNativeWindowHandle());
    if (!std::filesystem::exists(launcher)) {
      MessageBoxW(hwnd,L"Use the complete single-launcher portable build for this option.",caption,MB_OK|MB_ICONINFORMATION);
      return;
    }
    const std::wstring arguments = std::wstring(arguments_prefix) + (keep_open ? L" --game-pid=" : L" --wait-pid=") + std::to_wstring(GetCurrentProcessId());
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",launcher.c_str(),arguments.c_str(),launcher.parent_path().c_str(),SW_SHOWNORMAL))<=32) {
      MessageBoxW(hwnd,L"Could not open the portable launcher.",caption,MB_OK|MB_ICONERROR);
      return;
    }
    if (!keep_open) PostMessageW(hwnd,WM_CLOSE,0,0); // Normal runtime shutdown; manager waits for exit.
#endif
  }

  static void OpenDlcImporter() {
    auto* app = current_instance_;
    if (!app || !app->window()) return;
    if (dlc_installed_) {
#ifdef _WIN32
      const auto hwnd = static_cast<HWND>(app->window()->GetNativeWindowHandle());
      MessageBoxW(hwnd,L"Boom Boom Rock Pack DLC is already installed.",L"Download Content",MB_OK|MB_ICONINFORMATION);
#else
      bbr::ShowMessage("Download Content", "Boom Boom Rock Pack DLC is already installed.");
#endif
      return;
    }
    OpenLauncher("--dlc","Download Content",true);
  }

  // Settings > Run Setup: the first-launch setup window again (re-import the
  // game package, add DLC, Extras), then Play. Saves and settings are kept.
  // No Windows confirmation box: a controller can't answer one, and Play in
  // the setup window returns straight to the game (like Download Content).
  static void OpenSetup() { OpenLauncher("--setup","Run Setup"); }

  // Settings > Check for Updates: the launcher asks GitHub for the latest
  // release in its own small window. The game keeps running and nothing is
  // downloaded; a newer version only offers to open its release page.
  // Settings > Player Name. Guest thread.
  static void SetPlayerName(const std::string& name) {
    const std::string normalized = bbr::NormalizePlayerName(name, 0);
    {
      std::lock_guard<std::mutex> lock(player_name_mutex_);
      typed_player_name_ = bbr::RememberTypedName(normalized, typed_player_name_);
    }
    if (rex::cvar::SetFlagByName("bbr_player_one_name", normalized)) SavePcSettings();
  }
  static std::string TypedPlayerName() {
    std::lock_guard<std::mutex> lock(player_name_mutex_);
    return typed_player_name_;
  }
  static const std::string& LaunchSavedPlayerName() { return launch_saved_player_name_; }

  // Shows the Player Name text box and waits for it to close, so the game
  // takes no input meanwhile (the window keeps drawing). Guest thread.
  // Returns true when a name was saved.
  static bool EditPlayerName() {
    BoomBoomRocketApp* app = current_instance_;
    if (!app || !app->imgui_drawer()) return false;
    auto closed = std::make_shared<rex::thread::Fence>();
    auto result = std::make_shared<std::string>();
    const std::string current = bbr::PlayerName(0);
    if (!app->app_context().CallInUIThread([app, closed, result, current] {
          auto* dialog = new BbrPlayerNameDialog(
              app->imgui_drawer(), app->version_font_, current,
              [result](std::string name) { *result = std::move(name); });
          dialog->Then(closed.get());  // Signalled when the dialog is deleted.
        })) {
      return false;
    }
    closed->Wait();
    if (result->empty()) return false;  // Cancelled.
    SetPlayerName(*result);
    REXLOG_CAT_INFO(rex::log::core(), "BBR: player name set to \"{}\"", bbr::PlayerName(0));
    return true;
  }

  static void OpenUpdateCheck() { OpenLauncher("--updates","Check for Updates",true); }

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
#ifndef _WIN32
    // Linux: a 10 ms SDL audio buffer (480 frames at 48 kHz), like WASAPI's
    // period on Windows. SDL's default of 1024 frames runs PipeWire at a 21 ms
    // quantum, which puts the music you hear about 20 ms further behind the
    // arrows. A hint, not setenv: SDL3 reads its own copy of the environment,
    // taken before this runs. The SDL_AUDIO_DEVICE_SAMPLE_FRAMES variable
    // still wins over a normal-priority hint.
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "480");
#endif
    auto app = std::unique_ptr<BoomBoomRocketApp>(
        new BoomBoomRocketApp(
            ctx,
            "boom_boom_rocket",
            PPCImageConfig));

    current_instance_ = app.get();
    return app;
  }

#ifdef _WIN32
  // Called by the native renderer plugin (through BBR_NativeRendererFailed)
  // when Plume cannot start on the presenter's Direct3D 12 device after the
  // startup checks let it through. The renderer cannot be swapped in place, so
  // this starts the game again, once, with classic. bbr_renderer stays native:
  // the startup guard remembers the failure for this version only. Returns
  // only when it could not restart; the caller then fails as before.
  static void RestartWithClassicRenderer(const char* reason) {
    REXLOG_CAT_ERROR(rex::log::core(), "BBR: the native renderer could not start: {}",
                     reason ? reason : "unknown");
    if (GetEnvironmentVariableW(L"BBR_RENDERER_RESTARTED", nullptr, 0) != 0) {
      REXLOG_CAT_ERROR(rex::log::core(), "BBR: already restarted once for this; not again");
      return;
    }
    // A clean hand-over, not a crash: keep the saved shaders.
    bbr::CompleteStartupGuard();
    bbr::SetNativeStartsFailed(bbr::build_version, bbr::kMaxNativeStartFailures);
    std::wstring command_line = GetCommandLineW();
    std::vector<wchar_t> buffer(command_line.begin(), command_line.end());
    buffer.push_back(L'\0');
    const std::wstring exe = bbr::ExecutablePath().wstring();
    SetEnvironmentVariableW(L"BBR_RENDERER_RESTARTED", L"1");
    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(startup_info);
    PROCESS_INFORMATION process_info{};
    if (!CreateProcessW(exe.c_str(), buffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                        &startup_info, &process_info)) {
      REXLOG_CAT_ERROR(rex::log::core(), "BBR: could not restart the game (error {})",
                       GetLastError());
      SetEnvironmentVariableW(L"BBR_RENDERER_RESTARTED", nullptr);
      return;
    }
    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    REXLOG_CAT_WARN(rex::log::core(),
                    "BBR: restarting the game with the classic renderer");
    rex::FlushLogging();
    // Other threads (audio, guest) are still running: end the process at once
    // rather than run exit handlers under them.
    TerminateProcess(GetCurrentProcess(), 0);
  }
#endif

  static void SavePcSettings() {
    BoomBoomRocketApp* app = current_instance_;
    if (!app || app->config_path().empty()) {
      return;
    }

    // The game's own config file, keeping the other renderer plugin's
    // settings (src/config_keep.h).
    const std::string before = bbr::ReadTextFile(app->config_path());
    rex::cvar::SaveConfig(app->config_path());
    const std::string kept = bbr::UnknownConfigLines(
        before, bbr::ReadTextFile(app->config_path()),
        [](const std::string& key) { return rex::cvar::GetFlagInfo(key) != nullptr; });
    if (!kept.empty()) {
      std::ofstream(app->config_path(), std::ios::binary | std::ios::app) << kept;
    }
  }

  // Turns the saved bbr_aspect_ratio preference and the selected resolution
  // height into guest video mode, window size and presenter settings.
  // Returns whether a saved value changed.
  static bool ApplyAspectPlan(uint32_t height, bbr::AspectPlan* plan_out = nullptr,
                              bool set_16x9_video_mode = true) {
    const auto aspect = bbr::ParseAspectRatio(rex::cvar::GetFlagByName("bbr_aspect_ratio"));
    const bbr::AspectPlan plan = bbr::PlanAspect(aspect, height);
    bool changed = false;
    // A video mode left over from the removed 4:3 Native / ultrawide choices
    // is put back to 16:9 as well.
    if (aspect != bbr::AspectRatio::k16x9 || set_16x9_video_mode ||
        rex::cvar::HasNonDefaultValue("video_mode_width")) {
      changed |= rex::cvar::SetFlagByName("video_mode_width", std::to_string(plan.guest_width));
      changed |= rex::cvar::SetFlagByName("video_mode_height", std::to_string(plan.guest_height));
    }
    if (aspect == bbr::AspectRatio::k16x9) {
      // Original behaviour: the window follows the guest video mode.
      for (const char* name : {"window_width", "window_height"}) {
        if (rex::cvar::HasNonDefaultValue(name)) {
          rex::cvar::ResetToDefault(name);
          changed = true;
        }
      }
    } else {
      changed |= rex::cvar::SetFlagByName("window_width", std::to_string(plan.window_width));
      changed |= rex::cvar::SetFlagByName("window_height", std::to_string(plan.window_height));
    }
    bbr::visible_aspect.store(plan.visible_aspect, std::memory_order_relaxed);
    bbr::wide_aspect.store(bbr::WideAspect(plan), std::memory_order_relaxed);
    if (plan_out) *plan_out = plan;
    return changed;
  }

  // The presenter reads these integer settings every frame, so an Aspect
  // Ratio change from the Graphics page takes effect immediately. The source
  // aspect is always the display's (0); it also clears a value saved by older
  // builds. 21:9/32:9 stretch the 16:9 frame to the wide shape (the cameras
  // are widened to match in src/widescreen.cpp) and letterbox it as needed.
  static void ApplyAspectPresenter(const bbr::AspectPlan& plan) {
    rex::cvar::SetFlagByName("present_source_aspect", "0");
    rex::cvar::SetFlagByName("present_crop_aspect_x", std::to_string(plan.crop_x));
    rex::cvar::SetFlagByName("present_crop_aspect_y", std::to_string(plan.crop_y));
    rex::cvar::SetFlagByName("present_stretch_aspect_x", std::to_string(plan.stretch_x));
    rex::cvar::SetFlagByName("present_stretch_aspect_y", std::to_string(plan.stretch_y));
    REXLOG_CAT_INFO(rex::log::core(),
                    "BBR: aspect {}, guest video mode {}x{}, window {}x{}, crop {}:{}, stretch {}:{}",
                    rex::cvar::GetFlagByName("bbr_aspect_ratio"), plan.guest_width,
                    plan.guest_height, plan.window_width, plan.window_height, plan.crop_x,
                    plan.crop_y, plan.stretch_x, plan.stretch_y);
  }

  // Resizes the window on the UI thread.
  static void ResizeWindow(uint32_t window_width, uint32_t window_height) {
    BoomBoomRocketApp* app = current_instance_;
    if (!app) return;
    app->app_context().CallInUIThreadDeferred([app, window_width, window_height]() {
      if (app->window()) {
        static_cast<rex::ui::WindowSDL*>(app->window())->SetLogicalSize(window_width,
                                                                       window_height);
      }
    });
  }

  // Aspect Ratio row: every choice applies at once.
  static void ApplyAspectChoiceLive() {
    bbr::AspectPlan plan;
    ApplyAspectPlan(uint32_t(CurrentOutputHeight()), &plan);
    ApplyAspectPresenter(plan);
    ResizeWindow(plan.window_width, plan.window_height);
  }

  // bbr_render_scale: 1-3, a fixed multiple of the game's 1280x720 frame, or
  // 0.75 with Plume.
  static double RenderScalePreference() {
    return bbr::NormalizeRenderScale(
        bbr::ParseNumber(rex::cvar::GetFlagByName("bbr_render_scale"), bbr::kRenderScaleDefault),
        bbr::boot_native.load());
  }

  // Height of the selected Resolution (the window height when an aspect
  // preference set one, else the guest video mode).
  static int32_t CurrentOutputHeight() {
    int32_t height = bbr::ParseInt(rex::cvar::GetFlagByName("window_height"), 0);
    if (height <= 0) height = bbr::ParseInt(rex::cvar::GetFlagByName("video_mode_height"), 720);
    return height > 0 ? height : 720;
  }

  // Serialises GPU context rebuilds from the Resolution and Render Scale rows.
  inline static std::mutex render_scale_mutex_;
  // The render scale the GPU resources were made for.
  inline static double applied_render_scale_ = bbr::kRenderScaleDefault;

  // Sets resolution_scale and rebuilds the scale-dependent GPU resources if it
  // changed. Runs on the guest thread (Settings rows); never on the UI thread,
  // because the rebuild waits for the GPU command thread. (SetFlagByName
  // reports success, not change, so compare.)
  static bool ApplyRenderScaleLocked() {
    BoomBoomRocketApp* app = current_instance_;
    const double scale = RenderScalePreference();
    if (applied_render_scale_ == scale ||
        !rex::cvar::SetFlagByName("resolution_scale",
                                  std::to_string(bbr::SdkResolutionScale(scale)))) {
      return false;
    }
    applied_render_scale_ = scale;
    REXLOG_CAT_INFO(rex::log::core(), "BBR: render scale {}x", scale);
    if (app && app->runtime() && app->runtime()->graphics_system()) {
      app->runtime()->graphics_system()->ReinitializeContext();
    }
    return true;
  }

  // Applies present_* changes to the presenter. UI thread only.
  static void ReloadPresenterFromUIThread() {
    BoomBoomRocketApp* app = current_instance_;
    if (!app || !app->runtime() || !app->runtime()->graphics_system()) return;
    if (auto* presenter = app->runtime()->graphics_system()->presenter()) {
      presenter->ReloadGuestOutputPaintConfigFromUIThread();
    }
  }

  // Low-end defaults for every graphics option. Any thread; the render scale
  // is applied by the caller (SetPcResolution).
  static void SetGraphicsDefaults() {
    for (const auto& setting : bbr::kGraphicsDefaults) {
      rex::cvar::SetFlagByName(setting.name, setting.value);
    }
    ApplyAspectChoiceLive();  // Back to 16:9 now.
    if (BoomBoomRocketApp* app = current_instance_) {
      app->app_context().CallInUIThreadDeferred([] { ReloadPresenterFromUIThread(); });
    }
  }

  // Graphics page rows 4-10 (Frame Rate, Render Scale, Upscaling,
  // Anti-Aliasing, Texture Filter, Aspect Ratio, Low Effects). Guest thread.
  // All apply at once.
  static void SetPcGraphicsChoice(uint32_t pc_row, uint32_t choice) {
    BoomBoomRocketApp* app = current_instance_;
    const bbr::GraphicsRow* row = bbr::GraphicsRowFor(pc_row, bbr::boot_native.load());
    if (!app || !row || choice >= row->count) return;
    if (!rex::cvar::SetFlagByName(row->setting, row->choices[choice].value)) return;
    const std::string_view setting(row->setting);
    if (setting == "bbr_render_scale") {
      std::lock_guard<std::mutex> lock(render_scale_mutex_);
      ApplyRenderScaleLocked();
    } else if (setting == "bbr_aspect_ratio") {
      ApplyAspectChoiceLive();
    } else if (setting == "present_effect") {
      // The presenter's paint settings belong to the UI thread.
      app->app_context().CallInUIThreadDeferred([] { ReloadPresenterFromUIThread(); });
    }
    // bbr_low_effects is read by the renderer every frame,
    // swap_post_effect applies through the SDK's change callback,
    // anisotropic_override is read for every draw and frame_rate_limit by
    // the guest vblank clock on its next tick.
    SavePcSettings();
  }

  static uint32_t GetPcGraphicsChoice(uint32_t pc_row) {
    const bbr::GraphicsRow* row = bbr::GraphicsRowFor(pc_row, bbr::boot_native.load());
    if (!row) return 0;
    return bbr::ChoiceIndex(*row, rex::cvar::GetFlagByName(row->setting));
  }

  static void SetPcResolution(
      int32_t width,
      int32_t height,
      int32_t scale) {
    BoomBoomRocketApp* app = current_instance_;
    if (!app) {
      return;
    }

    // The menu offers 16:9 sizes; the width follows the aspect preference.
    (void)width;
    bbr::AspectPlan plan;
    bool changed = ApplyAspectPlan(uint32_t(std::max(height, 0)), &plan);

    // The render scale is the Render Scale row's own choice (1x default); the
    // Resolution row no longer changes it, so `scale` is unused.
    (void)scale;
    {
      std::lock_guard<std::mutex> lock(render_scale_mutex_);
      changed |= ApplyRenderScaleLocked();
    }

    if (changed) {
      SavePcSettings();
    }

    // Apply the output/window resolution immediately.
    ResizeWindow(plan.window_width, plan.window_height);
  }

  static int32_t GetPcResolutionIndex() {
    // Match by height: the width depends on the aspect ratio preference, and
    // 4:3 keeps the resolution in the window size.
    std::string height = rex::cvar::GetFlagByName("window_height");
    if (height.empty() || height == "0") {
      height = rex::cvar::GetFlagByName("video_mode_height");
    }

    if (height == "720") {
      return 0;
    }
    if (height == "1080") {
      return 1;
    }
    if (height == "1440") {
      return 2;
    }
    if (height == "2160") {
      return 3;
    }

    return 1;
  }
  static bool GetPcVSync() {
    std::string value = rex::cvar::GetFlagByName("vsync");
    return value == "true" || value == "1";
  }

  // The graphics API chosen at startup ("d3d12" or "vulkan").
  inline static std::string gpu_backend_;
  // Shader files removed by the startup guard this run (-1: none).
  inline static std::intmax_t shader_cache_cleared_ = -1;
  // One-time setting resets that OnPostSetup still has to save.
  bool resets_unsaved_ = false;

  // Vulkan counterpart of the D3D12 no-tearing VSync patch. The presenter only
  // picks modes the surface lists, in the order immediate, mailbox, FIFO
  // relaxed, FIFO (always available). With VSync on, the two modes that can
  // tear are skipped: mailbox (newest frame at the next refresh, no blocking)
  // where the driver has it, else FIFO. VSync off keeps the original order.
  // Applies when the swap chain is next created (startup, resize, fullscreen).
  static void ApplyVulkanVSync(bool enabled) {
    if (gpu_backend_ != "vulkan") return;
    const char* allow_tearing = enabled ? "false" : "true";
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_immediate", allow_tearing);
    rex::cvar::SetFlagByName("vulkan_allow_present_mode_fifo_relaxed", allow_tearing);
  }

  static void SetPcVSync(bool enabled) {
    ApplyVulkanVSync(enabled);
    if (rex::cvar::SetFlagByName(
            "vsync",
            enabled ? "true" : "false")) {
      SavePcSettings();
    }
  }
  static bool GetPcShowFps() {
    std::string value = rex::cvar::GetFlagByName("show_fps");
    return value == "true" || value == "1";
  }

  static void SetPcShowFps(bool enabled) {
    if (rex::cvar::SetFlagByName(
            "show_fps",
            enabled ? "true" : "false")) {
      SavePcSettings();
    }
  }

  static bool GetPcFullscreen() {
    std::string value = rex::cvar::GetFlagByName("fullscreen");
    return value == "true" || value == "1";
  }
  static void SetPcFullscreen(bool fullscreen) {
    BoomBoomRocketApp* app = current_instance_;
    if (!app) {
      return;
    }

    // Keep the ReXGlue CVar/F4 setting synchronized.
    if (rex::cvar::SetFlagByName(
            "fullscreen",
            fullscreen ? "true" : "false")) {
      SavePcSettings();
    }

    // Window state changes belong on the UI thread.
    app->app_context().CallInUIThreadDeferred(
        [app, fullscreen]() {
          if (app->window()) {
            app->window()->SetFullscreen(fullscreen);
          }
        });
  }

  void OnConfigurePaths(rex::PathConfig& paths) override {
    const auto app_directory = bbr::ExecutablePath().parent_path();

    // Keep only the five most recent runtime logs. Portable installs should
    // not accumulate an unbounded collection of diagnostic files.
    {
      const auto logs_path = app_directory / "logs";
      std::error_code iterator_error;
      std::vector<std::pair<
          std::filesystem::file_time_type,
          std::filesystem::path>> log_files;

      for (std::filesystem::directory_iterator iterator(
               logs_path, iterator_error), end;
           !iterator_error && iterator != end;
           iterator.increment(iterator_error)) {
        std::error_code entry_error;
        if (!iterator->is_regular_file(entry_error)) {
          continue;
        }

        const auto filename = iterator->path().filename().wstring();
        if (!filename.starts_with(L"boom_boom_rocket_") ||
            iterator->path().extension() != L".log") {
          continue;
        }

        const auto write_time =
            iterator->last_write_time(entry_error);
        if (!entry_error) {
          log_files.emplace_back(write_time, iterator->path());
        }
      }

      std::sort(
          log_files.begin(), log_files.end(),
          [](const auto& left, const auto& right) {
            return left.first > right.first;
          });

      constexpr std::size_t kRetainedLogCount = 5;
      for (std::size_t index = kRetainedLogCount;
           index < log_files.size(); ++index) {
        std::error_code remove_error;
        std::filesystem::remove(log_files[index].second, remove_error);
      }
    }

    // Keep saves, achievements, installed DLC and runtime caches alongside
    // the game so the entire installation can be moved as one portable folder,
    // unless the player chose another save folder in the launcher's setup.
    auto user_data_path = app_directory / "userdata";
    bool custom_user_data = false;
    if (const auto custom = bbr::ReadUserDataLocation(app_directory);
        !custom.empty()) {
      std::error_code error;
      if (std::filesystem::is_directory(custom, error)) {
        user_data_path = custom;
        custom_user_data = true;
      } else {
        // Never start a fresh, empty save in place of a missing drive. The
        // launcher normally catches this first; this covers a direct start.
#ifndef _WIN32
        bbr::ShowMessage("Boom Boom Rocket",
                         "Your save folder is not available:\n" + custom.string() +
                             "\n\nThe game will use the default save folder (resources/userdata) "
                             "this time. To use your save folder, close the game, reconnect its "
                             "drive and start Boom Boom Rocket again.",
                         true);
#else
        const std::wstring message =
            L"Your save folder is not available:\n" + custom.wstring() +
            L"\n\nThe game will use the default save folder (resources\\userdata) "
            L"this time. To use your save folder, close the game, reconnect its "
            L"drive and open Boom Boom Rocket.exe.";
        MessageBoxW(nullptr, message.c_str(), L"Boom Boom Rocket",
                    MB_OK | MB_ICONWARNING);
#endif
      }
    }

    paths.user_data_root = user_data_path;
    paths.cache_root = user_data_path / "cache";
    // Crash reports beside the logs; shader cache guard before the runtime
    // opens the cache (see src/startup_guard.h).
    bbr::InstallCrashHandler(app_directory / "logs");
    shader_cache_cleared_ = bbr::BeginStartupGuard(paths.cache_root);

    // ReXGlue preserves the Xbox 360 storage layout internally. Leave a
    // human-readable map beside it so portable installs are self-explanatory.
    {
      std::error_code error;
      std::filesystem::create_directories(user_data_path, error);

      std::ofstream readme(
          user_data_path / "README - SAVE AND DLC LOCATIONS.txt",
          std::ios::out | std::ios::trunc);

      if (readme) {
        readme
            << "Boom Boom Rocket - Portable User Data\n"
            << "=======================================\n\n"
            << "PLAYER 1 SAVE DATA\n"
            << "  5841086A\\profile\\User\\\n\n"
            << "PLAYER 2 SAVE DATA (local multiplayer)\n"
            << "  5841086A\\profile\\Player2\\\n\n"
            << "BOOM BOOM ROCK PACK DLC\n"
            << "  0000000000000000\\5841086A\\00000002\\\n\n"
            << "ACHIEVEMENT PROGRESS\n"
            << "  achievements\\5841086A.toml\n\n"
            << "RUNTIME/SHADER CACHE (safe to delete)\n"
            << "  cache\\\n\n"
            << "The numbered folders use the Xbox 360 storage layout.\n"
            << "Do not rename or move them individually. To back up or move\n"
            << (custom_user_data
                    ? "your saves, copy this entire folder. To change it, use\n"
                      "Save folder in setup (Help & Options > Settings > Run Setup).\n"
                    : "the game, copy the entire Boom Boom Rocket folder.\n");
      }
    }

    const auto assets_path =
        app_directory / "assets";

#if defined(BBR_LEGACY_IMPORT) && defined(_WIN32)
    const auto temp_path =
        app_directory / "assets_import_tmp";

    const auto extractor_path =
        app_directory / "tools" / "Extract-STFS.ps1";

    install_base_mode_ =
        HasCommandLineArgument(L"--install-base");

    install_dlc_mode_ =
        HasCommandLineArgument(L"--install-dlc");

    // Do not allow both installer modes at once.
    if (install_base_mode_ && install_dlc_mode_) {
      MessageBoxW(
          nullptr,
          L"Only one installer can be run at a time.",
          L"Boom Boom Rocket Setup",
          MB_OK | MB_ICONERROR);

      ExitProcess(1);
    }

    bool base_game_installed =
        std::filesystem::exists(
            assets_path / "default.xex");

    if (base_game_installed) {
      EnsurePcSettingStrings(assets_path);
    }

    // ------------------------------------------------------------
    // BASE GAME INSTALLER MODE
    // ------------------------------------------------------------
    if (install_base_mode_) {
      if (base_game_installed) {
        MessageBoxW(
            nullptr,
            L"Boom Boom Rocket is already installed.",
            L"Boom Boom Rocket Setup",
            MB_OK | MB_ICONINFORMATION);

        ExitProcess(0);
      }

      if (!InstallBaseGame(
              app_directory,
              assets_path,
              temp_path,
              extractor_path)) {
        ExitProcess(0);
      }

      MessageBoxW(
          nullptr,
          L"Boom Boom Rocket was installed successfully.\n\n"
          L"You can now run boom_boom_rocket.exe,\n"
          L"or install the optional Boom Boom Rock Pack DLC.",
          L"Installation Complete",
          MB_OK | MB_ICONINFORMATION);

      ExitProcess(0);
    }

    // ------------------------------------------------------------
    // DLC INSTALLER MODE
    // ------------------------------------------------------------
    if (install_dlc_mode_) {
      if (!base_game_installed) {
        MessageBoxW(
            nullptr,
            L"Boom Boom Rocket must be installed before the "
            L"Boom Boom Rock Pack DLC.\n\n"
            L"Please run:\n"
            L"Setup Boom Boom Rocket.exe in your portable folder",
            L"Base Game Required",
            MB_OK | MB_ICONINFORMATION);

        ExitProcess(0);
      }

      if (!SelectAndValidatePackage(
              true,
              pending_dlc_path_)) {
        ExitProcess(0);
      }

      dlc_install_only_mode_ = true;

      paths.game_data_root = assets_path;
      return;
    }

    // ------------------------------------------------------------
    // NORMAL GAME LAUNCH
    // ------------------------------------------------------------
    if (!base_game_installed) {
      int result = MessageBoxW(
          nullptr,
          L"Boom Boom Rocket game data has not been installed.\n\n"
          L"Would you like to install it now?\n\n"
          L"You can also close this window and run:\n"
          L"Setup Boom Boom Rocket.exe in your portable folder",
          L"Boom Boom Rocket Setup",
          MB_YESNO | MB_ICONINFORMATION);

      if (result != IDYES) {
        ExitProcess(0);
      }

      if (!InstallBaseGame(
              app_directory,
              assets_path,
              temp_path,
              extractor_path)) {
        ExitProcess(0);
      }

      MessageBoxW(
          nullptr,
          L"Boom Boom Rocket was installed successfully.\n\n"
          L"The game will now start.",
          L"Installation Complete",
          MB_OK | MB_ICONINFORMATION);
    }

#else
    // The public launcher performs validation/import. Do not invoke a second
    // runtime installer or PowerShell extractor in the single-launcher build.
    if (!std::filesystem::exists(assets_path / "default.xex")) {
#ifdef _WIN32
      MessageBoxW(nullptr,L"Open Boom Boom Rocket.exe in the portable root and select your original package.",L"Game files required",MB_OK|MB_ICONINFORMATION);
      ExitProcess(1);
#else
      bbr::ShowMessage("Game files required",
                       "Start Boom Boom Rocket.sh in the release folder and select your original package.");
      std::exit(1);
#endif
    }
    EnsurePcSettingStrings(assets_path);
#endif
    UpdateMainMenuText(
        assets_path,
        paths.user_data_root);
    paths.game_data_root = assets_path;
    bbr::button_sheet_file = assets_path / "UI" / "Data" / "ui.xpr";
  }

  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    title_version_ = std::make_unique<BbrTitleVersion>(drawer, version_font_);
  }

  void OnConfigureFonts(ImFontAtlas* atlas) override {
    // Use the system's installed font, not a redistributed font asset. Baking
    // at twice the display size gives the small label smooth proportional glyphs.
    const std::filesystem::path font = bbr::SystemBoldFont();
    if (font.empty()) return;
    ImFontConfig config{};
    config.OversampleH = 3; config.OversampleV = 2;
    version_font_ = atlas->AddFontFromFileTTF(font.string().c_str(), 36.f, &config, atlas->GetGlyphRangesDefault());
  }

  void OnPostSetup() override {
    // The song clock now corrects for the host audio queue (src/song_clock.cpp),
    // which an offset chosen on older builds was making up for. Start such
    // offsets again from 0 once.
    if (rex::cvar::GetFlagByName("bbr_audio_sync_offset_reset") != "1") {
      if (std::atoi(rex::cvar::GetFlagByName("bbr_timing_offset_ms").c_str()) != 0) {
        REXLOG_CAT_INFO(rex::log::core(),
                        "BBR: timing offset {} ms reset to 0 for the audio-lag correction",
                        rex::cvar::GetFlagByName("bbr_timing_offset_ms"));
        rex::cvar::SetFlagByName("bbr_timing_offset_ms", "0");
      }
      rex::cvar::SetFlagByName("bbr_audio_sync_offset_reset", "1");
      resets_unsaved_ = true;
    }
    if (std::exchange(resets_unsaved_, false)) SavePcSettings();
    // The config is loaded now: label Player Name's typed-name choice.
    UpdateSavedPlayerNameText(game_data_root());
    UpdateDisplayRefreshText(game_data_root());
    typed_player_name_ = bbr::RememberTypedName(bbr::PlayerName(0), {});
    // Disable only the runtime bind dispatcher. Native game input has its own
    // listener; keeping ImGui preserves the title label and native Show FPS.
    auto keyboard = std::make_unique<BbrKeyboardDriver>();
    keyboard->Setup();
    keyboard->set_is_active_callback([this] {
      return !bbr::overlay_captures_input.load(std::memory_order_relaxed) &&
             (!imgui_drawer() || !imgui_drawer()->HasOpenModalPopup());
    });
    keyboard->OnWindowAvailable(window());
    static_cast<rex::input::InputSystem*>(runtime()->input_system())->AddDriver(std::move(keyboard));
#ifndef _WIN32
    // Visualiser music: SDL's file dialog opens on the UI thread.
    bbr::music::SetUiThreadRunner([this](std::function<void()> function) {
      app_context().CallInUIThreadDeferred(std::move(function));
    });
#endif
    // Test-only scripted pad presses and screenshots (src/test_input.h).
    if (const std::string test_input = rex::cvar::GetFlagByName("bbr_test_input_file"); !test_input.empty()) {
      auto driver = std::make_unique<bbr::test_input::Driver>(test_input, [this](const std::string& raw) {
        std::string name;
        for (const char c : raw) name += (std::isalnum(uint8_t(c)) || c == '-' || c == '_') ? c : '_';
        auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
        const auto path = bbr::ExecutablePath().parent_path() / "screenshots" / (name + ".bmp");
        const bool saved = bbr::test_input::SaveCapture(graphics ? graphics->presenter() : nullptr, path);
        REXLOG_CAT_INFO(rex::log::core(), "BBR test capture {}: {}", saved ? "saved" : "FAILED", path.string());
      });
      driver->Setup();
      static_cast<rex::input::InputSystem*>(runtime()->input_system())->AddDriver(std::move(driver));
      REXLOG_CAT_WARN(rex::log::core(), "BBR: test input file {}", test_input);
    }
#if defined(BBR_MULTIPLAYER_TEST)
    auto second_test_pad = std::make_unique<BbrKeyboardDriver>(1, true);
    second_test_pad->Setup();
    second_test_pad->set_is_active_callback([this] {
      return !bbr::overlay_captures_input.load(std::memory_order_relaxed) &&
             (!imgui_drawer() || !imgui_drawer()->HasOpenModalPopup());
    });
    second_test_pad->OnWindowAvailable(window());
    static_cast<rex::input::InputSystem*>(runtime()->input_system())->AddDriver(std::move(second_test_pad));
#endif
    bbr::ConfigureLocalMultiplayer(runtime()->user_data_root(), [this] {
      rex::input::X_INPUT_CAPABILITIES caps{};
      return static_cast<rex::input::InputSystem*>(runtime()->input_system())->GetCapabilities(1, 0, &caps) == 0;
    });
  }

  void OnPreSetup(rex::RuntimeConfig& config) override {
    bbr::LogStartInfo();
    bbr::ApplyProcessPriority();
    if (shader_cache_cleared_ >= 0) {
      REXLOG_CAT_WARN(rex::log::core(),
                      "BBR: the last start did not finish; cleared {} saved shader file(s)",
                      shader_cache_cleared_);
    }
    {
      // SDL controller mappings shipped beside the runtime (SDL_GameControllerDB).
      // The SDK's default is a bare file name, which depends on the working folder.
      const auto mappings = bbr::ExecutablePath().parent_path() / "gamecontrollerdb.txt";
      std::error_code error;
      // Set on every start, so a moved portable folder still finds its copy.
      if (std::filesystem::is_regular_file(mappings, error)) {
        rex::cvar::SetFlagByName("hid_mappings_file", mappings.string());
      }
    }
    config.gpu_plugin = "xenos";
    {
      // D3D12 unless this PC has no D3D12 GPU (or bbr_gpu_backend forces one).
      // If the plugin fails here, the SDK retries "xenos" itself and reports.
#ifdef _WIN32
      const std::string preference = rex::cvar::GetFlagByName("bbr_gpu_backend");
#else
      const std::string preference = "vulkan";  // The only API on Linux.
#endif
      gpu_backend_ = std::string(bbr::ChooseGpuBackend(preference, bbr::D3D12Usable()));
      REXLOG_CAT_INFO(rex::log::core(), "BBR: graphics API {}", gpu_backend_);
      // Older versions saved classic after any start that did not finish, and
      // closing a slow PC's game in its first seconds counted as one. Go back
      // to Plume once; a player who wants classic can set it again. OnPostSetup
      // saves this: a save before the GPU plugin is loaded would lose that
      // plugin's settings.
      if (rex::cvar::GetFlagByName("bbr_renderer_reset") != "1") {
        if (rex::cvar::GetFlagByName("bbr_renderer") != BBR_DEFAULT_RENDERER) {
          REXLOG_CAT_INFO(rex::log::core(), "BBR: saved renderer {} reset to {} once",
                          rex::cvar::GetFlagByName("bbr_renderer"), BBR_DEFAULT_RENDERER);
          rex::cvar::SetFlagByName("bbr_renderer", BBR_DEFAULT_RENDERER);
        }
        rex::cvar::SetFlagByName("bbr_renderer_reset", "1");
        resets_unsaved_ = true;
      }
      // Plume renderer (bbr_renderer = native, the default on Windows). A start
      // that did not finish tries Plume again (with the saved shaders cleared);
      // after three in a row, or once Plume has reported that it cannot run,
      // this version of the game uses classic. The setting is never changed.
      int native_failures = bbr::NativeStartsFailed(bbr::build_version);
#ifdef _WIN32
      if (GetEnvironmentVariableW(L"BBR_RENDERER_RESTARTED", nullptr, 0) != 0) {
        native_failures = bbr::kMaxNativeStartFailures;
      }
#endif
      const std::string renderer = rex::cvar::GetFlagByName("bbr_renderer");
      const bbr::RendererChoice choice = bbr::ChooseRenderer(
          renderer, gpu_backend_,
          renderer == "native"
              ? bbr::NativeRendererProblem(
                    std::atoi(rex::cvar::GetFlagByName("bbr_test_old_windows").c_str()))
              : std::string_view{},
          native_failures >= bbr::kMaxNativeStartFailures);
      config.gpu_plugin = std::string(choice.plugin);
      if (!choice.reason.empty()) {
        REXLOG_CAT_WARN(rex::log::core(), "BBR: classic renderer used: {}", choice.reason);
      }
      if (choice.plugin == "native") {
        if (native_failures > 0) {
          REXLOG_CAT_WARN(rex::log::core(),
                          "BBR: {} start(s) in a row with the native renderer did not finish; "
                          "trying it again", native_failures);
        }
        bbr::boot_native.store(true);
        bbr::SetNativeStartsFailed(bbr::build_version, native_failures + 1);
      }
      REXLOG_CAT_INFO(rex::log::core(), "BBR: renderer {}", config.gpu_plugin);
      config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin, gpu_backend_);
      // Classic on Direct3D 12 does the game's blending in rasterizer-ordered
      // views (ROV) unless the config picks a path (a plugin setting, so only
      // after the plugin is loaded): the same picture, about 20%
      // faster at 3x on a desktop GPU, and on a Steam Deck under Proton about
      // 10% faster with 10% less power at 2x.
      if (config.gpu_plugin == "xenos" && gpu_backend_ == "d3d12" &&
          !rex::cvar::HasNonDefaultValue("render_target_path_d3d12")) {
        rex::cvar::SetFlagByName("render_target_path_d3d12", "rov");
      }
      if (config.gpu_plugin == "xenos" && gpu_backend_ == "d3d12") {
        const std::string path = rex::cvar::GetFlagByName("render_target_path_d3d12");
        REXLOG_CAT_INFO(rex::log::core(), "BBR: Classic render targets: {}",
                        path.empty() ? std::string("auto") : path);
      }
      ApplyVulkanVSync(GetPcVSync());  // The plugin registers the Vulkan settings.
    }
    {
      // Resolution height comes from the saved window size when an aspect
      // preference set one, else from the guest video mode.
      int32_t height = std::atoi(rex::cvar::GetFlagByName("window_height").c_str());
      if (height <= 0) height = std::atoi(rex::cvar::GetFlagByName("video_mode_height").c_str());
      bbr::AspectPlan plan;
      // At 16:9, leave an unset video mode alone so the SDK's own defaults
      // (including a `resolution` preset) behave exactly as before.
      ApplyAspectPlan(uint32_t(height > 0 ? height : 720), &plan,
                      rex::cvar::HasNonDefaultValue("video_mode_height"));
      ApplyAspectPresenter(plan);

      // Render Scale offers 1x, 2x and 3x, and 0.75x with Plume. A config
      // saved with the old Auto choice (0) or any other value is moved to 1x
      // here (saved with the next settings change); 0.75x is kept for the next
      // start with Plume.
      const double saved = bbr::ParseNumber(rex::cvar::GetFlagByName("bbr_render_scale"), 0.0);
      const double scale = RenderScalePreference();
      if (bbr::NormalizeRenderScale(saved, true) != saved) {
        rex::cvar::SetFlagByName("bbr_render_scale", std::to_string(scale));
      }
      rex::cvar::SetFlagByName("resolution_scale", std::to_string(bbr::SdkResolutionScale(scale)));
      applied_render_scale_ = scale;
    }
    // The title-local driver supplies the requested mappings. Do not also run
    // the runtime's generic shooter bindings/cursor-capture driver.
    rex::cvar::SetFlagByName("mnk_mode", "false");
  }

  void OnKeyDown(rex::ui::KeyEvent& event) override {
    bbr::DispatchRuntimeShortcut(event);
  }

  // ReXGlue creates its normal game window before constructing Runtime.
  // In DLC installer mode, immediately hide that temporary window so the
  // installer does not appear to launch the game.
  bool SetupPresentation() override {
    if (!rex::ReXApp::SetupPresentation()) {
      return false;
    }

#ifdef _WIN32
    // Use the same embedded artwork for Explorer, the title bar and Alt-Tab.
    const auto module = GetModuleHandleW(nullptr);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(102), MAKEINTRESOURCEW(10));
    if (resource && window()) {
      const auto data = LoadResource(module, resource);
      if (data) window()->SetIcon(LockResource(data), SizeofResource(module, resource));
    }

    if (install_dlc_mode_ && window()) {
      void* native_handle =
          window()->GetNativeWindowHandle();

      if (native_handle) {
        ShowWindow(
            static_cast<HWND>(native_handle),
            SW_HIDE);
      }
    }
#endif

    return true;
  }

  void OnPreLaunchModule() override {
    REXLOG_CAT_INFO(
        rex::log::core(),
        "BBR: OnPreLaunchModule");

    // Normal game launch.
    if (!dlc_install_only_mode_) {
      return;
    }
#ifdef _WIN32

    // DLC installer mode.
    if (pending_dlc_path_.empty()) {
      MessageBoxW(
          nullptr,
          L"No DLC package was selected.",
          L"DLC Installation",
          MB_OK | MB_ICONERROR);

      ExitProcess(1);
    }

    auto* kernel_state =
        runtime()->kernel_state();

    if (!kernel_state ||
        !kernel_state->content_manager()) {
      MessageBoxW(
          nullptr,
          L"The Boom Boom Rock Pack could not be installed "
          L"because ReXGlue's content manager is unavailable.",
          L"DLC Installation Failed",
          MB_OK | MB_ICONERROR);

      ExitProcess(1);
    }

    auto result =
        kernel_state
            ->content_manager()
            ->InstallContent(pending_dlc_path_);

    pending_dlc_path_.clear();

    if (result != 0) {
      MessageBoxW(
          nullptr,
          L"The Boom Boom Rock Pack could not be installed.",
          L"DLC Installation Failed",
          MB_OK | MB_ICONERROR);

      ExitProcess(1);
    }

    MessageBoxW(
        nullptr,
        L"Boom Boom Rock Pack was installed successfully.\n\n"
        L"You can now run boom_boom_rocket.exe to play.",
        L"DLC Installation Complete",
        MB_OK | MB_ICONINFORMATION);

    // Installer mode ends here. Do not launch the game.
    ExitProcess(0);
#endif
  }

  void OnPostLaunchModule(
      rex::system::XThread* thread) override {
    REXLOG_CAT_INFO(
        rex::log::core(),
        "BBR: OnPostLaunchModule");
  }

  void OnGuestThreadExit(
      rex::system::XThread* thread) override {
    REXLOG_CAT_INFO(
        rex::log::core(),
        "BBR: OnGuestThreadExit");
  }

  static int64_t SteadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }
  bool OnWindowCloseRequested() override {
    // The window's close path ends the process without OnShutdown.
    bbr::CompleteStartupGuardOnExit(SteadyMs());
    return true;
  }

  void OnShutdown() override {
    bbr::CompleteStartupGuardOnExit(SteadyMs());
    REXLOG_CAT_INFO(
        rex::log::core(),
        "BBR: OnShutdown");

    // Guest-initiated shutdown reaches ReXGlue's subsystem teardown after the
    // guest thread has already completed. That teardown can intermittently
    // deadlock, leaving the process behind. Match ReXGlue's window-close path:
    // preserve the final log messages and let the OS reclaim runtime resources.
    REXLOG_CAT_INFO(
        rex::log::core(),
        "BBR: Guest shutdown complete; hard-exiting process");
    rex::FlushLogging();
    std::_Exit(0);
  }

 private:
#ifdef _WIN32
  enum class PackageValidationResult {
    kValid,
    kCouldNotOpen,
    kNotLive,
    kMetadataError,
    kWrongPackage,
  };

  static bool HasCommandLineArgument(
      const wchar_t* argument) {
    int argument_count = 0;

    LPWSTR* arguments =
        CommandLineToArgvW(
            GetCommandLineW(),
            &argument_count);

    if (!arguments) {
      return false;
    }

    bool found = false;

    for (int i = 1; i < argument_count; ++i) {
      if (_wcsicmp(arguments[i], argument) == 0) {
        found = true;
        break;
      }
    }

    LocalFree(arguments);
    return found;
  }

  static PackageValidationResult ValidatePackage(
      const std::filesystem::path& package_path,
      std::uint32_t expected_content_type) {
    std::ifstream package_file(
        package_path,
        std::ios::binary);

    if (!package_file) {
      return PackageValidationResult::kCouldNotOpen;
    }

    // Microsoft LIVE STFS package signature.
    char signature[4] = {};
    package_file.read(signature, 4);

    if (!package_file ||
        signature[0] != 'L' ||
        signature[1] != 'I' ||
        signature[2] != 'V' ||
        signature[3] != 'E') {
      return PackageValidationResult::kNotLive;
    }

    // STFS Content Type at offset 0x344.
    package_file.seekg(0x344);

    unsigned char content_type_bytes[4] = {};
    package_file.read(
        reinterpret_cast<char*>(
            content_type_bytes),
        4);

    if (!package_file) {
      return PackageValidationResult::kMetadataError;
    }

    std::uint32_t content_type =
        (static_cast<std::uint32_t>(
             content_type_bytes[0]) << 24) |
        (static_cast<std::uint32_t>(
             content_type_bytes[1]) << 16) |
        (static_cast<std::uint32_t>(
             content_type_bytes[2]) << 8) |
        static_cast<std::uint32_t>(
            content_type_bytes[3]);

    // STFS Title ID at offset 0x360.
    package_file.seekg(0x360);

    unsigned char title_id_bytes[4] = {};
    package_file.read(
        reinterpret_cast<char*>(
            title_id_bytes),
        4);

    if (!package_file) {
      return PackageValidationResult::kMetadataError;
    }

    std::uint32_t title_id =
        (static_cast<std::uint32_t>(
             title_id_bytes[0]) << 24) |
        (static_cast<std::uint32_t>(
             title_id_bytes[1]) << 16) |
        (static_cast<std::uint32_t>(
             title_id_bytes[2]) << 8) |
        static_cast<std::uint32_t>(
            title_id_bytes[3]);

    // Boom Boom Rocket Title ID = 5841086A
    if (title_id != 0x5841086A ||
        content_type != expected_content_type) {
      return PackageValidationResult::kWrongPackage;
    }

    return PackageValidationResult::kValid;
  }

  static bool SelectAndValidatePackage(
      bool dlc,
      std::filesystem::path& selected_path) {
    while (true) {
      wchar_t selected_file[MAX_PATH] = {};

      OPENFILENAMEW dialog = {};
      dialog.lStructSize = sizeof(dialog);
      dialog.hwndOwner = nullptr;
      dialog.lpstrFile = selected_file;
      dialog.nMaxFile = MAX_PATH;

      if (dlc) {
        dialog.lpstrFilter =
            L"Xbox 360 DLC Package\0*.*\0"
            L"All Files\0*.*\0";

        dialog.lpstrTitle =
            L"Select your Boom Boom Rock Pack DLC package";
      } else {
        dialog.lpstrFilter =
            L"Xbox 360 XBLA Package\0*.*\0"
            L"All Files\0*.*\0";

        dialog.lpstrTitle =
            L"Select your original Boom Boom Rocket XBLA package";
      }

      dialog.nFilterIndex = 1;
      dialog.Flags =
          OFN_FILEMUSTEXIST |
          OFN_PATHMUSTEXIST |
          OFN_NOCHANGEDIR;

      if (!GetOpenFileNameW(&dialog)) {
        return false;
      }

      std::filesystem::path package_path(
          selected_file);

      const std::uint32_t expected_content_type =
          dlc ? 0x00000002 : 0x000D0000;

      PackageValidationResult validation =
          ValidatePackage(
              package_path,
              expected_content_type);

      if (validation ==
          PackageValidationResult::kValid) {
        selected_path = package_path;
        return true;
      }

      const wchar_t* message = nullptr;
      const wchar_t* title = nullptr;

      switch (validation) {
        case PackageValidationResult::kCouldNotOpen:
          message =
              dlc
                  ? L"The selected DLC package could not "
                    L"be opened.\n\n"
                    L"Would you like to select another file?"
                  : L"The selected game package could not "
                    L"be opened.\n\n"
                    L"Would you like to select another file?";
          title = L"Invalid Package";
          break;

        case PackageValidationResult::kNotLive:
          message =
              L"The selected file is not a valid Xbox 360 "
              L"LIVE package.\n\n"
              L"Would you like to select another file?";
          title = L"Invalid Package";
          break;

        case PackageValidationResult::kMetadataError:
          message =
              L"The Xbox 360 package metadata could not "
              L"be read.\n\n"
              L"Would you like to select another file?";
          title = L"Invalid Package";
          break;

        case PackageValidationResult::kWrongPackage:
          message =
              dlc
                  ? L"The selected package is not the "
                    L"Boom Boom Rock Pack DLC.\n\n"
                    L"Would you like to select another file?"
                  : L"The selected package is not "
                    L"Boom Boom Rocket.\n\n"
                    L"Would you like to select another file?";
          title =
              dlc
                  ? L"Incorrect DLC"
                  : L"Incorrect Game";
          break;

        default:
          return false;
      }

      int retry = MessageBoxW(
          nullptr,
          message,
          title,
          MB_YESNO | MB_ICONERROR);

      if (retry != IDYES) {
        return false;
      }
    }
  }
#endif  // _WIN32 (legacy installer helpers)

  // The game's language files are UTF-16LE: they are handled as char16_t text
  // (wchar_t is 32-bit on Linux).
  // Settings > Player Name labels (setup/PcStrings.txt lines 109-193).
  static std::u16string PlayerNameStrings() {
    std::u16string lines =
        u"IDS_PC_PLAYER_NAME = Player Name\r\n"
        u"IDS_PC_NAME_TYPE = Type a Name\r\n"
        u"IDS_PC_NAME_CUSTOM = Custom Name\r\n"
        u"IDS_PC_NAME_SAVED = Custom Name";
    for (size_t i = 0; i < bbr::kBuiltInPlayerNames.size(); ++i) {
      const std::string line =
          bbr::BuiltInNameStringKey(i) + " = " + std::string(bbr::kBuiltInPlayerNames[i]);
      lines += u"\r\n" + std::u16string(line.begin(), line.end());  // ASCII only.
    }
    return lines;
  }

  // Graphics > Frame Rate labels (setup/PcStrings.txt lines 194-197) and Low
  // Effects (198-199), then Render Scale's 0.75x (200),
  // after the Player Name strings so no earlier ID moves. 60, 120 and 240 FPS
  // and Unlimited reuse the IDS_PC_FRAME_* lines near the top.
  static std::u16string FrameLimitStrings() {
    return u"\r\nIDS_PC_FRAME_RATE = Frame Rate"
           u"\r\nIDS_PC_FRAME_MONITOR = Display"
           u"\r\nIDS_PC_FRAME_90 = 90 FPS"
           u"\r\nIDS_PC_FRAME_180 = 180 FPS"
           u"\r\nIDS_PC_LOW_EFFECTS = Low Effects"
           u"\r\nIDS_PC_LOW_EFFECTS_HELP = Turns off background blur and glow. Faster on weak graphics chips."
           u"\r\nIDS_PC_SCALE_075X = 0.75x";
  }

  // The game loads its text once, at startup, so IDS_PC_NAME_SAVED is set
  // here to the typed name in use (or "Custom Name"). Only that line's value
  // changes; every string ID stays where it is. Call after the config loads.
  static void UpdateSavedPlayerNameText(const std::filesystem::path& assets_path) {
    const std::string value = bbr::SavedNameText(bbr::PlayerName(0));
    launch_saved_player_name_ = value;
    SetLanguageLine(assets_path, u"IDS_PC_NAME_SAVED", value);
  }

  // Frame Rate's Display choice shows the main display's refresh rate, e.g.
  // "Display (100)", read once at startup like the saved player name.
  static void UpdateDisplayRefreshText(const std::filesystem::path& assets_path) {
    uint32_t hz = 0;
#ifdef _WIN32
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode)) hz = mode.dmDisplayFrequency;
#else
    if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay())) {
      hz = uint32_t(mode->refresh_rate + 0.5f);
    }
#endif
    REXLOG_CAT_INFO(rex::log::core(), "BBR: main display refresh {} Hz (Frame Rate label)", hz);
    SetLanguageLine(assets_path, u"IDS_PC_FRAME_MONITOR", bbr::DisplayChoiceText(hz));
  }

  // Sets one string's value in every language file, keeping its ID. ASCII
  // values only.
  static void SetLanguageLine(const std::filesystem::path& assets_path, const std::u16string& key,
                              const std::string& value) {
    const std::u16string line = key + u" = " + std::u16string(value.begin(), value.end());
    for (const char16_t* language_file :
         {u"English.ini", u"French.ini", u"german.ini", u"Italian.ini", u"spanish.ini"}) {
      const auto ini_path = assets_path / "UI" / "Text" / language_file;
      std::ifstream input(ini_path, std::ios::binary | std::ios::ate);
      if (!input) continue;
      const auto file_size = static_cast<std::size_t>(input.tellg());
      if (file_size < 2 || (file_size % 2) != 0) continue;
      input.seekg(0);
      std::u16string text(file_size / 2, u'\0');
      input.read(reinterpret_cast<char*>(text.data()), static_cast<std::streamsize>(file_size));
      input.close();
      if (text.empty() || text[0] != 0xFEFF) continue;
      const auto start = text.find(u"\n" + key + u" =");
      if (start == std::u16string::npos) continue;
      const auto label_start = start + 1;
      const auto label_end = std::min(text.find_first_of(u"\r\n", label_start), text.size());
      if (text.compare(label_start, label_end - label_start, line) == 0) continue;
      text.replace(label_start, label_end - label_start, line);
      std::ofstream output(ini_path, std::ios::binary | std::ios::trunc);
      if (output)
        output.write(reinterpret_cast<const char*>(text.data()),
                     static_cast<std::streamsize>(text.size() * sizeof(char16_t)));
    }
  }

  static void EnsurePcSettingStrings(
      const std::filesystem::path& assets_path) {
    const char16_t* language_files[] = {
        u"English.ini",
        u"French.ini",
        u"german.ini",
        u"Italian.ini",
        u"spanish.ini",
    };

    const std::u16string pc_strings =
        std::u16string(u"IDS_PC_DISPLAY_MODE = Display Mode\r\n"
        u"IDS_PC_RESOLUTION = Resolution\r\n"
        u"IDS_PC_VSYNC = VSync\r\n"
        u"IDS_PC_FRAME_LIMIT = Show FPS\r\n"
        u"IDS_PC_FULLSCREEN = Fullscreen\r\n"
        u"IDS_PC_WINDOWED = Windowed\r\n"
        u"IDS_PC_RES_720P = 1280x720\r\n"
        u"IDS_PC_RES_1080P = 1920x1080\r\n"
        u"IDS_PC_RES_1440P = 2560x1440\r\n"
        u"IDS_PC_RES_2160P = 3840x2160\r\n"
        u"IDS_PC_FRAME_UNLIMITED = Unlimited\r\n"
        u"IDS_PC_FRAME_60 = 60 FPS\r\n"
        u"IDS_PC_FRAME_120 = 120 FPS\r\n"
        u"IDS_PC_FRAME_144 = 144 FPS\r\n"
        u"IDS_PC_FRAME_165 = 165 FPS\r\n"
        u"IDS_PC_FRAME_240 = 240 FPS\r\n"
        u"IDS_PC_KEYBOARD_CONTROLS = Keyboard Controls\r\n"
        u"IDS_PC_KEYS_MOVE = D-pad: W A S D or Arrow keys\r\n"
        u"IDS_PC_KEYS_START = Start: Enter (Space in menus)\r\n"
        u"IDS_PC_KEYS_PAUSE = Pause / Resume: Esc during gameplay\r\n"
        u"IDS_PC_KEYS_A = A: E or Left mouse button\r\n"
        u"IDS_PC_KEYS_B = B: B, Backspace or Right mouse button\r\n"
        u"IDS_PC_KEYS_X = X: X key\r\n"
        u"IDS_PC_KEYS_Y = Y: Y key\r\n"
        u"IDS_PC_KEYS_MENU_ESC = Esc: Back in menus\r\n"
        u"IDS_PC_KEYS_PLAYER = Keyboard controls Player 1\r\n"
        u"IDS_PC_TIMING_CALIBRATION = Timing Calibration\r\n"
        u"IDS_PC_TIMING_OFFSET = Timing Offset\r\n"
        u"IDS_PC_TIMING_INFO = Adjust note judgement for your display / audio.\r\n"
        u"IDS_PC_TIMING_LATE = Positive offset: accept later hits.\r\n"
        u"IDS_PC_TIMING_EARLY = Negative offset: accept earlier hits.\r\n"
        u"IDS_PC_TIMING_KEYS = Left / Right: adjust   X: reset   A: save\r\n"
        u"IDS_PC_TIMING_NEXT_SONG = Changes apply from your next song. B cancels.\r\n"
        u"IDS_PC_TIMING_VALUE_0 = -200 ms\r\n"
        u"IDS_PC_TIMING_VALUE_1 = -190 ms\r\n"
        u"IDS_PC_TIMING_VALUE_2 = -180 ms\r\n"
        u"IDS_PC_TIMING_VALUE_3 = -170 ms\r\n"
        u"IDS_PC_TIMING_VALUE_4 = -160 ms\r\n"
        u"IDS_PC_TIMING_VALUE_5 = -150 ms\r\n"
        u"IDS_PC_TIMING_VALUE_6 = -140 ms\r\n"
        u"IDS_PC_TIMING_VALUE_7 = -130 ms\r\n"
        u"IDS_PC_TIMING_VALUE_8 = -120 ms\r\n"
        u"IDS_PC_TIMING_VALUE_9 = -110 ms\r\n"
        u"IDS_PC_TIMING_VALUE_10 = -100 ms\r\n"
        u"IDS_PC_TIMING_VALUE_11 = -90 ms\r\n"
        u"IDS_PC_TIMING_VALUE_12 = -80 ms\r\n"
        u"IDS_PC_TIMING_VALUE_13 = -70 ms\r\n"
        u"IDS_PC_TIMING_VALUE_14 = -60 ms\r\n"
        u"IDS_PC_TIMING_VALUE_15 = -50 ms\r\n"
        u"IDS_PC_TIMING_VALUE_16 = -40 ms\r\n"
        u"IDS_PC_TIMING_VALUE_17 = -30 ms\r\n"
        u"IDS_PC_TIMING_VALUE_18 = -20 ms\r\n"
        u"IDS_PC_TIMING_VALUE_19 = -10 ms\r\n"
        u"IDS_PC_TIMING_VALUE_20 = 0 ms\r\n"
        u"IDS_PC_TIMING_VALUE_21 = +10 ms\r\n"
        u"IDS_PC_TIMING_VALUE_22 = +20 ms\r\n"
        u"IDS_PC_TIMING_VALUE_23 = +30 ms\r\n"
        u"IDS_PC_TIMING_VALUE_24 = +40 ms\r\n"
        u"IDS_PC_TIMING_VALUE_25 = +50 ms\r\n"
        u"IDS_PC_TIMING_VALUE_26 = +60 ms\r\n"
        u"IDS_PC_TIMING_VALUE_27 = +70 ms\r\n"
        u"IDS_PC_TIMING_VALUE_28 = +80 ms\r\n"
        u"IDS_PC_TIMING_VALUE_29 = +90 ms\r\n"
        u"IDS_PC_TIMING_VALUE_30 = +100 ms\r\n"
        u"IDS_PC_TIMING_VALUE_31 = +110 ms\r\n"
        u"IDS_PC_TIMING_VALUE_32 = +120 ms\r\n"
        u"IDS_PC_TIMING_VALUE_33 = +130 ms\r\n"
        u"IDS_PC_TIMING_VALUE_34 = +140 ms\r\n"
        u"IDS_PC_TIMING_VALUE_35 = +150 ms\r\n"
        u"IDS_PC_TIMING_VALUE_36 = +160 ms\r\n"
        u"IDS_PC_TIMING_VALUE_37 = +170 ms\r\n"
        u"IDS_PC_TIMING_VALUE_38 = +180 ms\r\n"
        u"IDS_PC_TIMING_VALUE_39 = +190 ms\r\n"
        u"IDS_PC_TIMING_VALUE_40 = +200 ms\r\n"
        u"IDS_PC_RESET_DISPLAY = Reset Display Settings\r\n"
        u"IDS_PC_PLAYER_ONE_NAME = Player 1 Name\r\n"
        u"IDS_PC_PLAYER_TWO_NAME = Player 2 Name\r\n"
        u"IDS_PC_PRESS_A = Press A\r\n"
        u"IDS_PC_PRESS_ANY_KEY = Press Any Key\r\n"
        u"IDS_PC_KEYS_BONUS = Bonus Run: Space during gameplay\r\n"
        u"IDS_PC_MANAGE_FILES = Manage Game Files\r\n"
        u"IDS_PC_RENDER_SCALE = Render Scale\r\n"
        u"IDS_PC_SCALE_AUTO = Auto\r\n"
        u"IDS_PC_SCALE_1X = 1x\r\n"
        u"IDS_PC_SCALE_2X = 2x\r\n"
        u"IDS_PC_SCALE_3X = 3x\r\n"
        u"IDS_PC_UPSCALING = Upscaling\r\n"
        u"IDS_PC_BILINEAR = Bilinear\r\n"
        u"IDS_PC_FSR = FSR 1\r\n"
        u"IDS_PC_CAS = CAS\r\n"
        u"IDS_PC_ANTI_ALIASING = Anti-Aliasing\r\n"
        u"IDS_PC_FXAA = FXAA\r\n"
        u"IDS_PC_FXAA_HIGH = FXAA High\r\n"
        u"IDS_PC_TEXTURE_FILTER = Texture Filter\r\n"
        u"IDS_PC_FILTER_DEFAULT = Default\r\n"
        u"IDS_PC_SCALE_4X = 4x\r\n"
        u"IDS_PC_SCALE_8X = 8x\r\n"
        u"IDS_PC_SCALE_16X = 16x\r\n"
        u"IDS_PC_ASPECT_RATIO = Aspect Ratio\r\n"
        u"IDS_PC_ASPECT_16X9 = 16:9\r\n"
        u"IDS_PC_ASPECT_4X3 = 4:3\r\n"
        u"IDS_PC_ASPECT_4X3_NATIVE = 4:3 Native (Restart)\r\n"
        u"IDS_PC_ASPECT_21X9 = 21:9\r\n"
        u"IDS_PC_ASPECT_32X9 = 32:9\r\n"
        u"IDS_PCGRAPH = Graphics\r\n"
        u"IDS_PC_RUN_SETUP = Run Setup\r\n"
        u"IDS_PC_CHECK_UPDATES = Check for Updates\r\n"
        u"IDS_PC_SELECT_MUSIC = Select Music\r\n") + PlayerNameStrings() + FrameLimitStrings();

    for (const char16_t* language_file : language_files) {
      const auto ini_path =
          assets_path / "UI" / "Text" / language_file;

      std::ifstream input(
          ini_path,
          std::ios::binary | std::ios::ate);

      if (!input) {
        continue;
      }

      const auto file_size =
          static_cast<std::size_t>(input.tellg());

      if (file_size < sizeof(char16_t) ||
          ((file_size - sizeof(char16_t)) % sizeof(char16_t)) != 0) {
        continue;
      }

      input.seekg(0);

      char16_t bom = 0;
      input.read(
          reinterpret_cast<char*>(&bom),
          sizeof(bom));

      if (bom != 0xFEFF) {
        continue;
      }

      std::u16string text(
          (file_size - sizeof(char16_t)) / sizeof(char16_t),
          u'\0');

      input.read(
          reinterpret_cast<char*>(text.data()),
          static_cast<std::streamsize>(
              text.size() * sizeof(char16_t)));
      input.close();

      // Upgrade older portable installations without duplicating or shifting
      // their existing string IDs. Append new IDs in the authored order only.
      bool changed = false;
      for (size_t start=0; start<pc_strings.size();) {
        const auto end = pc_strings.find(u"\r\n", start);
        const auto line = pc_strings.substr(start, end == std::u16string::npos
            ? std::u16string::npos : end-start);
        const auto separator = line.find(u" =");
        if (separator != std::u16string::npos &&
            text.find(line.substr(0,separator)+u" =") == std::u16string::npos) {
          if (!text.empty() && text.back()!=u'\n') text+=u"\r\n";
          text += line+u"\r\n";
          changed = true;
        } else if (line.starts_with(u"IDS_PC_KEYS_MOVE =") ||
                   line.starts_with(u"IDS_PC_KEYS_START =") ||
                   line.starts_with(u"IDS_PC_ASPECT_21X9 =") ||
                   line.starts_with(u"IDS_PC_ASPECT_32X9 =")) {
          // Existing installations need revised keyboard help and the live
          // 21:9/32:9 labels (once "(Restart)") too. Replace only the value in
          // place, preserving every numeric string-table ID.
          const auto label_start = text.find(line.substr(0,separator)+u" =");
          const auto label_end = text.find_first_of(u"\r\n",label_start);
          const auto length = (label_end == std::u16string::npos ? text.size() : label_end)-label_start;
          if (text.compare(label_start,length,line)!=0) {
            text.replace(label_start,length,line);
            changed = true;
          }
        }
        if (end == std::u16string::npos) break;
        start = end+2;
      }
      // Visualiser: the Xbox music library becomes music files on the PC, picked
      // with X (keyboard or controller). Whole English lines only, so the string
      // IDs and other languages are untouched.
      static constexpr std::pair<std::u16string_view, std::u16string_view> kVisualiserText[] = {
          {u"IDS_VISUALISER_INFO = Play music from your Xbox 360 hard-drive and enjoy a synchronised fireworks display",
           u"IDS_VISUALISER_INFO = Play music files from your PC and enjoy a synchronised fireworks display"},
          {u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Press the ~~{J}~~ button to select music tracks to play to a spectacular firework show.",
           u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Choose Select Music here or in the pause menu to play music files from your PC to a spectacular firework show."},
          // Wording from an earlier test build of this change.
          {u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Press X on your keyboard or controller to choose music files from your PC for a spectacular firework show.",
           u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Choose Select Music here or in the pause menu to play music files from your PC to a spectacular firework show."},
          {u"IDS_CHOOSE_J_TRACK = ~~{J}~~ Select music", u"IDS_CHOOSE_J_TRACK = ~~{X}~~ Select music"},
#ifndef _WIN32
          // Linux test builds before own music played there said it was
          // Windows-only: back to the PC wording.
          {u"IDS_VISUALISER_INFO = Watch the city at night. Your own music with fireworks is in the Windows version only, for now",
           u"IDS_VISUALISER_INFO = Play music files from your PC and enjoy a synchronised fireworks display"},
          {u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Playing your own music files to a firework show is only in the Windows version for now.",
           u"IDS_VISUALISER_INFO = Welcome to the Boom Boom Rocket Visualiser.  Choose Select Music here or in the pause menu to play music files from your PC to a spectacular firework show."},
          {u"IDS_VISUALIZER_INFO = Sit back and relax over the city at night. Your own music is Windows-only for now.",
           u"IDS_VISUALIZER_INFO = Sit back and relax with a firework display set to your own music."},
          {u"IDS_CHOOSE_J_TRACK = ", u"IDS_CHOOSE_J_TRACK = ~~{X}~~ Select music"},
#endif
      };
      for (const auto& [from, to] : kVisualiserText) {
        for (size_t at = text.find(from); at != std::u16string::npos; at = text.find(from, at + to.size())) {
          const size_t end = at + from.size();
          if (end < text.size() && text[end] != u'\r' && text[end] != u'\n') continue;  // Whole line.
          text.replace(at, from.size(), to);
          changed = true;
        }
      }
      if (!changed) continue;

      std::ofstream output(
          ini_path,
          std::ios::binary | std::ios::trunc);

      if (!output) {
        continue;
      }

      output.write(
          reinterpret_cast<const char*>(&bom),
          sizeof(bom));
      output.write(
          reinterpret_cast<const char*>(text.data()),
          static_cast<std::streamsize>(
              text.size() * sizeof(char16_t)));
    }
  }

#ifdef _WIN32
  static bool InstallBaseGame(
      const std::filesystem::path& app_directory,
      const std::filesystem::path& assets_path,
      const std::filesystem::path& temp_path,
      const std::filesystem::path& extractor_path) {
    if (!std::filesystem::exists(
            extractor_path)) {
      MessageBoxW(
          nullptr,
          L"The game data extraction tool could not be found.\n\n"
          L"Please reinstall the Boom Boom Rocket package.",
          L"Setup Error",
          MB_OK | MB_ICONERROR);

      return false;
    }

    std::filesystem::path package_path;

    if (!SelectAndValidatePackage(
            false,
            package_path)) {
      return false;
    }

    std::error_code error;

    // Always extract into a temporary directory.
    std::filesystem::remove_all(
        temp_path,
        error);

    error.clear();

    std::filesystem::create_directories(
        temp_path,
        error);

    if (error) {
      MessageBoxW(
          nullptr,
          L"Could not create the temporary extraction folder.",
          L"Installation Failed",
          MB_OK | MB_ICONERROR);

      return false;
    }

    std::wstring command_line =
        L"powershell.exe -NoProfile "
        L"-ExecutionPolicy Bypass "
        L"-File \"" +
        extractor_path.wstring() +
        L"\" -Path \"" +
        package_path.wstring() +
        L"\" -OutputDir \"" +
        temp_path.wstring() +
        L"\"";

    std::vector<wchar_t> command_buffer(
        command_line.begin(),
        command_line.end());

    command_buffer.push_back(L'\0');

    STARTUPINFOW startup_info = {};
    startup_info.cb = sizeof(startup_info);

    PROCESS_INFORMATION process_info = {};

    BOOL process_created =
        CreateProcessW(
            nullptr,
            command_buffer.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            app_directory.c_str(),
            &startup_info,
            &process_info);

    if (!process_created) {
      std::filesystem::remove_all(
          temp_path,
          error);

      MessageBoxW(
          nullptr,
          L"The Xbox 360 package extractor could not be started.",
          L"Installation Failed",
          MB_OK | MB_ICONERROR);

      return false;
    }

    WaitForSingleObject(
        process_info.hProcess,
        INFINITE);

    DWORD exit_code = 1;

    GetExitCodeProcess(
        process_info.hProcess,
        &exit_code);

    CloseHandle(
        process_info.hThread);

    CloseHandle(
        process_info.hProcess);

    if (exit_code != 0) {
      std::filesystem::remove_all(
          temp_path,
          error);

      MessageBoxW(
          nullptr,
          L"The Xbox 360 package could not be extracted.",
          L"Installation Failed",
          MB_OK | MB_ICONERROR);

      return false;
    }

    // Confirm expected Boom Boom Rocket files exist.
    bool valid_game =
        std::filesystem::exists(
            temp_path / "default.xex") &&
        std::filesystem::exists(
            temp_path /
            "Content" /
            "contents.txt") &&
        std::filesystem::exists(
            temp_path /
            "UI" /
            "Text" /
            "English.ini") &&
        std::filesystem::exists(
            temp_path /
            "Textures" /
            "CityTextures.xpr");

    if (!valid_game) {
      std::filesystem::remove_all(
          temp_path,
          error);

      MessageBoxW(
          nullptr,
          L"The package was extracted, but it does not "
          L"contain the expected Boom Boom Rocket game data.",
          L"Incorrect Game",
          MB_OK | MB_ICONERROR);

      return false;
    }

    // Install extracted game data.
    std::filesystem::remove_all(
        assets_path,
        error);

    error.clear();

    std::filesystem::rename(
        temp_path,
        assets_path,
        error);

    if (error) {
      MessageBoxW(
          nullptr,
          L"The extracted Boom Boom Rocket game data "
          L"could not be installed.",
          L"Installation Failed",
          MB_OK | MB_ICONERROR);

      return false;
    }

    EnsurePcSettingStrings(assets_path);

    return true;
  }
#endif  // _WIN32

  void UpdateMainMenuText(
      const std::filesystem::path& assets_path,
      const std::filesystem::path& user_data_root) {
    const auto dlc_root =
        user_data_root /
        "0000000000000000" /
        "5841086A" /
        "00000002";

    bool dlc_installed = false;
    std::error_code error;

    if (std::filesystem::exists(dlc_root, error)) {
      std::filesystem::recursive_directory_iterator it(
          dlc_root,
          std::filesystem::directory_options::skip_permission_denied,
          error);

      const std::filesystem::recursive_directory_iterator end;

      while (it != end) {
        if (!error &&
            it->is_regular_file(error) &&
            it->path().filename() == L"CanonInDMajor.xma") {
          dlc_installed = true;
          break;
        }

        error.clear();
        it.increment(error);
      }
    }

    dlc_installed_ = dlc_installed;
    const auto ini_path =
        assets_path /
        "UI" /
        "Text" /
        "English.ini";

    std::ifstream input(
        ini_path,
        std::ios::binary | std::ios::ate);

    if (!input) {
      return;
    }

    const auto file_size =
        static_cast<std::size_t>(input.tellg());

    if (file_size < sizeof(char16_t) ||
        ((file_size - sizeof(char16_t)) % sizeof(char16_t)) != 0) {
      return;
    }

    input.seekg(0);

    char16_t bom = 0;
    input.read(
        reinterpret_cast<char*>(&bom),
        sizeof(bom));

    if (bom != 0xFEFF) {
      return;
    }

    std::u16string text(
        (file_size - sizeof(char16_t)) / sizeof(char16_t),
        u'\0');

    input.read(
        reinterpret_cast<char*>(text.data()),
        static_cast<std::streamsize>(
            text.size() * sizeof(char16_t)));

    input.close();

    const std::u16string key =
        u"IDS_DOWNLOADABLE_CONTENT_INFO = ";

    const auto start = text.find(key);

    if (start == std::u16string::npos) {
      return;
    }

    auto end_of_line =
        text.find_first_of(u"\r\n", start);

    if (end_of_line == std::u16string::npos) {
      end_of_line = text.size();
    }

    const std::u16string message =
        dlc_installed
            ? u"Boom Boom Rock Pack DLC is already installed."
            : u"Select to install your Boom Boom Rock Pack DLC.";

    text.replace(
        start,
        end_of_line - start,
        key + message);

    // Replace values in place so the game's string table IDs remain unchanged.
    const auto replace_menu_label = [&text](
        const std::u16string& label_key,
        const std::u16string& value) {
      const auto label_start = text.find(label_key);
      if (label_start == std::u16string::npos) {
        return;
      }
      const auto label_end = text.find_first_of(u"\r\n", label_start);
      text.replace(
          label_start,
          (label_end == std::u16string::npos ? text.size() : label_end) - label_start,
          label_key + value);
    };
    replace_menu_label(u"IDS_RETURN_TO_ARCADE = ", u"Exit Game");
    replace_menu_label(u"IDS_DOWNLOADABLE_CONTENT = ", u"Download Content");
    replace_menu_label(u"IDS_CONTROLS = ", u"Gamepad Controls");
    replace_menu_label(u"IDS_MULTI_PLAYER_INFO = ", u"Battle against a friend locally. Connect two controllers.");
    replace_menu_label(u"IDS_NOT_ENOUGH_USERS = ",
        u"Local multiplayer requires two controllers. Connect both controllers, then restart Boom Boom Rocket if Player 2 is not detected.");
    replace_menu_label(u"IDS_PROFILES_CHANGED = ",
        u"A controller was disconnected. Reconnect both controllers, then press Start to reload the local profiles.");
    replace_menu_label(
        u"IDS_RETURN_TO_ARCADE_INFO = ",
        u"Quit Boom Boom Rocket and return to desktop.");

    std::ofstream output(
        ini_path,
        std::ios::binary | std::ios::trunc);

    if (!output) {
      return;
    }

    bom = 0xFEFF;

    output.write(
        reinterpret_cast<const char*>(&bom),
        sizeof(bom));

    output.write(
        reinterpret_cast<const char*>(text.data()),
        static_cast<std::streamsize>(
            text.size() * sizeof(char16_t)));
  }
  bool install_base_mode_ = false;
  std::unique_ptr<BbrTitleVersion> title_version_;
  ImFont* version_font_ = nullptr;
  bool install_dlc_mode_ = false;
  bool dlc_install_only_mode_ = false;

  std::filesystem::path pending_dlc_path_;
};
