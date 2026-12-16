#!/bin/sh
# Compare the launcher's YM2610 (ymfm) with the jt10 of the MiSTer NeoGeo core (GPL, not part of this repository).
#   tools/jt10_sim/jt10_sim.sh <core dir> <prefix> <clocks> [workdir]
# <prefix> comes from a run with NGL_YMLOG=<prefix>; the result is <prefix>.jt (see tb.cpp).
set -e
CORE=$1; PRE=$2; N=$3; W=${4:-/tmp/jt10_sim}
HERE=$(cd "$(dirname "$0")" && pwd)
H=$CORE/rtl/jt12/hdl; J=$CORE/rtl/jt49/hdl
if [ ! -x "$W/obj/replay" ]; then
  mkdir -p "$W/obj"
  verilator --cc --exe --build -j 8 -O2 --no-timing --no-assert -Wno-fatal -Wno-lint -Wno-style --Mdir "$W/obj" \
    --top-module jt10 -I"$H" -I"$H/adpcm" -I"$H/mixer" -I"$J" \
    $(sed -n 's/.*\.\.\/\.\.\/hdl\/\([^ ]*\.v\).*/\1/p' "$CORE/rtl/jt12/target/quartus/jt10.qip" | while read f; do
        if [ -f "$H/$f" ]; then echo "$H/$f"; else echo "$J/$f"; fi; done) \
    "$HERE/tb.cpp" -o replay >/dev/null
fi
"$W/obj/replay" "$PRE" "$N"
