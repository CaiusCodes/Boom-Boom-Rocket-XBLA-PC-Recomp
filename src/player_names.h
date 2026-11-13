#pragma once
#include <string>
#include <string_view>
#include <rex/cvar.h>
#include "player_name_options.h"

namespace bbr {
inline std::string PlayerName(unsigned player) {
  return NormalizePlayerName(rex::cvar::GetFlagByName(player==0?"bbr_player_one_name":"bbr_player_two_name"),player);
}
} // namespace bbr
