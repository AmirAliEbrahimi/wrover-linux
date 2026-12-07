#!/bin/bash
# Write wrover-linux to an ESP32-WROVER-E over USB serial (esptool v5, ESP-IDF 6).
#   ./flash.sh [PORT]                           the whole flash (out/flash.bin)
#   ./flash.sh [PORT] kernel|rootfs|etc|loader  one part, for quick iteration
# PORT defaults to $ESPPORT, then /dev/ttyUSB0.
set -e
cd "$(dirname "$0")"
PORT=${ESPPORT:-/dev/ttyUSB0}
case ${1:-} in /dev/*|COM*) PORT=$1; shift ;; esac
part() { awk -F, -v n=$1 -v f=$2 '!/^#/ { gsub(/[ \t]/, ""); if ($1 == n) print $f }' loader/partitions.csv; }
case ${1:-all} in
all)    args=(0x0 out/flash.bin) ;;
kernel) args=("$(part linux 4)" out/xipImage) ;;
rootfs) args=("$(part rootfs 4)" out/rootfs.romfs) ;;
etc)    args=("$(part etc 4)" out/etc.jffs2) ;;
loader) args=(0x1000 out/bootloader.bin 0x8000 out/partition-table.bin "$(part factory 4)" out/loader.bin) ;;
*) echo "usage: $0 [PORT] [all|kernel|rootfs|etc|loader]"; exit 1 ;;
esac
ESPTOOL=$(command -v esptool || command -v esptool.py) || { echo "esptool not found (activate ESP-IDF)"; exit 1; }
$ESPTOOL --chip esp32 -p "$PORT" -b 921600 write-flash --flash-mode keep --flash-freq keep --flash-size keep "${args[@]}"
echo "Serial console: 115200 8N1 on $PORT (idf.py -p $PORT monitor, or picocom -b 115200 $PORT)"
