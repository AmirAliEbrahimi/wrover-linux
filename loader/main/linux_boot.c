/*
 * wrover-linux loader: an ESP-IDF app that hands the ESP32 over to Linux.
 *
 * Based on the linux_boot example by Max Filippov (jcmvbkbc), reworked for
 * ESP-IDF 6.x (warnings are errors there) and the 8 MB WROVER-E layout.
 *
 * What it does, in order:
 *  1. ESP-IDF's own startup has already brought up the PSRAM (CONFIG_SPIRAM)
 *     and mapped its 4 MB data window at 0x3f800000. Linux uses that as RAM.
 *  2. Check the kernel is there and read an optional command line from
 *     /cmdline in the "etc" partition (uncompressed JFFS2), all through
 *     ESP-IDF's own flash API.
 *  3. Only then, from IRAM with interrupts off: park the APP CPU, map flash
 *     0..4 MB at 0x40400000 on the instruction bus (kernel linked at
 *     0x40440000, ROMfs root runs in place) and flash 4..8 MB at 0x3f400000
 *     on the data bus (the etc partition), flush the caches, stop the
 *     watchdogs and jump to the kernel with the boot tags in a2.
 *
 * The order in 2/3 matters on real chips. Unmasking the IRAM1 cache region
 * and then letting ESP-IDF suspend the cache (any esp_partition_mmap or
 * flash read does) raises "Cache disabled but cached memory region
 * accessed". QEMU doesn't model that check, so it only shows on hardware.
 *
 * Public domain / CC0, like the example it comes from.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_rom_serial_output.h"
#include "freertos/FreeRTOS.h"
#include "soc/dport_reg.h"
#include "soc/reg_base.h"

#include "bootparam.h"
#include "tiny_jffs2_reader.h"

static const char *TAG = "wrover-linux";

#define FLASH_XIP_BASE		0x40400000u	/* VA of flash offset 0 (IRAM1) */
#define FLASH_XIP_PAGES		64		/* flash 0..4 MB there, 64 KB pages */
#define FLASH_XIP_MMU		128		/* MMU entry for 0x40400000 */
#define FLASH_DATA_PAGES	64		/* flash 4..8 MB at 0x3f400000 (DROM0) */
#define FLASH_DATA_MMU		0		/* MMU entry for 0x3f400000 */
#define KERNEL_FLASH_OFFSET	0x00040000u	/* CONFIG_KERNEL_LOAD_ADDRESS - base */

#define CMDLINE_MAX		260
#define N_TAGS			(3 + CMDLINE_MAX / sizeof(struct bp_tag))

/* APP CPU control (ESP32 TRM, chapter 5); cache registers come from soc/dport_reg.h */
#define DPORT_APPCPU_CTRL_A	0x3ff0002c	/* APP CPU reset */
#define DPORT_APPCPU_CTRL_B	0x3ff00030	/* APP CPU clock gate */
#define DPORT_APPCPU_CTRL_D	0x3ff00034	/* APP CPU boot address */
#define CACHE_ENABLE		(1u << 3)
#define CACHE_FLUSH_ENA		(1u << 4)
#define CACHE_FLUSH_DONE	(1u << 5)

/* Timer group watchdogs */
#define TIMG0_WDTCONFIG0	0x3ff5f048
#define TIMG0_WDTWPROTECT	0x3ff5f064
#define TIMG1_WDTCONFIG0	0x3ff60048
#define TIMG1_WDTWPROTECT	0x3ff60064
#define WDT_WKEY		0x50d83aa1

#define REG(a)			(*(volatile uint32_t *)(a))

static const esp_partition_t *find_partition(const char *name)
{
	return esp_partition_find_first(ESP_PARTITION_TYPE_ANY,
					ESP_PARTITION_SUBTYPE_ANY, name);
}

