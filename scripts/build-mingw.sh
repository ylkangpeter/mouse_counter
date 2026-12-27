#!/usr/bin/env bash
set -euo pipefail

# Cross-compile MouseClickRecorder (C++20 Win32 x64, static MinGW-w64) from WSL/Linux.
# Usage: ./scripts/build-mingw.sh [Release|Debug] [stage_dir]

CONFIG="${1:-Release}"
STAGE_DIR="${2:-publish-native}"
BUILD_DIR="build/mingw-$(echo "$CONFIG" | tr '[:upper:]' '[:lower:]')"

if ! command -v cmake >/dev/null 2>&1; then
    echo "Error: cmake not found on PATH." >&2
    exit 1
fi
if ! command -v x86_64-w64-mingw32-g++ >/dev/null 2>&1; then
    echo "Error: x86_64-w64-mingw32-g++ not found on PATH." >&2
    exit 1
fi

cmake -S . -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-x86_64.cmake \
    -DCMAKE_BUILD_TYPE="$CONFIG"

cmake --build "$BUILD_DIR" -j"$(nproc)"

# Safe staging: NEVER delete the output directory or overwrite mouse_clicker.db / config.json.
mkdir -p "$STAGE_DIR"
cp -f "$BUILD_DIR/MouseClickRecorder.exe" "$STAGE_DIR/MouseClickRecorder.exe"

echo "Built and staged: $STAGE_DIR/MouseClickRecorder.exe"
ls -lh "$STAGE_DIR/MouseClickRecorder.exe"

if command -v x86_64-w64-mingw32-objdump >/dev/null 2>&1; then
    echo "Imported DLLs:"
    x86_64-w64-mingw32-objdump -p "$STAGE_DIR/MouseClickRecorder.exe" | grep "DLL Name:"
fi
