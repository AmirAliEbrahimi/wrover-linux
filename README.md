# wrover-linux

**Mainline Linux on an ESP32-WROVER-E**, in the style of ActionRetro's
[nugget-linux](https://github.com/ActionRetro/nugget-linux) (mainline Linux on a
4 MB Macintosh Plus). A real no-MMU kernel runs natively on the ESP32's Xtensa
LX6 with no emulator, executes in place from flash, and gives you a BusyBox shell
on the serial port.

**Status: boots to a BusyBox shell on a real ESP32-WROVER-E and in QEMU.** Built
from scratch with this repo's scripts, Linux 7.3.7 boots in about 5 seconds to a
shell on the serial port ([docs/hardware-boot.txt](docs/hardware-boot.txt)), and
the same image boots on the patched Espressif QEMU
([docs/qemu-boot.txt](docs/qemu-boot.txt)). It has about 2.2 MB of RAM free and
programs run in place from flash. A stress test (`userland/wtest`) ran over 10,000
rounds of process start-ups on the hardware without a hang.

Known limits: Linux can't write the flash yet (root and `/etc` are read-only, and
`/tmp` is in RAM). There's no networking, Linux uses one CPU, and it uses 4 MB of
the 8 MB PSRAM.

## What's in it

- **Kernel:** mainline **Linux 7.3.7** from kernel.org plus
  `patches/linux-7.3.7-esp32.patch`, our port of the ESP32 support from Max
  Filippov's (jcmvbkbc) out-of-tree tree, credited per commit. It covers the ESP32
  core variant, the interrupt-matrix driver, clocks, GPIO, TRNG, the UART driver
  (in mainline until 6.16, restored here), the platform, the WROVER-E device tree
  and `esp32_wrover_e_defconfig`.
- **Toolchain:** stock **crosstool-NG 1.29** with **gcc 14.4.0**, **binutils
  2.44** and **uClibc-ng 1.0.54**, built in Docker, as in nugget-linux. The xtensa
  FDPIC support isn't upstream in gcc or binutils yet, so Max's patches ride along
  in `docker/patches/` (gcc: 3, binutils: 11). The ESP32 core description is
  Espressif's own (`xtensa-overlays`).
- **Userland:** BusyBox 1.36.1 on a **trimmed uClibc-ng** (no threads, wide
  characters, locales or IPv6; small stdio buffers), using nugget-linux's
  NOMMU BusyBox base plus `userland/esp32.frag`. The root is ROMfs and `/etc` is
  JFFS2.
- **Loader:** a small ESP-IDF 6.x app (`loader/`) that brings up the PSRAM, maps
  the flash (code at 0x40400000, data at 0x3f400000), passes an optional
  command line from `/etc/cmdline` and jumps to the kernel.
- **QEMU:** Espressif's QEMU plus `qemu/0001-*.patch`, which adds the two flash
  cache windows it was missing (where the kernel runs), so you can boot without
  hardware, the way nugget-linux uses MAME.

### Why FDPIC and not bFLT like nugget-linux

The ESP32 can't execute code from its PSRAM, only from internal IRAM (about
128 KB) or from flash through the cache. bFLT copies program code into RAM, so it
can't work here. FDPIC ELF lets the kernel map program code directly from the
ROMfs in flash and copy only the data into RAM. For the same reason the kernel
itself is XIP.

### Why uClibc-ng and not musl