/*
 * Map flash for Linux on both CPUs:
 *  - flash 0..4 MB at 0x40400000 (IRAM1, instruction bus): the kernel and
 *    the ROMfs root execute in place there;
 *  - flash 4..8 MB at 0x3f400000 (DROM0, data bus): the etc partition is
 *    read there as data (JFFS2); byte loads work on the data bus.
 *
 * Only ONE instruction window may be unmasked. The ESP32 has three
 * instruction buses (0x40000000, 0x40400000, 0x40800000) that all start
 * every access, only one of them for real; with more than one unmasked the
 * cache can stall (TRM, MMU chapter). With IRAM1 and IROM0 both open, the
 * same offset in the second window doubled every code line in its cache set,
 * and a kernel stack line in that set made three lines for a two-way cache:
 * the hard freezes in the timer interrupt. ESP-IDF opens only IRAM0,
 * jcmvbkbc's linux_boot only IRAM1, like here. IRAM0 (0x400d0000.., the
 * loader's own code) and IROM0 stay masked; an access there is a PIF
 * address error. Called last, with interrupts off: see the note at the top.
 */
static void IRAM_ATTR map_flash(void)
{
	for (int i = 0; i < FLASH_XIP_PAGES; ++i) {
		REG(DR_REG_FLASH_MMU_TABLE_PRO + 4 * (FLASH_XIP_MMU + i)) = i;
		REG(DR_REG_FLASH_MMU_TABLE_APP + 4 * (FLASH_XIP_MMU + i)) = i;
	}
	for (int i = 0; i < FLASH_DATA_PAGES; ++i) {
		REG(DR_REG_FLASH_MMU_TABLE_PRO + 4 * (FLASH_DATA_MMU + i)) = FLASH_XIP_PAGES + i;
		REG(DR_REG_FLASH_MMU_TABLE_APP + 4 * (FLASH_DATA_MMU + i)) = FLASH_XIP_PAGES + i;
	}
	REG(DPORT_PRO_CACHE_CTRL1_REG) = (REG(DPORT_PRO_CACHE_CTRL1_REG) |
		DPORT_PRO_CACHE_MASK_IRAM0 | DPORT_PRO_CACHE_MASK_IROM0) &
		~(DPORT_PRO_CACHE_MASK_IRAM1 | DPORT_PRO_CACHE_MASK_DROM0);
	REG(DPORT_APP_CACHE_CTRL1_REG) = (REG(DPORT_APP_CACHE_CTRL1_REG) |
		DPORT_APP_CACHE_MASK_IRAM0 | DPORT_APP_CACHE_MASK_IROM0) &
		~(DPORT_APP_CACHE_MASK_IRAM1 | DPORT_APP_CACHE_MASK_DROM0);
}

static void read_cmdline(struct bp_tag tag[])
{
	const esp_partition_t *etc = find_partition("etc");
	esp_partition_mmap_handle_t handle;
	const void *ptr;
	struct jffs2_image img;
	uint32_t inode;
	char *cmdline = (char *)tag[1].data;
	size_t rd = (size_t)-1;

	if (!etc)
		return;

	/*
	 * Read it through the data bus: the 0x40400000 window is on the
	 * instruction bus, where byte loads fault.
	 */
	if (esp_partition_mmap(etc, 0, etc->size, ESP_PARTITION_MMAP_DATA,
			       &ptr, &handle) != ESP_OK) {
		ESP_LOGW(TAG, "can't map 'etc', using the built-in cmdline");
		return;
	}
	img.data = (void *)ptr;
	img.sz = etc->size;
	inode = jffs2_lookup(&img, 1, "cmdline");
	if (inode)
		rd = jffs2_read(&img, inode, cmdline, CMDLINE_MAX - 1);
	esp_partition_munmap(handle);
	if (rd == (size_t)-1)
		return;

	/* drop a trailing newline, an editor will usually leave one */
	while (rd && (cmdline[rd - 1] == '\n' || cmdline[rd - 1] == '\r'))
		--rd;
	cmdline[rd] = 0;
	if (rd) {
		tag[1].id = BP_TAG_COMMAND_LINE;
		ESP_LOGI(TAG, "cmdline from etc: '%s'", cmdline);
	}
}

