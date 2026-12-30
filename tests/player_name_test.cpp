// Settings > Player Name: choices, labels, and that the built-in list and the
// string table match setup/PlayerNames.txt and setup/PcStrings.txt.
#include "src/player_name_options.h"
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef BBR_SOURCE_DIR
#define BBR_SOURCE_DIR "."
#endif

static void Check(bool good, const char* label) {
  if (!good) throw std::runtime_error(label);
  std::cout << "PASS: " << label << '\n';
}

static std::vector<std::string> Lines(const char* relative) {
  std::ifstream input(std::string(BBR_SOURCE_DIR) + "/" + relative, std::ios::binary);
  if (!input) throw std::runtime_error(std::string("Missing ") + relative);
  std::vector<std::string> lines;
  for (std::string line; std::getline(input, line);) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    const auto first = line.find_first_not_of(' ');
    if (first != std::string::npos) lines.push_back(line.substr(first));
  }
  return lines;
}

static std::string Lower(std::string text) {
  for (char& c : text) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return text;
}

int main() {
  try {
    using namespace bbr;
    // Setup's filter: valid characters, at most 15, case-insensitive duplicates removed.
    std::vector<std::string> expected;
    std::set<std::string> seen;
    for (const auto& name : Lines("setup/PlayerNames.txt")) {
      bool valid = name.size() <= kPlayerNameMaxLength;
      for (unsigned char c : name) valid &= IsPlayerNameCharacter(c);
      if (valid && seen.insert(Lower(name)).second) expected.push_back(name);
    }
    bool same = expected.size() == kBuiltInPlayerNames.size();
    for (size_t i = 0; same && i < expected.size(); ++i) same = expected[i] == kBuiltInPlayerNames[i];
    Check(same, "built-in names match setup/PlayerNames.txt as Setup loads it");

    const auto strings = Lines("setup/PcStrings.txt");
    auto id_line = [&](uint32_t id) { return strings.at(id - 0x11D); };
    // The built-in names, then the four Frame Rate labels, the two Low Effects lines and 0.75x.
    Check(strings.size() == 0x18D - 0x11D + kBuiltInPlayerNames.size() + 4 + 2 + 1, "PC string count");
    Check(id_line(text::kPlayerName) == "IDS_PC_PLAYER_NAME = Player Name" &&
              id_line(text::kTypeName) == "IDS_PC_NAME_TYPE = Type a Name" &&
              id_line(text::kCustomName) == "IDS_PC_NAME_CUSTOM = Custom Name" &&
              id_line(text::kSavedName) == std::string(kSavedNameKey) + " = " +
                                               std::string(kSavedNamePlaceholder),
          "Player Name label IDs");
    bool names_ok = true;
    for (size_t i = 0; i < kBuiltInPlayerNames.size(); ++i)
      names_ok &= id_line(text::kFirstBuiltInName + uint32_t(i)) ==
                  BuiltInNameStringKey(i) + " = " + std::string(kBuiltInPlayerNames[i]);
    Check(names_ok, "built-in name string IDs follow the list");

    Check(NormalizePlayerName("   ", 0) == "User" && NormalizePlayerName("  Rocket!  ", 1) == "Rocket" &&
              NormalizePlayerName("ABCDEFGHIJKLMNOPQ", 0) == "ABCDEFGHIJKLMNO",
          "normalize keeps safe characters, 15 at most");

    Check(PlayerNameChoice("Little Boomer") == 1 + *BuiltInPlayerNameIndex("Little Boomer") &&
              PlayerNameChoice("little boomer") == PlayerNameChoice("Little Boomer") &&
              PlayerNameChoice("Tester") == 0,
          "selected choice follows the saved name");
    Check(PlayerNameChoiceText(0, "", "Custom Name") == text::kTypeName &&
              PlayerNameChoiceText(0, "Tester", "Tester") == text::kSavedName &&
              PlayerNameChoiceText(0, "Tester2", "Tester") == text::kCustomName &&
              PlayerNameChoiceText(1, "", "") == text::kFirstBuiltInName &&
              PlayerNameChoiceText(kPlayerNameChoiceCount, "", "") == 1,
          "choice labels");
    Check(!PlayerNameForChoice(0, "") && PlayerNameForChoice(0, "Tester") == "Tester" &&
              PlayerNameForChoice(1, "Tester") == std::string(kBuiltInPlayerNames[0]) &&
              !PlayerNameForChoice(kPlayerNameChoiceCount, "Tester"),
          "choices select names; choice 0 restores the typed name");
    Check(RememberTypedName("Boomer", "Tester") == "Tester" && RememberTypedName("Tester2", "Tester") == "Tester2" &&
              RememberTypedName("Boomer", "").empty(),
          "a built-in name keeps the typed name for choice 0");
    Check(SavedNameText("Raver") == "Custom Name" && SavedNameText("Tester") == "Tester",
          "launch label for the typed name");
    Check(BuiltInNameStringKey(0) == "IDS_PC_NAME_000" && BuiltInNameStringKey(80) == "IDS_PC_NAME_080",
          "string keys");
  } catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
  return 0;
}
