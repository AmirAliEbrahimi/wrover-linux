#!/bin/bash
# Runs in the esp32-build container. Rebuilds the toolchain's uClibc-ng,
# trimmed, into a separate sysroot ($W/sysroot-bb) that BusyBox and our tools
# link against. Same idea as nugget-linux's: no threads (the pthread tables
# cost every process RAM that BusyBox never uses), small stdio buffers, and
# for the ESP32 also no wide characters (or iconv), locales or IPv6. Static only, as
# BusyBox links statically (xtensa's dynamic loader needs thread/TLS support).
set -e
VER=1.0.54
CROSS=xtensa-esp32-linux-uclibcfdpic-
SYS=$(${CROSS}gcc -print-sysroot)
W=${W:-/home/build/work}
SRC=${SRC_TARBALLS:-$HOME/src}
NEW=$W/sysroot-bb
mkdir -p $SRC
[ -f $SRC/uClibc-ng-$VER.tar.xz ] || [ -f $SRC/uClibc-ng-$VER.tar.gz ] ||
  wget -q -O $SRC/uClibc-ng-$VER.tar.xz https://downloads.uclibc-ng.org/releases/$VER/uClibc-ng-$VER.tar.xz
rm -rf $W/uclibc && mkdir -p $W/uclibc && cd $W/uclibc
tar xf $(ls $SRC/uClibc-ng-$VER.tar.* | head -1) && cd uClibc-ng-$VER

# Recreate the toolchain's .config from its installed uClibc_config.h.
sed -n -e 's/^#define __\([A-Za-z0-9_]*\)__ 1$/\1=y/p' \
       -e 's/^#define __\([A-Za-z0-9_]*\)__ \(.*\)$/\1=\2/p' \
       -e 's/^#undef __\([A-Za-z0-9_]*\)__$/# \1 is not set/p' \
       $SYS/usr/include/bits/uClibc_config.h > .config
cat >> .config <<CFG
# UCLIBC_HAS_THREADS is not set
# UCLIBC_HAS_THREADS_NATIVE is not set
# UCLIBC_HAS_LINUXTHREADS is not set
HAS_NO_THREADS=y
# UCLIBC_HAS_STDIO_BUFSIZ_4096 is not set
UCLIBC_HAS_STDIO_BUFSIZ_512=y
# UCLIBC_HAS_LIBICONV is not set
# UCLIBC_HAS_WCHAR is not set
# UCLIBC_HAS_LOCALE is not set
# UCLIBC_HAS_XLOCALE is not set
# UCLIBC_HAS_IPV6 is not set
# DOSTRIP is not set
# HAVE_SHARED is not set
KERNEL_HEADERS="$SYS/usr/include"
CROSS_COMPILER_PREFIX="$CROSS"
RUNTIME_PREFIX="/"
DEVEL_PREFIX="/usr/"
CFG
yes "" | make oldconfig >/dev/null
grep -E "^(HAS_NO_THREADS|UCLIBC_HAS_THREADS|UCLIBC_HAS_STDIO_BUFSIZ_[0-9]+|UCLIBC_FORMAT_FDPIC_ELF|UCLIBC_HAS_WCHAR|UCLIBC_HAS_LOCALE|UCLIBC_HAS_IPV6|HAVE_SHARED)=" .config
grep -q '^UCLIBC_FORMAT_FDPIC_ELF=y' .config || { echo "not an FDPIC uClibc"; exit 1; }
make -j$(nproc) >build.log 2>&1 || { tail -30 build.log; exit 1; }
rm -rf $NEW && cp -a $SYS $NEW && chmod -R u+w $NEW
make PREFIX=$NEW install >/dev/null
rm -f $NEW/usr/lib/libpthread.a $NEW/usr/lib/libthread_db.a   # stale threaded copies
echo "uClibc-ng $VER, trimmed, installed in $NEW"
