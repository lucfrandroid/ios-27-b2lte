/*
 * The Galaxy S10's modem started once, listened to and switched off (s10_cp.c, s10_cp=3), apart from the kernel so that a
 * host test plays the modem (workbench/s10_cp_start_test.c). The file that includes this one defines first:
 *
 *   uint32_t cp_rd(enum cp_block, uint32_t offset)         void cp_wr(enum cp_block, uint32_t offset, uint32_t value)
 *   uint64_t cp_smc(uint64_t, uint64_t, uint64_t, uint64_t)        void cp_wait_ms(uint32_t)
 *   void cp_say(const char *format, ...)                   bool cp_given_up(void): the watchdog has switched it off
 *
 * The order is Samsung's for this phone: LOS = LineageOS android_kernel_samsung_exynos9820, d6b3f0e, GPL-2.0, read as data,
 * nothing copied; file and function at each step. Its ioctls are called in this order by cbd: hakios-starlte's
 * docs/modem-plan.md 1.4 (the Galaxy S9's). Nothing is ever answered to the modem.
 */
#ifndef HAKIOS_S10_CP_START_H
#define HAKIOS_S10_CP_START_H

#include "s10_cp_calc.h"

#define PMU_CP_CONFIG   0x3000u         /* bit 0: powered. LOS pmucal_cp_exynos9820.h, all four */
#define PMU_CP_STATUS   0x3004u         /* bit 0: it is */
#define PMU_CP_OUT      0x3020u         /* bit 16: dump_pc_no_pg */
#define PMU_CP_IN       0x3024u         /* bit 4: its own start went through */
#define BOX_RAISE       0x1Cu           /* INTGR1. LOS mcu_ipc.c, regs-mcu_ipc.h */
#define BOX_PENDING     0x14u           /* INTSR0: bits 16 and up, what the modem raised */
#define BOX_WORD(n)     (0x80u + 4 * (n))
#define BOX_WORDS       64u             /* MAX_MBOX_NUM */
#define AP_CONFIRMED    (1u << 1)       /* of word 2: the device tree's sbi_ap_status_pos, mask 0xF */
#define SMC_CP          0x82000700u     /* LOS modem_v1.h, SMC_ID; pmucal_cp.h: 3 reads and 4 writes CP_CTRL_S (0) */
#define SMC_SSS_CLOCK   0x82001011u     /* LOS modem_v1.h, SMC_ID_CLK: 0 on, 1 off */
#define CP_CONTINUE     8u              /* LOS link_device_shmem.c, MODE_CP_CHECK_CONTINUE */
#define CP_NOT_FINISHED 0x100u          /* the same, CP_CHECK_SIGN_NOT_FINISH */
#define IPC_BOOT_MAGIC  0x424F4F54u     /* LOS link_device_memory.h, MEM_BOOT_MAGIC */
/*
 * The older rings: heads and tails, those of the commands (8 to 20) then the raw ones. LOS struct shmem_4mb_phys_map WITHOUT
 * CONFIG_MODEM_IF_LEGACY_QOS, which this phone's kernels do not have: the configuration in the Android kernel that was on it
 * says so, and its code has these very numbers.
 */
#define RAW_UP_HEAD     24u
#define RAW_UP_TAIL     28u
#define RAW_DOWN_HEAD   32u
#define RAW_DOWN_TAIL   36u
#define RINGS_END       40u
#define RAW_UP          0x3000u
#define RAW_UP_BYTES    0x1FD000u
#define RAW_DOWN        0x200000u
#define RAW_DOWN_BYTES  0x200000u

enum cp_end { CP_REFUSED, CP_SILENT, CP_BOOTED, CP_MESSAGE, CP_CRASHED, CP_GIVEN_UP };

struct cp_start {
	uint32_t window, boot_size, main_size, state;   /* state: our word for it, cp_our_state() */
	uint32_t message;                               /* its first message, when there is one */
	bool words;                                     /* the boot words follow: it is not listened to before them */
};

/*
 * Word 2, as LOS modem_ctrl_s5000ap.c init_mailbox_regs() and s5000ap_on() fill it, at the device tree's places: active,
 * the phone's revision, slots less one, and the panel (0x10 it is there | the low 4 bits of its first identity byte).
 */
static inline uint32_t
cp_our_state(uint32_t revision, uint32_t slots, uint32_t panel)
{
	return 1u << 5 | (revision & 0xFF) << 6 | ((slots - 1) & 3) << 14 | (0x10 | (panel >> 16 & 0xF)) << 18;
}

