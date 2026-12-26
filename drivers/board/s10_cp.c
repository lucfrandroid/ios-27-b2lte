/*
 * The Galaxy S10's modem (Samsung calls it the CP: a Shannon 5000 on the Exynos 9820's own die), two steps before
 * its start, which is not here. Boot-arg s10_cp=N:
 *
 *   0 (default)  nothing read
 *   1            on sysctl kern.hakios.cp=1, in the log: is the modem on (the PMU), what its mailbox says, does its
 *                memory meet any of ours, the RADIO partition's table and whether each section is whole (CRC); then,
 *                last because EL3 could refuse it, whether what S-Boot left in the modem's memory is still that firmware
 *   2            also, on kern.hakios.cp=2: the modem's program (MAIN) and its voice part (VSS) copied from RADIO to where
 *                they run in its memory, and read back by CRC. Only with the modem off, that memory apart from ours and
 *                still, and both sections good in RADIO. EL3 may refuse the first write and restart the phone; a restart
 *                undoes all of it
 *
 * No register is written, no partition, no secure call made. The modem is not started. RADIO is only read; EFS, SEC_EFS and
 * CPEFS are not opened. Nothing that names the phone or its owner (IMEI, IMSI, ICCID) is in what is read here.
 *
 * Facts from Samsung's modem_v1, mcu_ipc and cal-if (LineageOS android_kernel_samsung_exynos9820, GPL-2.0: read as data,
 * nothing copied) and from the phone's own device tree. The way on: Documentation/s10-modem-plan.md.
 */
#include <kern/kalloc.h>
#include <kern/thread.h>
#include <libkern/crc.h>
#include <libkern/libkern.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include "kernel.h"
#include "board.h"
#include "log.h"
#include "s10_cp_calc.h"
#include "s10_i2c.h"
#include "time.h"

extern void hakios_s10_cp_init(void);
extern unsigned long gPhysBase, gPhysSize;     /* osfmk/arm64/arm_vm_init.c: the memory this kernel manages */

#define PMU_PA          0x15860000ull
#define CP_CONFIG       0x3000u         /* bit 0: powered */
#define CP_STATUS       0x3004u         /* bit 0: it is */
#define CP_IN           0x3024u         /* bit 4: its own start went through (0x3014, CP_CTRL_S, only EL3 may read) */
#define MAILBOX_PA      0x15920000ull
#define MAILBOX_SHARED  0x80u
#define WINDOW_PA       0xF0000000ull   /* the device tree's modem_if */
#define WINDOW_BYTES    0xB900000u
#define FIRMWARE_BYTES  0x8000000u      /* of it, the modem's own memory (0x7800000) and VSS: what is loaded goes there */
#define CHUNK           (1u << 20)

/* all of it is mapped once: the mapping cannot be undone */
static uint8_t *
window_map(void)
{
	static uint8_t *window;

	if (window == NULL) {
		window = (uint8_t *)ml_io_map_wcomb(WINDOW_PA, FIRMWARE_BYTES);
	}
	return window;
}

/* true: the modem is seen to be off */
static bool
look_registers(void)
{
	volatile uint8_t *pmu = (volatile uint8_t *)ml_io_map(PMU_PA, 0x4000);
	volatile uint8_t *box = (volatile uint8_t *)ml_io_map(MAILBOX_PA, 0x1000);
	uint32_t word[10];

	if (pmu == NULL || box == NULL) {
		hakios_say("s10_cp: the PMU or the mailbox is not mapped\n");
		return false;
	}
	hakios_say("s10_cp: PMU: configuration %x status %x in %x: the modem is %s\n", s10_rd(pmu, CP_CONFIG), s10_rd(pmu, CP_STATUS),
	    s10_rd(pmu, CP_IN), (s10_rd(pmu, CP_STATUS) & 1) != 0 ? "powered" : "off");
	for (unsigned i = 0; i < 10; i++) {
		word[i] = s10_rd(box, MAILBOX_SHARED + 4 * i);
	}
	hakios_say("s10_cp: mailbox: to the modem %x (%s), from it %x (%s); state ours %x, its %x (boot state %u, LTE %u); "
	    "speeds asked %x %x %x; time %x\n", word[0], cp_message_name(word[0]), word[1], cp_message_name(word[1]), word[2], word[3],
	    word[3] >> 1 & 0xF, word[3] >> 5 & 1, word[5], word[6], word[7], word[9]);
	hakios_say("s10_cp: mailbox: interrupts masked %x pending %x here, masked %x pending %x there\n", s10_rd(box, 0x10), s10_rd(box, 0x14),
	    s10_rd(box, 0x24), s10_rd(box, 0x28));
	return ((s10_rd(pmu, CP_CONFIG) | s10_rd(pmu, CP_STATUS)) & 1) == 0;
}

