#!/bin/bash
# Put the mainline kernel where the build expects it (src/linux) and apply
# our patch, like step 2 of nugget-linux's build instructions.
set -e
cd "$(dirname "$0")"
KVER=7.3.7
if [ ! -d src/linux ]; then
  git clone --depth 1 -b v$KVER https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git src/linux ||
    git clone --depth 1 -b v$KVER https://github.com/gregkh/linux.git src/linux
  # 16 commits (Max Filippov's ESP32 work and ours), kept as commits
  git -C src/linux -c user.name=wrover-linux -c user.email=wrover-linux@localhost \
    am -q --whitespace=nowarn "$PWD/patches/linux-$KVER-esp32.patch"
  echo "src/linux: Linux $KVER + patches/linux-$KVER-esp32.patch"
else
  echo "src/linux exists; to start over: rm -rf src/linux && $0"
fi
