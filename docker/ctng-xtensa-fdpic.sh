#!/bin/sh
# Teach a stock crosstool-NG (1.29) to name and build an xtensa FDPIC
# toolchain: xtensa-esp32-linux-uclibcfdpic. Run once on the installed
# crosstool-NG (the Dockerfile does), like the m68k edits in nugget-linux.
# These are the three script changes from Max Filippov's crosstool-NG branch.
set -e
CT=${1:-/home/build/ct-ng/share/crosstool-ng}

# 1. The tuple's system part says fdpic (gcc and binutils key off it)
grep -q 'CT_TARGET_SYS=uclibc' $CT/scripts/build/arch/xtensa.sh || sed -i '/^    CT_ARCH_ENDIAN_LDFLAG=""$/a\
\
    # The system part of the tuple:\
    case "${CT_LIBC}" in\
        uClibc-ng)CT_TARGET_SYS=uclibc${CT_ARCH_BINFMT_FDPIC:+fdpic};;\
        musl)CT_TARGET_SYS=musl${CT_ARCH_BINFMT_FDPIC:+fdpic};;\
    esac' $CT/scripts/build/arch/xtensa.sh

# 2. No-MMU xtensa is "linux", not "uclinux", unless it's the FLAT format
sed -i 's/^            c6x|m68k|xtensa\*)   CT_TARGET_KERNEL="uclinux" ;;$/            c6x|m68k)           CT_TARGET_KERNEL="uclinux" ;;\n            xtensa*)            CT_TARGET_KERNEL="${CT_ARCH_BINFMT_FLAT:+uc}linux" ;;/' \
	$CT/scripts/build/kernel/linux.sh

# 3. uClibc-ng gets CT_TARGET_CFLAGS too (-mauto-litpools)
sed -i 's/^    for f in ${multi_flags}; do$/    for f in ${multi_flags} ${CT_TARGET_CFLAGS}; do/' \
	$CT/scripts/build/libc/uClibc-ng.sh

grep -n 'CT_TARGET_SYS=uclibc' $CT/scripts/build/arch/xtensa.sh
grep -n 'xtensa\*)' $CT/scripts/build/kernel/linux.sh
grep -n 'CT_TARGET_CFLAGS}; do' $CT/scripts/build/libc/uClibc-ng.sh
