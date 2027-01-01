/*
 * The Galaxy S10's (beyond1lte) SD card: whether one is in, what it is, how large, and its first sector. NOTHING IS WRITTEN
 * TO THE CARD: there is no command here that could. The commands are in s10_sd_core.h; here is what is around them on this board:
 *
 *   the controller  dwmmc2, 0x13D00000, in FSYS1, the block of the phone's own flash: always powered while iOS runs
 *   its clocks      CMU_FSYS1 0x13C00000 (cmucal-sfr.c): the two gates of MMC_CARD, opened if found closed
 *   its lines       gpf1-0 (clock) to gpf1-5, bank +0x00 of 0x13C40000 (exynos9820-pinctrl.dtsi, sd2_*)
 *   card in         gpa1-5, bank +0x20 of 0x15850000, low with a card (dw_mmc-exynos.c; no inversion in the device tree)
 *   its supplies    LDO15 (the card) and LDO2 (the lines) of the S2MPS19, registers 0x54 and 0x47: 1.8 V + 25 mV a step, on
 *                   with bits 7:6. The device tree gives both 2.8 V, and that is the one value written. No other rail.
 *
 * Boot-arg:
 *   s10_sd=1     one look at boot, from a thread of its own; the card loses its power again afterwards. Without a card one
 *                pin is read, once. Default off: nothing mapped, read or written.
 *   s10_sd=2     the card keeps its power, and it and its first exFAT or FAT volume are /dev/disk2 and disk2s1 (rdisk2,
 *                rdisk2s1), read only, by the processor, and an external disk to IOKit (BoardMedia.cpp).
 *
 *   sysctl kern.hakios.sd=1   (root, and the USB console) another look, for a card put in since. Reads: the megabytes of the
 *                             card last seen, 0 without.
 */
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <miscfs/devfs/devfs.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/malloc.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include "kernel.h"
#include "board.h"
#include "log.h"
#include "s10_acpm.h"

static volatile uint8_t *mmc;

static inline uint32_t sd_rd(uint32_t offset) { return s10_rd(mmc, offset); }
static inline void sd_wr(uint32_t offset, uint32_t value) { s10_wr(mmc, offset, value); }
static inline uint64_t sd_fifo(void) { return *(volatile uint64_t *)(mmc + 0x200); }
static inline uint64_t sd_now(void) { return now_us(); }
static inline void
sd_pause(uint32_t us)
{
	if (us < 10) {
		spin_us(us);
	} else {
		sleep_us(us);
	}
}
#include "s10_sd_core.h"

SYSCTL_DECL(_kern_hakios);              /* battery.c */

#define MMC_PA          0x13D00000ULL
#define CMU_PA          0x13C00000ULL   /* CMU_FSYS1 */
#define CMU_USER        0x0120u         /* bit 4: from CMU_CMU, else the oscillator */
#define CMU_PLL_MMC     0x01A0u
#define CMU_MUX         0x1004u         /* 0: the above; 1: PLL_MMC */
#define CMU_DIV         0x1804u
#define CMU_GATE_GPIO   0x201Cu
#define CMU_GATE_BUS    0x2028u
#define CMU_GATE_CARD   0x202Cu
#define CMU_QCH         0x3030u
#define GATE_OPEN       0x00300000u     /* by hand, open */
#define PINS_PA         0x13C40000ULL   /* gpf1: CON +0, PUD +8, DRV +0xC, four bits a pin, six pins */
#define PINS_ALL        0x00FFFFFFu
#define ALIVE_PA        0x15850000ULL
#define GPA1            0x20u
#define CARD_PIN        5u

#define PMIC_TYPE       1u
#define LDO_ON          0xC0u
#define LDO_2V8         (LDO_ON | (2800 - 1800) / 25)
enum { LINES, CARD, RAILS };
static const uint8_t rail_reg[RAILS] = { 0x47, 0x54 };          /* L2CTRL, L15CTRL: the only two of the PMIC used here */

static volatile uint8_t *cmu, *pins, *alive;
static struct s10_acpm acpm;
static uint32_t sd_megabytes;
static bool sd_busy;                    /* one look at a time */
static uint32_t sd_level;               /* boot-arg s10_sd */