static bool
apart(const char *what, uint64_t pa, uint64_t bytes)
{
	bool meets = cp_ranges_meet(WINDOW_PA, WINDOW_BYTES, pa, bytes);

	hakios_say("s10_cp: %s: %llx, %llx bytes: %s\n", what, pa, bytes, meets ? "IN THE MODEM'S MEMORY" : "apart");
	return !meets;
}

/* what this kernel knows of its own memory; what UEFI may have put there shows as a changed firmware in look_window() */
static bool
look_ranges(void)
{
	uint64_t lowdma = 0, lowdma_mb = 0, page = 0, ramlog = 0;
	bool free;

	(void)PE_parse_boot_argn("lowdma", &lowdma, sizeof(lowdma));
	(void)PE_parse_boot_argn("lowdma_mb", &lowdma_mb, sizeof(lowdma_mb));
	(void)PE_parse_boot_argn("ufs_shared_pa", &page, sizeof(page));
	(void)PE_parse_boot_argn("ramlog", &ramlog, sizeof(ramlog));
	free = apart("the kernel's memory", gPhysBase, gPhysSize);
	free &= apart("the drivers' low memory", lowdma, lowdma_mb << 20);
	free &= apart("the loader's storage page", page, page != 0 ? PAGE_SIZE : 0);
	free &= apart("the log kept in RAM", ramlog, ramlog != 0 ? 0x200000 : 0);
	free &= apart("the screen", 0xCA000000, 1440 * 3040 * 4);       /* device/samsung/beyond1lte/board.mk, this and the next */
	free &= apart("the loader's payload", 0x8E000000, 0x8000000);
	hakios_say("s10_cp: the modem's memory %llx, %x bytes, is %s\n", WINDOW_PA, WINDOW_BYTES, free ? "free of these" : "NOT FREE");
	return free;
}

/* the RADIO partition's table and sections; the table's entries, 0 without one. *good: bit i, entry i has its CRC */
static unsigned
look_radio(uint8_t *buffer, struct cp_toc_entry entry[CP_TOC_ENTRIES], uint32_t *good)
{
	uint64_t partition = 0;
	int error = hakios_ufs_read_partition("radio", 0, buffer, CP_TOC_BYTES, &partition);
	unsigned n = error == 0 ? cp_toc_read(buffer, entry) : 0;

	hakios_say("s10_cp: RADIO: error %d, %llu bytes, %u entries\n", error, partition, n);
	for (unsigned i = 0; i < n; i++) {
		const struct cp_toc_entry *e = &entry[i];
		enum cp_place place = cp_toc_place(e, partition);
		const char *state = place == CP_ELSEWHERE ? "not in this partition" : place == CP_BAD ? "OUTSIDE THE PARTITION" : "no CRC";
		uint32_t crc = 0;

		for (uint32_t at = 0; place == CP_IN_PARTITION && e->crc != 0 && at < e->size; at += CHUNK) {
			uint32_t bytes = MIN(CHUNK, e->size - at);

			error = hakios_ufs_read_partition("radio", (uint64_t)e->offset + at, buffer, bytes, NULL);
			if (error != 0) {
				state = "NOT READ";
				break;
			}
			crc = crc32(crc, buffer, bytes);
			state = crc == e->crc ? "CRC good" : "CRC BAD";
			if (at + bytes == e->size && crc == e->crc) {
				*good |= 1u << i;
			}
		}
		hakios_say("s10_cp: RADIO: %-11s at %8x, %8x bytes, for %8x, crc %08x, number %u: %s\n", e->name, e->offset, e->size,
		    e->load, e->crc, e->id, state);
	}
	return n;
}

static uint32_t
window_crc(const uint8_t *window, uint64_t at, uint32_t size, uint8_t *buffer)
{
	uint32_t crc = 0;

	for (uint32_t done = 0; done < size; done += CHUNK) {
		uint32_t bytes = MIN(CHUNK, size - done);

		memcpy(buffer, window + at + done, bytes);
		crc = crc32(crc, buffer, bytes);
	}
	return crc;
}

