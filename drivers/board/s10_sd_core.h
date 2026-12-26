/*
 * The Galaxy S10's SD card behind its controller (a Synopsys DesignWare MMC in Samsung's clothes): the commands that find a
 * card and read a block of it, by the processor, and what its answers and its first sector say. No command here writes to
 * a card. Nothing but the controller is touched, through the four functions the includer defines first:
 *
 *   sd_rd(), sd_wr()        a register; sd_fifo(): 8 bytes of what the card sent
 *   sd_now(), sd_pause()    microseconds
 *
 * From the SD Physical Layer Simplified Specification, and from facts read in Samsung's dw_mmc.c and dw_mmc-exynos.h (the
 * registers' places, CLKSEL's fields, the order of a clock's change) and JESVI's redwood_sdcard.c (the FIFO gives data only
 * by 64 bits; "FIFO full" is no error). No code is taken from either.
 */
#ifndef HAKIOS_S10_SD_CORE_H
#define HAKIOS_S10_SD_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
	SD_CTRL = 0x00, SD_PWREN = 0x04, SD_CLKDIV = 0x08, SD_CLKSRC = 0x0c, SD_CLKENA = 0x10, SD_TMOUT = 0x14, SD_CTYPE = 0x18,
	SD_BLKSIZ = 0x1c, SD_BYTCNT = 0x20, SD_INTMASK = 0x24, SD_CMDARG = 0x28, SD_CMD = 0x2c, SD_RESP0 = 0x30, SD_RINTSTS = 0x44,
	SD_STATUS = 0x48, SD_VERID = 0x6c, SD_HCON = 0x70, SD_UHS = 0x74, SD_BMOD = 0x80, SD_CLKSEL = 0xa8, SD_FIFO = 0x200,
};

#define SD_CMD_RESP     (1u << 6)
#define SD_CMD_LONG     (1u << 7)
#define SD_CMD_CRC      (1u << 8)
#define SD_CMD_DATA     (1u << 9)
#define SD_CMD_WAIT     (1u << 13)
#define SD_CMD_INIT     (1u << 15)              /* 80 clocks first */
#define SD_CMD_CLOCK    (1u << 21)              /* no command: the clock's registers are taken over */
#define SD_CMD_HOLD     (1u << 29)
#define SD_CMD_START    (1u << 31)
#define SD_R1           (SD_CMD_RESP | SD_CMD_CRC)
#define SD_R2           (SD_CMD_RESP | SD_CMD_CRC | SD_CMD_LONG)
#define SD_R3           SD_CMD_RESP

#define SD_INT_DONE     (1u << 2)
#define SD_INT_OVER     (1u << 3)
#define SD_INT_NOANSWER (1u << 8)
#define SD_INT_ERRORS   0xbbc2u                 /* not bit 10: the FIFO is full and the card's clock waits */
#define SD_R1_ERRORS    0xfd3f0000u             /* (bits 23 and 22 are about the command before) */

/*
 * The controller's source is 808 MHz at most (cmucal-vclk.c; 26 MHz if the bootloader left it on the oscillator), CLKSEL
 * makes a quarter of it, as Samsung's sdr-timing says, and CLKDIV n divides by 2n: no more than 399 kHz to find a card
 * and 20.2 MHz to read it, whichever source it is. A card in its default speed takes 25.
 */
#define SD_CLKSEL_SDR   0x03020000u             /* a quarter, drive phase 2, sample phase 0: <3 0 2 0> */
#define SD_CLKSEL_BITS  0x47cf0007u             /* those fields, and the two bits only eMMC's HS400 has */
#define SD_DIV_FIND     253u
#define SD_DIV_READ     5u
#define SD_FIND_KHZ     480u                    /* measured above it (the measure is some percent off): stop */

enum { SD_OK = 0, SD_E_NOANSWER = -1, SD_E_ERROR = -2, SD_E_TIMEOUT = -3, SD_E_STUCK = -4, SD_E_BUSY = -5, SD_E_CARD = -6,
	SD_E_CLOCK = -7, SD_E_KIND = -8 };

struct s10_sd_card {
	uint32_t cid[4], csd[4];                /* [3]: bits 127 to 96 */
	uint32_t ocr, rca, find_khz;
	uint64_t sectors;                       /* of 512 bytes */
	unsigned step;                          /* the last command sent; for the log */
	uint32_t status, answer;                /* ... RINTSTS and RESP0 after it */
	bool     blocks;                        /* addressed by the block (SDHC, SDXC), not the byte */
};

/* a bit field of the 128 bits of CID or CSD */
static inline uint32_t
sd_field(const uint32_t r[4], unsigned low, unsigned width)
{
	uint64_t v = r[low / 32];

	if (low / 32 < 3) {
		v |= (uint64_t)r[low / 32 + 1] << 32;
	}
	return (uint32_t)(v >> (low % 32)) & (uint32_t)((1ull << width) - 1);
}