static bool
card_in(void)
{
	return (s10_rd(alive, GPA1 + 4) & 1u << CARD_PIN) == 0;
}

static int
rail_read(unsigned rail, uint8_t *value)
{
	uint32_t answer[3];
	int e = s10_acpm_pmic(&acpm, PMIC_TYPE, rail_reg[rail], S10_PMIC_READ, 0, answer);

	*value = e == 0 ? (uint8_t)(answer[0] >> 8) : 0;
	return e;
}

/* The rail at 2.8 V, or off with its voltage left as it is; read back. */
static bool
rail_set(unsigned rail, bool on)
{
	uint32_t answer[3];
	uint8_t was, now;

	if (rail_read(rail, &was) != 0) {
		return false;
	}
	was = on ? LDO_2V8 : was & (uint8_t)~LDO_ON;
	return s10_acpm_pmic(&acpm, PMIC_TYPE, rail_reg[rail], S10_PMIC_WRITE, was, answer) == 0 && rail_read(rail, &now) == 0 &&
	       now == was;
}

static void
pins_set(uint32_t con, uint32_t pull, uint32_t drive)
{
	s10_wr(pins, 0x8, (s10_rd(pins, 0x8) & ~PINS_ALL) | pull);
	s10_wr(pins, 0xC, (s10_rd(pins, 0xC) & ~PINS_ALL) | drive);
	s10_wr(pins, 0x0, (s10_rd(pins, 0x0) & ~PINS_ALL) | con);
}

/* Off, in the order Samsung's driver has: the clock, the lines pulled low, their supply, the card's. */
static bool
card_off(void)
{
	bool ok;

	pins_set(0, 0x222222, 0x333334);
	ok = rail_set(LINES, false);
	return rail_set(CARD, false) && ok;
}

static bool
gate_open(uint32_t gate)
{
	return (gate & 1u << 20) == 0 || (gate & 1u << 21) != 0;
}

/* ---- the disk, s10_sd=2: read only, minor 0 the card, 1 its volume ---- */

static struct s10_sd_card disk_card;            /* (disk_lock) */
static struct { uint64_t start, count; } disk_part[2];
static bool disk_on, disk_gone;
static LCK_GRP_DECLARE(sd_lck_grp, "s10_sd");
static LCK_MTX_DECLARE(disk_lock, &sd_lck_grp);

/* bytes of a minor, whole sectors */
static int
disk_read(unsigned m, uint64_t offset, uint8_t *p, uint64_t length)
{
	int e = SD_OK;

	if (offset % 512 != 0 || length % 512 != 0 || offset > disk_part[m].count * 512 ||
	    length > disk_part[m].count * 512 - offset) {
		return EINVAL;
	}
	lck_mtx_lock(&disk_lock);
	while (length > 0 && e == SD_OK && !disk_gone) {
		uint32_t count = (uint32_t)MIN(length / 512, SD_BLOCKS);

		/* shortcut: a card taken out is gone until the next start, one put in again is not looked for */
		if (!card_in()) {
			disk_gone = true;
			hakios_say("s10_sd: the card is out: the disk answers no more\n");
			break;
		}
		e = sd_read(&disk_card, disk_part[m].start + offset / 512, count, (uint64_t *)(void *)p);
		if (e != SD_OK) {
			hakios_say("s10_sd: %u sectors from %llu are not read (%d; command %u, RINTSTS %08x, answer %08x)\n", count,
			    disk_part[m].start + offset / 512, e, disk_card.step, disk_card.status, disk_card.answer);
		}
		offset += count * 512ull;
		p += count * 512ull;
		length -= count * 512ull;
	}
	lck_mtx_unlock(&disk_lock);
	return disk_gone ? ENXIO : e != SD_OK ? EIO : 0;
}

/* (EACCES to a writer, not EROFS: iOS' UVFSService opens to write first, and again to read after that error alone) */
static int
disk_open(dev_t dev, int flags, __unused int devtype, __unused proc_t p)
{
	return minor(dev) > 1 || !disk_on || disk_gone ? ENXIO : flags & FWRITE ? EACCES : 0;
}

