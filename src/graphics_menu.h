#pragma once
// In-game Graphics menu: an ImGui panel drawn on the UI thread over the game.
// It opens with F2 anywhere, with R3 or the on-screen button on the game's
// Settings screen, and changes settings as soon as they are picked. Only the
// aspect ratio needs a restart (the runtime reads it when the game starts).
//
// The game's own Settings rows live in translated guest code, so this panel
// is native instead of extra guest rows. While it is open it is an ImGui
// modal popup, which the runtime treats as exclusive: the game receives no
// pad, keyboard or mouse input until it closes.
#include "aspect_ratio.h"
#include "graphics_options.h"
#include "title_screen_state.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include <SDL3/SDL_gamepad.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>

namespace bbr {
// True while the game's Settings screen (Options\Options.lua) is the current
// UI script. Written on the guest thread, read on the UI thread.
inline std::atomic<bool> settings_screen_active{false};
// True while the Graphics menu, or its Settings-screen button under the
// mouse, should keep input from reaching the game.
inline std::atomic<bool> graphics_menu_wants_input{false};
}  // namespace bbr

class BbrGraphicsMenu final : public rex::ui::ImGuiDialog {
 public:
  struct Hooks {
    // Persist the config file.
    std::function<void()> save;
    // bbr_render_scale changed: update resolution_scale and rebuild the GPU
    // context (off the UI thread).
    std::function<void()> apply_render_scale;
    // A present_* setting changed: rebuild the presenter paint config. Called
    // on the UI thread.
    std::function<void()> reload_presenter;
    // Restore every option to the low-end defaults.
    std::function<void()> reset_defaults;
    // "1920x1080 window" style description of the output.
    std::function<std::string()> describe_output;
  };

  BbrGraphicsMenu(rex::ui::ImGuiDrawer* drawer, ImFont* font, Hooks hooks)
      : ImGuiDialog(drawer), font_(font), hooks_(std::move(hooks)) {
    startup_aspect_ = rex::cvar::GetFlagByName("bbr_aspect_ratio");
    startup_aspect_method_ = rex::cvar::GetFlagByName("bbr_aspect_method");
  }

  // Any thread. Toggles the menu on the next UI frame.
  void RequestToggle() { toggle_requested_.store(true, std::memory_order_relaxed); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    const bbr::ContentBox box =
        bbr::FitContent(io.DisplaySize.x, io.DisplaySize.y, bbr::visible_aspect.load(std::memory_order_relaxed));
    scale_ = std::max(box.height / 720.f, 0.5f);
    PollGamepads();
    if (toggle_requested_.exchange(false, std::memory_order_relaxed)) {
      if (open_) {
        BeginClose();
      } else {
        Open();
      }
    }
    bool hint_hovered = false;
    if (!open_) {
      hint_hovered = DrawSettingsHint(io, box);
    } else {
      FeedGamepadNavigation(io);
      DrawMenu(io);
    }
    bbr::graphics_menu_wants_input.store(open_ || hint_hovered, std::memory_order_relaxed);
  }

 private:
  static constexpr const char* kPopupId = "Graphics##bbr";

  struct PadState {
    bool south = false, east = false, north = false, west = false;
    bool up = false, down = false, left = false, right = false;
    bool right_stick = false;
    float lx = 0, ly = 0;
  };

  void Open() {
    open_ = true;
    close_pending_ = false;
    popup_opened_ = false;
    // Ignore a button that is already held (the one that opened the menu).
    ignore_east_until_release_ = pad_.east;
  }

  // Close once the closing button or key is released (see CloseKeysReleased).
  void BeginClose() { close_pending_ = true; }

  void FinishClose(ImGuiIO& io) {
    open_ = false;
    close_pending_ = false;
    for (ImGuiKey key : kNavKeys) io.AddKeyEvent(key, false);
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    if (dirty_ && hooks_.save) hooks_.save();
    dirty_ = false;
  }

