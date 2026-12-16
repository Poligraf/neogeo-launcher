#!/bin/sh
# Build the fx68k testbench: tools/fx68k_sim/fx68k_sim.sh <fx68k dir> [workdir]
# <fx68k dir>: a checkout of github.com/ijor/fx68k (GPL, not part of this repository). Verilator 5.
# Then: bus_table.py (bus cycles of every opcode), gen_ipl_tail.py (src/m68k_ipl_tail.inc).
set -e
FX=$1; W=${2:-/tmp/fx68k_sim}; HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W"
cp "$FX/microrom.mem" "$FX/nanorom.mem" "$W/"
cd "$W"
verilator --cc --exe --build -j 8 -O2 --no-timing --no-assert -Wno-BLKANDNBLK -Wno-fatal -Wno-lint -Wno-style \
  --top-module fx68k "$FX/fx68k.sv" "$FX/fx68kAlu.sv" "$FX/uaddrPla.sv" "$HERE/tb.cpp" -o tb >build.log 2>&1
echo "$W/obj_dir/tb"