static int
disk_close(__unused dev_t dev, __unused int flags, __unused int devtype, __unused proc_t p)
{
	return 0;
}

static void
disk_strategy(buf_t bp)
{
	const unsigned m = (unsigned)minor(buf_device(bp));
	uint64_t offset = (uint64_t)buf_blkno(bp) * 512, length = buf_count(bp), size;
	caddr_t mapped;
	int error;

	if (m > 1 || !(buf_flags(bp) & B_READ)) {
		buf_seterror(bp, m > 1 ? ENXIO : EROFS);
		buf_biodone(bp);
		return;
	}
	size = disk_part[m].count * 512;
	if (offset >= size) {
		buf_seterror(bp, offset == size ? 0 : EINVAL);
		buf_setresid(bp, buf_count(bp));
		buf_biodone(bp);
		return;
	}
	length = MIN(length, size - offset);
	if ((error = buf_map_range(bp, &mapped)) == 0) {        /* (not buf_map(): ufs.c says why) */
		error = disk_read(m, offset, (uint8_t *)mapped, length);
		buf_unmap_range(bp);
	}
	buf_setresid(bp, (uint32_t)(buf_count(bp) - (error ? 0 : length)));
	if (error) {
		buf_seterror(bp, error);
	}
	buf_biodone(bp);
}

static int
disk_ioctl(dev_t dev, u_long cmd, caddr_t data, __unused int fflag, __unused proc_t p)
{
	if (minor(dev) > 1) {
		return ENXIO;
	}
	switch (cmd) {
	case DKIOCGETBLOCKSIZE:
	case DKIOCGETPHYSICALBLOCKSIZE:
		*(uint32_t *)data = 512;
		return 0;
	case DKIOCSETBLOCKSIZE:
		return *(uint32_t *)data == 512 ? 0 : EINVAL;
	case DKIOCGETBLOCKCOUNT:
		*(uint64_t *)data = disk_part[minor(dev)].count;
		return 0;
	case DKIOCISWRITABLE:
		*(uint32_t *)data = 0;
		return 0;
	case DKIOCGETMAXBLOCKCOUNTREAD:
		*(uint64_t *)data = SD_BLOCKS;
		return 0;
	default:
		return ENOTTY;
	}
}

static int
disk_psize(dev_t dev)
{
	return minor(dev) > 1 ? -1 : 512;
}

/* /dev/rdiskN: through memory of the kernel's, whole sectors, as a disk's */
static int
disk_cread(dev_t dev, struct uio *uio, __unused int ioflag)
{
	const unsigned m = (unsigned)minor(dev);
	uint8_t *bounce;
	int error = 0;

	if (m > 1 || uio_offset(uio) < 0) {
		return m > 1 ? ENXIO : EINVAL;
	}
	if ((bounce = kalloc_data(SD_BLOCKS * 512, Z_WAITOK)) == NULL) {
		return ENOMEM;
	}
	while (error == 0 && uio_resid(uio) > 0 && (uint64_t)uio_offset(uio) < disk_part[m].count * 512) {
		uint64_t at = (uint64_t)uio_offset(uio);
		uint64_t want = MIN(MIN((uint64_t)uio_resid(uio), SD_BLOCKS * 512), disk_part[m].count * 512 - at);

		if ((error = disk_read(m, at, bounce, want)) == 0) {
			error = uiomove((caddr_t)bounce, (int)want, uio);
		}
	}
	kfree_data(bounce, SD_BLOCKS * 512);
	return error;
}

static const struct bdevsw disk_bdevsw = {
	.d_open = disk_open, .d_close = disk_close, .d_strategy = disk_strategy, .d_ioctl = disk_ioctl, .d_dump = eno_dump,
	.d_psize = disk_psize, .d_type = D_DISK,
};
static const struct cdevsw disk_cdevsw = {
	.d_open = disk_open, .d_close = disk_close, .d_read = disk_cread, .d_write = eno_rdwrt, .d_ioctl = disk_ioctl,
	.d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat,
	.d_reserved_1 = eno_getc, .d_reserved_2 = eno_putc, .d_type = D_DISK,
};