/* every step is said, and its line let out, before it is made, and none is made once the watchdog has fired */
#define CP_STEP(...)    do { if (cp_given_up()) { return CP_GIVEN_UP; } cp_say("s10_cp: start: " __VA_ARGS__); \
	cp_wait_ms(50); } while (0)

static bool
cp_wait_for(uint32_t offset, uint32_t mask, uint32_t want, uint32_t ms)
{
	for (; (cp_rd(CP_PMU, offset) & mask) != want; ms--) {
		if (ms == 0) {
			return false;
		}
		cp_wait_ms(1);
	}
	return true;
}

/* LOS modem_ctrl_s5000ap.c s5000ap_off(), pmucal_cp_exynos9820.h cp_reset_assert. True: the PMU says it is off */
static bool
cp_stop(void)
{
	cp_say("s10_cp: stop: the modem woken, then its power off\n");
	cp_wr(CP_BOX, BOX_RAISE, 1u << 1);
	cp_wait_ms(10);
	cp_wr(CP_PMU, PMU_CP_OUT, cp_rd(CP_PMU, PMU_CP_OUT) | 1u << 16);
	cp_wr(CP_PMU, PMU_CP_CONFIG, cp_rd(CP_PMU, PMU_CP_CONFIG) & ~1u);
	return cp_wait_for(PMU_CP_STATUS, 1, 0, 100);
}

/* LOS pmucal_cp.c pmucal_cp_init(), pmucal_smc_write(): only EL3 reads and writes CP_CTRL_S, 16 bits in an answer's top */
static bool
cp_power(void)
{
	uint32_t low = (uint32_t)cp_smc(SMC_CP, 3, 0, 0), high = (uint32_t)cp_smc(SMC_CP, 3, 1, 0), answer;

	if (((low | high) & 0xFFFF) != 0) {
		cp_say("s10_cp: start: CP_CTRL_S not read: %x %x\n", low, high);
		return false;
	}
	answer = (uint32_t)cp_smc(SMC_CP, 4, (high & 0xFFFF0000) | low >> 16 | 1u << 3, 0);
	if ((int32_t)answer > 0) {
		cp_say("s10_cp: start: CP_CTRL_S not written: %x\n", answer);
		return false;
	}
	cp_wr(CP_PMU, PMU_CP_CONFIG, cp_rd(CP_PMU, PMU_CP_CONFIG) | 1);
	if (!cp_wait_for(PMU_CP_STATUS, 1, 1, 20) || !cp_wait_for(PMU_CP_IN, 1u << 4, 1u << 4, 20)) {
		cp_say("s10_cp: start: not powered: status %x in %x\n", cp_rd(CP_PMU, PMU_CP_STATUS), cp_rd(CP_PMU, PMU_CP_IN));
		return false;
	}
	return true;
}

/* waits for a word to say something: word 3's boot state, or word 1's message. Says what else moves, never its contents */
static bool
cp_listen(struct cp_start *s, bool message, uint32_t ms)
{
	uint32_t seen[4] = { 0 };

	for (uint32_t t = 0; t < ms && !cp_given_up(); t += 10, cp_wait_ms(10)) {
		/* the state, what it raised, and how far it wrote in its two boot rings (link_device_memory.h's layout) */
		uint32_t now[4] = { cp_rd(CP_BOX, BOX_WORD(3)), cp_rd(CP_BOX, BOX_PENDING) >> 16, cp_rd(CP_IPC, 16), cp_rd(CP_IPC, RAW_DOWN_HEAD) };

		s->message = cp_rd(CP_BOX, BOX_WORD(1));
		if (memcmp(now, seen, sizeof(now)) != 0) {
			cp_say("s10_cp: %u ms: its state %x (boot state %u), raised %x, rings at %x %x\n", t, now[0], now[0] >> 1 & 0xF, now[1],
			    now[2], now[3]);
			memcpy(seen, now, sizeof(now));
		}
		if ((s->message & 0x80) != 0 || (!message && (now[0] >> 1 & 0xF) != 0)) {
			return true;
		}
	}
	return false;
}

