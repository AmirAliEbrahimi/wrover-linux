#!/bin/bash
# Runs in the esp32-build container. Builds BusyBox (FDPIC, against the
# trimmed uClibc-ng in $W/sysroot-bb from docker/build-uclibc.sh) and stages
# the root filesystem in $W/rootfs. Same shape as nugget-linux's.
set -e
BB_VER=1.36.1
CROSS=xtensa-esp32-linux-uclibcfdpic-
U=${U:-/userland}
W=${W:-/home/build/work}
KSRC=${KSRC:-/src/linux}
SRC=${SRC_TARBALLS:-$HOME/src}
FRAGS="$U/busybox-nommu-base.config $U/esp32.frag"
mkdir -p $SRC
[ -f $SRC/busybox-$BB_VER.tar.bz2 ] || wget -q -O $SRC/busybox-$BB_VER.tar.bz2 https://busybox.net/downloads/busybox-$BB_VER.tar.bz2
rm -rf $W/busybox && mkdir -p $W/busybox && cd $W/busybox
tar xf $SRC/busybox-$BB_VER.tar.bz2 && cd busybox-$BB_VER
# our sysroot: the fragment can't know the path
printf 'CONFIG_SYSROOT="%s"\n' $W/sysroot-bb > /tmp/sysroot.frag
$KSRC/scripts/kconfig/merge_config.sh -m -Q -O . $FRAGS /tmp/sysroot.frag >/dev/null
{ yes "" || true; } | make ARCH=xtensa CROSS_COMPILE=$CROSS oldconfig >/dev/null
make ARCH=xtensa CROSS_COMPILE=$CROSS -j$(nproc) busybox busybox.links 2>&1 | grep -E " error|Error " || true
${CROSS}readelf -h busybox | grep -q 'XTENSA FDPIC' || { ${CROSS}readelf -h busybox | head -12; echo "not FDPIC"; exit 1; }
ls -l busybox

R=$W/rootfs
rm -rf $R && mkdir -p $R/{bin,sbin,etc,proc,sys,dev,root,tmp,run,mnt,lib}
ln -s tmp $R/var
cp busybox $R/bin/busybox
while read -r p; do
  case "$p" in ""|/bin/busybox) continue;; esac
  mkdir -p "$R${p%/*}"; ln -sf /bin/busybox "$R$p"
done < busybox.links
ln -sf /bin/busybox $R/sbin/init
# a dynamic build needs the loader and libc from the trimmed sysroot
for lib in $(${CROSS}readelf -d busybox | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p') \
           $(${CROSS}readelf -l busybox | sed -n 's/.*interpreter: \/lib\/\([^]]*\)\]/\1/p'); do
  cp -L $W/sysroot-bb/lib/$lib $R/lib/ && ${CROSS}strip --strip-unneeded $R/lib/$lib
done
rmdir $R/lib 2>/dev/null || true
cp -a $U/rootfs/. $R/
KVER=$(cat $W/kbuild/include/config/kernel.release 2>/dev/null || echo unknown)
sed -i "s/@KVER@/$KVER/; s/@DATE@/$(date -u +%Y-%m-%d)/" $R/etc/motd
chmod 755 $R/etc/init.d/rcS
echo "rootfs: $(du -sk $R | cut -f1) KB, $(wc -l < busybox.links) applets"