/* iokit/Kernel/BoardMedia.cpp */
extern int hakios_media_publish_card(unsigned unit, uint64_t bytes, uint64_t part_start, uint64_t part_bytes, const char *content,
    int major);

/* The card and its volume as /dev/disk2 and disk2s1, and to IOKit; true: the card is to keep its power */
static bool
disk_make(const struct s10_sd_card *c, const struct s10_sd_part *volume)
{
	enum { UNIT = 2, SPEED_BYTES = 1 << 20 };
	uint8_t *data = kalloc_data(SPEED_BYTES, Z_WAITOK);
	uint64_t began;
	int bmajor, cmajor, e;

	if (data == NULL) {
		return false;
	}
	disk_card = *c;
	disk_card.looks = disk_card.empty = disk_card.full = 0;
	disk_part[0].count = c->sectors;
	disk_part[1].start = volume->start;
	disk_part[1].count = volume->count;
	began = now_us();
	e = disk_read(1, 0, data, MIN(SPEED_BYTES, volume->count * 512));
	began = now_us() - began;
	kfree_data(data, SPEED_BYTES);
	if (e != 0) {
		hakios_say("s10_sd: many sectors at once are not read (%d): no disk\n", e);
		return false;
	}
	bmajor = bdevsw_add(-1, &disk_bdevsw);
	cmajor = bmajor < 0 ? -1 : cdevsw_add_with_bdev(-1, &disk_cdevsw, bmajor);
	if (cmajor < 0) {
		hakios_say("s10_sd: no device numbers to be had: no disk\n");
		return false;
	}
	disk_on = true;
	/* (mobile's: the programs that read an external disk's file system on iOS run as mobile) */
	for (int m = 0; m < 2; m++) {
		(void)devfs_make_node(makedev(bmajor, m), DEVFS_BLOCK, 501, GID_OPERATOR, 0440, "disk%d%s", UNIT, m ? "s1" : "");
		(void)devfs_make_node(makedev(cmajor, m), DEVFS_CHAR, 501, GID_OPERATOR, 0440, "rdisk%d%s", UNIT, m ? "s1" : "");
	}
	e = hakios_media_publish_card(UNIT, c->sectors * 512, volume->start * 512, volume->count * 512,
	    strcmp(volume->volume, "exFAT") == 0 ? "Windows_NTFS" : strcmp(volume->volume, "FAT32") == 0 ? "DOS_FAT_32" : "DOS_FAT_16",
	    bmajor);
	hakios_say("s10_sd: /dev/disk%d and disk%ds1 (%s), READ ONLY; 1 MB in %llu us (the FIFO empty at %u of %u looks, full at %u); "
	    "to IOKit: %d\n", UNIT, UNIT, volume->volume, began, disk_card.empty, disk_card.looks, disk_card.full, e);
	return true;
}

