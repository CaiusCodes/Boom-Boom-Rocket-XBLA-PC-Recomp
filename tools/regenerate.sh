#!/usr/bin/env bash
# Linux counterpart of tools/Regenerate.ps1: regenerates generated/default from
# your own extracted default.xex with the pinned SDK's rexglue, applies
# patches/generated.json and copies only the verified output.
#
# Usage: tools/regenerate.sh <game folder with default.xex> [sdk prefix] [output dir]
#   sdk prefix defaults to out/sdk-install, output to generated/default.
# The game folder can be an imported install's resources/assets.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
GAME="$(cd "${1:?usage: tools/regenerate.sh <game folder> [sdk prefix] [output dir]}" && pwd)"
SDK="${2:-$ROOT/out/sdk-install}"
OUT="${3:-$ROOT/generated/default}"
GEN="$SDK/bin/rexglue"
[ -x "$GEN" ] || { echo "Build the pinned SDK first: $GEN is missing" >&2; exit 1; }

want="$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1],encoding="utf-8-sig"))["originalXexSha256"])' "$ROOT/patches/generated.json")"
got="$(sha256sum "$GAME/default.xex" | cut -d' ' -f1 | tr a-f A-F)"
[ "$got" = "$want" ] || { echo "Unsupported Boom Boom Rocket executable revision." >&2; exit 1; }

STAGE="$ROOT/out/codegen/$(date +%Y%m%d-%H%M%S)-$$"
mkdir -p "$STAGE"
escaped="$(printf '%s' "$GAME" | sed 's/["\\&|]/\\&/g')"
sed -e "s|^game_root = .*$|game_root = \"$escaped\"|" \
    -e "s|^file_path = .*$|file_path = \"$escaped/default.xex\"|" \
    "$ROOT/boom_boom_rocket_manifest.toml" > "$STAGE/boom_boom_rocket_manifest.toml"
# CLI logging and every intermediate stay private, outside publishable source.
if ! (cd "$STAGE" && "$GEN" --log-file "$STAGE/codegen.log" codegen "$STAGE/boom_boom_rocket_manifest.toml" \
      >"$STAGE/stdout.txt" 2>"$STAGE/stderr.txt"); then
  echo "Code generation failed; see $STAGE" >&2; exit 1
fi
python3 "$ROOT/tools/apply_source_patches.py" "$STAGE/generated/default" "$ROOT/patches/generated.json"
expected="$(python3 -c 'import json,sys;print("\n".join(sorted(f["file"] for f in json.load(open(sys.argv[1],encoding="utf-8-sig"))["files"])))' "$ROOT/patches/generated.json")"
actual="$(cd "$STAGE/generated/default" && find . -maxdepth 1 -type f -printf '%f\n' | LC_ALL=C sort)"
[ "$(printf '%s\n' "$expected" | LC_ALL=C sort)" = "$actual" ] || { echo "Unexpected generator output set" >&2; exit 1; }
mkdir -p "$OUT"
while IFS= read -r f; do cp "$STAGE/generated/default/$f" "$OUT/$f"; done <<< "$expected"
echo "Verified clean regeneration: $OUT"
