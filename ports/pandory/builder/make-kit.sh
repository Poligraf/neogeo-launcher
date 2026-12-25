#!/bin/sh
# Makes the three builder kits (for whoever builds the port, not for players).
#   make-kit.sh <pandorydx-toolchain dir> <SDL 2.0.7 include dir> <output dir>
set -e
[ $# -eq 3 ] || { echo "usage: $0 <pandorydx-toolchain> <SDL 2.0.7 include> <out>" >&2; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../../.." && pwd)
SDK=$(cd "$1" && pwd)
SDLINC=$(cd "$2" && pwd)
mkdir -p "$3"
OUT=$(cd "$3" && pwd)
TC=$SDK/existing_toolchain_gcc_6.3.1_linaro
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# 1. the launcher for the card
sh "$SRC/ports/pandory/build.sh" "$TC" "$SDK/libraries_from_pandoradx" "$SDLINC" "$WORK/build" > "$WORK/build.log" 2>&1 ||
    { tail -30 "$WORK/build.log"; exit 1; }
BASE=$WORK/base
G=$BASE/card/pandory/neogeo-launcher
mkdir -p "$G/fonts" "$G/roms" "$BASE/card/roms_pandory/scripts" "$BASE/builder/mac" "$BASE/source"
cp "$WORK/build/neogeo-launcher.stripped" "$G/neogeo-launcher"
cp "$SRC/third_party/fonts/PressStart2P-Regular.ttf" "$SRC/third_party/fonts/OFL.txt" "$G/fonts/"
cp "$SRC/ports/pandory/README.txt" "$SRC/LICENSE" "$G/"
cp -r "$SRC/ports/pandory/licenses" "$G/"
cp "$SRC/ports/pandory/neogeo-launcher.sh" "$BASE/card/roms_pandory/scripts/"
chmod 755 "$G/neogeo-launcher" "$BASE/card/roms_pandory/scripts/neogeo-launcher.sh"

# 2. the source the translator is built from
for item in CMakeLists.txt VERSION LICENSE README.md cmake src tools third_party ports packaging docs; do
    [ -e "$SRC/$item" ] && cp -r "$SRC/$item" "$BASE/source/"
done
rm -rf "$BASE/source/third_party/shaders"
find "$BASE/source" -name __pycache__ -type d -prune -exec rm -rf {} +

# 3. starters
cp "$HERE/builder.py" "$HERE/windows.ps1" "$HERE/windows-run.sh" "$HERE/mac-in-container.sh" "$BASE/builder/"
cp "$HERE/mac/Dockerfile" "$BASE/builder/mac/"
cp "$HERE/README.txt" "$BASE/"

# 4. the compiler (Linux and Windows kits): C only, no C library (game.so is linked without one)
T=$WORK/toolchain
V=6.3.1
mkdir -p "$T/bin" "$T/arm-linux-gnueabihf/bin" "$T/arm-linux-gnueabihf/libc/usr" "$T/libexec/gcc/arm-linux-gnueabihf/$V" \
    "$T/lib/gcc/arm-linux-gnueabihf/$V"
for p in gcc as ld strip; do cp -L "$TC/bin/arm-linux-gnueabihf-$p" "$T/bin/"; done
for p in as ld; do cp -L "$TC/arm-linux-gnueabihf/bin/$p" "$T/arm-linux-gnueabihf/bin/"; done
for f in cc1 collect2 lto-wrapper liblto_plugin.so; do cp -L "$TC/libexec/gcc/arm-linux-gnueabihf/$V/$f" "$T/libexec/gcc/arm-linux-gnueabihf/$V/"; done
for f in include include-fixed libgcc.a; do cp -rL "$TC/lib/gcc/arm-linux-gnueabihf/$V/$f" "$T/lib/gcc/arm-linux-gnueabihf/$V/"; done
cp -rL "$TC/arm-linux-gnueabihf/libc/usr/include" "$T/arm-linux-gnueabihf/libc/usr/"
cat > "$T/SOURCE.txt" <<'TXT'
GCC 6.3.1 and binutils from the Linaro toolchain release 6.3-2017.05 (arm-linux-gnueabihf), unchanged, only
the parts needed to compile C. Licences: GPL (COPYING3 beside this file); headers of glibc: LGPL.
Source code: https://releases.linaro.org/components/toolchain/binaries/6.3-2017.05/ and the GCC, binutils and
glibc projects.
TXT
if [ -f /usr/share/common-licenses/GPL-3 ]; then cp /usr/share/common-licenses/GPL-3 "$T/COPYING3"; fi

# 5. the three kits
pack() {   # name
    d=$WORK/$1/pandory-neogeo-builder
    mkdir -p "$d"
    cp -r "$BASE/." "$d/"
}
pack linux
cp -r "$T" "$WORK/linux/pandory-neogeo-builder/toolchain"
cp "$HERE/build-games.sh" "$WORK/linux/pandory-neogeo-builder/"
chmod 755 "$WORK/linux/pandory-neogeo-builder/build-games.sh"
rm "$WORK/linux/pandory-neogeo-builder/builder/windows.ps1" "$WORK/linux/pandory-neogeo-builder/builder/windows-run.sh" \
   "$WORK/linux/pandory-neogeo-builder/builder/mac-in-container.sh"
rm -r "$WORK/linux/pandory-neogeo-builder/builder/mac"
pack windows
cp -r "$T" "$WORK/windows/pandory-neogeo-builder/toolchain"
W=$WORK/windows/pandory-neogeo-builder
cp "$HERE/build-games.sh" "$W/"
sed 's/$/\r/' "$HERE/Build Pandory Games (Windows).bat" > "$W/Build Pandory Games (Windows).bat"
sed 's/$/\r/' "$HERE/windows.ps1" > "$W/builder/windows.ps1"
rm "$W/builder/mac-in-container.sh"; rm -r "$W/builder/mac"
sed 's/$/\r/' "$HERE/README.txt" > "$W/README.txt"
pack mac
M=$WORK/mac/pandory-neogeo-builder
cp "$HERE/Build Pandory Games (Mac).command" "$M/"
chmod 755 "$M/Build Pandory Games (Mac).command" "$M/builder/mac-in-container.sh"
rm "$M/builder/windows.ps1" "$M/builder/windows-run.sh"

rm -f "$OUT"/pandory-neogeo-builder-*
(cd "$WORK/linux" && tar -czf "$OUT/pandory-neogeo-builder-linux.tar.gz" pandory-neogeo-builder)
(cd "$WORK/windows" && zip -q -r -X "$OUT/pandory-neogeo-builder-windows.zip" pandory-neogeo-builder)
(cd "$WORK/mac" && zip -q -r -X "$OUT/pandory-neogeo-builder-mac.zip" pandory-neogeo-builder)
ls -l "$OUT"/pandory-neogeo-builder-*
