/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The Galaxy S10's (beyond1lte, Exynos 9820) own way to its flash, READ ONLY, next to the loader's (Documentation/s10-ufs-plan.md).
 * From this port's former kernel (beyond2lte-ios, drivers/ufs/b2l_ufs_transport.c), which read this phone's flash with it;
 * the request and the exchange of lists are in s10_ufs_core.h, where no write can be made. The link, clocks and power
 * are the firmware's and stay so: no reset, no link command, no power mode, none of Samsung's registers is written.
 * board/ufs.c calls this when the controller is the S10's; board/ufshc.c (Snapdragon) describes its requests in another
 * layout and can write, and is never given this controller. The hand-back is its design: the loader lends the memory
 * for the list, is asked for nothing while the list is in, and puts its own back itself after a kernel that hung.
 *
 * Boot-args, off when absent:
 *   ufs_native=2                       the controller's registers, read and said. Any loader.
 *   ufs_native=1 ufs_native_check=1    ... then parts of userdata and of the partition table read both ways and compared, and the
 *                                      controller given back before anything is mounted. Needs a loader that lends its memory.
 */
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <vm/memory_types.h>
#include "kernel.h"
#include "board.h"
#include "cache.h"
#include "log.h"
#include "mmio.h"
#include "time.h"
#include "s10_ufs.h"

extern boolean_t pmap_valid_address(uint64_t addr);
extern boolean_t ml_set_interrupts_enabled(boolean_t enable);

#define UFS_PA          0x13D60000ULL   /* ufs@13D60000, reg's first; Samsung's registers from +0x1100, its second */
#define UFS_SIZE        0x3000
#define UFS_VS          0x1100u
#define COHERENCY_PA    0x13C10700ULL   /* ufs-io-coherency's reg; bits 22 and 23: the controller sees the processors' caches */
#define RAM_FIRST       0x80000000ULL
#define UCD_AT          0x1000u         /* in the loader's area, the list at its start */

/* shortcut: one request at a time and one caller, the check before anything is mounted; a lock or more slots for plan step (c) */
static vm_offset_t hc, area, data_va;
static struct ufshc_loader lent;
static bool masked;

static inline uint32_t uf_rd(uint32_t offset) { return rd(hc + offset); }
static inline uint32_t uf_vs(uint32_t offset) { return rd(hc + UFS_VS + offset); }
static inline void
uf_wr(uint32_t offset, uint32_t value)
{
	hakios_barrier();
	wr(hc + offset, value);
	hakios_barrier();
}
static inline uint64_t uf_now(void) { return now_us(); }
static inline void uf_pause(void) { spin_us(1); }
static inline void uf_mask(void) { masked = ml_set_interrupts_enabled(FALSE); }
static inline void uf_unmask(void) { (void)ml_set_interrupts_enabled(masked); }
static inline bool uf_taken_back(void) { return *lent.take_back != 0; }
static void uf_sync(bool done);
#include "s10_ufs_core.h"

static struct s10_ufs_list ours, firmware;
static struct s10_ufs_utrd *utrd;
static struct s10_ufs_ucd *ucd;
static const volatile uint32_t *firmware_utrd;  /* the firmware's slot 0 and its command: read, never written */
static const volatile uint8_t *firmware_command;
static uint64_t firmware_command_pa, data_pa;
static volatile bool list_in, lost, closed;     /* lost: our list may still be in; nothing is asked of either driver */
static uint64_t requests;

/* Cached memory, as the loader's own mapping of it; right whether or not the controller sees the caches */
static void
uf_sync(bool done)
{
	void (*lines)(uintptr_t, uintptr_t) = done ? hakios_cache_flush : hakios_cache_clean;

	lines((uintptr_t)utrd, (uintptr_t)(utrd + 1));
	lines((uintptr_t)ucd, (uintptr_t)(ucd + 1));
	lines(data_va, data_va + UF_MOST * UF_BLOCK);
}

bool
s10_ufs_board(void)
{
	const struct hakios_board *b = hakios_board();

	return b != NULL && b->name != NULL && (strcmp(b->name, "beyond1lte") == 0 || strcmp(b->name, "beyond2lte") == 0);
}

bool
s10_ufs_list_in(void)
{
	return list_in || lost;
}

/* PA's memory, outside this kernel's, cached; NULL if it is no place for it */
static void *
firmware_memory(uint64_t pa, uint32_t bytes)
{
	uint64_t page = pa & ~(uint64_t)PAGE_MASK;

	if (pa < RAM_FIRST || pmap_valid_address(pa) || pmap_valid_address(pa + bytes - 1)) {
		return NULL;
	}
	return (void *)(ml_io_map_unmappable((vm_offset_t)page, (vm_size_t)round_page(pa - page + bytes), VM_WIMG_DEFAULT) +
	       (vm_offset_t)(pa - page));
}

