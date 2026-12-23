#!/usr/bin/env bash
# Builds and installs BBR's patched ReXGlue SDK on Linux (the counterpart of
# tools/Build-Sdk.ps1). Every SDK object, shared libraries and static libraries,
# is built for one CPU level, which must match BBR_X86_MARCH in CMakeLists.txt
# (default x86-64-v2: SSE4.2 + POPCNT, no AVX). The level is recorded in
# share/rexglue/bbr-x86-march.txt, which CMakeLists.txt checks.
#
# Usage: tools/build_sdk.sh <sdk checkout> [build folder] [install folder]
#   The checkout must be at the commit in patches/sdk.json, with submodules.
#   Environment: MARCH (default x86-64-v2), JOBS (default: all cores),
#   CC/CXX (default clang-20/clang++-20).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SDK="$(cd "${1:?usage: tools/build_sdk.sh <sdk checkout> [build folder] [install folder]}" && pwd)"
BUILD="${2:-$ROOT/out/sdk-build-linux}"
INSTALL="${3:-$ROOT/out/sdk-install}"
MARCH="${MARCH:-x86-64-v2}"
JOBS="${JOBS:-$(nproc)}"

python3 "$ROOT/tools/apply_source_patches.py" "$SDK" "$ROOT/patches/sdk.json"
flags="-march=$MARCH -ffile-prefix-map=$SDK/=rexglue-sdk/ -ffile-prefix-map=$BUILD/=sdk-build/"
cmake -S "$SDK" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER="${CC:-clang-20}" -DCMAKE_CXX_COMPILER="${CXX:-clang++-20}" \
  -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" \
  -DCMAKE_INSTALL_PREFIX="$INSTALL" \
  -DREXGLUE_USE_D3D12=OFF -DREXGLUE_USE_VULKAN=ON -DREXGLUE_BUILD_TESTS=OFF
cmake --build "$BUILD" --parallel "$JOBS"
cmake --install "$BUILD"
mkdir -p "$INSTALL/share/rexglue"
printf '%s\n' "$MARCH" > "$INSTALL/share/rexglue/bbr-x86-march.txt"
echo "SDK installed for $MARCH: $INSTALL"
