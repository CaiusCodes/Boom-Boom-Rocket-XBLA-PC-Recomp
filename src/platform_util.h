#pragma once
// Small platform helpers shared by the Windows and Linux builds.

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <SDL3/SDL_messagebox.h>
#endif

namespace bbr {

// The running executable (resources/boom_boom_rocket[.exe] in a release).
inline std::filesystem::path ExecutablePath() {
#ifdef _WIN32
  wchar_t path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return std::filesystem::path(std::wstring(path, length));
#else
  std::error_code error;
  return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
}

#ifndef _WIN32
// A simple message box (Windows code calls MessageBoxW itself). UTF-8 text.
inline void ShowMessage(const char* title, const std::string& text, bool warning = false) {
  if (!SDL_ShowSimpleMessageBox(warning ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION, title,
                                text.c_str(), nullptr)) {
    std::fprintf(stderr, "%s: %s\n", title, text.c_str());
  }
}
#endif

// A bold sans-serif system font for the small title-screen labels, or empty.
// Windows: Segoe UI Bold. Linux: a common bold sans font, else fontconfig's pick.
inline std::filesystem::path SystemBoldFont() {
  std::error_code error;
#ifdef _WIN32
  char windows_dir[MAX_PATH]{};
  if (!GetWindowsDirectoryA(windows_dir, MAX_PATH)) return {};
  const auto font = std::filesystem::path(windows_dir) / "Fonts" / "segoeuib.ttf";
  return std::filesystem::is_regular_file(font, error) ? font : std::filesystem::path();
#else
  for (const char* candidate : {
           "/usr/share/fonts/noto/NotoSans-Bold.ttf",            // SteamOS, Arch
           "/usr/share/fonts/TTF/NotoSans-Bold.ttf",
           "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",   // Debian, Ubuntu
           "/usr/share/fonts/google-noto/NotoSans-Bold.ttf",     // Fedora
           "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
           "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
           "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
           "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
           "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
       }) {
    if (std::filesystem::is_regular_file(candidate, error)) return candidate;
  }
  // fontconfig's choice (TrueType/OpenType only; ImGui reads no other format).
  std::string path;
  if (FILE* pipe = popen("fc-match -f '%{file}' 'sans:bold' 2>/dev/null", "r")) {
    char buffer[512];
    while (std::fgets(buffer, sizeof(buffer), pipe)) path += buffer;
    pclose(pipe);
  }
  const auto ext = std::filesystem::path(path).extension().string();
  if ((ext == ".ttf" || ext == ".otf" || ext == ".TTF" || ext == ".OTF") &&
      std::filesystem::is_regular_file(path, error)) {
    return path;
  }
  return {};
#endif
}

}  // namespace bbr
