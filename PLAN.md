# Mainline Linux on an ESP32-WROVER-E (Xtensa LX6, no MMU)

Modelled on nugget-linux (mainline Linux on a 4 MB Mac Plus): the same layout,
the same toolchain recipe (stock crosstool-NG, uClibc-ng, BusyBox, Docker), a
kernel patch over a mainline release, and an emulator to test in.

## Reference: Max Filippov's (jcmvbkbc) ESP32 port
- Linux on the ESP32 and ESP32-S3, out of tree:
  https://github.com/jcmvbkbc/linux-xtensa (tag `xtensa-6.16-esp32-tag`, 55
  commits over v6.16). We take the ESP32 pieces from it, with credit, into
  `patches/linux-7.3.7-esp32.patch`: the core variant, the interrupt-matrix
  irqchip, xtensa-pic domain hierarchy, vectors in text with XIP, MTD xip
  annotations, clock, GPIO, TRNG, reset and clk-gpio support, the platform and
  the device tree. Left out: ESP32-S3, Wi-Fi, USB, SPI, TRAX, perf and the WIP
  noMMU mm changes.
- The ESP32 UART driver was in mainline until after v6.16; the patch brings
  it back (the device tree binding is still upstream).
- Toolchain: xtensa FDPIC is in uClibc-ng upstream (since 2024), but not in
  gcc (even 17-dev) or binutils (even 2.47). Max's gcc and binutils changes
  are carried as patch files: `docker/patches/gcc/14.4.0` (3 patches) and
  `docker/patches/binutils/2.44` (11 patches, rebased from a 2024 snapshot).
- Loader: an ESP-IDF app derived from his `linux_boot` example (CC0).

## ESP32 facts we build against
- RAM: 4 MB of PSRAM mapped at 0x3f800000 on the data bus (an 8 MB chip can
  only map 4 MB at a time). Internal SRAM: the loader's; Linux uses a little
  IRAM at 0x40087000 for its vectors.
- **The ESP32 can't execute code from PSRAM.** Code runs from internal IRAM or
  from flash through the instruction cache. So everything executes in place
  from flash: the kernel (XIP, linked at 0x40440000) and programs (FDPIC ELF on
  ROMfs: the text is mapped from flash, only data goes to RAM). nugget-linux's
  bFLT can't do this here: it copies code to RAM.
- Flash: 8 MB. The loader maps flash 0..4 MB at 0x40400000 (IRAM1, the
  instruction bus: kernel and ROMfs run in place there) and flash 4..8 MB at
  0x3f400000 (DROM0, the data bus: the etc partition). Only one instruction
  window may be open (see "Found along the way").
- Console: UART0 (GPIO1/3), 115200 8N1.

## Phases
0. Environment: Docker (Debian trixie) with crosstool-NG 1.29 for
   xtensa-esp32-linux-uclibcfdpic; Espressif's QEMU, patched, for bring-up.
1. Kernel: Linux 7.3.7 + `patches/linux-7.3.7-esp32.patch`, XIP xipImage,
   `esp32_wrover_e_defconfig` in the patch.
2. Loader (ESP-IDF 6.x app): PSRAM up, flash mapped, cmdline from /etc,
   second core parked, jump.
3. Userland: BusyBox (FDPIC) on uClibc-ng without threads, wide chars,
   locales or IPv6; ROMfs root; JFFS2 /etc.
4. Bring-up in QEMU, then real hardware on a USB serial port.
5. Next: a flash write driver (writable /etc); the other 4 MB of PSRAM as a
   bank-switched RAM disk; Wi-Fi on the second core; an LCD framebuffer.

## Memory budget (measured in QEMU)
- Boot: `Memory: 3564K/4096K available` (89 KB kernel data, 43 KB bss, 248 KB
  reserved). The kernel log is cut to 8 KB: the default 128 KB log with 400 KB
  of record metadata would take a sixth of the RAM.
- At the shell prompt: ~2.2 MB free. BusyBox is static FDPIC on the trimmed
  uClibc-ng: per process ~10 KB of data/bss and a 16 KB stack; its code stays
  in flash.

## Found along the way
- Espressif QEMU lacks the IRAM1/IROM0 cache windows (fixed: `qemu/`).
- ESP-IDF masks the IRAM1/IROM0 cache regions; the loader unmasks IRAM1. It
  used to unmask IROM0 too, for an 8 MB instruction window: see the freezes
  below.
- The loader's JFFS2 reader skipped a dirent with version 0, which mkfs.jffs2
  gives the first file (fixed in `loader/main/tiny_jffs2_reader.c`).
- Mainline 7.3 removed the ESP32 UART driver, changed the gpio_chip set
  callbacks and irqchip probe signature, and broke /dev/mem mmap on noMMU.
- uClibc-ng's xtensa dynamic loader needs thread/TLS support, so the trimmed
  uClibc-ng is static-only (BusyBox is static anyway).
- A benign modpost section-mismatch warning in generic init code (gcc clones
  xtensa's inline strcpy); not from the ESP32 patch.
- First real-hardware run: "Cache disabled but cached memory region accessed"
  in app_main. The loader unmasked IRAM1/IROM0 and then called
  esp_partition_mmap, which suspends the cache. QEMU doesn't model that check.
  Fixed by doing every ESP-IDF flash call first and the MMU/cache setup last,
  from IRAM with interrupts and the cache-error interrupt off.
- The loader is a MINIMAL_BUILD, so CONFIG_SPIRAM silently didn't exist and
  PSRAM was never initialised (QEMU maps it anyway). main/CMakeLists.txt now
  requires esp_psram; the boot log shows the esp_psram lines when it's right.
- Hard freezes on hardware, in fresh processes (the "hang at Run /sbin/init",
  stuck `ls`, wtest stopping between vfork and exec): the CPU stalled on a
  memory access in the timer interrupt, which no interrupt (not even level 5)
  could break; the watchdog's CPU record gave the same PC every time. Cause:
  the loader had two instruction windows unmasked (IRAM1 and IROM0). The ESP32
  TRM (MMU chapter) says the three instruction buses all start every access,
  only one for real, and that with more than one unmasked the cache can stall.
  The same offset in the second window doubles each code line in its set of
  the two-way cache; one more line needed in that set (in the record, the
  kernel stack, whose depth there is fixed, so half of all processes collide)
  makes three lines for two ways. ESP-IDF opens only IRAM0, jcmvbkbc's
  linux_boot only IRAM1. Fixed: IRAM1 only (flash 0..4 MB), the etc partition
  read through the data window at 0x3f400000, rootfs limited to end by 4 MB.
