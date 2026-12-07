/*
 * wtest: a stand-in for init that does what BusyBox does during boot and
 * when running commands, but without BusyBox. Same toolchain and C library.
 *
 * Boot it with init=/sbin/wtest. It loops forever; every round prints
 * "[round N]" and one letter as each phase starts, so if it ever stops,
 * the last letter shows which phase it stopped in:
 *
 *   s  C-library strings on RAM (strcmp/strlen/memcpy/memset), unaligned too
 *   r  read constant strings straight from flash (byte loads that trap)
 *   q  qsort of a small array (what ls does with directory names)
 *   d  read /dev with opendir/readdir and sort the names (ls /dev)
 *   p  read /proc/meminfo (cat /proc/meminfo)
 *   m  mount and unmount a tmpfs (the startup script's mounts)
 *   x  start 3 child processes one after another (vfork + exec of itself).
 *      Inside x, per child: v = vfork returned in the parent, c = the child
 *      is running its own code after exec, e = the child is about to exit,
 *      w = the parent's wait returned.
 *
 * A second copy runs as a watcher ("wtest watch", started once at boot). If
 * init stops making progress it prints every process's state, CPU time and
 * syscall, plus registers and code/stack words of anything that's runnable.
 * If the watcher goes quiet too, the whole system is stuck, not one process:
 * then nobody feeds the hardware watchdog it armed, the chip resets after
 * 60 s, and the bootloader prints the PC the CPU was stuck at (more of the
 * CPU's record with a debug-level bootloader). If the watcher itself was
 * held up, its next check says for how long and which interrupts came in
 * meanwhile. The watchdog is timer group 0's, driven straight from user
 * space (no MMU); the kernel doesn't use that timer group.
 *
 * This is how the cache stall described in PLAN.md was found: on the old
 * flash mapping it froze within 10-80 rounds, with the fix it runs on.
 *
 * Build (toolchain and sysroot from docker/):
 *   xtensa-esp32-linux-uclibcfdpic-gcc --sysroot=SYSROOT -static -mfdpic \
 *     -mauto-litpools -Os -Wall -Wl,-z,stack-size=16384 -o wtest wtest.c
 * then put it in the root as /sbin/wtest and boot with init=/sbin/wtest
 * (e.g. in /cmdline on the etc partition).
 *
 * SPDX-License-Identifier: GPL-2.0
 */
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char keywords[] = "sysinit\0wait\0once\0respawn\0askfirst\0"
			       "ctrlaltdel\0shutdown\0restart\0";

static void say(const char *s)
{
	write(1, s, strlen(s));
}

static void say_num(unsigned long n)
{
	char b[16], *p = b + sizeof(b);

	*--p = 0;
	do
		*--p = '0' + n % 10;
	while (n /= 10);
	say(p);
}

static int index_in(const char *list, const char *key)
{
	int i = 0;

	while (*list) {
		if (strcmp(list, key) == 0)
			return i;
		list += strlen(list) + 1;
		++i;
	}
	return -1;
}

static int cmp_int(const void *a, const void *b)
{
	return *(const int *)a - *(const int *)b;
}