  // Reads every connected pad on the UI thread. The runtime's SDL driver has
  // already opened them; SDL_GetGamepadFromID does not open new handles.
  void PollGamepads() {
    PadState state;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i) {
      SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]);
      if (!pad) continue;
      auto button = [pad](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
      state.south |= button(SDL_GAMEPAD_BUTTON_SOUTH);
      state.east |= button(SDL_GAMEPAD_BUTTON_EAST);
      state.north |= button(SDL_GAMEPAD_BUTTON_NORTH);
      state.west |= button(SDL_GAMEPAD_BUTTON_WEST);
      state.up |= button(SDL_GAMEPAD_BUTTON_DPAD_UP);
      state.down |= button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
      state.left |= button(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
      state.right |= button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
      state.right_stick |= button(SDL_GAMEPAD_BUTTON_RIGHT_STICK);
      const float lx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
      const float ly = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
      if (std::abs(lx) > std::abs(state.lx)) state.lx = lx;
      if (std::abs(ly) > std::abs(state.ly)) state.ly = ly;
    }
    SDL_free(ids);
    // R3 on the Settings screen opens the menu (it has no use in menus).
    if (state.right_stick && !pad_.right_stick && !open_ &&
        bbr::settings_screen_active.load(std::memory_order_relaxed) &&
        !bbr::gameplay_screen_active.load(std::memory_order_relaxed)) {
      toggle_requested_.store(true, std::memory_order_relaxed);
    }
    pad_ = state;
  }

  static constexpr ImGuiKey kNavKeys[] = {
      ImGuiKey_GamepadFaceDown,  ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadFaceUp,
      ImGuiKey_GamepadFaceLeft,  ImGuiKey_GamepadDpadUp,    ImGuiKey_GamepadDpadDown,
      ImGuiKey_GamepadDpadLeft,  ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickUp,
      ImGuiKey_GamepadLStickDown, ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight,
  };

  // The SDK's ImGui backend has no gamepad input, so feed it while open.
  // Events queued here are seen on the next frame.
  void FeedGamepadNavigation(ImGuiIO& io) {
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    if (!pad_.east) ignore_east_until_release_ = false;
    const bool east = pad_.east && !ignore_east_until_release_;
    io.AddKeyEvent(ImGuiKey_GamepadFaceDown, pad_.south);
    io.AddKeyEvent(ImGuiKey_GamepadFaceRight, false);  // B closes the menu below.
    io.AddKeyEvent(ImGuiKey_GamepadFaceUp, pad_.north);
    io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, pad_.west);
    io.AddKeyEvent(ImGuiKey_GamepadDpadUp, pad_.up);
    io.AddKeyEvent(ImGuiKey_GamepadDpadDown, pad_.down);
    io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, pad_.left);
    io.AddKeyEvent(ImGuiKey_GamepadDpadRight, pad_.right);
    auto stick = [&io](ImGuiKey key, float value) {
      io.AddKeyAnalogEvent(key, value > 0.35f, value > 0.35f ? value : 0.f);
    };
    stick(ImGuiKey_GamepadLStickLeft, -pad_.lx);
    stick(ImGuiKey_GamepadLStickRight, pad_.lx);
    stick(ImGuiKey_GamepadLStickUp, -pad_.ly);
    stick(ImGuiKey_GamepadLStickDown, pad_.ly);
    if (east) BeginClose();
  }

  // Every key or button that can close the menu (B, A on Close, Esc, F2,
  // Enter/Space on Close, a mouse click) must be up before the game sees
  // input again, or it would act on that press too.
  bool CloseKeysReleased() const {
    return !pad_.east && !pad_.south && !ImGui::IsKeyDown(ImGuiKey_Escape) &&
           !ImGui::IsKeyDown(ImGuiKey_F2) && !ImGui::IsKeyDown(ImGuiKey_Enter) &&
           !ImGui::IsKeyDown(ImGuiKey_KeypadEnter) && !ImGui::IsKeyDown(ImGuiKey_Space) &&
           !ImGui::IsMouseDown(ImGuiMouseButton_Left);
  }

  // A small button on the game's Settings screen. It only takes input while
  // the mouse is over it, so the game's own mouse support keeps working.
  bool DrawSettingsHint(ImGuiIO& io, const bbr::ContentBox& box) {
    if (!bbr::settings_screen_active.load(std::memory_order_relaxed) ||
        bbr::gameplay_screen_active.load(std::memory_order_relaxed)) {
      return false;
    }
    const float size = 17.f * scale_;
    const char* text = bbr::physical_controller_connected.load(std::memory_order_relaxed)
                           ? "Graphics settings  (R3 / F2)"
                           : "Graphics settings  (F2)";
    ImFont* font = font_ ? font_ : ImGui::GetFont();
    const ImVec2 text_size = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    const ImVec2 pad(10.f * scale_, 6.f * scale_);
    const ImVec2 max(box.left + box.width - 24.f * scale_, box.top + box.height - 24.f * scale_);
    const ImVec2 min(max.x - text_size.x - pad.x * 2, max.y - text_size.y - pad.y * 2);
    const bool hovered = io.MousePos.x >= min.x && io.MousePos.x < max.x &&
                         io.MousePos.y >= min.y && io.MousePos.y < max.y;
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(min, max, hovered ? IM_COL32(40, 110, 140, 230) : IM_COL32(10, 30, 45, 200),
                        6.f * scale_);
    draw->AddRect(min, max, IM_COL32(120, 210, 235, hovered ? 255 : 160), 6.f * scale_, 0,
                  1.5f * scale_);
    draw->AddText(font, size, ImVec2(min.x + pad.x, min.y + pad.y), IM_COL32(220, 245, 250, 255),
                  text);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      toggle_requested_.store(true, std::memory_order_relaxed);
    }
    return hovered;
  }

  void DrawMenu(ImGuiIO& io) {
    if (!popup_opened_) {
      ImGui::OpenPopup(kPopupId);
      popup_opened_ = true;
    }
    ImGui::PushFont(font_, 16.f * scale_);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.f * scale_, 14.f * scale_));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.f * scale_, 5.f * scale_));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.f * scale_, 8.f * scale_));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.f * scale_);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f * scale_);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * .5f, io.DisplaySize.y * .5f),
                            ImGuiCond_Always, ImVec2(.5f, .5f));
    ImGui::SetNextWindowSize(ImVec2(580.f * scale_, 0.f), ImGuiCond_Always);
    if (ImGui::BeginPopupModal(kPopupId, nullptr,
                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
      DrawRows();
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) BeginClose();
      if (close_pending_ && CloseKeysReleased()) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    } else {
      // Closed by ImGui itself.
      BeginClose();
    }
    ImGui::PopStyleVar(5);
    ImGui::PopFont();
    if (close_pending_ && CloseKeysReleased()) FinishClose(io);
  }

  void Note(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.62f, .78f, .84f, 1.f));
    ImGui::PushTextWrapPos(0.f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
  }

  void Section(const char* title) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.55f, .9f, 1.f, 1.f));
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::Separator();
  }

  // A labelled combo bound to one setting. Returns true when it changed.
  template <size_t N>
  bool Combo(const char* label, const char* setting,
             const std::array<bbr::GraphicsChoice, N>& choices, size_t current) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(200.f * scale_);
    ImGui::SetNextItemWidth(-1.f);
    bool changed = false;
    const std::string id = std::string("##") + setting;
    if (ImGui::BeginCombo(id.c_str(), choices[current].label)) {
      for (size_t i = 0; i < N; ++i) {
        const bool selected = i == current;
        if (ImGui::Selectable(choices[i].label, selected) && !selected) {
          changed = rex::cvar::SetFlagByName(setting, choices[i].value);
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    if (changed) dirty_ = true;
    return changed;
  }

  void DrawRows() {
    Note("Changes apply straight away unless marked.");

    Section("Resolution and scaling");
    if (hooks_.describe_output) {
      const std::string output = "Output: " + hooks_.describe_output() +
                                 ". Change it with Resolution and Display Mode in Settings.";
      Note(output.c_str());
    }
    const auto scale_index = bbr::IntChoiceIndex(
        bbr::kRenderScaleChoices, rex::cvar::GetFlagByName("bbr_render_scale"),
        bbr::kRenderScaleDefault);
    if (Combo("Render scale", "bbr_render_scale", bbr::kRenderScaleChoices, scale_index) &&
        hooks_.apply_render_scale) {
      hooks_.apply_render_scale();
    }
    Note("Multiple of the original 1280x720. 2x and 3x are much sharper but cost far more "
         "GPU time. The picture may flash once while it switches.");

    const std::string effect = rex::cvar::GetFlagByName("present_effect");
    const auto effect_index = bbr::ChoiceIndex(bbr::kUpscaleChoices, effect);
    if (Combo("Upscaling", "present_effect", bbr::kUpscaleChoices, effect_index) &&
        hooks_.reload_presenter) {
      hooks_.reload_presenter();
    }
    if (effect == "cas" || effect == "fsr") {
      const bool fsr = effect == "fsr";
      const char* setting = fsr ? "present_fsr_sharpness_reduction" : "present_cas_additional_sharpness";
      const double value = bbr::ParseDouble(rex::cvar::GetFlagByName(setting), fsr ? .2 : 0.);
      float percent = fsr ? bbr::FsrReductionToPercent(value) : bbr::CasSharpnessToPercent(value);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted("Sharpness");
      ImGui::SameLine(200.f * scale_);
      ImGui::SetNextItemWidth(-1.f);
      if (ImGui::SliderFloat("##sharpness", &percent, 0.f, 100.f, "%.0f%%")) {
        const double next =
            fsr ? bbr::PercentToFsrReduction(percent) : bbr::PercentToCasSharpness(percent);
        char text[32];
        std::snprintf(text, sizeof(text), "%.3f", next);
        if (rex::cvar::SetFlagByName(setting, text)) {
          dirty_ = true;
          if (hooks_.reload_presenter) hooks_.reload_presenter();
        }
      }
    }
    Note("FSR 1 helps most when the window is larger than the render size (for example 1x "
         "in a 1440p window). CAS only sharpens.");

    Section("Image quality");
    Combo("Anti-aliasing", "swap_post_effect", bbr::kAntiAliasingChoices,
          bbr::ChoiceIndex(bbr::kAntiAliasingChoices, rex::cvar::GetFlagByName("swap_post_effect")));
    Note("FXAA smooths jagged edges for a small cost, and softens the picture a little.");
    Combo("Texture filtering", "anisotropic_override", bbr::kTextureFilterChoices,
          bbr::IntChoiceIndex(bbr::kTextureFilterChoices,
                              rex::cvar::GetFlagByName("anisotropic_override"), -1));
    Note("Anisotropic filtering keeps the track and floor textures sharp at an angle.");
    bool dither = rex::cvar::GetFlagByName("present_dither") == "true";
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Dithering");
    ImGui::SameLine(200.f * scale_);
    if (ImGui::Checkbox("Reduce colour banding##dither", &dither) &&
        rex::cvar::SetFlagByName("present_dither", dither ? "true" : "false")) {
      dirty_ = true;
      if (hooks_.reload_presenter) hooks_.reload_presenter();
    }

    Section("Picture shape (restart needed)");
    Combo("Aspect ratio", "bbr_aspect_ratio", bbr::kAspectChoices,
          bbr::ChoiceIndex(bbr::kAspectChoices, rex::cvar::GetFlagByName("bbr_aspect_ratio")));
    const std::string aspect = rex::cvar::GetFlagByName("bbr_aspect_ratio");
    if (aspect == "4:3") {
      Combo("4:3 method", "bbr_aspect_method", bbr::kAspectMethodChoices,
            bbr::ChoiceIndex(bbr::kAspectMethodChoices,
                             rex::cvar::GetFlagByName("bbr_aspect_method")));
    }
    if (aspect != startup_aspect_ ||
        (aspect == "4:3" && rex::cvar::GetFlagByName("bbr_aspect_method") != startup_aspect_method_)) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, .82f, .35f, 1.f));
      ImGui::TextUnformatted("Restart the game to use the new picture shape.");
      ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Low-end defaults") && hooks_.reset_defaults) {
      hooks_.reset_defaults();
      dirty_ = false;  // reset_defaults saves.
    }
    ImGui::SameLine();
    if (ImGui::Button("Close")) BeginClose();
    ImGui::SameLine();
    Note(bbr::physical_controller_connected.load(std::memory_order_relaxed) ? "B, Esc or F2 closes."
                                                                       : "Esc or F2 closes.");
  }

  ImFont* font_ = nullptr;  // Owned by the ImGui font atlas; may be null.
  Hooks hooks_;
  std::atomic<bool> toggle_requested_{false};
  bool open_ = false;
  bool popup_opened_ = false;
  bool close_pending_ = false;
  bool ignore_east_until_release_ = false;
  bool dirty_ = false;
  float scale_ = 1.f;
  PadState pad_;
  std::string startup_aspect_;
  std::string startup_aspect_method_;
};
