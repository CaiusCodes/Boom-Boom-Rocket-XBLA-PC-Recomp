#pragma once
#include <rex/ui/keybinds.h>

namespace bbr {
// Every PC setting lives in the game's own Settings menu. ReXGlue's
// function-key overlays (F3 debug, F4 settings, F7 achievements, Backtick
// console) are never dispatched, including when an old config file rebinds
// one of them to another key. Native game input uses its own listener.
inline bool DispatchRuntimeShortcut(rex::ui::KeyEvent&) {
  return false;
}
}  // namespace bbr
