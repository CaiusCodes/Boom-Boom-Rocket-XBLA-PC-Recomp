#pragma once
// Settings > Player Name > Type a Name: a small text box drawn over the
// paused Settings page. The guest thread that asked for it waits until it
// closes (see BoomBoomRocketApp::EditPlayerName), so the game ignores input
// meanwhile. Enter or OK saves; Escape, Cancel, or B / Back on a controller
// cancels. Created and drawn on the UI thread only.
#include "player_name_options.h"
#include <SDL3/SDL_gamepad.h>
#include <imgui.h>
#include <rex/ui/imgui_dialog.h>
#include <algorithm>
#include <array>
#include <functional>
#include <string>

class BbrPlayerNameDialog final : public rex::ui::ImGuiDialog {
 public:
  // on_done(name) runs on the UI thread when the box closes; name is empty
  // when the player cancelled.
  BbrPlayerNameDialog(rex::ui::ImGuiDrawer* drawer, ImFont* font, const std::string& current,
                      std::function<void(std::string)> on_done)
      : ImGuiDialog(drawer), font_(font), on_done_(std::move(on_done)) {
    const std::string start = bbr::NormalizePlayerName(current, 0);
    start.copy(buffer_.data(), std::min(start.size(), bbr::kPlayerNameMaxLength));
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (done_) return;
    if (!opened_) {
      ImGui::OpenPopup(kTitle);
      opened_ = true;
    }
    const float scale = std::max(1.f, io.DisplaySize.y / 720.f);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(440.f * scale, 0.f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(12, 8, 28, 245));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(236, 64, 196, 255));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(20, 40, 70, 255));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(24, 92, 150, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(150, 40, 150, 255));
    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 140));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.f * scale, 16.f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.f * scale, 6.f * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.f * scale, 10.f * scale));
    ImGui::PushFont(font_, 20.f * scale);  // nullptr keeps the default font.

    if (ImGui::BeginPopupModal(kTitle, nullptr,
                               ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextColored(ImVec4(1.f, 0.55f, 0.95f, 1.f), "Player Name");
      ImGui::TextColored(ImVec4(0.75f, 0.9f, 1.f, 1.f),
                         "Up to 15 letters, numbers, spaces, - or _");
      if (!focused_) {
        ImGui::SetKeyboardFocusHere();
        focused_ = true;
      }
      ImGui::SetNextItemWidth(-1.f);
      const bool entered = ImGui::InputText(
          "##name", buffer_.data(), bbr::kPlayerNameMaxLength + 1,
          ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll |
              ImGuiInputTextFlags_CallbackCharFilter,
          [](ImGuiInputTextCallbackData* data) {
            return data->EventChar < 128 && bbr::IsPlayerNameCharacter(
                                                 static_cast<unsigned char>(data->EventChar))
                       ? 0
                       : 1;
          });
      const float button_width = (ImGui::GetContentRegionAvail().x - 10.f * scale) * 0.5f;
      const bool ok = ImGui::Button("OK", ImVec2(button_width, 0.f));
      ImGui::SameLine();
      const bool cancel = ImGui::Button("Cancel", ImVec2(button_width, 0.f));
      if (entered || ok) {
        Finish(bbr::NormalizePlayerName(buffer_.data(), 0));
      } else if (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape) || ControllerBackPressed()) {
        Finish({});
      }
      ImGui::EndPopup();
    } else {
      Finish({});
    }
    ImGui::PopFont();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(6);
    if (done_) Close();
  }

 private:
  static constexpr const char* kTitle = "BBR Player Name";

  void Finish(std::string name) {
    if (done_) return;
    done_ = true;
    if (ImGui::IsPopupOpen(kTitle)) ImGui::CloseCurrentPopup();
    if (on_done_) on_done_(std::move(name));
  }

  // B or Back on any controller cancels, so a pad-only player is never stuck.
  // It acts on release: the game resumes with the button up, so it does not
  // also see B and leave Settings. A button held when the box opens is
  // ignored until it is let go.
  bool ControllerBackPressed() {
    bool down = false;
    int count = 0;
    if (SDL_JoystickID* pads = SDL_GetGamepads(&count)) {
      for (int i = 0; i < count; ++i) {
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(pads[i])) {
          down |= SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST) ||
                  SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
        }
      }
      SDL_free(pads);
    }
    const bool released = !down && back_pressed_;
    if (!down) back_held_at_open_ = false;
    if (down && !back_held_at_open_) back_pressed_ = true;
    return released;
  }

  ImFont* font_ = nullptr;  // Owned by the ImGui font atlas.
  std::function<void(std::string)> on_done_;
  std::array<char, bbr::kPlayerNameMaxLength + 1> buffer_{};
  bool opened_ = false, focused_ = false, done_ = false;
  bool back_held_at_open_ = true, back_pressed_ = false;
};