static void IRAM_ATTR flush_cache(uint32_t ctrl)
{
	REG(ctrl) &= ~CACHE_ENABLE;
	REG(ctrl) |= CACHE_FLUSH_ENA;
	REG(ctrl) &= ~CACHE_FLUSH_ENA;
	while (!(REG(ctrl) & CACHE_FLUSH_DONE))
		;
	REG(ctrl) |= CACHE_ENABLE;
}

static void IRAM_ATTR __attribute__((noreturn)) jump_to_linux(const void *entry,
							       struct bp_tag *tag)
{
	/*
	 * Nothing of ESP-IDF's may run from here on: mask every interrupt
	 * (portDISABLE_INTERRUPTS leaves levels 4-5 open), and turn off the
	 * cache-error interrupt, which ESP-IDF routes to its own handler and
	 * Linux doesn't handle. The kernel sets INTENABLE itself on entry.
	 */
	portDISABLE_INTERRUPTS();
	asm volatile ("wsr %0, intenable\n\trsync" :: "r"(0) : "memory");
	REG(DPORT_CACHE_IA_INT_EN_REG) = 0;

	/* park the APP CPU: hold it in reset with its clock gated */
	REG(DPORT_APPCPU_CTRL_D) = 0;
	REG(DPORT_APPCPU_CTRL_A) = 1;
	REG(DPORT_APPCPU_CTRL_B) = 0;
	REG(DPORT_APPCPU_CTRL_A) = 0;

	map_flash();
	flush_cache(DPORT_PRO_CACHE_CTRL_REG);
	flush_cache(DPORT_APP_CACHE_CTRL_REG);

	/* the kernel doesn't feed these */
	REG(TIMG0_WDTWPROTECT) = WDT_WKEY;
	REG(TIMG0_WDTCONFIG0) = 0;
	REG(TIMG1_WDTWPROTECT) = WDT_WKEY;
	REG(TIMG1_WDTCONFIG0) = 0;

	asm volatile ("mov a2, %1\n\tjx %0" :: "r"(entry), "r"(tag) : "a2", "memory");
	__builtin_unreachable();
}

void app_main(void)
{
	static struct bp_tag tag[N_TAGS];
	const esp_partition_t *linux_part = find_partition("linux");
	const esp_partition_t *rootfs = find_partition("rootfs");
	const void *entry;
	uint32_t first_word;

	tag[0].id = BP_TAG_FIRST;
	tag[1].id = BP_TAG_LAST;
	tag[1].size = CMDLINE_MAX;
	tag[N_TAGS - 1].id = BP_TAG_LAST;

	if (!linux_part || !rootfs) {
		ESP_LOGE(TAG, "partition table has no 'linux' or 'rootfs' entry");
		return;
	}
	if (linux_part->address != KERNEL_FLASH_OFFSET) {
		ESP_LOGE(TAG, "'linux' must start at 0x%08" PRIx32 " (kernel is linked there), found 0x%08" PRIx32,
			 KERNEL_FLASH_OFFSET, linux_part->address);
		return;
	}

	/* an erased partition reads as all ones */
	if (esp_partition_read(linux_part, 0, &first_word, sizeof(first_word)) != ESP_OK ||
	    first_word == 0xffffffff) {
		ESP_LOGE(TAG, "'linux' partition is empty: flash xipImage to 0x%08" PRIx32,
			 linux_part->address);
		return;
	}

	read_cmdline(tag);

	entry = (const void *)(FLASH_XIP_BASE + linux_part->address);
	ESP_LOGI(TAG, "kernel at %p, rootfs at 0x%08" PRIx32 " (%" PRIu32 " KB), booting",
		 entry, FLASH_XIP_BASE + rootfs->address, rootfs->size / 1024);
	fflush(stdout);
	esp_rom_output_tx_wait_idle(CONFIG_ESP_CONSOLE_UART_NUM);

	jump_to_linux(entry, tag);
}