/* S-Boot copies the firmware there: a section that still has its CRC says that nobody wrote over it since */
static void
look_window(uint8_t *buffer, const struct cp_toc_entry *entry, unsigned n)
{
	const uint8_t *window = window_map();
	const struct cp_toc_entry *boot = cp_toc_find(entry, n, "BOOT");
	struct cp_toc_entry there[CP_TOC_ENTRIES];
	struct cp_map map;
	unsigned found;

	if (window == NULL) {
		hakios_say("s10_cp: the modem's memory is not mapped\n");
		return;
	}
	hakios_say("s10_cp: reading the modem's memory: if this line is the last, EL3 refuses it\n");
	memcpy(buffer, window, CP_TOC_BYTES);
	found = cp_toc_read(buffer, there);
	hakios_say("s10_cp: its memory: %s\n", found == 0 ? "no table at its start" : found == n && memcmp(there, entry, n * 32) == 0 ?
	    "RADIO's table at its start" : "another table than RADIO's at its start");
	for (unsigned i = 0; i < n && boot != NULL; i++) {
		const struct cp_toc_entry *e = &entry[i];
		uint64_t loaded = (uint64_t)e->load - boot->load;

		if (e->offset == 0 || e->crc == 0) {
			continue;
		}
		/* as in the partition, which is how S-Boot leaves it, or each section where the table wants it to run */
		if (cp_toc_place(e, FIRMWARE_BYTES) == CP_IN_PARTITION && window_crc(window, e->offset, e->size, buffer) == e->crc) {
			hakios_say("s10_cp: its memory: %s whole, as in the partition\n", e->name);
		} else if (e->load >= boot->load && loaded <= FIRMWARE_BYTES && e->size <= FIRMWARE_BYTES - loaded &&
		    window_crc(window, loaded, e->size, buffer) == e->crc) {
			hakios_say("s10_cp: its memory: %s whole, in its place to run\n", e->name);
		} else {
			hakios_say("s10_cp: its memory: %s not there whole\n", e->name);
		}
	}
	if (boot == NULL || boot->offset > FIRMWARE_BYTES - CP_MAP_IN_BOOT - CP_MAP_BYTES) {
		return;
	}
	memcpy(buffer, window + boot->offset + CP_MAP_IN_BOOT, CP_MAP_BYTES);
	if (!cp_map_read(buffer, &map)) {
		hakios_say("s10_cp: no memory map in the firmware there: %x %x %x %x\n", map.version, map.dram, map.extra, map.count);
		return;
	}
	hakios_say("s10_cp: the firmware's memory map: %x of its own, %x more\n", map.dram, map.extra);
	for (uint32_t i = 0; i < map.count; i++) {
		hakios_say("s10_cp:   %s at %x, %x bytes\n", map.part[i].tag, map.part[i].at, map.part[i].size);
	}
}