/* What the card is and what is on it: types, starts and sizes, no names. True: it is a disk now, and keeps its power. */
static bool
describe(struct s10_sd_card *c)
{
	struct s10_sd_part part[SD_PARTS];
	uint8_t *sector = kalloc_data(512, Z_WAITOK | Z_ZERO);
	bool kept = false;
	int n, chosen;

	/* (not the card's own number, bits 55:24) */
	hakios_say("s10_sd: card: maker 0x%02x, name %c%c%c%c%c, revision %u.%u, made %u/%u; %s, %llu sectors (%llu MB), OCR %08x\n",
	    sd_field(c->cid, 120, 8), sd_field(c->cid, 96, 8), sd_field(c->cid, 88, 8), sd_field(c->cid, 80, 8),
	    sd_field(c->cid, 72, 8), sd_field(c->cid, 64, 8), sd_field(c->cid, 60, 4), sd_field(c->cid, 56, 4),
	    sd_field(c->cid, 8, 4), 2000 + sd_field(c->cid, 12, 8), c->blocks ? "SDHC or SDXC" : "SDSC", c->sectors,
	    c->sectors / 2048, c->ocr);
	hakios_say("s10_sd: CSD %08x %08x %08x %08x; to read, the clock is divided by %u\n", c->csd[3], c->csd[2], c->csd[1], c->csd[0],
	    2 * sd_read_div(c->find_khz));
	if (sector == NULL) {
		return false;
	}
	n = sd_parts(c, (uint64_t *)(void *)sector, part);
	if (n < 0 && n != SD_E_KIND) {
		hakios_say("s10_sd: the card is not read (%d; command %u, RINTSTS %08x, answer %08x)\n", n, c->step, c->status, c->answer);
		goto out;
	}
	sd_megabytes = (uint32_t)(c->sectors / 2048);
	if (n <= 0) {
		/* the numbers a FAT volume would have there, for a kind not known here */
		hakios_say("s10_sd: %s; sector 0: starts %02x, ends %02x%02x, bytes a sector %u, sectors a cluster %u, of the volume %u; "
		    "entries' types %02x %02x %02x %02x\n", n == 0 ? "a table with nothing in it" : "neither a volume nor a table known here",
		    sector[0], sector[510], sector[511], sector[11] | sector[12] << 8, sector[13], sd_le32(sector + 32),
		    sector[450], sector[466], sector[482], sector[498]);
	}
	for (int i = 0; i < n; i++) {
		hakios_say("s10_sd: %s %d: type 0x%02x, from sector %llu, %llu sectors (%llu MB): %s\n", part[i].type ? "partition" : "volume",
		    i + 1, part[i].type, part[i].start, part[i].count, part[i].count / 2048, part[i].wrong != NULL ? part[i].wrong :
		    part[i].volume != NULL ? part[i].volume : "no file system known here");
	}
	chosen = sd_choose(part, n);
	if (sd_level == 2 && chosen >= 0) {
		kept = disk_make(c, &part[chosen]);
	}
out:
	kfree_data(sector, 512);
	return kept;
}

