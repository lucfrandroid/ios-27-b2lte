/* The Galaxy S10 modem's first start (drivers/board/s10_cp_start.h) against a modem that is played here. */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include "../drivers/board/s10_cp_calc.h"

enum cp_block { CP_PMU, CP_BOX, CP_CFG, CP_IPC };

/* how this one behaves; times in ms after its processor runs, 0: never */
static struct play {
	uint32_t answer, not_finished, boot_after, message_after, message, watchdog_at;
	bool no_power, locked, stays_on;
} play;
static uint32_t now, ran_at, regs[4][0x1000], ctrl_s, continues, clocks, raised;
static bool stopped;
static char last[200];

static uint32_t
cp_rd(enum cp_block b, uint32_t offset)
{
	bool runs = regs[CP_CFG][0] == 1 && (regs[CP_PMU][0xC00] & 1) != 0;

	if (b == CP_BOX && runs && offset == 0x8C) {
		return play.boot_after != 0 && now - ran_at >= play.boot_after ? 1u << 1 : 0;
	}
	if (b == CP_BOX && runs && offset == 0x84) {
		return play.message_after != 0 && now - ran_at >= play.message_after ? play.message : 0;
	}
	return regs[b][offset / 4];
}

static void
cp_wr(enum cp_block b, uint32_t offset, uint32_t value)
{
	/* what a first start may touch, and no more: nothing is said to the modem in word 0 */
	assert(b != CP_PMU || offset == 0x3000 || offset == 0x3020);
	assert(b != CP_BOX || offset == 0x1C || (offset >= 0x80 && offset < 0x180));
	assert(b != CP_BOX || offset != 0x80 || value == 0);
	/* status 1 in our word: the modem looks for BOOT once, right then */
	assert(b != CP_BOX || offset != 0x88 || (value & 0x1E) == 0 || ((value & 0x1E) == 2 && regs[CP_IPC][0] == 0x424F4F54 &&
	    value == (regs[CP_BOX][0x88 / 4] | 2) && regs[CP_IPC][6] == 0));
	assert(b != CP_CFG || (offset == 0 && value == 1 && ctrl_s == 0x12348008 && play.answer == 0));
	assert(b != CP_IPC || (offset < 40 && offset != 4));
	if (b == CP_BOX && offset == 0x1C) {
		raised |= value;
		return;
	}
	if (b == CP_CFG && play.locked) {
		return;
	}
	regs[b][offset / 4] = value;
	if (b == CP_CFG) {
		ran_at = now;
	}
	if (b == CP_PMU && offset == 0x3000 && !play.no_power && ((value & 1) != 0 || !play.stays_on)) {
		regs[CP_PMU][0x3004 / 4] = value & 1;
		regs[CP_PMU][0x3024 / 4] = 0xC | (value & 1) << 4;
	}
}

static uint64_t
cp_smc(uint64_t function, uint64_t a, uint64_t b, uint64_t c)
{
	if (function == 0x82001011) {
		clocks += a == 0 ? 1 : -1u;
		return 0;
	}
	assert(function == 0x82000700);
	switch (a) {
	case 3:
		assert(c == 0);
		return b == 0 ? ctrl_s << 16 : ctrl_s & 0xFFFF0000;
	case 4:
		assert(c == 0);
		ctrl_s = (uint32_t)b;
		return 0;
	case 8:
		return ++continues < play.not_finished ? 0x100 : play.answer;
	default:
		assert(a == 0xF0000000 && b == 0x1FF0 && c == 0x262D250 && (regs[CP_PMU][0xC01] & 1) != 0 && clocks == 1);
		return play.not_finished != 0 ? 0x100 : play.answer;
	}
}

static bool cp_stop(void);

static bool
cp_given_up(void)
{
	if (play.watchdog_at != 0 && now >= play.watchdog_at && !stopped) {
		stopped = true;
		(void)cp_stop();
	}
	return stopped;
}

