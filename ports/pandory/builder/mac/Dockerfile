# The Linux the Mac builder works in: Ubuntu 24.04 for the Mac's own processor, with Ubuntu's compiler for ARM.
FROM ubuntu:24.04
RUN apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      build-essential cmake python3 pkg-config libsdl2-dev libgl-dev g++-arm-linux-gnueabihf \
 && rm -rf /var/lib/apt/lists/*