/* MAIN and VSS from RADIO to where they run. BOOT stays where S-Boot left it: its move belongs to the secure call. */
static void
load_sections(uint8_t *buffer, const struct cp_toc_entry *entry, unsigned n, uint32_t good)
{
	const struct cp_toc_entry *boot = cp_toc_find(entry, n, "BOOT");
	const struct cp_toc_entry *part[2] = { cp_toc_find(entry, n, "MAIN"), cp_toc_find(entry, n, "VSS") };
	uint8_t *window = window_map();
	uint32_t at[2], before[2];

	for (unsigned i = 0; i < 2; i++) {
		if (window == NULL || boot == NULL || part[i] == NULL || (good >> (part[i] - entry) & 1) == 0 ||
		    !cp_load_offset(part[i], boot, FIRMWARE_BYTES, &at[i])) {
			hakios_say("s10_cp: load refused: %s has no good copy or no place\n", i == 0 ? "MAIN" : "VSS");
			return;
		}
	}
	if (cp_ranges_meet(at[0], part[0]->size, at[1], part[1]->size)) {
		hakios_say("s10_cp: load refused: MAIN and VSS meet\n");
		return;
	}
	/* UEFI keeps this memory reserved; should something use it all the same, it would likely change */
	for (unsigned i = 0; i < 2; i++) {
		before[i] = window_crc(window, at[i], part[i]->size, buffer);
	}
	sleep_ms(2000);
	for (unsigned i = 0; i < 2; i++) {
		if (window_crc(window, at[i], part[i]->size, buffer) != before[i]) {
			hakios_say("s10_cp: load refused: something writes where %s goes\n", part[i]->name);
			return;
		}
	}
	hakios_say("s10_cp: first write to the modem's memory: if this line is the last, EL3 refuses it\n");
	sleep_ms(200);                  /* the line is out */
	for (unsigned i = 0; i < 2; i++) {
		volatile uint32_t *first = (volatile uint32_t *)(window + at[i]);
		uint32_t was = *first;

		*first = ~was;
		__builtin_arm_dsb(0xf);
		if (*first != ~was) {
			hakios_say("s10_cp: load refused: a write where %s goes does not stay\n", part[i]->name);
			return;
		}
	}
	for (unsigned i = 0; i < 2; i++) {
		for (uint32_t done = 0; done < part[i]->size; done += CHUNK) {
			uint32_t bytes = MIN(CHUNK, part[i]->size - done);
			int error = hakios_ufs_read_partition("radio", (uint64_t)part[i]->offset + done, buffer, bytes, NULL);

			if (error != 0) {
				hakios_say("s10_cp: load stopped: RADIO at %x: error %d\n", part[i]->offset + done, error);
				return;
			}
			memcpy(window + at[i] + done, buffer, bytes);
		}
		__builtin_arm_dsb(0xf);
	}
	for (unsigned i = 0; i < 2; i++) {
		hakios_say("s10_cp: %s, %x bytes at %llx: read back, CRC %s\n", part[i]->name, part[i]->size, WINDOW_PA + at[i],
		    window_crc(window, at[i], part[i]->size, buffer) == part[i]->crc ? "good" : "BAD");
	}
}

SYSCTL_DECL(_kern_hakios);              /* battery.c */
static uint32_t cp_level;
static bool cp_busy;

static void
s10_cp_thread(void *argument, __unused wait_result_t result)
{
	bool load = (uintptr_t)argument == 2;
	uint32_t good = 0;
	struct cp_toc_entry entry[CP_TOC_ENTRIES];
	uint8_t *buffer = kalloc_data(CHUNK, Z_WAITOK);
	unsigned n;

	if (buffer != NULL) {
		bool off = look_registers(), free = look_ranges();

		n = look_radio(buffer, entry, &good);
		if (!load) {
			look_window(buffer, entry, n);
		} else if (off && free) {
			load_sections(buffer, entry, n, good);
		} else {
			hakios_say("s10_cp: load refused: %s\n", off ? "its memory is not free" : "the modem is not off");
		}
		kfree_data(buffer, CHUNK);
		hakios_say("s10_cp: done, %sthe modem not started\n", load ? "" : "nothing written, ");
	}
	__sync_lock_release(&cp_busy);
}

/* On demand, not at the start: EL3 may refuse the modem's memory and restart the phone, each time it starts. */
static int
cp_sysctl SYSCTL_HANDLER_ARGS
{
	int value = 0, changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);
	thread_t thread;

	if (error != 0 || !changed) {
		return error;
	}
	if (value < 1 || value > 2 || (uint32_t)value > cp_level) {
		return ENOTSUP;
	}
	if (__sync_lock_test_and_set(&cp_busy, true)) {
		return EBUSY;
	}
	if (kernel_thread_start(s10_cp_thread, (void *)(uintptr_t)value, &thread) != KERN_SUCCESS) {
		__sync_lock_release(&cp_busy);
		return ENOMEM;
	}
	thread_set_thread_name(thread, "s10-cp");
	thread_deallocate(thread);
	return 0;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, cp, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_KERN, 0, 0, cp_sysctl, "I",
    "1: look at the modem, read only (boot-arg s10_cp=1); 2: its firmware copied into its memory, not started (s10_cp=2)");

void
hakios_s10_cp_init(void)
{
	const struct hakios_board *b = hakios_board();
	uint32_t on = 0;

	if (!PE_parse_boot_argn("s10_cp", &on, sizeof(on)) || on == 0 || b == NULL || b->name == NULL || strcmp(b->name, "beyond1lte") != 0) {
		return;
	}
	cp_level = on;
	hakios_say("s10_cp: s10_cp=%u: sysctl kern.hakios.cp=1 looks at the modem%s\n", on, on >= 2 ? ", 2 loads it, not started" : "");
}