/* The controller as the firmware keeps it, said; true: as expected, and with READ the memory for a request of ours is ready */
bool
s10_ufs_probe(const struct ufshc_loader *loader, bool read)
{
	vm_offset_t coherency = ml_io_map(COHERENCY_PA & ~(uint64_t)PAGE_MASK, PAGE_SIZE) + (COHERENCY_PA & PAGE_MASK);
	const char *no;

	hc = ml_io_map(UFS_PA, UFS_SIZE);
	lent = *loader;
	firmware = (struct s10_ufs_list){ uf_rd(UF_UTRLBA), uf_rd(UF_UTRLBAU) };
	hakios_say("s10_ufs: CAP %08x VER %08x HCE %08x HCS %08x IS %08x IE %08x, aggregation %08x, idle timer %08x\n", uf_rd(UF_CAP),
	    uf_rd(UF_VER), uf_rd(UF_HCE), uf_rd(UF_HCS), uf_rd(UF_IS), uf_rd(UF_IE), uf_rd(UF_UTRIACR), uf_rd(UF_AHIT));
	hakios_say("s10_ufs: requests %08x:%08x doorbell %08x run %08x done %08x; tasks %08x:%08x doorbell %08x run %08x\n", firmware.hi,
	    firmware.lo, uf_rd(UF_UTRLDBR), uf_rd(UF_UTRLRSR), uf_rd(UF_UTRLCNR), uf_rd(UF_UTMRLBAU), uf_rd(UF_UTMRLBA),
	    uf_rd(UF_UTMRLDBR), uf_rd(UF_UTMRLRSR));
	hakios_say("s10_ufs: Samsung's: pages out %08x in %08x, byte order %08x, SCSI slots %08x tasks %08x, burst %08x, clocks %08x %08x "
	    "%08x, coherency %08x\n", uf_vs(UF_VS_TXPRDT), uf_vs(UF_VS_RXPRDT), uf_vs(UF_VS_REORDER), uf_vs(UF_VS_NEXUS),
	    uf_vs(UF_VS_TNEXUS), uf_vs(UF_VS_BURST), uf_vs(UF_VS_CLKSTOP), uf_vs(UF_VS_FORCE_HCS), uf_vs(UF_VS_ACG), rd(coherency));
	no = s10_ufs_state_wrong(firmware);
	if (no != NULL) {
		hakios_say("s10_ufs: NOT as expected: %s\n", no);
		return false;
	}
	hakios_say("s10_ufs: as expected; nothing was written\n");
	if (!read) {
		return true;
	}
	if (lent.hc_pa != UFS_PA || lent.area_size < UCD_AT + sizeof(*ucd) || (lent.area_pa & 0x3FF) || lent.uefi_lo != firmware.lo ||
	    lent.uefi_hi != firmware.hi) {
		hakios_say("s10_ufs: no read of ours: the loader lends no memory for it (one built since soc.dtsi has ufs)\n");
		return false;
	}
	area = (vm_offset_t)firmware_memory(lent.area_pa, lent.area_size);
	firmware_utrd = firmware_memory((uint64_t)firmware.hi << 32 | firmware.lo, sizeof(*utrd));
	if (area == 0 || firmware_utrd == NULL) {
		hakios_say("s10_ufs: no read of ours: a list is in this kernel's own memory\n");
		return false;
	}
	firmware_command_pa = (uint64_t)firmware_utrd[5] << 32 | firmware_utrd[4];
	firmware_command = firmware_memory(firmware_command_pa, 32);
	if (firmware_command == NULL || kmem_alloc_contig(kernel_map, &data_va, round_page(UF_MOST * UF_BLOCK), PAGE_MASK, 0, 0,
	    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		hakios_say("s10_ufs: no read of ours: %s\n", firmware_command == NULL ? "the firmware's command is nowhere" : "no memory");
		return false;
	}
	data_pa = kvtophys(data_va);
	utrd = (struct s10_ufs_utrd *)area;
	ucd = (struct s10_ufs_ucd *)(area + UCD_AT);
	ours = (struct s10_ufs_list){ (uint32_t)lent.area_pa, (uint32_t)(lent.area_pa >> 32) };
	return true;
}

static void
lose(const char *why)
{
	lost = true;
	hakios_say("s10_ufs: %s: the storage is asked for nothing more until the phone restarts\n", why);
}

/* One request; what it read is in data_va */
static int
one(uint8_t lun, uint32_t lba, uint32_t blocks)
{
	const char *no;
	bool stuck = false;

	if (!list_in || lost || closed) {
		return ENXIO;
	}
	/* (what the controller does not write is then no block of the flash's) */
	memset((void *)data_va, 0xA5, UF_MOST * UF_BLOCK);
	if (!s10_ufs_build(utrd, ucd, lent.area_pa + UCD_AT, data_pa, lun, lba, blocks)) {
		return EINVAL;
	}
	no = s10_ufs_run(ours, utrd, ucd, &stuck);
	if (no != NULL) {
		hakios_say("s10_ufs: unit %u, %u blocks from %u: %s (status %x, answer %02x %02x %02x, IS %08x, doorbell %08x)\n", lun, blocks, lba,
		    no, utrd->dw[2], ucd->response[0], ucd->response[6], ucd->response[7], uf_rd(UF_IS), uf_rd(UF_UTRLDBR));
		if (stuck) {
			lose("a read that does not end");
		}
		return EIO;
	}
	requests++;
	return 0;
}

/* The firmware's list back in the controller. No lock, no print: also on the way out of a panic. */
static bool
put_back(void)
{
	bool good;

	uf_mask();
	good = uf_rd(UF_UTRLDBR) == 0 && s10_ufs_put_list(firmware);
	uf_unmask();
	if (good) {
		*lent.list_in = 0;
		(*lent.switched_out)++;
		list_in = false;
	}
	return good;
}

/* board/ufs.c holds the loader's mailbox around these two, and asks the loader for nothing between them */
int
s10_ufs_switch_out(void)
{
	if (lost) {
		return EIO;
	}
	if (list_in && !put_back()) {
		lose("the firmware's list did not go back in");
		return EIO;
	}
	return 0;
}

int
s10_ufs_switch_in(void)
{
	const char *no;
	uint32_t ready;
	bool in = false;

	if (list_in || lost || closed) {
		return lost || closed ? EIO : 0;
	}
	uf_mask();
	no = uf_taken_back() ? "the loader wants the controller" : s10_ufs_state_wrong(firmware);
	if (no == NULL && (((uint64_t)firmware_utrd[5] << 32 | firmware_utrd[4]) != firmware_command_pa ||
	    !s10_ufs_only_reads(firmware_utrd[0], firmware_command))) {
		no = "the firmware's last request was not a read";
	}
	if (no == NULL) {
		*lent.cnr_at_switch = uf_rd(UF_UTRLCNR);
		*lent.list_in = 1;              /* (said before it is so: a loader that looks between the two takes it back) */
		(*lent.switched_in)++;
		list_in = in = s10_ufs_put_list(ours);
	}
	uf_unmask();
	if (no != NULL) {
		hakios_say("s10_ufs: our list not put in: %s\n", no);
		return EIO;
	}
	if (!in) {
		if (!put_back()) {
			lose("neither list went in");
		}
		return EIO;
	}
	/* no read before the controller has answered in our list; twice, the storage may have something to say first */
	for (ready = 0; ready < 2; ready++) {
		if (one(0, 0, 0) == 0) {
			return 0;
		}
	}
	(void)s10_ufs_switch_out();
	return EIO;
}

/* Bytes [OFFSET, OFFSET + LENGTH) of unit LUN */
int
s10_ufs_read(uint8_t lun, uint64_t offset, uint8_t *to, uint64_t length)
{
	while (length > 0) {
		uint64_t lba = offset / UF_BLOCK, skip = offset % UF_BLOCK, blocks, take;
		int error;

		blocks = MIN(howmany(skip + MIN(length, UF_MOST * UF_BLOCK), UF_BLOCK), UF_MOST);
		take = MIN(blocks * UF_BLOCK - skip, length);
		if (lba > UINT32_MAX) {
			return EINVAL;
		}
		if ((error = one(lun, (uint32_t)lba, (uint32_t)blocks)) != 0) {
			return error;
		}
		memcpy(to, (const void *)(data_va + skip), take);
		offset += take;
		to += take;
		length -= take;
	}
	return 0;
}

void
s10_ufs_report(void)
{
	hakios_say("s10_ufs: %llu requests answered; our list %s\n", requests, s10_ufs_list_in() ? "IS STILL IN" : "is out");
}

/* The run ends (loader_return(): one processor, interrupts off): a read under way has a second, then the firmware's list goes back */
void
s10_ufs_quiesce(void)
{
	uint64_t start;

	closed = true;
	if (!list_in) {
		return;
	}
	for (start = uf_now(); uf_rd(UF_UTRLDBR) != 0 && uf_now() - start < 1000000;) {
	}
	(void)put_back();                       /* (if not, the loader does it: hc_take_back) */
}
