#!/bin/bash
# Run by windows.ps1 inside WSL: the kit is copied to the Linux side (building on the Windows drive is much
# slower), built there, the results copied back to output/ beside the kit, and the copy in WSL removed.
#   windows-run.sh KIT_FOLDER ROM_FOLDER [builder options]     (as WSL paths, /mnt/c/...)
set -u
WINKIT="$1"
ROMS="$2"
shift 2
KIT="$HOME/pandory-neogeo-builder"

finish() {
    # also after an error or Ctrl+C: what was made goes to Windows, nothing of the build stays in WSL
    if [ -d "$KIT/output" ]; then
        echo
        echo "Copying the results back to Windows ($WINKIT/output) ..."
        mkdir -p "$WINKIT/output" && rm -rf "$WINKIT/output/logs" && cp -r "$KIT/output/." "$WINKIT/output/" ||
            { echo "COPYING FAILED. The results are still in WSL: $KIT/output"; return; }
    fi
    echo "Removing the build files ..."
    rm -rf "$KIT"
}
trap finish EXIT

echo "Copying the builder into WSL ($KIT) ..."
rm -rf "$KIT"
mkdir -p "$KIT"
for item in builder source toolchain card learned build-games.sh; do
    [ -e "$WINKIT/$item" ] && cp -r "$WINKIT/$item" "$KIT/"
done
# translations of an earlier run, so that they are not made again
if [ -d "$WINKIT/output/pandory/neogeo-launcher/cache" ]; then
    mkdir -p "$KIT/output/pandory/neogeo-launcher"
    cp -r "$WINKIT/output/pandory/neogeo-launcher/cache" "$KIT/output/pandory/neogeo-launcher/"
fi
chmod +x "$KIT/build-games.sh"
find "$KIT/toolchain" -type f \( -path '*/bin/*' -o -path '*/libexec/*' \) -exec chmod +x {} +
echo
PANDORY_WRAPPED=1 "$KIT/build-games.sh" "$ROMS" "$@"
