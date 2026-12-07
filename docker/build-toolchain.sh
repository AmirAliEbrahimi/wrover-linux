#!/bin/bash
# Runs inside the esp32-build container (or natively: see the paths below).
# Builds xtensa-esp32-linux-uclibcfdpic with stock crosstool-NG:
#   - binutils 2.44 and gcc 14.4.0 releases plus the xtensa FDPIC patches
#     in docker/patches (Max Filippov's, not upstream yet)
#   - uClibc-ng 1.0.54 (xtensa FDPIC is upstream there)
#   - the ESP32 core description from Espressif's xtensa-overlays, switched
#     to the call0 ABI that the Linux userland uses
# FDPIC is what lets programs run in place from flash: the ESP32 can't
# execute code from its PSRAM, so bFLT (which copies code to RAM) won't do.
set -e
SCRIPTS=${SCRIPTS:-/scripts}
W=${W:-/home/build/work}
XTOOLS=${XTOOLS:-/home/build/x-tools}
SRC=${SRC_TARBALLS:-$HOME/src}
OVERLAY_REPO=https://github.com/espressif/xtensa-overlays.git
OVERLAY_REF=ef3bd5ed567e363e714d32402e73f2be99f03cfe	# 2026-10-14

mkdir -p $W/toolchain $W/overlay $SRC

# The ESP32 core overlay, as crosstool-NG wants it: xtensa_esp32.tar.gz
# holding binutils/, gcc/ and gdb/. The Linux userland is call0, not windowed.
if [ ! -f $W/overlay/xtensa_esp32.tar.gz ]; then
  rm -rf $W/overlay/src
  git init -q $W/overlay/src
  git -C $W/overlay/src fetch -q --depth 1 $OVERLAY_REPO ${OVERLAY_REF}
  git -C $W/overlay/src -c advice.detachedHead=false checkout -q FETCH_HEAD
  sed -i 's/\(XSHAL_ABI\s\+\)XTHAL_ABI_WINDOWED/\1XTHAL_ABI_CALL0/' \
    $W/overlay/src/xtensa_esp32/binutils/include/xtensa-config.h \
    $W/overlay/src/xtensa_esp32/gcc/include/xtensa-config.h \
    $W/overlay/src/xtensa_esp32/gdb/include/xtensa-config.h
  tar -czf $W/overlay/xtensa_esp32.tar.gz -C $W/overlay/src/xtensa_esp32 binutils gcc gdb
fi

cd $W/toolchain
rm -rf .build .config
ct-ng xtensa-fsf-linux-uclibc
cat >> .config <<CFG
# ESP32: little-endian LX6 without an MMU, our core overlay
# CT_ARCH_BE is not set
CT_ARCH_LE=y
# CT_ARCH_USE_MMU is not set
CT_XTENSA_CUSTOM=y
# CT_ARCH_xtensa_fsf is not set
CT_OVERLAY_NAME="esp32"
CT_OVERLAY_LOCATION="$W/overlay"
CT_TARGET_VENDOR="esp32"
# FDPIC ELF executables (the tuple becomes ...-linux-uclibcfdpic)
# CT_ARCH_BINFMT_FLAT is not set
CT_ARCH_BINFMT_FDPIC=y
CT_TARGET_CFLAGS="-mauto-litpools -Os"
# Versions: our patches are for these
CT_BINUTILS_V_2_44=y
CT_GCC_V_14=y
CT_UCLIBC_NG_V_1_0_54=y
CT_LINUX_V_7_1=y
# C only, no debugger: the userland is BusyBox and our C tools
# CT_CC_LANG_CXX is not set
# CT_DEBUG_GDB is not set
CT_LOCAL_TARBALLS_DIR="$SRC"
CT_SAVE_TARBALLS=y
CT_PREFIX_DIR="$XTOOLS/\${CT_TARGET}"
# CT_LOG_PROGRESS_BAR is not set
CT_PATCH_BUNDLED_LOCAL=y
CT_LOCAL_PATCH_DIR="$SCRIPTS/patches"
CFG
[ "$(id -u)" = 0 ] && printf 'CT_EXPERIMENTAL=y\nCT_ALLOW_BUILD_AS_ROOT=y\nCT_ALLOW_BUILD_AS_ROOT_SURE=y\n' >> .config
ct-ng olddefconfig
grep -E '^CT_(TARGET|ARCH_BINFMT_FDPIC|ARCH_LE|ARCH_USE_MMU|XTENSA_CUSTOM|OVERLAY_NAME|BINUTILS_VERSION|GCC_VERSION|UCLIBC_NG_VERSION|LINUX_VERSION|CC_LANG_CXX)=|^# CT_ARCH_USE_MMU' .config
grep -q '^CT_ARCH_BINFMT_FDPIC=y' .config || { echo "FDPIC not selected"; exit 1; }
grep -q '^CT_ARCH_USE_MMU=y' .config && { echo "MMU still on"; exit 1; }
grep -q '^CT_GCC_VERSION="14.4.0"' .config || { echo "not gcc 14.4.0 (the patches are for it)"; exit 1; }
grep -q '^CT_BINUTILS_VERSION="2.44"' .config || { echo "not binutils 2.44 (the patches are for it)"; exit 1; }
ct-ng build.$(nproc)
