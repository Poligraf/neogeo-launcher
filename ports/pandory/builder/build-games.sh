#!/bin/bash
# Translates every Neo Geo game in a folder of yours for the Pandory DX.
#   ./build-games.sh                          asks for the folder
#   ./build-games.sh /path/to/roms            uses that folder
#   ./build-games.sh /path/to/roms --list     only says which games are there
#   ./build-games.sh /path/to/roms --redo     translates again what is already in output/
# The result is in output/: copy its "pandory" and "roms_pandory" folders to the card.
set -u
KIT="$(cd "$(dirname "$0")" && pwd)"
YES=0
ARGS=()
for a in "$@"; do
    if [ "$a" = "--yes" ]; then YES=1; else ARGS+=("$a"); fi
done
echo "== neogeo-launcher builder for the Pandory DX =="
echo
if [ -d "$KIT/toolchain" ] && [ "$(uname -m)" != "x86_64" ]; then
    echo "This builder runs on a 64-bit PC (x86_64); this is $(uname -m)."; exit 1
fi

# the tools it uses from the system (installed with your permission)
have_all() {
    command -v cmake > /dev/null 2>&1 && command -v make > /dev/null 2>&1 && command -v python3 > /dev/null 2>&1 &&
    command -v g++ > /dev/null 2>&1 && command -v pkg-config > /dev/null 2>&1 && pkg-config --exists sdl2 gl
}
if ! have_all; then
    if command -v apt-get > /dev/null 2>&1; then
        INSTALL="sudo apt-get update && sudo apt-get install -y build-essential cmake python3 pkg-config libsdl2-dev libgl-dev"
    elif command -v pacman > /dev/null 2>&1; then
        INSTALL="sudo pacman -S --needed --noconfirm base-devel cmake python sdl2-compat libglvnd"
    elif command -v dnf > /dev/null 2>&1; then
        INSTALL="sudo dnf install -y gcc-c++ make cmake python3 pkgconf-pkg-config SDL2-devel libglvnd-devel"
    elif command -v zypper > /dev/null 2>&1; then
        INSTALL="sudo zypper install -y gcc-c++ make cmake python3 pkg-config SDL2-devel Mesa-libGL-devel"
    else
        echo "Please install: a C++ compiler, make, cmake, python3, pkg-config, SDL2 and OpenGL development files."
        exit 1
    fi
    echo "Some tools the builder needs are not installed. They can be installed with:"
    echo "  $INSTALL"
    if [ "$YES" = 1 ]; then answer=y; else read -r -p "Install them now? (your password may be asked) [Y/n] " answer; fi
    case "${answer:-y}" in
        [Nn]*) echo "Nothing built."; exit 1 ;;
    esac
    bash -c "$INSTALL" && have_all || { echo "The install did not work; nothing built."; exit 1; }
    echo
fi

# the ROM folder
if [ ${#ARGS[@]} -eq 0 ] || [ "${ARGS[0]#--}" != "${ARGS[0]}" ]; then
    ROMS=""
    if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity > /dev/null 2>&1; then
        ROMS="$(zenity --file-selection --directory --title='The folder with your Neo Geo games' 2>/dev/null)"
    elif [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v kdialog > /dev/null 2>&1; then
        ROMS="$(kdialog --getexistingdirectory "$HOME" --title 'The folder with your Neo Geo games' 2>/dev/null)"
    fi
    if [ -z "$ROMS" ]; then
        echo "Which folder are your games in? (type it, or drag the folder into this window, then press Enter)"
        read -r ROMS
        ROMS="${ROMS%"${ROMS##*[![:space:]]}"}"
        ROMS="${ROMS%\'}"; ROMS="${ROMS#\'}"; ROMS="${ROMS%\"}"; ROMS="${ROMS#\"}"
    fi
    ARGS=("$ROMS" ${ARGS[@]+"${ARGS[@]}"})
fi
ROMS="${ARGS[0]}"
[ -d "$ROMS" ] || { echo "Not a folder: $ROMS"; exit 1; }
echo
exec python3 "$KIT/builder/builder.py" --roms "$ROMS" ${ARGS[@]:1}
