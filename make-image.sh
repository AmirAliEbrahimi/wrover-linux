#!/bin/bash
# Build the ESP32-WROVER-E flash image: out/flash.bin (8 MB, write it at 0x0).
#   ./make-image.sh           toolchain (first time), kernel, userland, loader, image
#   ./make-image.sh linux     only the Linux side (no ESP-IDF needed)
#   ./make-image.sh loader    only the loader and image (after a linux build)
#
# Like nugget-linux's make-floppy.sh: the toolchain, kernel and userland are
# built in the esp32-build Docker image (docker build -t esp32-build docker).
# The loader is an ESP-IDF app, built on the host with your ESP-IDF:
# activate it first (. $IDF_PATH/export.sh).
set -e
cd "$(dirname "$0")"
WHAT=${1:-all}
mkdir -p out
[ -f src/linux/arch/xtensa/configs/esp32_wrover_e_defconfig ] || {
  echo "no patched kernel in src/linux: run ./fetch-sources.sh first"; exit 1; }
# the loader step needs ESP-IDF: check now, not after an hour of Linux build
if [ "$WHAT" = all ] || [ "$WHAT" = loader ]; then
  command -v idf.py >/dev/null || {
    echo "activate ESP-IDF first: . \$IDF_PATH/export.sh (or ./make-image.sh linux to build without it)"
    exit 1; }
fi

if [ "$WHAT" = all ] || [ "$WHAT" = linux ]; then
  VOLS="-v esp32-xtools:/home/build/x-tools -v esp32-work:/home/build/work -v esp32-tarballs:/home/build/src
        -v $PWD/src:/src -v $PWD/docker:/scripts -v $PWD/userland:/userland -v $PWD/out:/out"
  docker run --rm $VOLS esp32-build bash -c '
    set -e
    T=/home/build/x-tools/xtensa-esp32-linux-uclibcfdpic/bin/xtensa-esp32-linux-uclibcfdpic-gcc
    [ -x $T ] || /scripts/build-toolchain.sh
    [ -d /home/build/work/sysroot-bb ] || /scripts/build-uclibc.sh | tail -1
    /scripts/kbuild.sh 2>&1 | grep -iE "error|warning:" || true
    cp /home/build/work/kbuild/arch/xtensa/boot/xipImage /out/xipImage
    /userland/build-userland.sh | grep -E "rootfs:|not FDPIC|busybox$"
    /scripts/mkimage.sh /home/build/work/rootfs /out'
fi

if [ "$WHAT" = all ] || [ "$WHAT" = loader ]; then
  B=$PWD/build/loader
  idf.py -C loader -B $B -DSDKCONFIG=$B/sdkconfig set-target esp32 >/dev/null
  idf.py -C loader -B $B -DSDKCONFIG=$B/sdkconfig build | grep -E "binary size|error" || true
  cp $B/bootloader/bootloader.bin $B/partition_table/partition-table.bin out/
  cp $B/wrover_linux_loader.bin out/loader.bin

  # offset and size of a partition in loader/partitions.csv
  part() { awk -F, -v n=$1 -v f=$2 '!/^#/ { gsub(/[ \t]/, ""); if ($1 == n) print $f }' loader/partitions.csv; }
  fits() { [ "$(stat -c %s "out/$1")" -le "$(($(part "$2" 5)))" ] || { echo "out/$1 doesn't fit partition $2"; exit 1; }; }
  fits xipImage linux; fits rootfs.romfs rootfs; fits etc.jffs2 etc; fits loader.bin factory
  ESPTOOL=$(command -v esptool || command -v esptool.py)
  $ESPTOOL --chip esp32 merge-bin -o out/flash.bin \
    --flash-mode keep --flash-freq keep --flash-size keep --pad-to-size 8MB \
    0x1000 out/bootloader.bin 0x8000 out/partition-table.bin \
    "$(part factory 4)" out/loader.bin "$(part linux 4)" out/xipImage \
    "$(part rootfs 4)" out/rootfs.romfs "$(part etc 4)" out/etc.jffs2 >/dev/null
  for f in xipImage rootfs.romfs etc.jffs2 loader.bin flash.bin; do printf '  %-14s %8d bytes\n' "$f" "$(stat -c %s "out/$f")"; done
fi
