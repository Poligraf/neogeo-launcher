#!/bin/bash
# The builder on a Mac: the work is done in a small Linux run by Docker Desktop, OrbStack or Colima.
# Double-click it (the first time: right-click, Open). A ROM folder can also be given:  ... /path/to/roms
KIT="$(cd "$(dirname "$0")" && pwd)"
IMAGE=pandory-neogeo-builder
PATH="$PATH:/usr/local/bin:/opt/homebrew/bin:$HOME/.orbstack/bin:$HOME/.docker/bin"

stop() { echo; echo "$1"; echo; read -r -p "Press Enter to close." _; exit 1; }

echo "== neogeo-launcher builder for the Pandory DX (Mac) =="
echo
command -v docker > /dev/null 2>&1 || stop "This needs Docker Desktop, OrbStack or Colima. Install one of them, then run this again.
  Docker Desktop: https://www.docker.com/products/docker-desktop/
  OrbStack:       https://orbstack.dev/"
if ! docker info > /dev/null 2>&1; then
    echo "Starting Docker ..."
    if [ -d /Applications/OrbStack.app ]; then open -a OrbStack
    elif [ -d /Applications/Docker.app ]; then open -a Docker
    elif command -v colima > /dev/null 2>&1; then colima start
    fi
    for i in $(seq 1 90); do docker info > /dev/null 2>&1 && break; sleep 2; done
    docker info > /dev/null 2>&1 || stop "Docker did not start. Start it yourself, then run this again."
fi

ROMS="${1:-}"
if [ -z "$ROMS" ]; then
    ROMS="$(osascript -e 'POSIX path of (choose folder with prompt "Choose the folder with your Neo Geo games")' 2>/dev/null)"
fi
ROMS="${ROMS%/}"
[ -n "$ROMS" ] && [ -d "$ROMS" ] || stop "No folder chosen; nothing built."
echo "ROM folder: $ROMS"
echo
echo "Preparing the builder's Linux (the first time downloads it and takes a while) ..."
docker build -t "$IMAGE" "$KIT/builder/mac" || stop "The builder's Linux could not be made (is there an internet connection?)."
echo
TTY=-i
[ -t 0 ] && TTY=-it
docker run --rm --init $TTY -v "$KIT:/kit" -v "$ROMS:/roms:ro" "$IMAGE" bash /kit/builder/mac-in-container.sh
STATUS=$?
if [ -d "$KIT/output/pandory" ]; then
    echo
    echo "Your files are in $KIT/output : copy the folders 'pandory' and 'roms_pandory' to the root of the card."
    command -v open > /dev/null 2>&1 && open "$KIT/output"
fi
echo
read -r -p "Press Enter to close." _
exit $STATUS
