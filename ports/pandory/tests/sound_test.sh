#!/bin/sh
# sound_test.sh [toolchain checkout]: the sound board's fast paths against the original code, on this PC and (with the
# toolchain checkout) as ARM code under qemu; then broken copies of them, which the tests must catch.
cd "$(dirname "$0")/../../.." || exit 1
PDX=${1:-/opt/pandorydx}; W=$(mktemp -d) || exit 1; trap 'rm -rf "$W"' EXIT
Y=third_party/ymfm/src; F="-std=c++14 -O2 -w"
ym() { c=$1; y=$2; o=$3; shift 3; $c $F "$@" -I$y ports/pandory/tests/ym_block_test.cpp $y/ymfm_opn.cpp $y/ymfm_adpcm.cpp $y/ymfm_ssg.cpp -o $o; }
z80() { c=$1; p=$2; o=$3; shift 3; $c $F "$@" -Ithird_party/chips -I$p ports/pandory/tests/z80_fast_test.cpp -o $o; }
mutant() { # name, ym|z80, file, sed expression
    d=$W/m_$1; mkdir -p $d; [ $2 = ym ] && cp $Y/* $d/ || cp ports/pandory/z80_fast.* $d/
    cp $d/$3 $d/before; sed -i "$4" $d/$3
    cmp -s $d/before $d/$3 && { echo "FAIL mutant $1: nothing changed"; return; }
    $2 g++ $d $d/t || { echo "FAIL mutant $1: does not compile"; return; }
    timeout 60 $d/t > $d/log 2>&1; rc=$?
    if [ $rc -ne 0 ] && grep -q '^FAIL' $d/log; then echo "ok   mutant $1 caught: $(grep -m1 '^FAIL' $d/log | cut -c1-90)"
    else echo "FAIL mutant $1 not caught (rc $rc)"; fi
}
{
( ym g++ $Y $W/ym && $W/ym 600 ) &
( z80 g++ ports/pandory $W/z && $W/z 6000 ) &
( ym g++ $Y $W/yms -fsanitize=address,undefined -fno-sanitize-recover=bounds && $W/yms 40 2>&1 | grep -v 'runtime error: left shift' ) &
C=$PDX/existing_toolchain_gcc_6.3.1_linaro/bin/arm-linux-gnueabihf-g++
if [ -x $C ] && command -v qemu-arm-static >/dev/null; then
    A="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -O3 -static"
    ( ym $C $Y $W/ya $A && echo "ARM: $(qemu-arm-static $W/ya 60)" ) &
    ( z80 $C ports/pandory $W/za $A && echo "ARM: $(qemu-arm-static $W/za 2000)" ) &
fi
mutant feedback ym ngl_block.ipp 's/(fb0 + fb1) >> (10 - feedback)/(fb0 + fb1) >> (9 - feedback)/' &
mutant envtick ym ngl_block.ipp 's/tick = 2 - (env_counter \& 3); /tick = 3 - (env_counter \& 3); /' &
mutant ssgperiod ym ymfm_ssg.cpp 's/next += period;/next += period + 1;/' &
mutant adpcmtick ym ymfm_opn.cpp 's/ngl_block(nfm, 2 - (env_counter/ngl_block(nfm, 1 - (env_counter/' &
mutant lfo ym ymfm_opn.h 's/subcount < max)$/subcount <= max)/;s/max - subcount)/max + 1 - subcount)/' &
mutant index z80 z80_fast.h 's/cpu->hlx_idx = (uint8_t)idx; //' &
mutant refresh z80 z80_fast.h 's/zf_refresh(cpu, 2)/zf_refresh(cpu, 1)/' &
mutant clocks z80 z80_fast.inc 's/case 0x34:\(.*\)return 11;/case 0x34:\1return 10;/' &
wait
} > $W/out 2>&1
cat $W/out
[ "$(grep -c '^ok   mutant' $W/out)" = 8 ] && ! grep -q 'FAIL [^m]*$\|^FAIL\|error' $W/out && echo "ALL OK" || { echo "SOUND TEST FAILED"; exit 1; }
