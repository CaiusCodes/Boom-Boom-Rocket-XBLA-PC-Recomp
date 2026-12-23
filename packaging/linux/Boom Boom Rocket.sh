#!/usr/bin/env bash
# Boom Boom Rocket XBLA PC Recomp - Linux launcher.
#
# First run: imports the game files from your own Xbox 360 Boom Boom Rocket
# package (title ID 5841086A) into resources/assets, then starts the game.
# Later runs start the game at once.
#
#   ./Boom\ Boom\ Rocket.sh                      start (import first if needed)
#   ./Boom\ Boom\ Rocket.sh <package-or-folder>  import that copy if needed, then start
#   ./Boom\ Boom\ Rocket.sh --setup [path]       import the game again, then start
#   ./Boom\ Boom\ Rocket.sh --dlc [package]      add the Boom Boom Rock Pack DLC
#   ./Boom\ Boom\ Rocket.sh --prepare --game <path>   import only, do not start: no windows,
#                                                "progress" lines on stdout (RecompLauncher)
#   --fullscreen / --windowed                    start in that window mode
#   --<setting>=<value>                          pass a game setting for this run
#                                                (Steam launch options, e.g. --frame_rate_limit=90)
#
# Steam Deck / Steam: add this file as a non-Steam game. No Proton is needed.
# The game itself opens this script for Help & Options > Settings > Run Setup,
# Download Content and Check for Updates.

set -u
HERE="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
RES="$HERE/resources"
GAME="$RES/boom_boom_rocket"
IMPORTER="$RES/bbr_import.py"
TITLE="Boom Boom Rocket"
RELEASES="https://github.com/CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp/releases"

have_desktop() { [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; }

say() {  # say <info|error|warning> <text>: a message box when a desktop is there, else the terminal
  local kind="$1"; shift
  local text="$*"
  if [ "${prepare:-0}" = 1 ]; then  # --prepare shows no windows
    printf '%s: %b\n' "$TITLE" "$text" >&2; return
  fi
  if have_desktop && command -v kdialog >/dev/null 2>&1; then
    case "$kind" in info) kind=msgbox ;; warning) kind=sorry ;; esac
    kdialog --title "$TITLE" "--$kind" "$text" 2>/dev/null && return
  elif have_desktop && command -v zenity >/dev/null 2>&1; then
    zenity --title="$TITLE" "--$kind" --no-wrap --text="$text" 2>/dev/null && return
  fi
  echo "$TITLE: $text" >&2
}

pick_file() {  # pick_file <caption>: file chooser; prints the chosen path
  if have_desktop && command -v kdialog >/dev/null 2>&1; then
    kdialog --title "$1" --getopenfilename "${start_dir:-$HOME}" 2>/dev/null
  elif have_desktop && command -v zenity >/dev/null 2>&1; then
    zenity --title="$1" --file-selection --filename="${start_dir:-$HOME}/" 2>/dev/null
  fi
}

importer() { python3 -I "$IMPORTER" "$@"; }

# The running game, when its process is this installation's game.
our_game_pid() {
  local pid="$1"
  [ -n "$pid" ] && [ "$(readlink -f "/proc/$pid/exe" 2>/dev/null)" = "$(readlink -f "$GAME")" ]
}

wait_for_exit() {  # wait_for_exit <pid>: up to 30 s
  local pid="$1" waited=0
  while kill -0 "$pid" 2>/dev/null; do
    [ "$waited" -ge 300 ] && return 1
    sleep 0.1; waited=$((waited + 1))
  done
  return 0
}

close_game() {  # close_game <pid>: close it normally (it saves and shuts down as from its window)
  local pid="$1"
  our_game_pid "$pid" || return 0
  kill -TERM "$pid" 2>/dev/null
  wait_for_exit "$pid" || { say error "The game is still closing. Try again in a moment."; exit 1; }
}

find_base_package() {
  importer find --base "$HERE" "$HOME/Downloads" "$HOME/Desktop" 2>/dev/null | head -n 1
}