/* the card's 512-byte sectors, 0: a CSD this does not know */
static inline uint64_t
sd_sectors(const uint32_t csd[4])
{
	uint32_t kind = sd_field(csd, 126, 2);

	if (kind == 1) {
		return ((uint64_t)sd_field(csd, 48, 22) + 1) * 1024;
	}
	if (kind == 0 && sd_field(csd, 80, 4) >= 9 && sd_field(csd, 80, 4) <= 11) {
		return ((uint64_t)sd_field(csd, 62, 12) + 1) << (sd_field(csd, 47, 3) + 2 + sd_field(csd, 80, 4) - 9);
	}
	return 0;
}

static inline int
sd_start(uint32_t command)
{
	uint64_t until = sd_now() + 100000;

	sd_wr(SD_CMD, SD_CMD_START | command);
	while (sd_rd(SD_CMD) & SD_CMD_START) {
		if (sd_now() > until) {
			return SD_E_STUCK;      /* no clock reaches the block */
		}
		sd_pause(1);
	}
	return SD_OK;
}

/* the card's clock: the source / 4 / (2 DIV) */
static inline int
sd_clock(uint32_t div)
{
	int e;

	sd_wr(SD_CLKENA, 0);
	sd_wr(SD_CLKSRC, 0);
	if ((e = sd_start(SD_CMD_CLOCK)) != SD_OK) {
		return e;
	}
	sd_wr(SD_CLKDIV, div);
	if ((e = sd_start(SD_CMD_CLOCK)) != SD_OK) {
		return e;
	}
	sd_wr(SD_CLKENA, 1);
	return sd_start(SD_CMD_CLOCK);
}

static inline int
sd_idle(void)
{
	uint64_t until = sd_now() + 500000;

	while (sd_rd(SD_STATUS) & 1u << 9) {
		if (sd_now() > until) {
			return SD_E_BUSY;
		}
		sd_pause(10);
	}
	return SD_OK;
}

/* A command, and its data with SD_CMD_DATA (one block of 512 bytes, into OUT). */
static inline int
sd_command(struct s10_sd_card *c, unsigned index, uint32_t argument, uint32_t flags, uint64_t *out)
{
	unsigned got = 0;
	uint64_t until;
	int e;

	c->step = index;
	c->status = c->answer = 0;
	if ((e = sd_idle()) != SD_OK) {
		return e;
	}
	sd_wr(SD_RINTSTS, 0xffffffff);
	if (flags & SD_CMD_DATA) {
		sd_wr(SD_BLKSIZ, 512);
		sd_wr(SD_BYTCNT, 512);
	}
	sd_wr(SD_CMDARG, argument);
	until = sd_now() + 100000;
	e = sd_start(SD_CMD_HOLD | SD_CMD_WAIT | flags | index);
	while (e == SD_OK) {
		c->status = sd_rd(SD_RINTSTS);
		if (c->status & SD_INT_ERRORS) {
			e = (c->status & SD_INT_ERRORS) == SD_INT_NOANSWER ? SD_E_NOANSWER : SD_E_ERROR;
			break;
		}
		while ((flags & SD_CMD_DATA) && got < 64 && !(sd_rd(SD_STATUS) & 1u << 2)) {
			out[got++] = sd_fifo();
		}
		if ((c->status & SD_INT_DONE) && (!(flags & SD_CMD_DATA) || ((c->status & SD_INT_OVER) && got == 64))) {
			break;
		}
		if (sd_now() > until + ((flags & SD_CMD_DATA) ? 400000 : 0)) {
			e = SD_E_TIMEOUT;
			break;
		}
		sd_pause(1);
	}
	c->answer = sd_rd(SD_RESP0);
	return e;
}

/* ... whose answer is the card's state */
static inline int
sd_command_r1(struct s10_sd_card *c, unsigned index, uint32_t argument, uint32_t flags, uint64_t *out)
{
	int e = sd_command(c, index, argument, SD_R1 | flags, out);

	return e == SD_OK && (c->answer & SD_R1_ERRORS) ? SD_E_CARD : e;
}

/* The controller alone: known, reset, silent, slow. The card has its power. */
static inline int
sd_controller(void)
{
	uint32_t id = sd_rd(SD_VERID), clksel = sd_rd(SD_CLKSEL);
	uint64_t until = sd_now() + 500000;

	if (id >> 16 != 0x5342 || (id & 0xffff) < 0x240a || (sd_rd(SD_HCON) >> 7 & 7) != 2) {
		return SD_E_KIND;       /* not the block this knows, or its FIFO is not 64 bits wide */
	}
	sd_wr(SD_CLKSEL, clksel & ~0xc7u);      /* (no sample phase while it is reset, as Samsung's) */
	sd_wr(SD_CTRL, 7);
	while (sd_rd(SD_CTRL) & 7) {
		if (sd_now() > until) {
			return SD_E_STUCK;
		}
		sd_pause(10);
	}
	sd_wr(SD_INTMASK, 0);
	sd_wr(SD_RINTSTS, 0xffffffff);
	sd_wr(SD_BMOD, 0);                      /* no DMA */
	sd_wr(SD_TMOUT, 0xffffffff);
	sd_wr(SD_CTYPE, 0);
	sd_wr(SD_UHS, 0);
	sd_wr(SD_CLKSEL, (clksel & ~SD_CLKSEL_BITS) | SD_CLKSEL_SDR);
	sd_wr(SD_PWREN, 1);
	return sd_clock(SD_DIV_FIND);
}

