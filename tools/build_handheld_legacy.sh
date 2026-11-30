#!/bin/bash
# Build the SDL2 handheld binary on an old glibc so it runs on every PortMaster firmware, including the oldest ones
# (ArkOS on Ubuntu 19.10 ships glibc 2.30 / GLIBCXX_3.4.28; Ubuntu 24.04 builds need glibc 2.38).
# Runs inside an arm64 ubuntu:18.04 container (glibc 2.27):
#   docker run --rm --platform linux/arm64 -v "$PWD":/src -w /src ubuntu:18.04 tools/build_handheld_legacy.sh
# Output: build-legacy/projectreddoor (needs glibc >= 2.27 and the firmware's libSDL2 >= 2.0.12; libstdc++ is static).
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends software-properties-common gnupg ca-certificates wget make python3 binutils >/dev/null
add-apt-repository -y ppa:ubuntu-toolchain-r/test >/dev/null
apt-get update -qq
apt-get install -y -qq --no-install-recommends gcc-11 g++-11 >/dev/null
# The native-table generator needs Python >= 3.8 (bionic has 3.6): portable CPython build (glibc >= 2.17).
PY=/opt/python/bin/python3
if [ ! -x $PY ]; then
  wget -q 'https://github.com/indygreg/python-build-standalone/releases/download/20240107/cpython-3.11.7+20240107-aarch64-unknown-linux-gnu-install_only.tar.gz' -O /tmp/py.tgz
  tar xzf /tmp/py.tgz -C /opt
fi
$PY -m pip install -q 'cmake<3.28' ninja
export PATH=/opt/python/bin:$PATH
export CC=gcc-11 CXX=g++-11
# SDL2 headers + an import library to link against. Only the soname (libSDL2-2.0.so.0) is recorded: at run time the
# firmware's own SDL2 is used, so this copy needs no video/audio backends.
SDLV=2.0.14
if [ ! -f /opt/sdl2/lib/cmake/SDL2/SDL2Config.cmake ]; then
  wget -q "https://github.com/libsdl-org/SDL/archive/refs/tags/release-$SDLV.tar.gz" -O /tmp/sdl2.tgz
  tar xzf /tmp/sdl2.tgz -C /tmp
  cmake -S /tmp/SDL-release-$SDLV -B /tmp/sdl2-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/sdl2 \
        -DSDL_STATIC=OFF -DSDL_SHARED=ON -DVIDEO_X11=OFF -DVIDEO_WAYLAND=OFF -DVIDEO_OPENGL=OFF -DVIDEO_VULKAN=OFF >/dev/null
  cmake --build /tmp/sdl2-build >/dev/null
  cmake --install /tmp/sdl2-build >/dev/null
fi
cmake -S . -B build-legacy -G Ninja -DCMAKE_BUILD_TYPE=Release -DRD_SDL2=ON -DRD_STATIC_CXX=ON -DCMAKE_PREFIX_PATH=/opt/sdl2 -DPython3_EXECUTABLE=$PY \
      -DCMAKE_C_FLAGS="-mtune=cortex-a53" -DCMAKE_CXX_FLAGS="-mtune=cortex-a53"
cmake --build build-legacy --parallel --target projectreddoor
objdump -p build-legacy/projectreddoor | grep NEEDED
echo "highest glibc symbol: $(objdump -T build-legacy/projectreddoor | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -n 1)"
if objdump -T build-legacy/projectreddoor | grep -q GLIBCXX; then echo "libstdc++ is not static"; exit 1; fi
