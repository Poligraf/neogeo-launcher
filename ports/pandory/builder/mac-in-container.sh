#!/bin/bash
# Run inside the builder's Linux: the kit (/kit, the Mac's folder) is copied to the container's own disk
# (building in the Mac's folder is much slower), built there with the games at /roms, and the results copied
# back to /kit/output. The container is removed when it ends (docker run --rm).
set -u
finish() {
    if [ -d /work/kit/output ]; then
        echo
        echo "Copying the results back to the Mac (output/) ..."
        mkdir -p /kit/output && rm -rf /kit/output/logs && cp -r /work/kit/output/. /kit/output/
    fi
}
trap finish EXIT
trap 'exit 130' INT TERM HUP
mkdir -p /work/kit
for item in builder source card learned; do
    [ -e "/kit/$item" ] && cp -r "/kit/$item" /work/kit/
done
if [ -d /kit/output/pandory/neogeo-launcher/cache ]; then
    mkdir -p /work/kit/output/pandory/neogeo-launcher
    cp -r /kit/output/pandory/neogeo-launcher/cache /work/kit/output/pandory/neogeo-launcher/
fi
PANDORY_WRAPPED=1 python3 /work/kit/builder/builder.py --roms /roms --out /work/kit/output "$@"