musl has no xtensa port (there's an unmerged 2024 RFC), and the kernel's nolibc
doesn't support xtensa either. uClibc-ng has xtensa FDPIC upstream, and it's
what nugget-linux uses.

## Hardware

An ESP32-WROVER-E or -IE with **8 MB flash and 8 MB PSRAM** (`-N8R8`), on any
board with a USB serial port. GPIO6–11 are wired to the flash and GPIO16/17 to the
PSRAM, so leave them alone. Console: UART0 (GPIO1/3) at 115200 8N1. Linux gets 4 MB
of the PSRAM, since the ESP32 can only map 4 MB at a time.

## Build

You need Docker, and **ESP-IDF 6.x** for the loader (tested with v6.1.1; this
project uses your install).

```sh
docker build -t esp32-build docker   # crosstool-NG 1.29 in Debian trixie
./fetch-sources.sh                   # src/linux: Linux 7.3.7 + our patch
. $IDF_PATH/export.sh                # activate ESP-IDF
./make-image.sh                      # out/flash.bin (first run builds the toolchain: ~1 h)
```

`./make-image.sh linux` builds only the Linux side (no ESP-IDF needed), and
`./make-image.sh loader` builds only the loader and the image.

## Flash and run

```sh
./flash.sh /dev/ttyUSB0              # out/flash.bin at 0x0
idf.py -p /dev/ttyUSB0 monitor       # or any terminal at 115200 8N1
./flash.sh /dev/ttyUSB0 kernel       # later: one part only (kernel|rootfs|etc|loader)
```

## Run it in QEMU

```sh
qemu/build-qemu.sh                   # once: Espressif QEMU + our patch, into build/qemu
./run-qemu.sh                        # Ctrl-A X quits
```

## How it boots

```
ROM -> ESP-IDF bootloader (0x1000)
    -> loader (0x10000): PSRAM up, flash 0..4 MB mapped at 0x40400000 (code),
       4..8 MB at 0x3f400000 (data: /etc), /etc/cmdline,
       second core parked, caches flushed, jump
    -> kernel at 0x40440000, executing from flash; data in PSRAM at 0x3f800000
    -> ROMfs root (mtd:rootfs), programs run in place
    -> BusyBox init -> /etc/init.d/rcS -> shell on ttyS0
```

| Partition | Offset   | Size    | Contents |
|-----------|----------|---------|----------|
| bootloader| 0x1000   |         | ESP-IDF 2nd-stage bootloader |
| factory   | 0x10000  | 192 KB  | the loader |
| linux     | 0x40000  | 2 MB    | `xipImage` (must stay here: linked to run at 0x40440000) |
| rootfs    | 0x240000 | 1.75 MB | `rootfs.romfs` (must end by 4 MB: code runs in place) |
| (free)    | 0x400000 | 3 MB    | reachable only as data, at 0x3f400000 |
| etc       | 0x700000 | 1 MB    | `etc.jffs2`, mounted on /etc; optional `/cmdline` |

`loader/partitions.csv` is the master copy; the device tree in the kernel patch
mirrors it. Flash 0..4 MB is mapped at 0x40400000 on the instruction bus and
4..8 MB at 0x3f400000 on the data bus: only one instruction window may be open,
or the ESP32's cache can stall (see PLAN.md).

## Where things are

| Directory | What's in it |
|---|---|
| `patches/` | The kernel patch over Linux 7.3.7 (ESP32 platform, drivers, device tree, defconfig) |
| `docker/` | The build image; toolchain, trimmed uClibc-ng, kernel and image scripts; gcc/binutils patches |
| `userland/` | BusyBox config (nugget-linux's NOMMU base + `esp32.frag`), the root filesystem's files, and `wtest`, a stand-in init for stress-testing the hardware |
| `loader/` | The ESP-IDF loader app and the flash partition table |
| `qemu/` | Our patch to Espressif's QEMU and a script to build it |

`PLAN.md` has the port notes and the memory budget.

## Credits

- **Max Filippov (jcmvbkbc):** the ESP32 Linux port, xtensa FDPIC in gcc, binutils
  and uClibc-ng, and the `linux_boot` example. Every commit taken from his tree
  keeps his authorship in the patch.
- **ActionRetro:** nugget-linux, whose layout, build recipe and BusyBox NOMMU base
  this follows.
- **Espressif:** ESP-IDF, the xtensa overlays and QEMU.
- Linux, BusyBox, uClibc-ng and crosstool-NG are the work of their authors, under
  their own licenses.

## License

GPL-2.0 for our own code (`LICENSE`). The loader keeps the CC0 terms of the
ESP-IDF example it comes from; third-party code keeps its own license.
