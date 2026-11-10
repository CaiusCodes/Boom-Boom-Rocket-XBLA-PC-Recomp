#include "src/user_data_location.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

static void Check(bool value, const char* label) {
  if (!value) throw std::runtime_error(label);
  std::cout << "PASS: " << label << '\n';
}

int main() {
  try {
#if defined(_WIN32)
    const std::string absolute = "D:\\Saves\\Boom Boom Rocket";
#else
    const std::string absolute = "/saves/Boom Boom Rocket";
#endif
    const std::filesystem::path expected(absolute);
    Check(bbr::ParseUserDataLocation("").empty(), "empty file keeps the default folder");
    Check(bbr::ParseUserDataLocation("  \r\n").empty(), "blank line keeps the default folder");
    Check(bbr::ParseUserDataLocation("userdata").empty(), "relative path is ignored");
    Check(bbr::ParseUserDataLocation(absolute + "\r\n") == expected, "launcher line ending trimmed");
    Check(bbr::ParseUserDataLocation("\xEF\xBB\xBF" + absolute) == expected, "UTF-8 BOM ignored");
    Check(bbr::ParseUserDataLocation("  " + absolute + "  \nextra") == expected, "only the first line is used");
    const std::string accented = absolute + "\xC3\xA9";  // U+00E9
    Check(bbr::ParseUserDataLocation(accented).u8string() ==
              std::u8string(accented.begin(), accented.end()),
          "non-ASCII folder names survive as UTF-8");

    const auto folder = std::filesystem::temp_directory_path() / "bbr_user_data_location_test";
    std::filesystem::create_directories(folder);
    std::filesystem::remove(folder / bbr::kUserDataLocationFile);
    Check(bbr::ReadUserDataLocation(folder).empty(), "missing file keeps the default folder");
    { std::ofstream(folder / bbr::kUserDataLocationFile, std::ios::binary) << absolute << "\r\n"; }
    Check(bbr::ReadUserDataLocation(folder) == expected, "location file read from resources");
    std::filesystem::remove_all(folder);
    std::cout << "SUCCESS\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