/* The card just given power, 2.8 V: found, told its number, chosen, on four lines at 20 MHz. */
static inline int
sd_find(struct s10_sd_card *c)
{
	uint32_t high = 1u << 30;
	uint64_t began, until;
	int e;

	began = sd_now();
	if ((e = sd_command(c, 0, 0, SD_CMD_INIT, NULL)) != SD_OK) {
		return e;
	}
	began = sd_now() - began;
	c->find_khz = (uint32_t)(128000 / (began ? began : 1));         /* 80 clocks and the command's 48 bits */
	if (c->find_khz > SD_FIND_KHZ) {
		return SD_E_CLOCK;
	}
	e = sd_command(c, 8, 0x1aa, SD_R1, NULL);
	if (e == SD_E_NOANSWER) {
		high = 0;               /* a card older than version 2, or none */
	} else if (e != SD_OK) {
		return e;
	} else if ((c->answer & 0xfff) != 0x1aa) {
		return SD_E_CARD;
	}
	for (until = sd_now() + 1500000;;) {
		if ((e = sd_command(c, 55, 0, SD_R1, NULL)) != SD_OK ||
		    (e = sd_command(c, 41, high | 0x00018000, SD_R3, NULL)) != SD_OK) {     /* 2.7 to 2.9 V */
			return e;
		}
		if (c->answer >> 31) {
			break;
		}
		if (sd_now() > until) {
			return SD_E_TIMEOUT;
		}
		sd_pause(10000);
	}
	c->ocr = c->answer;
	c->blocks = (c->ocr & high) != 0;
	if ((e = sd_command(c, 2, 0, SD_R2, NULL)) != SD_OK) {
		return e;
	}
	for (unsigned i = 0; i < 4; i++) {
		c->cid[i] = sd_rd(SD_RESP0 + 4 * i);
	}
	if ((e = sd_command(c, 3, 0, SD_R1, NULL)) != SD_OK) {
		return e;
	}
	c->rca = c->answer & 0xffff0000u;
	if ((e = sd_command(c, 9, c->rca, SD_R2, NULL)) != SD_OK) {
		return e;
	}
	for (unsigned i = 0; i < 4; i++) {
		c->csd[i] = sd_rd(SD_RESP0 + 4 * i);
	}
	if ((c->sectors = sd_sectors(c->csd)) == 0) {
		return SD_E_KIND;
	}
	if ((e = sd_command_r1(c, 7, c->rca, 0, NULL)) != SD_OK) {
		return e;
	}
	if (c->answer & 1u << 25) {
		return SD_E_CARD;       /* locked with a password */
	}
	if ((e = sd_command_r1(c, 55, c->rca, 0, NULL)) != SD_OK || (e = sd_command_r1(c, 6, 2, 0, NULL)) != SD_OK ||
	    (e = sd_command_r1(c, 16, 512, 0, NULL)) != SD_OK) {
		return e;
	}
	sd_wr(SD_CTYPE, 1);             /* four lines */
	return sd_clock(SD_DIV_READ);
}

static inline int
sd_read_sector(struct s10_sd_card *c, uint64_t sector, uint64_t out[64])
{
	if (sector >= c->sectors) {
		return SD_E_KIND;
	}
	return sd_command_r1(c, 17, (uint32_t)(c->blocks ? sector : sector * 512), SD_CMD_DATA, out);
}

/* ---- the first sector --------------------------------------------------------------------------------------------- */

struct s10_sd_part {
	uint8_t  type;
	uint32_t start, count;
};

static inline uint32_t
sd_le32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* what a volume's first sector says it is; NULL: none this knows */
static inline const char *
sd_volume(const uint8_t *s)
{
	if (s[510] != 0x55 || s[511] != 0xaa) {
		return NULL;
	}
	return memcmp(s + 3, "EXFAT   ", 8) == 0 ? "exFAT" : memcmp(s + 82, "FAT32   ", 8) == 0 ? "FAT32" :
	       memcmp(s + 54, "FAT1", 4) == 0 ? "FAT16" : memcmp(s + 3, "NTFS    ", 8) == 0 ? "NTFS" : NULL;
}

/* the partitions of an MBR that lie on a card of SECTORS; how many, -1: no table */
static inline int
sd_partitions(const uint8_t *s, uint64_t sectors, struct s10_sd_part part[4])
{
	int n = 0;

	if (s[510] != 0x55 || s[511] != 0xaa) {
		return -1;
	}
	for (unsigned i = 0; i < 4; i++) {
		const uint8_t *e = s + 446 + 16 * i;
		struct s10_sd_part p = { e[4], sd_le32(e + 8), sd_le32(e + 12) };

		if (p.type != 0 && p.start != 0 && p.count != 0 && (uint64_t)p.start + p.count <= sectors) {
			part[n++] = p;
		}
	}
	return n;
}

#endif /* HAKIOS_S10_SD_CORE_H */
