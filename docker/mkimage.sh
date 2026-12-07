#!/bin/bash
# Usage (in container): mkimage.sh ROOTFS_DIR OUT_DIR
# The two filesystem images that go into flash next to the kernel:
#   rootfs.romfs  ROMfs (genromfs, as in nugget-linux). The kernel maps it
#                 from flash, so programs run in place (FDPIC, no copy to RAM)
#   etc.jffs2     /etc, mounted over the root's copy; the loader reads the
#                 optional kernel command line from /cmdline in it
set -e
ROOT=$1; OUT=$2
ETC_SIZE=${ETC_SIZE:-0x100000}
mkdir -p $OUT
# busybox runs in place from flash: put it on a 4 KB boundary, the alignment
# it was linked for (genromfs's default is 16 bytes)
genromfs -f $OUT/rootfs.romfs -d "$ROOT" -V wrover -A 4096,/bin/busybox
# uncompressed (the loader's reader can't inflate), 64 KB erase blocks like
# the flash, padded so a partial update can't leave stale nodes behind
mkfs.jffs2 -l -U -m none -e 0x10000 --pad=$ETC_SIZE -d "$ROOT/etc" -o $OUT/etc.jffs2
printf 'rootfs.romfs: %d bytes, etc.jffs2: %d bytes\n' $(stat -c %s $OUT/rootfs.romfs) $(stat -c %s $OUT/etc.jffs2)
