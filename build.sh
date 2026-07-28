#!/usr/bin/env bash
# Build using the toolchain the STM32 VS Code extension manages, without
# needing anything on PATH.
#
#   ./build.sh          configure + build
#   ./build.sh clean    wipe the build directory first
#
# The extension keeps its bundles under %LOCALAPPDATA%\stm32cube\bundles.
# CMake and Ninja are already installed there; the compiler bundle
# (gnu-tools-for-stm32) must be installed once from the STM32Cube view ->
# Bundles Manager. See README section 3.

set -euo pipefail

BUNDLES="${LOCALAPPDATA:-$HOME/AppData/Local}/stm32cube/bundles"
BUNDLES="${BUNDLES//\\//}"

# Pick the newest installed version of a bundle.
latest() {
    local dir="$BUNDLES/$1"
    [ -d "$dir" ] || return 1
    ls -1 "$dir" | sort -V | tail -1
}

CMAKE_V="$(latest cmake)"   || { echo "cmake bundle not installed" >&2; exit 1; }
NINJA_V="$(latest ninja)"   || { echo "ninja bundle not installed" >&2; exit 1; }

CMAKE="$BUNDLES/cmake/$CMAKE_V/bin/cmake.exe"
NINJA="$BUNDLES/ninja/$NINJA_V/bin/ninja.exe"

if GCC_V="$(latest gnu-tools-for-stm32 2>/dev/null)"; then
    GCC_BIN="$BUNDLES/gnu-tools-for-stm32/$GCC_V/bin"
else
    cat >&2 <<'EOF'
ERROR: the ARM compiler bundle is not installed.

In VS Code: open the STM32Cube view -> Bundles Manager -> install
"GNU Tools for STM32 toolchain (GCC)" (about 326 MB), then re-run.
EOF
    exit 1
fi

if [ ! -x "$GCC_BIN/arm-none-eabi-gcc.exe" ]; then
    echo "ERROR: no arm-none-eabi-gcc.exe under $GCC_BIN" >&2
    exit 1
fi

# cmake.exe is a native Windows binary and cannot read the MSYS-style paths
# this shell uses, so hand it absolute Windows paths for every tool rather
# than relying on PATH.
winpath() { printf '%s' "$1" | sed -e 's|^/\([a-zA-Z]\)/|\1:/|'; }

CC_EXE="$(winpath "$GCC_BIN/arm-none-eabi-gcc.exe")"
OBJCOPY_EXE="$(winpath "$GCC_BIN/arm-none-eabi-objcopy.exe")"
SIZE_EXE="$(winpath "$GCC_BIN/arm-none-eabi-size.exe")"

CUBE_FW="$(winpath "${CUBE_FW_PATH:-$HOME/STM32Cube/Repository/STM32Cube_FW_F1_V1.8.7}")"
NINJA_W="$(winpath "$NINJA")"

if [ "${1:-}" = "clean" ]; then
    rm -rf build
fi

"$CMAKE" -B build -G Ninja \
    -DCMAKE_MAKE_PROGRAM="$NINJA_W" \
    -DCMAKE_C_COMPILER="$CC_EXE" \
    -DCMAKE_ASM_COMPILER="$CC_EXE" \
    -DCMAKE_OBJCOPY="$OBJCOPY_EXE" \
    -DCMAKE_SIZE="$SIZE_EXE" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DCUBE_FW_PATH="$CUBE_FW"

"$CMAKE" --build build

echo
echo "Artifacts:"
for f in boot.bin app.bin combined.bin; do
    [ -f "build/$f" ] && printf "  %-14s %8s bytes\n" "$f" "$(wc -c < "build/$f")"
done
cat <<'EOF'

  boot.bin      DFU bootloader, flashes to 0x08000000  (SWD, once)
  app.bin       serial bridge, flashes to 0x08004000   (SWD or DFU)
  combined.bin  both, flashes to 0x08000000            (SWD, initial setup)
EOF
