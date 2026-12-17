#!/bin/sh
# The Linux x64 build and the ctest suite, as docs/linux.md describes, on a
# fresh Ubuntu (the hosted runner, or a container). No game files exist
# here: the build is GDL_DATA_AT_RUNTIME (datarun/), FFmpeg is off, and the
# tests are the ones that need no disc.
#
#   sh .github/scripts/build_linux.sh [deps]     deps: install packages first (sudo)
set -eu

if [ "${1:-}" = deps ]; then
	SUDO=; [ "$(id -u)" = 0 ] || SUDO=sudo
	$SUDO apt-get update -q
	DEBIAN_FRONTEND=noninteractive $SUDO apt-get install -y -q --no-install-recommends \
		build-essential cmake ninja-build git python3 python3-capstone libc6-dev \
		libsdl2-dev libgl-dev libcurl4-openssl-dev
fi

cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
	-DGDL_GAME_C=ON -DGDL_DATA_AT_RUNTIME=ON -DGDL_FFMPEG=OFF -DGDL_NET_BUILD=ci/ci -DGDL_REQUIRE_HTTP=ON
ninja -C build/linux
ctest --test-dir build/linux --output-on-failure -j "$(nproc)"