static void
cp_wait_ms(uint32_t ms)
{
	now += ms;
}

static void __attribute__((format(printf, 1, 2)))
cp_say(const char *format, ...)
{
	va_list list;

	va_start(list, format);
	vsnprintf(last, sizeof(last), format, list);
	va_end(list);
}

#include "../drivers/board/s10_cp_start.h"

/* runs one, always stops it as the driver does, and says whether the PMU has it off */
static enum cp_end
run(struct play p, bool off)
{
	struct cp_start s = { .window = 0xF0000000, .boot_size = 0x1FF0, .main_size = 0x262D250, .state = cp_our_state(26, 1, 0xA10013) };
	enum cp_end end;

	play = p;
	memset(regs, 0, sizeof(regs));
	now = 1;
	ran_at = continues = clocks = raised = 0;
	stopped = false;
	ctrl_s = 0x12348000;
	end = cp_start(&s);
	assert(clocks == 0 && now < 8000);
	assert((end == CP_GIVEN_UP ? (regs[CP_PMU][0xC01] & 1) == 0 : cp_stop()) == off);
	assert((regs[CP_PMU][0xC00] & 1) == 0 && raised == 1u << 1);
	return end;
}

int
main(void)
{
	assert(cp_our_state(26, 1, 0xA10013) == (0x20u | 26u << 6 | 0x11u << 18) && (cp_our_state(0, 2, 0) >> 14 & 3) == 1);

	assert(run((struct play){ .boot_after = 300, .message_after = 1000, .message = 0xC1 }, true) == CP_MESSAGE);
	assert(strstr(last, "stop") != NULL && regs[CP_IPC][0] == 0x424F4F54 && (regs[CP_BOX][0x88 / 4] & 0x1E) == 2);
	assert(run((struct play){ .not_finished = 50, .boot_after = 300, .message_after = 1000, .message = 0xC1 }, true) == CP_MESSAGE);
	/* silence: none at all, or after its boot code */
	assert(run((struct play){ 0 }, true) == CP_SILENT && regs[CP_IPC][0] == 0 && (regs[CP_BOX][0x88 / 4] & 0x1E) == 0);
	assert(run((struct play){ .boot_after = 100 }, true) == CP_BOOTED);
	/* wrong answers: a word that is no message, a message nobody knows */
	assert(run((struct play){ .boot_after = 100, .message_after = 200, .message = 0x41 }, true) == CP_BOOTED);
	assert(run((struct play){ .boot_after = 100, .message_after = 200, .message = 0xFF }, true) == CP_MESSAGE);
	/* it crashes, before its boot state too */
	assert(run((struct play){ .boot_after = 100, .message_after = 200, .message = 0xC9 }, true) == CP_CRASHED);
	assert(run((struct play){ .message_after = 200, .message = 0xC7 }, true) == CP_CRASHED);
	/* refused: its processor never runs */
	assert(run((struct play){ .answer = 5 }, true) == CP_REFUSED && regs[CP_CFG][0] == 0);
	assert(run((struct play){ .not_finished = 0x2000 }, true) == CP_REFUSED && continues == 0x1000 && regs[CP_CFG][0] == 0);
	assert(run((struct play){ .no_power = true }, true) == CP_REFUSED && regs[CP_CFG][0] == 0);
	assert(run((struct play){ .locked = true }, true) == CP_REFUSED);
	/* it does not go off; the watchdog fires while it is listened to, and nothing is started after */
	assert(run((struct play){ .boot_after = 100, .stays_on = true }, false) == CP_BOOTED);
	assert(run((struct play){ .boot_after = 100, .watchdog_at = 1000 }, true) == CP_GIVEN_UP);
	assert(run((struct play){ .watchdog_at = 50 }, true) == CP_GIVEN_UP);
	puts("s10_cp_start_test: a message, silence, wrong answers, a crash, refusals, no way off, the watchdog: good");
	return 0;
}
