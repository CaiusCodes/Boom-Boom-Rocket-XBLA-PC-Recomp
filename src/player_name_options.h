#pragma once
// Help & Options > Settings > Player Name. Pure data and functions, so the
// row's choices can be tested without the runtime. The generated Settings
// hook (patches/generated.json, recomp.2) builds the row as PC row 12 through
// the BBR_PcRow* functions in main.cpp.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace bbr {

// The Xbox name buffer holds 15 ASCII characters plus NUL.
inline constexpr size_t kPlayerNameMaxLength = 15;

inline bool IsPlayerNameCharacter(unsigned char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
         c == ' ' || c == '_' || c == '-';
}

// Keeps the characters the game can draw, at most 15, without outer spaces.
// An empty result becomes "User" (player 1) or "User 2".
inline std::string NormalizePlayerName(std::string_view input, unsigned player) {
  std::string result;
  for (unsigned char c : input) {
    if (IsPlayerNameCharacter(c)) result += char(c);
    if (result.size() == kPlayerNameMaxLength) break;
  }
  const auto first = result.find_first_not_of(' ');
  if (first == std::string::npos) return player == 0 ? "User" : "User 2";
  return result.substr(first, result.find_last_not_of(' ') - first + 1);
}

// setup/PlayerNames.txt as Setup loads it (valid, case-insensitive duplicates
// removed, in file order). tests/player_name_test.cpp checks they match.
inline constexpr std::array<std::string_view, 81> kBuiltInPlayerNames{{
    "Boomer", "Raver", "Bass Man", "Funky Bach", "Disco Bach", "Electric Bach",
    "Mozart Mayhem", "Rocket Rave", "Dvorak", "Gandalf", "Numa Numa", "Chocolate Rain",
    "Keyboard Cat", "Leeroy", "Badger Badger", "Toccata", "Sonata Steve", "Sonata Sam",
    "Moonlight Mick", "Moonlight Mike", "Maestro Mike", "Maestro", "Symphony Steve",
    "Tempo Tom", "Beat Blaster", "Beat Rocket", "Big Beat", "Bass Cannon", "Bass Blaster",
    "Disco Dave", "Disco Dan", "Funky Frank", "Rocket Ron", "Big Boom", "Big Bada Boom",
    "Little Boomer", "Beat Boy", "Beat Dave", "Rhythm Ron", "Groovy Gary", "Tempo Tim",
    "Bass Bob", "Bass Barry", "Treble Ted", "DJ Dave", "DJ Gary", "DJ Bob", "DJ Kev",
    "Party Pete", "Rave Dave", "Rave Rob", "Dance Dan", "Dance Dave", "Boogie Bob",
    "Boogie Barry", "Beat Master", "Boom Master", "Boom Blaster", "Firework Frank",
    "Sparkler", "Firecracker", "Big Banger", "Beat Raider", "Rhythm Guy", "Rhythm King",
    "Beat King", "Boom King", "Beat Wizard", "Techno Viking", "Rocket Wizard", "Old Mate",
    "Big Kev", "Big Al", "Barry", "Gary", "Dave", "Bruce", "Firework Bob", "Cannon Carl",
    "Some Maestro", "Boom Mate",
}};

inline bool SamePlayerName(std::string_view a, std::string_view b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
           return lower(x) == lower(y);
         });
}

inline std::optional<size_t> BuiltInPlayerNameIndex(std::string_view name) {
  for (size_t i = 0; i < kBuiltInPlayerNames.size(); ++i)
    if (SamePlayerName(kBuiltInPlayerNames[i], name)) return i;
  return std::nullopt;
}

// Native string IDs (setup/PcStrings.txt; ID = 0x11D + line index).
namespace text {
inline constexpr uint32_t kPlayerName = 0x189;
inline constexpr uint32_t kTypeName = 0x18A;    // "Type a Name"
inline constexpr uint32_t kCustomName = 0x18B;  // "Custom Name"
// IDS_PC_NAME_SAVED: rewritten at each launch to the typed name in use, so
// the row can show it. The game loads its text once, at startup.
inline constexpr uint32_t kSavedName = 0x18C;
inline constexpr uint32_t kFirstBuiltInName = 0x18D;  // IDS_PC_NAME_000...
}  // namespace text

// The ini line for IDS_PC_NAME_SAVED at launch.
inline constexpr std::string_view kSavedNameKey = "IDS_PC_NAME_SAVED";
inline constexpr std::string_view kSavedNamePlaceholder = "Custom Name";
inline std::string SavedNameText(std::string_view current_name) {
  return BuiltInPlayerNameIndex(current_name) ? std::string(kSavedNamePlaceholder)
                                              : std::string(current_name);
}

// Row choices: 0 is the typed name ("Type a Name" until there is one), then
// every built-in name. typed_name is the last name typed this run, or the
// name the game started with when it is not a built-in one.
inline constexpr uint32_t kPlayerNameChoiceCount = 1 + uint32_t(kBuiltInPlayerNames.size());

// Choice 0's label. A name typed this run has no string of its own until the
// next launch rewrites IDS_PC_NAME_SAVED, so it shows "Custom Name".
inline uint32_t PlayerNameFirstChoiceText(std::string_view typed_name,
                                          std::string_view launch_saved_text) {
  if (typed_name.empty()) return text::kTypeName;
  return typed_name == launch_saved_text ? text::kSavedName : text::kCustomName;
}

inline uint32_t PlayerNameChoiceText(uint32_t choice, std::string_view typed_name,
                                     std::string_view launch_saved_text) {
  if (choice == 0) return PlayerNameFirstChoiceText(typed_name, launch_saved_text);
  return choice < kPlayerNameChoiceCount ? text::kFirstBuiltInName + (choice - 1) : 1;
}

inline uint32_t PlayerNameChoice(std::string_view current_name) {
  const auto index = BuiltInPlayerNameIndex(current_name);
  return index ? uint32_t(*index) + 1 : 0;
}

// The name a choice selects; nullopt keeps the current name (choice 0 before
// any name has been typed).
inline std::optional<std::string> PlayerNameForChoice(uint32_t choice,
                                                      std::string_view typed_name) {
  if (choice == 0) {
    if (typed_name.empty()) return std::nullopt;
    return std::string(typed_name);
  }
  if (choice >= kPlayerNameChoiceCount) return std::nullopt;
  return std::string(kBuiltInPlayerNames[choice - 1]);
}

// The typed name to remember for choice 0 after `name` is saved: itself when
// it is not a built-in name, otherwise the previous one.
inline std::string RememberTypedName(std::string_view name, std::string_view previous) {
  return BuiltInPlayerNameIndex(name) ? std::string(previous) : std::string(name);
}

// setup/PcStrings.txt lines for the built-in names, in ID order.
inline std::string BuiltInNameStringKey(size_t index) {
  std::string number = std::to_string(index);
  return "IDS_PC_NAME_" + std::string(3 - std::min<size_t>(3, number.size()), '0') + number;
}

}  // namespace bbr
