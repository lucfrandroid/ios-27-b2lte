/*
 * The Galaxy S10's (beyond1lte) part of the system's sleep (arch/arm64/kernel/psci_smp.c): what Samsung's kernel tells the
 * power manager as a core goes and comes back (s10_sleep.h), whether a core is powered, and the power button.
 *
 * Boot-args: syssleep=1, the system sleeps when powerd asks; syssleep=2, only when asked here; syssleep=3, here and when
 * powerd asks, but then only off the cable and 15 minutes after the last sleep (s10_sleep_may(); needs s10_battery=).
 * Without it nothing is mapped, read or written.
 *
 *   sysctl kern.hakios.sleep=N   (root, and the USB console) the system sleeps in a second, and wakes after N seconds
 *                                (1 to 3600) or at the power button. Reads: the sleeps since the system booted.
 */
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include "../../../osfmk/arm64/psci_smp.h"        /* not an exported header */
#include "kernel.h"
#include "board.h"
#include "log.h"
#include "time.h"

static uint32_t s10_sleep_rd(uint32_t address);
static void s10_sleep_wr(uint32_t address, uint32_t value);
#include "s10_sleep.h"

SYSCTL_DECL(_kern_hakios);                      /* battery.c */
extern bool hakios_sec_keys_power_down(void);   /* sec_keys.c */
extern bool hakios_sleep_asked;                 /* iokit/Kernel/GenericARMPE.cpp, for the root domain */
extern bool hakios_sleep_allowed;               /* ... powerd's requests are taken, with syssleep=3; false after each sleep */
extern long hakios_sleep_began, hakios_seconds(void);   /* ... the last sleep, by its clock, which goes on in the sleep */
extern void hakios_sleep_reconsider(void);      /* ... the root domain looks again at what kept it awake */
extern bool (*hakios_sleep_key)(void);          /* ufs.c: the power button, while it writes the volume before a sleep */
extern int hakios_system_sleep(void);           /* ... which it asks for the sleep; 0 or an IOReturn */

static volatile uint8_t *pmu, *intr;

static volatile uint32_t *
s10_sleep_at(uint32_t address)
{
	return (volatile uint32_t *)(address >= S10_INTR ? intr + (address - S10_INTR) : pmu + (address - S10_PMU));
}

static uint32_t
s10_sleep_rd(uint32_t address)
{
	return *s10_sleep_at(address);
}

static void
s10_sleep_wr(uint32_t address, uint32_t value)
{
	*s10_sleep_at(address) = value;
	__asm__ volatile ("dsb sy" ::: "memory");
}

static void
core_off(uint32_t psci_id)
{
	int n = s10_core_of(psci_id);

	if (n >= 0) {
		s10_core_off(n);
	}
}

static void
core_on(uint32_t psci_id)
{
	int n = s10_core_of(psci_id);

	if (n >= 0) {
		s10_core_on(n);
	}
}

static bool
core_powered(uint32_t psci_id)
{
	int n = s10_core_of(psci_id);

	return n < 0 || s10_core_powered(n);
}

static const struct psci_sleep_board s10_sleep_board = {
	.core_off = core_off, .core_on = core_on, .core_powered = core_powered, .power_key = hakios_sec_keys_power_down,
};

static uint32_t sleep_level;            /* syssleep= */

/* The battery's thread, every 15 s: a cable is in (1), is not (0), or it cannot say (-1). */
void hakios_s10_sleep_look(int cable);
void
hakios_s10_sleep_look(int cable)
{
	static int said = -1;
	bool may;

	if (sleep_level != 3) {
		return;
	}
	may = s10_sleep_may(cable, hakios_seconds(), hakios_sleep_began);
	if (may != said) {
		said = may;
		hakios_say("s10_sleep: iOS %s\n", may ? "may sleep by itself" : cable == 0 ? "stays awake: the last sleep is too recent" :
		    cable > 0 ? "stays awake: a cable is in" : "stays awake: the charger does not answer");
	}
	if (may && !hakios_sleep_allowed) {
		hakios_sleep_allowed = true;
		hakios_sleep_reconsider();      /* (a request refused before is not made again by itself) */
	}
	hakios_sleep_allowed = may;
}

static bool sleep_busy;

static void
sleep_thread(void *arg, __unused wait_result_t wr)
{
	uint32_t before = psci_sleep_count;
	int answer;

	sleep_ms(1000);         /* the console's answer goes out first */
	psci_sleep_test_s = (uint32_t)(uintptr_t)arg;
	hakios_sleep_asked = true;
	answer = hakios_system_sleep();
	/* (GenericARMPE::sleepKernel() takes it back once the system has slept, or has given it up) */
	for (int i = 0; i < 1200 && answer == 0 && hakios_sleep_asked; i++) {
		sleep_ms(100);
	}
	if (psci_sleep_count == before) {
		hakios_say("s10_sleep: the system did not sleep (0x%x, %s): not asked any more\n", answer,
		    hakios_sleep_asked ? "two minutes have gone" : "given up");
	}
	hakios_sleep_asked = false;
	psci_sleep_test_s = 0;
	sleep_busy = false;
}

static int
sleep_sysctl SYSCTL_HANDLER_ARGS
{
	int value = (int)psci_sleep_count, changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	thread_t thread;

	if (error != 0 || !changed) {
		return error;
	}
	if (value < 1 || value > 3600) {
		return EINVAL;
	}
	if (pmu == NULL) {
		return ENOTSUP;         /* no syssleep= */
	}
	if (__sync_lock_test_and_set(&sleep_busy, true)) {
		return EBUSY;
	}
	if (kernel_thread_start(sleep_thread, (void *)(uintptr_t)value, &thread) != KERN_SUCCESS) {
		sleep_busy = false;
		return ENOMEM;
	}
	thread_deallocate(thread);
	return 0;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, sleep, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_KERN, 0, 0, sleep_sysctl, "I",
    "N: the system sleeps now, N seconds at most (boot-arg syssleep=); reads how many times it has slept");

void hakios_s10_sleep_init(void);
void
hakios_s10_sleep_init(void)
{
	const struct hakios_board *b = hakios_board();
	uint32_t on = 0, powered = 0;

	if (!PE_parse_boot_argn("syssleep", &on, sizeof(on)) || on == 0 || on > 3 || b == NULL || b->name == NULL ||
	    (strcmp(b->name, "beyond1lte") != 0 && strcmp(b->name, "beyond2lte") != 0)) {
		return;
	}
	intr = (volatile uint8_t *)ml_io_map(S10_INTR, S10_INTR_SIZE);
	pmu = (volatile uint8_t *)ml_io_map(S10_PMU, S10_PMU_SIZE);
	for (int n = 0; n < S10_CORES; n++) {
		powered |= (uint32_t)s10_core_powered(n) << n;
	}
	psci_sleep_board = &s10_sleep_board;
	hakios_sleep_key = hakios_sec_keys_power_down;
	sleep_level = on;
	hakios_say("s10_sleep: syssleep=%u: %s; cores powered 0x%02x, requests 0x%08x\n", on,
	    on == 2 ? "only sysctl kern.hakios.sleep=N" : on == 3 ? "when powerd asks, off the cable, 15 minutes apart" :
	    "when powerd asks", powered, s10_sleep_rd(S10_GRP2_ENABLE));
}
