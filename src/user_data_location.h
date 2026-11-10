#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace bbr {

// Optional save folder chosen in the launcher's setup window. The launcher
// writes the folder's full path (UTF-8, one line) to
// resources\userdata-location.txt; no file means the default
// resources\userdata. Anything that is not a full path is ignored.
inline constexpr const char* kUserDataLocationFile = "userdata-location.txt";

inline std::filesystem::path ParseUserDataLocation(std::string text) {
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF) {
    text.erase(0, 3);
  }
  const auto first_line_end = text.find_first_of("\r\n");
  if (first_line_end != std::string::npos) text.resize(first_line_end);
  const auto is_space = [](char c) { return c == ' ' || c == '\t'; };
  while (!text.empty() && is_space(text.back())) text.pop_back();
  std::size_t start = 0;
  while (start < text.size() && is_space(text[start])) ++start;
  text.erase(0, start);
  if (text.empty()) return {};
  std::filesystem::path path(std::u8string(text.begin(), text.end()));
  if (!path.is_absolute()) return {};
  return path.lexically_normal();
}

inline std::filesystem::path ReadUserDataLocation(
    const std::filesystem::path& resources_directory) {
  std::ifstream file(resources_directory / kUserDataLocationFile,
                     std::ios::in | std::ios::binary);
  if (!file) return {};
  std::string text((std::istreambuf_iterator<char>(file)),
                   std::istreambuf_iterator<char>());
  return ParseUserDataLocation(std::move(text));
}

}  // namespace bbr