import_base() {  # import_base <path>
  local path="$1" kind
  kind="$(importer kind "$path" 2>/dev/null)"
  if [ "$kind" = "dlc" ]; then
    if importer status "$RES"; then import_dlc "$path"; return; fi
    say error "That is the Boom Boom Rock Pack DLC. Select your Boom Boom Rocket game package first; you can add the DLC afterwards (Help & Options > Settings > Download Content)."
    return 1
  fi
  if [ "$kind" = "several" ]; then
    say error "Several Boom Boom Rocket game packages are in this folder. Select one package file:\n$path"
    return 1
  fi
  if [ "$kind" = "other" ]; then
    say error "This is not a Boom Boom Rocket Xbox 360 package, a folder holding one, or an unpacked game folder:\n$path"
    return 1
  fi
  echo "$TITLE: importing from $path ..." >&2
  local out
  if ! out="$(importer base "$RES" "$path" 2>&1 >/dev/null | tee /dev/stderr)"; then
    say error "The game files could not be imported:\n$(printf '%s\n' "$out" | tail -n 1 | sed 's/^BBR: //')"
    return 1
  fi
}

import_dlc() {  # import_dlc <path>
  local out
  echo "$TITLE: importing DLC from $1 ..." >&2
  if ! out="$(importer dlc "$RES" "$1" 2>&1 >/dev/null | tee /dev/stderr)"; then
    say error "The DLC could not be imported:\n$(printf '%s\n' "$out" | tail -n 1 | sed 's/^BBR: //')"
    return 1
  fi
  say info "The Boom Boom Rock Pack DLC was added."
}

choose_base() {  # asks for the game package; prints its path
  local found
  found="$(find_base_package)"
  if [ -n "$found" ] && [ "${1:-}" != "--ask" ]; then echo "$found"; return; fi
  say info "Select your own Xbox 360 Boom Boom Rocket package\n(the file in 5841086A/000D0000, for example B5E072E74D680F44619103EEBA838E8CC7710B6258),\nor the default.xex of an unpacked copy." >&2
  pick_file "Select your Boom Boom Rocket package"
}

setup=0 dlc=0 updates=0 prepare=0 input="" game_pid="" runtime_args=()
for arg in "$@"; do [ "$arg" = "--prepare" ] && prepare=1; done  # before any message
while [ $# -gt 0 ]; do
  case "$1" in
    --setup|--manage) setup=1 ;;
    --dlc) dlc=1 ;;
    --updates) updates=1 ;;
    --prepare) prepare=1 ;;
    --game) input="${2:-}"; shift ;;
    --game=*) input="${1#--game=}" ;;
    --fullscreen) runtime_args+=(--fullscreen=true) ;;
    --windowed) runtime_args+=(--fullscreen=false) ;;
    --wait-pid=*)  # Run Setup: the game is closing itself
      pid="${1#--wait-pid=}"
      if our_game_pid "$pid" && ! wait_for_exit "$pid"; then
        say error "The game is still closing. Open Run Setup again after it closes."; exit 1
      fi ;;
    --game-pid=*) game_pid="${1#--game-pid=}"; our_game_pid "$game_pid" || game_pid="" ;;
    --*=*) runtime_args+=("$1") ;;  # a game setting for this run, e.g. --frame_rate_limit=90
    -*) say error "Unknown option $1.\nUse: Boom Boom Rocket.sh [package-or-folder] [--setup] [--dlc] [--fullscreen|--windowed]"; exit 2 ;;
    *) if [ -z "$input" ]; then input="$1"; else say error "Only one package or folder can be imported at a time."; exit 2; fi ;;
  esac
  shift
done

if [ ! -x "$GAME" ] || [ ! -f "$IMPORTER" ]; then
  say error "resources/boom_boom_rocket is missing. Extract the whole download again."
  exit 1
