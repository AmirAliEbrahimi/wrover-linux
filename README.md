# wrover-linux

```
       .-------------.
     --| ESP32       |--    wrover-linux
     --|  WROVER-E   |--    Linux 7.3.7-wrover (mainline + patches)
     --|             |--    4 MB PSRAM for RAM, 8 MB flash
     --'-------------'--    kernel and programs run from flash
```

Mainline Linux on an ESP32-WROVER-E, in the style of ActionRetro's
[nugget-linux](https://github.com/ActionRetro/nugget-linux). A no-MMU Linux 7.3.7
kernel runs natively on the ESP32's Xtensa LX6, executes in place from flash and
gives you a BusyBox shell on the serial port.

**Status:** boots to a shell on a real ESP32-WROVER-E in about 5 seconds
([boot log](docs/hardware-boot.txt)) and in QEMU ([boot log](docs/qemu-boot.txt)).
About 2.2 MB of RAM is free at the prompt.

**Limits:** root and `/etc` are read-only (no flash write driver yet), no
networking, one CPU, and 4 MB of the 8 MB PSRAM.

## How it works

- **Kernel:** Linux 7.3.7 plus `patches/linux-7.3.7-esp32.patch` (ESP32 support
  ported from Max Filippov's tree). It runs in place from flash; its data and all
  RAM are in PSRAM at 0x3f800000.
- **Programs:** BusyBox on a trimmed uClibc-ng, built as FDPIC ELF on a ROMfs root,
  so their code also runs in place from flash. The ESP32 can't execute code from
  PSRAM, which is why nugget-linux's bFLT doesn't work here.
- **Loader:** an ESP-IDF app that brings up the PSRAM, maps the flash, reads an
  optional kernel command line from `/cmdline` on the etc partition, parks the
  second core and jumps to the kernel.

## Hardware

ESP32-WROVER-E or -IE with 8 MB flash and 8 MB PSRAM (N8R8), on any board with a
USB serial port. Console: UART0 at 115200 8N1.

## Build

Needs Docker and ESP-IDF 6.x with the esp32 tools installed
(`$IDF_PATH/install.sh esp32`; tested with v6.1.1).

```sh
docker build -t esp32-build docker   # The first run builds the toolchain, about 1 h
./fetch-sources.sh                   # Linux 7.3.7 + the patch, into src/linux
. $IDF_PATH/export.sh                # ESP-IDF must be active in the terminal that runs make-image.sh
./make-image.sh                      # Generates out/flash.bin 
```

`./make-image.sh linux` builds only the Linux side (no ESP-IDF needed).
`./make-image.sh loader` builds only the loader and `out/flash.bin`, e.g. if
ESP-IDF wasn't active the first time.

## Flash and run

```sh
esptool --chip esp32 -p /dev/ttyUSB0 -b 921600 write-flash 0x0 out/flash.bin                   # Replace /dev/ttyUSB0 with your esp32 serial port
tio /dev/ttyUSB0            # or any terminal at 115200 8N1
```

`./flash.sh /dev/ttyUSB0 kernel` (or `rootfs`, `etc`, `loader`) rewrites one part only.

## Run it in QEMU

```sh
qemu/build-qemu.sh          # once: Espressif QEMU with our patch
./run-qemu.sh               # Ctrl-A X quits
```

## Flash layout

| Partition | Offset   | Size    | Contents |
|-----------|----------|---------|----------|
| factory   | 0x10000  | 192 KB  | the loader |
| linux     | 0x40000  | 2 MB    | kernel (`xipImage`) |
| rootfs    | 0x240000 | 1.75 MB | ROMfs root |
| etc       | 0x700000 | 1 MB    | JFFS2 `/etc`, optional `/cmdline` |

The loader maps flash 0..4 MB at 0x40400000 for code, so the kernel and the
rootfs must stay in the first 4 MB, and flash 4..8 MB at 0x3f400000 for data
(the etc partition). 0x400000 to 0x6fffff is free. `loader/partitions.csv` is
the master copy.

## Repo

| Directory   | Contents |
|-------------|----------|
| `patches/`  | the kernel patch over Linux 7.3.7 |
| `docker/`   | build image, toolchain, uClibc-ng, kernel and image scripts, gcc/binutils FDPIC patches |
| `userland/` | BusyBox config, root filesystem files, `wtest` (a hardware stress test) |
| `loader/`   | the ESP-IDF loader and the partition table |
| `qemu/`     | our QEMU patch and its build script |

## Credits

- **Max Filippov (jcmvbkbc):** the ESP32 Linux port, xtensa FDPIC in gcc,
  binutils and uClibc-ng, and the `linux_boot` loader example. Commits from his
  tree keep his authorship.
- **ActionRetro:** nugget-linux, whose layout and build recipe this follows.
- **Espressif:** ESP-IDF, the xtensa overlays and QEMU.

## License

GPL-2.0 for our code (`LICENSE`). The loader keeps the CC0 terms of the example
it comes from; third-party code keeps its own license.
