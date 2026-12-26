/*
 * arch/arm64/kernel/samsung_log.h on a computer: S-Boot and Linux played after a panic, and whether the kernel's ring is
 * whole in what Linux keeps as /proc/last_kmsg. With a file (a dump of the 2 MB, "sec_log.bin") the area starts as that.
 */
#include <stdio.h>
#include <string.h>

#include "../arch/arm64/kernel/samsung_log.h"

#define RING_AT         0x100800u       /* loader_return.c: RAMLOG_AT, RAMLOG_ROOM */
#define RING_ROOM       0xff000u
#define SBOOT_WRITES    0xb041u         /* boot-hw64's restart */

static union { uint8_t b[SAMSUNG_LOG_SIZE]; uint64_t q[SAMSUNG_LOG_SIZE / 8]; } area;
static uint8_t kept[SAMSUNG_LOG_SIZE];
static uint32_t word;
static unsigned failures;

static void
write_log(uint32_t n)
{
	uint32_t at = word - SAMSUNG_LOG_AT;

	while (n--) {
		if (at >= SAMSUNG_LOG_SIZE) {
			at = 0;
		}
		area.b[at++] = 's';
	}
	word = SAMSUNG_LOG_AT + at;
}

/* sec_debug_save_last_kmsg(): how much it keeps */
static uint32_t
last_kmsg(void)
{
	uint32_t at = word - SAMSUNG_LOG_AT;

	if (area.q[SAMSUNG_LOG_FULL_AT / 8] != SAMSUNG_LOG_FULL) {
		memcpy(kept, area.b, at);
		return at;
	}
	memcpy(kept, area.b + at, SAMSUNG_LOG_SIZE - at);
	memcpy(kept + SAMSUNG_LOG_SIZE - at, area.b, at);
	return SAMSUNG_LOG_SIZE;
}

static bool
ring_kept(void)
{
	uint32_t n = last_kmsg(), run = 0;

	for (uint32_t i = 0; i < n; i++) {
		run = kept[i] == 'k' ? run + 1 : 0;
		if (run == RING_ROOM) {
			return true;
		}
	}
	return false;
}

static void
check(bool ok, const char *what)
{
	printf("%s: %s\n", ok ? "ok" : "FAILED", what);
	failures += !ok;
}

static bool
run(uint32_t position, bool rewind)
{
	uint32_t was = 0;

	word = position;
	if (rewind && !samsung_log_rewind(&word, &area.q[SAMSUNG_LOG_FULL_AT / 8], &was)) {
		return false;
	}
	memset(area.b + RING_AT, 'k', RING_ROOM);
	write_log(SBOOT_WRITES);
	return ring_kept();
}

int
main(int argc, char **argv)
{
	uint32_t was, bad[] = { 0, SAMSUNG_LOG_AT - 1, SAMSUNG_LOG_AT + SAMSUNG_LOG_SIZE + 1, 0xffffffffu };
	bool all = true;

	if (argc > 1) {
		FILE *f = fopen(argv[1], "rb");

		check(f != NULL && fread(area.b, 1, sizeof(area.b), f) == sizeof(area.b), "the dump is read");
		area.q[SAMSUNG_LOG_FULL_AT / 8] = 0;    /* (as it was before that restart: its last_kmsg was cut at the word) */
	}
	check(!run(SAMSUNG_LOG_AT + 0x1489e0, false), "as boot-hw64 was, the ring is not whole");
	for (uint32_t at = 0; at <= SAMSUNG_LOG_SIZE; at += 0x1000) {
		area.q[SAMSUNG_LOG_FULL_AT / 8] = 0;
		all = all && run(SAMSUNG_LOG_AT + at, true);
	}
	check(all, "rewound, it is whole wherever the position was");
	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		uint64_t full = 7;

		word = bad[i];
		check(!samsung_log_rewind(&word, &full, &was) && word == bad[i] && full == 7 && was == bad[i], "no position: nothing written");
	}
	return failures != 0;
}
