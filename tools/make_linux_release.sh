#!/usr/bin/env bash
# Builds the Linux portable release in out/release:
#   Boom-Boom-Rocket-XBLA-PC-Recomp-v<VERSION>-linux-x86_64.tar.gz, holding one
#   folder "Boom Boom Rocket/":
#     Boom Boom Rocket.sh   launcher: imports the player's own package on first run
#     README.txt, licenses/
#     resources/            the game, its libraries, defaults and the importer
# No game data is ever packed: the player imports their own copy.
#
# Run after: cmake --build out/build/linux-amd64-release
# Usage: tools/make_linux_release.sh [version] [build folder]
#   version defaults to the VERSION file, the build folder to out/build/linux-amd64-release.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-$(tr -d ' \r\n' < "$ROOT/VERSION")}"
BUILD="${2:-$ROOT/out/build/linux-amd64-release}"
OUT="$ROOT/out/release"
NAME="Boom-Boom-Rocket-XBLA-PC-Recomp-v$VERSION-linux-x86_64"
STAGE="$OUT/staging-linux/Boom Boom Rocket"
RES="$STAGE/resources"
case "$VERSION" in *[!A-Za-z0-9._-]*|"") echo "Invalid version: $VERSION" >&2; exit 1 ;; esac

for f in boom_boom_rocket librexruntime.so librexgpu-xenos.so; do
  [ -f "$BUILD/$f" ] || { echo "missing $BUILD/$f - build first" >&2; exit 1; }
done
command -v patchelf >/dev/null 2>&1 || { echo "patchelf not found: install it (it clears build paths from the libraries' search path)" >&2; exit 1; }
[ -e "$OUT/$NAME.tar.gz" ] && { echo "Existing release preserved: $OUT/$NAME.tar.gz" >&2; exit 1; }

# The PC labels appended to the game's language files: the same table the
# Windows launcher embeds, and it must start with the game's own copy.
python3 - "$ROOT" <<'PY'
import re, sys
root = sys.argv[1]
B, CR, LF = chr(92), chr(13), chr(10)
app = open(root + "/src/boom_boom_rocket_app.h", encoding="utf-8").read()
block = re.search(r"const std::u16string pc_strings\s*=([\s\S]*?);", app).group(1)
native = "".join(m.replace(B + "r", CR).replace(B + "n", LF) for m in re.findall(r'u"([^"]*)"', block))
full = open(root + "/setup/PcStrings.txt", encoding="utf-8", newline="").read().replace(CR + LF, LF).replace(LF, CR + LF)
if not full.startswith(native) or full.rstrip(CR + LF).count(LF) + 1 != 197:
    sys.exit("setup/PcStrings.txt does not match the native PC string table.")
PY

rm -rf "$OUT/staging-linux"
mkdir -p "$RES" "$STAGE/licenses"

install -m 755 "$ROOT/packaging/linux/Boom Boom Rocket.sh" "$STAGE/Boom Boom Rocket.sh"
sed "s/@VERSION@/$VERSION/g" "$ROOT/packaging/linux/README.txt" > "$STAGE/README.txt"
install -m 644 "$ROOT/recomplauncher.json" "$STAGE/recomplauncher.json"  # RecompLauncher's Easy Setup
cp "$ROOT"/packaging/licenses/*.txt "$STAGE/licenses/"

install -m 755 "$BUILD/boom_boom_rocket" "$RES/"
install -m 644 "$BUILD/librexruntime.so" "$BUILD/librexgpu-xenos.so" "$RES/"
# Any other non-system library the game loads from its build folder or the
# SDK (the shared Tracy client) ships beside it too.
SDK_PREFIX="$(sed -n 's/^BBR_SDK_PREFIX:[A-Z]*=//p' "$BUILD/CMakeCache.txt" 2>/dev/null)"
while read -r lib; do
  if [ -f "$lib" ] && [ ! -e "$RES/$(basename "$lib")" ]; then install -m 644 "$lib" "$RES/"; fi
done < <(LD_LIBRARY_PATH="$BUILD${SDK_PREFIX:+:$SDK_PREFIX/lib}" ldd "$BUILD/boom_boom_rocket" "$BUILD/librexruntime.so" "$BUILD/librexgpu-xenos.so" 2>/dev/null \
  | awk '$3 ~ "^/" && $3 !~ "^/(usr|lib|lib64|lib32)/" {print $3}' | sort -u)
for f in "$RES/boom_boom_rocket" "$RES"/*.so*; do patchelf --set-rpath '$ORIGIN' "$f"; done
install -m 644 "$ROOT/packaging/boom_boom_rocket.toml" "$RES/defaults.toml"
install -m 644 "$ROOT/packaging/gamecontrollerdb.txt" "$RES/gamecontrollerdb.txt"
install -m 644 "$ROOT/tools/bbr_import.py" "$RES/bbr_import.py"
tr -d '\r' < "$ROOT/setup/PcStrings.txt" > "$RES/pc-strings.txt"
install -m 644 "$ROOT/setup/PlayerNames.txt" "$RES/PlayerNames.txt"
printf '%s' "$VERSION" > "$RES/version.txt"
(cd "$STAGE" && find . -type f ! -name SHA256SUMS.txt | LC_ALL=C sort | sed 's|^\./||' | while IFS= read -r f; do
  printf '%s  %s\n' "$(sha256sum "$f" | cut -d' ' -f1 | tr a-f A-F)" "$f"; done) > "$OUT/SHA256SUMS.tmp"
mv "$OUT/SHA256SUMS.tmp" "$RES/SHA256SUMS.txt"

# Audit: no game data, no build-machine paths, nothing unexpected.
bad=0
if find "$STAGE" \( -iname 'default.xex' -o -iname '*.xma' -o -iname '*.xpr' -o -name assets -o -name userdata \) | grep -q .; then
  echo "AUDIT: game data must never ship" >&2; bad=1
fi
if grep -rlaF -- "$HOME" "$STAGE" >/dev/null 2>&1; then
  echo "AUDIT: the builder's home folder ($HOME) appears in:" >&2; grep -rlaF -- "$HOME" "$STAGE" >&2; bad=1
fi
for f in "$RES/boom_boom_rocket" "$RES"/*.so*; do
  rp="$(readelf -d "$f" | sed -n 's/.*\(RPATH\|RUNPATH\).*\[\(.*\)\]/\2/p')"
  [ -z "$rp" ] || [ "$rp" = '$ORIGIN' ] || { echo "AUDIT: $f search path $rp" >&2; bad=1; }
done
missing="$(cd "$RES" && LD_LIBRARY_PATH= ldd ./boom_boom_rocket ./librexgpu-xenos.so 2>&1 | grep 'not found' || true)"
[ -z "$missing" ] || { echo "AUDIT: unresolved libraries: $missing" >&2; bad=1; }
[ "$bad" = 0 ] || { echo "Release audit failed." >&2; exit 1; }

(cd "$OUT/staging-linux" && tar --owner=0 --group=0 --sort=name -czf "$OUT/$NAME.tar.gz" "Boom Boom Rocket")
echo "TAR:    $OUT/$NAME.tar.gz"
echo "Size:   $(du -sh "$OUT/$NAME.tar.gz" | cut -f1)"
echo "SHA256: $(sha256sum "$OUT/$NAME.tar.gz" | cut -d' ' -f1)"