static int cmp_str(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

/* s: strings on RAM, at odd offsets so the byte paths run, like BusyBox */
static int phase_strings(unsigned round)
{
	char *a = malloc(96), *b = malloc(96);
	int bad = 0;

	if (!a || !b)
		return 1;
	memset(a, 0, 96);
	memset(b, 0, 96);
	strcpy(a + 1, "/etc/init.d/rcS");
	strcpy(b + 2, "/etc/init.d/rcS");
	bad |= strcmp(a + 1, b + 2) != 0;
	b[2 + 5 + (round & 7)] ^= 1;
	bad |= strcmp(a + 1, b + 2) == 0;
	memcpy(a + 3, b + 2, 40);
	bad |= memcmp(a + 3, b + 2, 40) != 0;
	bad |= strlen(a + 1) != 2 + strlen(b + 2);	/* "/e" + the copied tail */
	free(a);
	free(b);
	return bad;
}

/* r: walk the keyword table that lives in flash, byte by byte */
static int phase_rodata(void)
{
	static const char *const want[] = { "sysinit", "respawn", "ctrlaltdel",
					    "shutdown", "restart" };
	unsigned i;

	for (i = 0; i < sizeof(want) / sizeof(want[0]); ++i) {
		char key[16];

		strcpy(key, want[i]);	/* key in RAM, table in flash */
		if (index_in(keywords, key) < 0)
			return 1;
	}
	return index_in(keywords, "nothere") != -1;
}

/* q: qsort ints */
static int phase_qsort(unsigned round)
{
	int v[64], i;

	for (i = 0; i < 64; ++i)
		v[i] = (int)((i * 7919u + round * 104729u) % 1000);
	qsort(v, 64, sizeof(v[0]), cmp_int);
	for (i = 1; i < 64; ++i)
		if (v[i - 1] > v[i])
			return 1;
	return 0;
}

/* d: ls /dev */
static int phase_dev(void)
{
	char *names[128];
	int n = 0, i;
	DIR *d = opendir("/dev");
	struct dirent *e;

	if (!d)
		return 1;
	while (n < 128 && (e = readdir(d)))
		names[n++] = strdup(e->d_name);
	closedir(d);
	qsort(names, n, sizeof(names[0]), cmp_str);
	for (i = 0; i < n; ++i)
		free(names[i]);
	return n < 3;
}

/* p: cat /proc/meminfo */
static int phase_proc(void)
{
	char buf[512];
	int fd = open("/proc/meminfo", O_RDONLY), n, total = 0;

	if (fd < 0)
		return 1;
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		total += n;
	close(fd);
	return total < 100;
}

/* m: the startup script's tmpfs mount */
static int phase_mount(void)
{
	if (mount("tmpfs", "/tmp", "tmpfs", 0, "mode=1777"))
		return 1;
	return umount("/tmp") != 0;
}

static char *const child_argv[] = { "wtest", "child", NULL };
static char *const watch_argv[] = { "wtest", "watch", NULL };

static void say_hex(unsigned long v)
{
	char b[11];
	int i;

	b[0] = '0';
	b[1] = 'x';
	for (i = 0; i < 8; ++i)
		b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
	b[10] = 0;
	say(b);
}

/*
 * x: three short-lived children, back to back. Prints v when vfork()
 * returns in the parent, the child prints c when it starts running its own
 * code after exec and e just before it exits, and the parent prints w when
 * the wait returns. Stalls are reported by the separate watcher process.
 */
static int phase_exec(void)
{
	int i;

	for (i = 0; i < 3; ++i) {
		int st;
		pid_t pid = vfork(), r;

		if (pid == 0) {
#ifdef TEST_SLOW
			/* QEMU check of the watcher: the 5th child spins before exec */
			static int k;

			if (++k == 5) {
				volatile unsigned long j;

				for (j = 0; j < 900000000UL; ++j)
					;
			}
#endif
			execve("/sbin/wtest", child_argv, NULL);
			_exit(127);
		}
		if (pid < 0)
			return 1;
		say("v");
		r = waitpid(pid, &st, 0);
		say("w");
		if (r != pid || !WIFEXITED(st) || WEXITSTATUS(st))
			return 1;
	}
	return 0;
}

/* ---- watcher: a separate process that reports when init stops moving ---- */

/* arch/xtensa/include/uapi/asm/ptrace.h, struct user_pt_regs */
struct xt_regs {
	unsigned long pc, ps, lbeg, lend, lcount, sar, windowstart, windowbase;
	unsigned long threadptr, syscall, reserved[6 + 48], a[64];
};
#define XT_PTRACE_GETREGS 12

/* only read memory that exists, so a wild PC or SP can't kill the watcher */
static int readable(unsigned long addr, unsigned long len)
{
	static const unsigned long ok[][2] = {
		{ 0x3f800000, 0x3fc00000 },	/* PSRAM (data bus) */
		{ 0x3ffae000, 0x40000000 },	/* internal DRAM */
		{ 0x40070000, 0x400a0000 },	/* internal IRAM */
		{ 0x40400000, 0x40c00000 },	/* flash, executed in place */
	};
	unsigned i;

	for (i = 0; i < sizeof(ok) / sizeof(ok[0]); ++i)
		if (addr >= ok[i][0] && addr + len <= ok[i][1])
			return 1;
	return 0;
}

static void say_words(const char *label, unsigned long addr, int n)
{
	const unsigned long *w = (const unsigned long *)(addr & ~3UL);
	int i;

	say(label);
	say_hex(addr & ~3UL);
	say(":");
	if (!readable(addr & ~3UL, 4 * n)) {
		say(" (not in known memory)\r\n");
		return;
	}
	for (i = 0; i < n; ++i) {
		say(" ");
		say_hex(w[i]);
	}
	say("\r\n");
}

/*
 * Stop a process with ptrace, print its user registers, the instruction
 * words at its PC and the stack around its SP, then let it go. No MMU: its
 * code and data are at the same addresses for us, so we read them directly.
 * Never blocks: if the process doesn't stop within 2 s, say so and move on.
 */
static void dump_regs(pid_t pid)
{
	static struct xt_regs r;
	int st = 0, i;

	if (ptrace(PTRACE_ATTACH, pid, 0, 0)) {
		say("    (ptrace attach failed)\r\n");
		return;
	}
	for (i = 0; i < 20; ++i) {
		if (waitpid(pid, &st, WNOHANG | __WALL) == pid)
			break;
		usleep(100000);
	}
	if (i == 20 || !WIFSTOPPED(st)) {
		say("    (did not stop within 2 s: busy inside the kernel?)\r\n");
		ptrace(PTRACE_DETACH, pid, 0, 0);
		return;
	}
	if (ptrace(XT_PTRACE_GETREGS, pid, 0, &r) == 0) {
		say("    pc=");      say_hex(r.pc);
		say(" ps=");        say_hex(r.ps);
		say(" sar=");       say_hex(r.sar);
		say("\r\n    lbeg="); say_hex(r.lbeg);
		say(" lend=");      say_hex(r.lend);
		say(" lcount=");    say_hex(r.lcount);
		say("\r\n    wb=");   say_num(r.windowbase);
		say(" ws=");        say_hex(r.windowstart);
		say(" syscall=");   say_num(r.syscall);
		for (i = 0; i < 16; ++i) {
			say(i % 4 ? " " : "\r\n    ");
			say("a");
			say_num(i);
			say(i < 10 ? "= " : "=");
			say_hex(r.a[i]);
		}
		say("\r\n");
		say_words("    code at ", r.pc, 4);
		say_words("    stack at ", r.a[1] - 16, 12);
	} else {
		say("    (PTRACE_GETREGS failed)\r\n");
	}
	ptrace(PTRACE_DETACH, pid, 0, 0);
}

/* read a /proc file; returns its length, or -1 */
static int slurp(const char *path, char *buf, int size)
{
	int fd = open(path, O_RDONLY), n;

	if (fd < 0)
		return -1;
	n = read(fd, buf, size - 1);
	close(fd);
	if (n < 0)
		return -1;
	buf[n] = 0;
	while (n && buf[n - 1] == '\n')
		buf[--n] = 0;
	return n;
}

/* the number after "name:" at the start of a line of a /proc status file */
static long status_field(const char *buf, const char *name)
{
	size_t len = strlen(name);
	const char *p = buf;

	for (;;) {
		if (!strncmp(p, name, len) && p[len] == ':')
			return strtol(p + len + 1, NULL, 10);
		p = strchr(p, '\n');
		if (!p++)
			return -1;
	}
}

/*
 * One user process: stat summary, status counters, syscall; registers too if
 * it's runnable. Kernel threads (pid 2 and its children) are skipped.
 */
static void report_proc(pid_t pid)
{
	char path[40], buf[1600], state = '?', *name = "", *p;
	int f;
	long v[16] = { 0 };

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
	if (slurp(path, buf, sizeof(buf)) < 0)
		return;
	p = strrchr(buf, ')');
	if (p && strchr(buf, '(')) {
		*p = 0;
		name = strchr(buf, '(') + 1;
		p += 2;
		state = *p;
		/* fields after the state: ppid pgrp session tty tpgid flags
		 * minflt cminflt majflt cmajflt utime stime */
		for (f = 0; f < 12 && (p = strchr(p, ' ')); ++f)
			v[f] = strtol(++p, NULL, 10);
	}
	if (pid == 2 || v[0] == 2)
		return;
	say("  pid ");   say_num(pid);
	say(" (");       say(name);
	say(") state="); write(1, &state, 1);
	say(" ppid=");   say_num(v[0]);
	say(" utime=");  say_num(v[10]);
	say(" stime=");  say_num(v[11]);

	snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
	if (slurp(path, buf, sizeof(buf)) > 0) {
		say(" vol=");    say_num(status_field(buf, "voluntary_ctxt_switches"));
		say(" nonvol="); say_num(status_field(buf, "nonvoluntary_ctxt_switches"));
	}
	snprintf(path, sizeof(path), "/proc/%d/syscall", (int)pid);
	if (slurp(path, buf, sizeof(buf)) > 0) {
		say("\r\n    syscall: ");
		say(buf);
	}
	say("\r\n");
	if (state == 'R')
		dump_regs(pid);
}

static void report_all(unsigned secs)
{
	DIR *d = opendir("/proc");
	struct dirent *e;
	pid_t self = getpid();

	say("\r\n[watch] init has not slept or woken for ");
	say_num(secs);
	say(" s. User processes (times in 10 ms ticks):\r\n");
	if (!d)
		return;
	while ((e = readdir(d))) {
		pid_t pid = (pid_t)strtol(e->d_name, NULL, 10);

		if (pid > 0 && pid != self)
			report_proc(pid);
	}
	closedir(d);
	say("[watch] end of report\r\n");
}

/*
 * Checks every 5 s whether init (pid 1) has gone to sleep or woken up since
 * the last check: it does many times per round (every vfork, wait and console
 * write), so a frozen count means init is stuck. Then it reports every
 * process, every 5 s for the first 15 s and once a minute after that.
 */
/*
 * Hardware watchdog: the main watchdog of timer group 0 (the kernel doesn't
 * use timer group 0). If the whole chip freezes, the watcher can't feed it,
 * it resets the chip after the timeout, and the ESP-IDF bootloader prints
 * "PRO CPU has been reset by WDT" and the PC the CPU had reached. No MMU:
 * user code reaches the registers directly. Values as ESP-IDF's mwdt_ll.h.
 */
#define TIMG0_REG(off)	(*(volatile unsigned long *)(0x3ff5f000UL + (off)))
#define WDTCONFIG0	TIMG0_REG(0x48)
#define WDTCONFIG1	TIMG0_REG(0x4c)
#define WDTCONFIG2	TIMG0_REG(0x50)	/* stage 0 timeout, in prescaled ticks */
#define WDTFEED		TIMG0_REG(0x60)
#define WDTWPROTECT	TIMG0_REG(0x64)
#define WDT_KEY		0x50d83aa1UL
#define WDT_SECONDS	60

static void hw_wdt_start(void)
{
	WDTWPROTECT = WDT_KEY;
	WDTCONFIG0 = 0;				/* off while configuring */
	WDTCONFIG1 = 40000UL << 16;		/* APB/40000: 0.5 ms per tick */
	WDTCONFIG2 = WDT_SECONDS * 2000UL;
	WDTFEED = 1;
	WDTCONFIG0 = (1UL << 31)		/* enabled */
		   | (3UL << 29)		/* stage 0 action: reset the system */
		   | (7UL << 18) | (7UL << 15);	/* 3.2 us CPU/system reset pulses */
	WDTWPROTECT = 0;
}

static void hw_wdt_feed(void)
{
#ifdef TEST_NOFEED
	/* QEMU check: stop feeding after 30 s, so the watchdog must fire */
	static int n;

	if (++n > 6)
		return;
#endif
	WDTWPROTECT = WDT_KEY;
	WDTFEED = 1;
	WDTWPROTECT = 0;
}

static long init_switches(void)
{
	char buf[1600];

	if (slurp("/proc/1/status", buf, sizeof(buf)) < 0)
		return -1;
	return status_field(buf, "voluntary_ctxt_switches");
}

/*
 * Interrupt counters from /proc/interrupts, so a freeze can be explained
 * afterwards: how many interrupts of each kind came in while it lasted.
 */
#define MAX_IRQ_LINES 24
struct irqline {
	char label[8];
	unsigned long count;
	char desc[48];
};
static struct irqline irq_prev[MAX_IRQ_LINES], irq_now[MAX_IRQ_LINES];
static int nprev, nnow;

static int read_irqs(struct irqline *t)
{
	char buf[1600], *l, *save = NULL;
	int n = 0;

	if (slurp("/proc/interrupts", buf, sizeof(buf)) < 0)
		return 0;
	for (l = strtok_r(buf, "\n", &save); l && n < MAX_IRQ_LINES;
	     l = strtok_r(NULL, "\n", &save)) {
		char *c = strchr(l, ':'), *p = l, *e;

		if (!c)
			continue;	/* the "CPU0" header */
		*c = 0;
		while (*p == ' ')
			++p;
		t[n].count = strtoul(c + 1, &e, 10);
		if (!*p || e == c + 1)
			continue;
		while (*e == ' ')
			++e;
		snprintf(t[n].label, sizeof(t[n].label), "%s", p);
		snprintf(t[n].desc, sizeof(t[n].desc), "%s", e);
		++n;
	}
	return n;
}

static void say_irq_deltas(void)
{
	int i, j;

	say("    interrupts since the previous check (irq: how many, source):\r\n");
	for (i = 0; i < nnow; ++i) {
		unsigned long before = 0;

		for (j = 0; j < nprev; ++j)
			if (!strcmp(irq_prev[j].label, irq_now[i].label)) {
				before = irq_prev[j].count;
				break;
			}
		say("      ");
		say(irq_now[i].label);
		say(": ");
		say_num(irq_now[i].count - before);
		say("   ");
		say(irq_now[i].desc);
		say("\r\n");
	}
}

/* the "cpu" line of /proc/stat: user nice system idle iowait irq softirq */
static unsigned long cpu_prev[7], cpu_now[7];

static void read_cpu(unsigned long *v)
{
	char buf[256], *p;
	int i;

	memset(v, 0, 7 * sizeof(*v));
	if (slurp("/proc/stat", buf, sizeof(buf)) < 0 || strncmp(buf, "cpu ", 4))
		return;
	p = buf + 4;
	for (i = 0; i < 7; ++i)
		v[i] = strtoul(p, &p, 10);
}

static void say_cpu_deltas(void)
{
	static const char *const name[7] = { "user", "nice", "system", "idle",
					     "iowait", "irq", "softirq" };
	int i;

	say("    timer ticks since the previous check (100 per second):");
	for (i = 0; i < 7; ++i) {
		say(" ");
		say(name[i]);
		say("=");
		say_num(cpu_now[i] - cpu_prev[i]);
	}
	say("\r\n");
}

static long seconds_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

/*
 * Every 5 s: feed the hardware watchdog, then
 *  - if this check came late (the watcher couldn't run either, so the whole
 *    board was stuck), say how late and which interrupts came in meanwhile;
 *  - if init hasn't slept or woken since the last check, report every user
 *    process (every 5 s for the first 15 s, then once a minute).
 */
static void __attribute__((noreturn)) watcher(void)
{
	long last = init_switches(), now, t_prev, gap;
	unsigned stalled = 0;
	int checks = 0;

	hw_wdt_start();
	say("[watch] started, checking init every 5 s; hardware watchdog armed: "
	    "resets the chip if everything freezes for 60 s\r\n");
	nprev = read_irqs(irq_prev);
	read_cpu(cpu_prev);
	t_prev = seconds_now();
	for (;;) {
		sleep(5);
		hw_wdt_feed();
#ifdef TEST_LATE
		/* QEMU check: once, act as if the watcher was starved for 12 s */
		if (++checks == 3) {
			long t = seconds_now();

			while (seconds_now() - t < 12)
				;
		}
#endif
		gap = seconds_now() - t_prev;
		nnow = read_irqs(irq_now);
		read_cpu(cpu_now);
		if (gap >= 8) {
			say("\r\n[watch] the watcher was stuck too: this check came ");
			say_num(gap);
			say(" s after the previous one instead of 5 s\r\n");
			say_irq_deltas();
			say_cpu_deltas();
		}
		now = init_switches();
		if (now != last) {
			if (stalled)
				say("[watch] init is moving again\r\n");
			last = now;
			stalled = 0;
		} else {
			++stalled;
			if (stalled <= 3 || stalled % 12 == 0) {
				report_all(5 * stalled);
				if (gap < 8) {
					say_irq_deltas();
					say_cpu_deltas();
				}
				hw_wdt_feed();
			}
		}
		memcpy(irq_prev, irq_now, sizeof(irq_prev));
		memcpy(cpu_prev, cpu_now, sizeof(cpu_prev));
		nprev = nnow;
		t_prev = seconds_now();
		(void)checks;
	}
}

static int child(void)
{
	/* a little of the same work, then exit, like a short command */
	int bad;

	say("c");
	bad = phase_strings(3) | phase_rodata() | phase_qsort(5);
	say("e");
	return bad;
}

int main(int argc, char **argv)
{
	unsigned round = 0;

	if (argc > 1 && !strcmp(argv[1], "child"))
		return child();
	if (argc > 1 && !strcmp(argv[1], "watch"))
		watcher();

	mkdir("/proc", 0555);
	mount("proc", "/proc", "proc", 0, NULL);
	say("\r\nwtest: init without BusyBox, phases s r q d p m x\r\n");
	if (vfork() == 0) {
		execve("/sbin/wtest", watch_argv, NULL);
		_exit(127);
	}

	for (;;) {
		int bad = 0;

		++round;
		say("[round ");
		say_num(round);
		say("] ");
		say("s"); bad |= phase_strings(round) << 0;
		say("r"); bad |= phase_rodata() << 1;
		say("q"); bad |= phase_qsort(round) << 2;
		say("d"); bad |= phase_dev() << 3;
		say("p"); bad |= phase_proc() << 4;
		say("m"); bad |= phase_mount() << 5;
		say("x"); bad |= phase_exec() << 6;
		if (bad) {
			say(" FAILED mask=");
			say_num(bad);
		} else {
			say(" ok");
		}
		say("\r\n");
	}
}