fi
# The game is built for x86-64-v2 (SSE4.2 + POPCNT). Below that it would die
# with SIGILL and no message, so check the CPU flags first.
if [ -r /proc/cpuinfo ] && [ "$(uname -m)" = x86_64 ]; then
  cpu_flags=" $(grep -m1 '^flags' /proc/cpuinfo | cut -d: -f2) "
  case "$cpu_flags" in
    *" sse4_2 "*" popcnt "*|*" popcnt "*" sse4_2 "*) ;;
    *) say error "This PC's processor is not supported. Boom Boom Rocket needs a 64-bit CPU with SSE4.2 and POPCNT (Intel Core i3/i5/i7 first generation, Pentium or Celeron from 2011 or newer, or AMD FX / Ryzen or newer)."
       exit 1 ;;
  esac
fi
if ! command -v python3 >/dev/null 2>&1; then
  say error "Boom Boom Rocket needs Python 3 (python3) to import your game files, and it was not found."
  exit 1
fi

if [ "$prepare" = 1 ]; then  # RecompLauncher's Easy Setup: import only, nothing is asked or started
  if [ -z "$input" ]; then
    importer prepare "$RES" && { echo "progress 1.00 Game files ready"; exit 0; }
    echo "--prepare needs the game: --game <path to the game package, its folder, or default.xex>" >&2
    exit 1
  fi
  importer game "$RES" "$input"
  exit $?
fi

if [ "$updates" = 1 ]; then  # Check for Updates (the game stays open)
  version="$(cat "$RES/version.txt" 2>/dev/null)"
  if have_desktop && command -v xdg-open >/dev/null 2>&1 && xdg-open "$RELEASES" >/dev/null 2>&1; then exit 0; fi
  say info "This is version ${version:-unknown}. New versions are listed at:\n$RELEASES"
  exit 0
fi

if [ "$dlc" = 1 ]; then  # Download Content: the game stays open until a package is chosen
  if ! importer status "$RES"; then
    say error "Import the base game before the DLC."; exit 1
  fi
  path="$input"
  if [ -z "$path" ]; then
    path="$(importer find --dlc "$HERE" "$HOME/Downloads" "$HOME/Desktop" 2>/dev/null | head -n 1)"
    if [ -z "$path" ]; then
      say info "Select your Boom Boom Rock Pack DLC package\n(the file in 5841086A/00000002, for example 6AEA31EE84E8BEA3F4B54E11550BE98EC94C68D758)."
      path="$(pick_file "Select the Boom Boom Rock Pack DLC")"
    fi
  fi
  [ -n "$path" ] || exit 0  # closed: back to the still-running game
  if [ "$(importer kind "$path" 2>/dev/null)" != "dlc" ]; then
    say error "This is not the Boom Boom Rock Pack DLC package:\n$path"; exit 1
  fi
  [ -n "$game_pid" ] && close_game "$game_pid"
  import_dlc "$path" || exit 1
  [ -n "$game_pid" ] || exit 0  # started from a terminal: nothing to reopen
elif [ "$setup" = 1 ] || [ -n "$input" ] || ! importer prepare "$RES"; then
  path="$input"
  if [ -z "$path" ]; then
    if [ "$setup" = 1 ] && importer status "$RES"; then
      path="$(choose_base --ask)"
      # Closed without choosing: keep the current game files and play.
    else
      path="$(choose_base)"
      if [ -z "$path" ]; then
        say error "No package selected. Start again and select your Boom Boom Rocket package, or run:\n\"$HERE/Boom Boom Rocket.sh\" <your package>"
        exit 3
      fi
    fi
  fi
  if [ -n "$path" ]; then
    if [ "$setup" = 1 ] || ! importer status "$RES"; then
      import_base "$path" || exit 1
    fi
  fi
  importer prepare "$RES" || { say error "The game files are not ready. Start again to import them."; exit 1; }
fi

[ "$prepare" = 1 ] && exit 0
cd "$RES" || exit 1
exec "$GAME" ${runtime_args[@]+"${runtime_args[@]}"}
