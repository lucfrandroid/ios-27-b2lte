/*
 * drivers/board/s10_sleep.h on a computer: what is written as a core goes and comes back, against Samsung's table
 * (flexpmu_cal_cpu_exynos9820.h, core03 and core20), with the other cores' bits left as they were.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static struct { uint32_t address, value; } wrote[16];
static unsigned writes, failures;
static uint32_t pend1, pend2, status, enable2;

static uint32_t
s10_sleep_rd(uint32_t address)
{
	return address == 0x15870108 ? pend1 : address == 0x15870208 ? pend2 : address == 0x15870200 ? enable2 :
	       address == 0x15861504 ? status : 0x70;
}

static void
s10_sleep_wr(uint32_t address, uint32_t value)
{
	wrote[writes].address = address;
	wrote[writes++].value = value;
	if (address == 0x15870200) {
		enable2 = value;
	}
}

#include "../drivers/board/s10_sleep.h"

static void
expect(const char *what, unsigned n, const uint32_t (*want)[2])
{
	int ok = writes == n;

	for (unsigned i = 0; ok && i < n; i++) {
		ok = wrote[i].address == want[i][0] && wrote[i].value == want[i][1];
	}
	if (!ok) {
		failures++;
		fprintf(stderr, "FAIL %s:", what);
		for (unsigned i = 0; i < writes; i++) {
			fprintf(stderr, " %08x=%x", wrote[i].address, wrote[i].value);
		}
		fprintf(stderr, "\n");
	}
	writes = 0;
}

#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); } } while (0)

int
main(void)
{
	/* everything pending, core 0 already gone */
	pend1 = pend2 = 0xffffffff;
	enable2 = 1;
	s10_core_off(s10_core_of(3));
	expect("A55 3 off", 5, (const uint32_t[][2]){ { 0x1586086c, 1 }, { 0x15870200, 0x9 }, { 0x1587010c, 0x8 },
	    { 0x1587010c, 0x800 }, { 0x158611c4, 0x78 } });
	s10_core_off(s10_core_of(0x100));
	expect("M4 0 off", 5, (const uint32_t[][2]){ { 0x15860878, 1 }, { 0x15870200, 0x49 }, { 0x1587010c, 0x40 },
	    { 0x1587010c, 0x4000 }, { 0x15861544, 0x78 } });
	s10_core_on(s10_core_of(3));
	expect("A55 3 on", 4, (const uint32_t[][2]){ { 0x1586086c, 0 }, { 0x15870200, 0x41 }, { 0x1587020c, 0x8 },
	    { 0x158611c4, 0x70 } });
	CHECK(s10_core_of(0x101) == 7 && s10_core_of(5) == 5 && s10_core_of(6) == -1 && s10_core_of(0x200) == -1);
	CHECK(!s10_core_powered(6));
	status = 1;
	CHECK(s10_core_powered(6));
	/* syssleep=3: off the cable, and 15 minutes after the last sleep began */
	CHECK(s10_sleep_may(0, 100, 0) && !s10_sleep_may(1, 100, 0) && !s10_sleep_may(-1, 100, 0));
	CHECK(!s10_sleep_may(0, 1000 + 899, 1000) && s10_sleep_may(0, 1000 + 900, 1000) && !s10_sleep_may(1, 5000, 1000));
	fprintf(stderr, "s10_sleep_test: %s\n", failures ? "FAILED" : "ok");
	return failures != 0;
}
