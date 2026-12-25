#!/bin/sh
# Neo Geo Launcher for Pandory DX. Lives in <card>/roms_pandory/scripts/; the program is in <card>/pandory/neogeo-launcher/.
BIN_NAME="neogeo-launcher"
GAME_DIR=""
for DIR in \
    "/media/usb0/pandory/neogeo-launcher" \
    "/media/sdcard/pandory/neogeo-launcher" \
    "/mnt/sdcard/pandory/neogeo-launcher" \
    "/media/mmcblk1p1/pandory/neogeo-launcher"
do
    if [ -x "${DIR}/${BIN_NAME}" ]; then GAME_DIR="$DIR"; break; fi
done
if [ -z "$GAME_DIR" ]; then echo "ERROR: Could not find ${BIN_NAME}" >&2; exit 1; fi
cd "$GAME_DIR" || exit 1
for GOV in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
    echo performance > "$GOV" 2>/dev/null
done
# Test build: logs to neogeo-launcher.log. A file called "nolog" in the game folder stops that.
LOG="${GAME_DIR}/neogeo-launcher.log"
if [ -e "${GAME_DIR}/nolog" ]; then LOG=/dev/null; fi
echo "governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null)" > "$LOG"
echo "stack limit: $(ulimit -s), $(grep -E 'MemAvailable|MemFree' /proc/meminfo 2>/dev/null | head -1)" >> "$LOG"
# Sound: the stock sound setup, then the stock card; SDL's "default" can be busy.
[ -x /usr/bin/av_config_hp.sh ] && /usr/bin/av_config_hp.sh --set-playback internal >/dev/null 2>&1
amixer cset name='Playback Path' 'HP' >/dev/null 2>&1
AUDIODEV=internal; export AUDIODEV
HOLD=""
for P in $(fuser /dev/snd/pcmC*p 2>/dev/null); do
    case "$P" in *[!0-9]*) continue;; esac
    HOLD="$HOLD $P($(cat "/proc/$P/comm" 2>/dev/null))"
done
echo "audio: /tmp/alsa_device.cfg = $(cat /tmp/alsa_device.cfg 2>/dev/null), AUDIODEV=$AUDIODEV, card held by:${HOLD:- nobody}" >> "$LOG"
# The mixer starts at its maximum, so the program's own volume starts at 10 % (in-game menu: VOLUME).
echo "volume: mixer at $(amixer cget name='Master Playback Volume' 2>/dev/null | sed -n 's/.*: values=//p')" >> "$LOG"
mkdir -p "${GAME_DIR}/config" "${GAME_DIR}/data" "${GAME_DIR}/cache" "${GAME_DIR}/roms"
set -- ./"$BIN_NAME" "$@"
# export SDL_GAMECONTROLLERCONFIG="<GUID>,<name>,a:b0,b:b1,...,platform:Linux,"   # if the buttons are not a known controller
# NGL_PROFILE=1 logs frame timing every 120 frames. NGL_FRAMESKIP=0 draws every frame.
HOME="$GAME_DIR" \
XDG_CONFIG_HOME="${GAME_DIR}/config" \
XDG_DATA_HOME="${GAME_DIR}/data" \
XDG_CACHE_HOME="${GAME_DIR}/cache" \
NGL_PROFILE=1 \
    "$@" >> "$LOG" 2>&1
EXIT_CODE=$?
echo "${BIN_NAME} exit code: $EXIT_CODE (128 + n: killed by signal n)" >> "$LOG"
unset BIN_NAME GAME_DIR DIR GOV LOG HOLD P
exit "$EXIT_CODE"
