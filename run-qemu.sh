#!/bin/bash
# Boot out/flash.bin in Espressif's QEMU, patched to model the flash window
# the kernel runs from (qemu/build-qemu.sh builds it into build/qemu).
# The serial console is this terminal; Ctrl-A X quits. Extra arguments go to QEMU.
set -e
cd "$(dirname "$0")"
QEMU=${QEMU:-build/qemu/build/qemu-system-xtensa}
[ -x "$QEMU" ] || { echo "no patched QEMU: run qemu/build-qemu.sh (stock Espressif QEMU can't run the kernel)"; exit 1; }
[ -f out/flash.bin ] || { echo "no out/flash.bin: run ./make-image.sh"; exit 1; }
mkdir -p build
cp out/flash.bin build/qemu-flash.bin		# QEMU writes to it
# eFuses of a revision 3 ESP32 (what WROVER-E has); same blob as "idf.py qemu"
if [ ! -f build/qemu-efuse.bin ]; then
  hex=00000000000000000000000000800000000000000000100000000000000000000000000000000000
  hex+=$(printf '0%.0s' $(seq 168))
  printf "$(sed 's/../\\x&/g' <<<"$hex")" > build/qemu-efuse.bin
fi
exec "$QEMU" -nographic -M esp32 -m 4M \
  -drive file=build/qemu-flash.bin,if=mtd,format=raw \
  -drive file=build/qemu-efuse.bin,if=none,format=raw,id=efuse \
  -global driver=nvram.esp32.efuse,property=drive,value=efuse \
  -serial mon:stdio "$@"
