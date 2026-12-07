# Plan and notes

## Approach

nugget-linux's recipe on an ESP32-WROVER-E: a mainline Linux release plus one
patch, stock crosstool-NG with uClibc-ng and BusyBox built in Docker, and an
emulator (Espressif QEMU) to test in. The ESP32 support comes from Max Filippov's
[linux-xtensa](https://github.com/jcmvbkbc/linux-xtensa) tree
(`xtensa-6.16-esp32-tag`), ESP32 parts only, credited per commit.

## Done

1. Toolchain: crosstool-NG 1.29, gcc 14.4.0 and binutils 2.44 with Max's FDPIC
   patches (`docker/patches/`), uClibc-ng 1.0.54 trimmed and static-only.
2. Kernel: Linux 7.3.7, XIP, with the ESP32 platform and drivers, and the ESP32
   UART driver that mainline dropped after 6.16.
3. Loader: ESP-IDF 6.x app derived from Max's `linux_boot` example.
4. Userland: BusyBox 1.36.1, ROMfs root, JFFS2 `/etc`.
5. Boots in QEMU and on real hardware.

## Next

- Flash write driver, for a writable `/etc`.
- The other 4 MB of PSRAM as a RAM disk.
- Wi-Fi on the second core.
- LCD framebuffer.
- Boot pauses about 4 s while the serial port probes; serial break (SysRq)
  isn't detected.

## ESP32 constraints

- Code can't run from PSRAM, so the kernel and all programs run in place from
  flash.
- Only 4 MB of PSRAM can be mapped at a time (0x3f800000). That's Linux's RAM.
- Only one flash instruction window may be open (see below).

## Lessons from bring-up

- **Two instruction windows open stalls the cache.** The loader first mapped all
  8 MB of flash for code, which opens two windows, IRAM1 (0x40400000) and IROM0
  (0x40800000). The ESP32 TRM (MMU chapter) says the three instruction buses
  start every access together and that with more than one unmasked the cache can
  stall. On the board, new processes froze in the timer interrupt, and the
  watchdog's CPU record showed the same stalled instruction every time. Now only
  IRAM1 is open (flash 0..4 MB), and the etc partition is read through the data
  window at 0x3f400000.
- ESP-IDF's flash calls suspend the cache, so the loader makes them all first,
  then sets up the MMU and cache from IRAM with interrupts off.
- The loader is a MINIMAL_BUILD: without `esp_psram` in its requirements the
  PSRAM is never initialised.
- Espressif's QEMU lacked the IRAM1/IROM0 windows (fixed in `qemu/`) and doesn't
  model the cache checks, so cache problems only show on hardware.
- mkfs.jffs2 gives the first file a dirent with version 0; the loader's JFFS2
  reader handles it.
- RAM at the prompt is about 2.2 MB free; the kernel log is cut to 8 KB to save
  RAM.
