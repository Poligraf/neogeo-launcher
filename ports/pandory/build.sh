#!/bin/sh
# Cross-builds neogeo-launcher for the Pandory DX.
#   build.sh <toolchain dir> <device libraries dir> <SDL 2.0.7 include dir> [build dir]
set -e
[ $# -ge 3 ] || { echo "usage: $0 <toolchain> <device libs> <SDL 2.0.7 include> [build dir]" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../.." && pwd)
PANDORY_TOOLCHAIN=$(cd "$1" && pwd)
PANDORY_LIBS=$(cd "$2" && pwd)
export PANDORY_TOOLCHAIN PANDORY_LIBS
SDLINC=$(cd "$3" && pwd)
OUT=${4:-$SRC/build-pandory}
mkdir -p "$OUT"
cc -O1 -w -o "$OUT/m68kmake" "$SRC/third_party/musashi/m68kmake.c"
cmake -S "$SRC" -B "$OUT" -DCMAKE_TOOLCHAIN_FILE="$HERE/linaro_armhf.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DNGL_PANDORY=ON -DNGL_HOST_M68KMAKE="$OUT/m68kmake" \
    -DSDL2_INCLUDE_DIRS="$SDLINC" -DSDL2_LIBRARIES="$PANDORY_LIBS/libSDL2-2.0.so.0"
cmake --build "$OUT" --target neogeo-launcher -j "$(nproc)"
"$PANDORY_TOOLCHAIN/bin/arm-linux-gnueabihf-strip" -o "$OUT/neogeo-launcher.stripped" "$OUT/neogeo-launcher"
echo "built $OUT/neogeo-launcher.stripped"
