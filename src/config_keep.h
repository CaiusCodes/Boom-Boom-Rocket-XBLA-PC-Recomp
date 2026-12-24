#pragma once
// Settings of the renderer plugin that this start did not load. The SDK saves
// only the settings it knows, and a GPU plugin's settings (for instance
// Classic's render_target_path_d3d12) are known only once that plugin is
// loaded: a save during a start with Plume used to drop Classic's settings,
// and the other way round. Before a save the config file's lines for unknown
// keys are read, and put back after it.

#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

namespace bbr {

// The key of a top-level "key = value" line; empty for anything else.
inline std::string ConfigLineKey(std::string_view line) {
  size_t start = line.find_first_not_of(" \t");
  if (start == std::string_view::npos || line[start] == '#' || line[start] == '[') return {};
  const size_t eq = line.find('=', start);
  if (eq == std::string_view::npos) return {};
  size_t end = eq;
  while (end > start && (line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
  return std::string(line.substr(start, end - start));
}

// The lines of old_text whose keys are not known (is_known false) and not in
// new_text, each ending in '\n'.
inline std::string UnknownConfigLines(std::string_view old_text, std::string_view new_text,
                                      const std::function<bool(const std::string&)>& is_known) {
  std::set<std::string> written;
  {
    std::istringstream in{std::string(new_text)};
    for (std::string line; std::getline(in, line);) {
      if (auto key = ConfigLineKey(line); !key.empty()) written.insert(key);
    }
  }
  std::string kept;
  std::istringstream in{std::string(old_text)};
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::string key = ConfigLineKey(line);
    if (key.empty() || written.count(key) || is_known(key)) continue;
    written.insert(key);
    kept += line + "\n";
  }
  return kept;
}

inline std::string ReadTextFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  if (in) text << in.rdbuf();
  return text.str();
}

}  // namespace bbr
