#!/bin/bash
# Build Espressif's QEMU with our patch, into build/qemu (run-qemu.sh uses it).
# Stock Espressif QEMU, including the one ESP-IDF installs, models only two of
# the ESP32's four flash cache windows; the kernel runs from 0x40440000, in one
# of the missing ones, so it stops at the loader with LoadStorePIFAddrError.
# Debian/Ubuntu: build-essential git python3 python3-venv ninja-build pkg-config
#   libglib2.0-dev libpixman-1-dev libgcrypt20-dev libslirp-dev libfdt-dev
set -e
cd "$(dirname "$0")/.."
REF=esp-develop-9.2.2-20260417		# the QEMU that ESP-IDF v6.1.1 installs
mkdir -p build
[ -d build/qemu ] || git clone --depth 1 -b $REF https://github.com/espressif/qemu.git build/qemu
git -C build/qemu reset -q --hard
git -C build/qemu apply "$PWD"/qemu/*.patch
mkdir -p build/qemu/build && cd build/qemu/build
[ -f build.ninja ] || ../configure --target-list=xtensa-softmmu --enable-gcrypt --enable-slirp \
  --disable-user --disable-capstone --disable-vnc --disable-sdl --disable-gtk \
  --disable-docs --disable-tools --disable-werror
make -j$(nproc) qemu-system-xtensa
echo "built build/qemu/build/qemu-system-xtensa"