/* LOS link_device_shmem.c shmem_security_request(): the power the first time, then the check. CP_BOOTED: it may run */
static enum cp_end
cp_check(const struct cp_start *s)
{
	uint32_t answer;

	CP_STEP("2, its power on, its processor still held\n");
	if (!cp_power()) {
		return CP_REFUSED;
	}
	CP_STEP("3, EL3 checks the firmware: BOOT %x bytes, MAIN %x\n", s->boot_size, s->main_size);
	answer = (uint32_t)cp_smc(SMC_CP, s->window, s->boot_size, s->main_size);
	for (unsigned i = 0; answer == CP_NOT_FINISHED && i < 0x1000 && !cp_given_up(); i++) {
		answer = (uint32_t)cp_smc(SMC_CP, CP_CONTINUE, 0, 0);
	}
	cp_say("s10_cp: start: EL3 answers %x: %s\n", answer, answer == 0 ? "good" : "refused");
	return answer == 0 ? CP_BOOTED : CP_REFUSED;
}

/* from a modem that is off, its firmware in place, to its first message or the time limit. The caller stops it, always. */
static enum cp_end
cp_start(struct cp_start *s)
{
	enum cp_end checked;

	CP_STEP("1, the crypto block's clock on (secure call)\n");
	(void)cp_smc(SMC_SSS_CLOCK, 0, 0, 0);
	checked = cp_check(s);
	(void)cp_smc(SMC_SSS_CLOCK, 1, 0, 0);
	if (checked != CP_BOOTED) {
		return checked;
	}
	/* whose the boot state of step 6 is: said by its code after step 5, or there before it */
	cp_say("s10_cp: start: before the mailbox is cleared: words %x %x %x %x, AP2CP_CFG %x\n", cp_rd(CP_BOX, BOX_WORD(0)),
	    cp_rd(CP_BOX, BOX_WORD(1)), cp_rd(CP_BOX, BOX_WORD(2)), cp_rd(CP_BOX, BOX_WORD(3)), cp_rd(CP_CFG, 0));
	/* LOS modem_ctrl_s5000ap.c s5000ap_on() */
	CP_STEP("4, the mailbox cleared, our state %x\n", s->state);
	for (unsigned i = 0; i < BOX_WORDS; i++) {
		cp_wr(CP_BOX, BOX_WORD(i), 0);
	}
	cp_wr(CP_BOX, BOX_WORD(2), s->state);
	CP_STEP("5, AP2CP_CFG: its processor runs from here\n");
	cp_say("s10_cp: start: right before it runs: its state %x\n", cp_rd(CP_BOX, BOX_WORD(3)));
	cp_wr(CP_CFG, 0, 1);
	if (cp_rd(CP_CFG, 0) != 1) {
		cp_say("s10_cp: start: AP2CP_CFG does not stay\n");
		return CP_REFUSED;
	}
	/* s5000ap_boot_on(): 100 looks, 10 to 20 ms apart */
	CP_STEP("6, waiting for its boot state, 2 s at most\n");
	if (!cp_listen(s, false, 2000)) {
		return cp_given_up() ? CP_GIVEN_UP : CP_SILENT;
	}
	if ((s->message & 0x80) == 0) {
		/*
		 * link_device_shmem.c shmem_start_download(): the rings empty, the word BOOT. Then modem_ctrl_s5000ap.c
		 * s5000ap_modem_boot_confirm(), of the same ioctl: status 1. The modem's boot code waits for that status, looks at the
		 * word once, and only then at its ring: the word must be there first
		 */
		CP_STEP("7, BOOT in the shared memory, then our status 1; its first message, 5 s at most\n");
		for (uint32_t at = 8; at < RINGS_END; at += 4) {
			cp_wr(CP_IPC, at, 0);
		}
		cp_wr(CP_IPC, 0, IPC_BOOT_MAGIC);
		if (cp_rd(CP_IPC, 0) != IPC_BOOT_MAGIC) {
			cp_say("s10_cp: start: BOOT does not stay in the shared memory\n");
			return CP_REFUSED;
		}
		cp_wr(CP_BOX, BOX_WORD(2), s->state | AP_CONFIRMED);
		if (s->words) {
			return CP_BOOTED;
		}
		if (!cp_listen(s, true, 5000)) {
			return cp_given_up() ? CP_GIVEN_UP : CP_BOOTED;
		}
	}
	cp_say("s10_cp: its first message: %x (%s)\n", s->message, cp_message_name(s->message));
	return (s->message & 0xFF) == 0xC7 || (s->message & 0xFF) == 0xC9 ? CP_CRASHED : CP_MESSAGE;
}

static inline const char *
cp_end_name(enum cp_end end)
{
	static const char *const name[] = { "refused, its processor did not run", "SILENT: no boot state",
		"its boot code runs, no message", "a message came", "it says that it CRASHED", "stopped by the watchdog" };

	return name[end];
}

#endif /* HAKIOS_S10_CP_START_H */
