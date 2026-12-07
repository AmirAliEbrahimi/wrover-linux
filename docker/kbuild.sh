#!/bin/bash
# Usage (in container): kbuild.sh [make targets...]   (default: xipImage)
# Kernel source: /src/linux = mainline 7.3.7 + patches/linux-7.3.7-esp32.patch
set -e
KSRC=${KSRC:-/src/linux}
W=${W:-/home/build/work}
CROSS=${CROSS:-xtensa-esp32-linux-uclibcfdpic-}
O=$W/kbuild
export LOCALVERSION=	# no "+" for our commits on top of the release tag
DEFCONFIG=esp32_wrover_e_defconfig
cd $KSRC
mkdir -p $O
if [ ! -f $O/.config ] || [ arch/xtensa/configs/$DEFCONFIG -nt $O/.config ]; then
  make O=$O ARCH=xtensa CROSS_COMPILE=$CROSS $DEFCONFIG >/dev/null
fi
make O=$O ARCH=xtensa CROSS_COMPILE=$CROSS -j$(nproc) "${@:-xipImage}"