static void
look(void)
{
	static const char *const why[] = { "", "no answer", "an error on the lines", "too slow", "no clock reaches the controller",
		"the card stays busy", "the card says no", "the clock is faster than meant", "of a kind not known here" };
	struct s10_sd_card card = { 0 };
	uint32_t gates[2];
	uint8_t was[RAILS];
	int e;

	sd_megabytes = 0;
	if (!card_in()) {
		hakios_say("s10_sd: no card (gpa1-5 is high)\n");
		return;
	}
	if (mmc == NULL) {
		cmu = (volatile uint8_t *)ml_io_map(CMU_PA, 0x8000);
		pins = (volatile uint8_t *)ml_io_map(PINS_PA, 0x1000);
		if (cmu == NULL || pins == NULL || !s10_acpm_open(&acpm) || (mmc = (volatile uint8_t *)ml_io_map(MMC_PA, 0x2000)) == NULL) {
			hakios_say("s10_sd: the registers or the APM's channel are not there\n");
			return;
		}
	}
	if (rail_read(LINES, &was[LINES]) != 0 || rail_read(CARD, &was[CARD]) != 0) {
		hakios_say("s10_sd: the PMIC does not answer: nothing done\n");
		return;
	}
	gates[0] = s10_rd(cmu, CMU_GATE_BUS);
	gates[1] = s10_rd(cmu, CMU_GATE_CARD);
	hakios_say("s10_sd: a card is in; found: LDO2 %02x, LDO15 %02x, gates %08x %08x, QCH %08x, mux %08x %08x, divider %08x, "
	    "PLL_MMC %08x\n", was[LINES], was[CARD], gates[0], gates[1], s10_rd(cmu, CMU_QCH), s10_rd(cmu, CMU_USER),
	    s10_rd(cmu, CMU_MUX), s10_rd(cmu, CMU_DIV), s10_rd(cmu, CMU_PLL_MMC));
	if (!gate_open(s10_rd(cmu, CMU_GATE_GPIO))) {
		hakios_say("s10_sd: the pins' clock is off: nothing done\n");
		return;
	}
	if (!gate_open(gates[0])) {
		s10_wr(cmu, CMU_GATE_BUS, GATE_OPEN);
	}
	if (!gate_open(gates[1])) {
		s10_wr(cmu, CMU_GATE_CARD, GATE_OPEN);
	}
	spin_us(10);
	hakios_say("s10_sd: found: controller %08x, HCON %08x, power %x, clock %x/%x, CLKSEL %08x, last command %08x; gpf1 %08x\n",
	    sd_rd(SD_VERID), sd_rd(SD_HCON), sd_rd(SD_PWREN), sd_rd(SD_CLKENA), sd_rd(SD_CLKDIV), sd_rd(SD_CLKSEL), sd_rd(SD_CMD),
	    s10_rd(pins, 0));

	/* its power off and on, so that whatever the bootloader did with it is forgotten */
	if (!card_off()) {
		hakios_say("s10_sd: LDO2 or LDO15 does not switch off: given up\n");
		goto off;
	}
	sleep_ms(50);
	if (!rail_set(CARD, true) || !rail_set(LINES, true)) {
		hakios_say("s10_sd: LDO15 or LDO2 does not come on at 2.8 V: given up\n");
		goto off;
	}
	pins_set(0x222222, 0x333330, 0x333334);
	sleep_ms(10);                   /* (the specification: 1 ms after the supply is there) */
	e = sd_controller();
	if (e == SD_OK) {
		sleep_ms(1);
		e = sd_find(&card);
	}
	hakios_say("s10_sd: %s%s (command %u, RINTSTS %08x, answer %08x; the slow clock was about %u kHz)\n",
	    e == SD_OK ? "the card is ready" : "stopped: ", e == SD_OK ? "" : why[-e], card.step, card.status, card.answer, card.find_khz);
	if (e == SD_OK && describe(&card)) {
		return;
	}
	sd_wr(SD_CLKENA, 0);
	(void)sd_start(SD_CMD_CLOCK);
	sd_wr(SD_PWREN, 0);
off:
	if (!card_off()) {
		hakios_say("s10_sd: LDO2 or LDO15 is NOT off\n");
	}
	if (!gate_open(gates[0])) {
		s10_wr(cmu, CMU_GATE_BUS, gates[0]);
	}
	if (!gate_open(gates[1])) {
		s10_wr(cmu, CMU_GATE_CARD, gates[1]);
	}
	hakios_say("s10_sd: the card's power is off again\n");
}

static void
sd_thread(__unused void *arg, __unused wait_result_t wr)
{
	look();
	__sync_lock_release(&sd_busy);
}

static int
sd_look_soon(void)
{
	thread_t thread;

	if (disk_on || __sync_lock_test_and_set(&sd_busy, true)) {
		return EBUSY;           /* (the disk is not made twice) */
	}
	if (kernel_thread_start(sd_thread, NULL, &thread) != KERN_SUCCESS) {
		__sync_lock_release(&sd_busy);
		return ENOMEM;
	}
	thread_deallocate(thread);
	return 0;
}

static int
sd_sysctl SYSCTL_HANDLER_ARGS
{
	int value = (int)sd_megabytes, changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);

	if (error != 0 || !changed) {
		return error;
	}
	return value != 1 ? EINVAL : alive == NULL ? ENOTSUP : sd_look_soon();
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, sd, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_KERN, 0, 0, sd_sysctl, "I",
    "1: look at the SD card again (boot-arg s10_sd=1); reads the megabytes of the card last seen");

void hakios_s10_sd_init(void);
void
hakios_s10_sd_init(void)
{
	const struct hakios_board *b = hakios_board();

	if (!PE_parse_boot_argn("s10_sd", &sd_level, sizeof(sd_level)) || sd_level == 0 || b == NULL || b->name == NULL ||
	    (strcmp(b->name, "beyond1lte") != 0 && strcmp(b->name, "beyond2lte") != 0)) {
		return;
	}
	alive = (volatile uint8_t *)ml_io_map(ALIVE_PA, 0x1000);
	if (!card_in()) {
		hakios_say("s10_sd: no card (gpa1-5 is high)\n");
	} else {
		(void)sd_look_soon();
	}
}
