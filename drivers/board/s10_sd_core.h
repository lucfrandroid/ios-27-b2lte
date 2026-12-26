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
#define SD_CMD_AUTOSTOP (1u << 12)              /* command 12 by itself after the last block */
#define SD_CMD_WAIT     (1u << 13)
#define SD_CMD_ABORT    (1u << 14)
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
#define SD_INT_STOPPED  (1u << 14)              /* the command 12 by itself is answered */
#define SD_INT_ERRORS   0xbbc2u                 /* not bit 10: the FIFO is full and the card's clock waits */
#define SD_R1_ERRORS    0xfd3f0000u             /* (bits 23 and 22 are about the command before) */

/*
 * The controller's source is 808 MHz at most (cmucal-vclk.c; 26 MHz if the bootloader left it on the oscillator), CLKSEL
 * makes a quarter of it, as Samsung's sdr-timing says, and CLKDIV n divides by 2n (0: by nothing): no more than 399 kHz to
 * find a card, whichever source it is. To read, what was measured then says how fast the source is (the phone's bootloader
 * leaves it at some 50 MHz): 20 MHz at most. A card in its default speed takes 25.
 */
#define SD_CLKSEL_SDR   0x03020000u             /* a quarter, drive phase 2, sample phase 0: <3 0 2 0> */
#define SD_CLKSEL_BITS  0x47cf0007u             /* those fields, and the two bits only eMMC's HS400 has */
#define SD_DIV_FIND     253u
#define SD_READ_KHZ     20000u
#define SD_BLOCKS       128u                    /* the most in one command */
#define SD_FIND_KHZ     480u                    /* measured above it (the measure is some percent off): stop */

enum { SD_OK = 0, SD_E_NOANSWER = -1, SD_E_ERROR = -2, SD_E_TIMEOUT = -3, SD_E_STUCK = -4, SD_E_BUSY = -5, SD_E_CARD = -6,
	SD_E_CLOCK = -7, SD_E_KIND = -8 };

struct s10_sd_card {
	uint32_t cid[4], csd[4];                /* [3]: bits 127 to 96 */
	uint32_t ocr, rca, find_khz;
	uint64_t sectors;                       /* of 512 bytes */
	unsigned step;                          /* the last command sent; for the log */
	uint32_t status, answer;                /* ... RINTSTS and RESP0 after it */
	uint32_t count;                         /* the blocks of the next command with data */
	uint32_t looks, empty, full;            /* looks at the FIFO, and those that found nothing in it, or no room */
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

/* A command, and its data with SD_CMD_DATA (c->count blocks of 512 bytes, into OUT). */
static inline int
sd_command(struct s10_sd_card *c, unsigned index, uint32_t argument, uint32_t flags, uint64_t *out)
{
	const unsigned words = flags & SD_CMD_DATA ? 64 * c->count : 0;
	const uint32_t done = SD_INT_DONE | (words ? SD_INT_OVER : 0) | (flags & SD_CMD_AUTOSTOP ? SD_INT_STOPPED : 0);
	unsigned got = 0;
	uint64_t until;
	int e;

	c->step = index;
	c->status = c->answer = 0;
	if (index != 12 && (e = sd_idle()) != SD_OK) {
		return e;
	}
	sd_wr(SD_RINTSTS, 0xffffffff);
	if (words) {
		sd_wr(SD_BLKSIZ, 512);
		sd_wr(SD_BYTCNT, 8 * words);
	}
	sd_wr(SD_CMDARG, argument);
	until = sd_now() + 100000;
	e = sd_start(SD_CMD_HOLD | (index == 12 ? SD_CMD_ABORT : SD_CMD_WAIT) | flags | index);
	while (e == SD_OK) {
		c->status = sd_rd(SD_RINTSTS);
		if (c->status & SD_INT_ERRORS) {
			e = (c->status & SD_INT_ERRORS) == SD_INT_NOANSWER ? SD_E_NOANSWER : SD_E_ERROR;
			break;
		}
		if (got < words) {
			const uint32_t state = sd_rd(SD_STATUS);

			/* (how many words of 64 bits wait there, bits 29:17: one look for all of them, not one each) */
			c->looks++;
			c->empty += state >> 2 & 1;
			c->full += state >> 3 & 1;
			for (uint32_t n = state >> 17 & 0x1fff; n > 0 && got < words; n--) {
				out[got++] = sd_fifo();
			}
		}
		if ((c->status & done) == done && got == words) {
			break;
		}
		if (sd_now() > until + (words ? 400000 : 0)) {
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

/* CLKDIV to read with, from the clock measured with SD_DIV_FIND */
static inline uint32_t
sd_read_div(uint32_t find_khz)
{
	uint32_t khz = find_khz * 2 * SD_DIV_FIND;

	return khz <= SD_READ_KHZ ? 0 : (khz + 2 * SD_READ_KHZ - 1) / (2 * SD_READ_KHZ);
}

/* The card just given power, 2.8 V: found, told its number, chosen, on four lines at 20 MHz at most. */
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
	return sd_clock(sd_read_div(c->find_khz));
}

/* COUNT sectors, SD_BLOCKS at most; after an error the card is told to stop, and asked once more */
static inline int
sd_read(struct s10_sd_card *c, uint64_t sector, uint32_t count, uint64_t *out)
{
	const uint32_t at = (uint32_t)(c->blocks ? sector : sector * 512);
	int e = SD_E_KIND;

	if (count == 0 || count > SD_BLOCKS || sector >= c->sectors || count > c->sectors - sector) {
		return SD_E_KIND;
	}
	for (unsigned tries = 0; tries < 2; tries++) {
		struct s10_sd_card stop = *c;
		uint64_t until;

		c->count = count;
		e = count == 1 ? sd_command_r1(c, 17, at, SD_CMD_DATA, out) :
		    sd_command_r1(c, 18, at, SD_CMD_DATA | SD_CMD_AUTOSTOP, out);
		if (e == SD_OK) {
			break;
		}
		(void)sd_command(&stop, 12, 0, SD_R1, NULL);
		sd_wr(SD_CTRL, sd_rd(SD_CTRL) | 2);     /* what is left in the FIFO goes */
		for (until = sd_now() + 100000; (sd_rd(SD_CTRL) & 2) && sd_now() < until;) {
			sd_pause(10);
		}
	}
	return e;
}

/* ---- what is on the card ------------------------------------------------------------------------------------------- */

#define SD_PARTS        8
#define SD_TYPE_GPT     0xeeu
#define SD_TYPE_EFI     0xc12a7328u             /* (a GPT's types: the first four bytes of the GUID) */

struct s10_sd_part {
	uint32_t type;                          /* 0: the whole card is one volume */
	uint64_t start, count;
	const char *wrong;                      /* why it is not looked into, or NULL */
	const char *volume;                     /* the file system its first sector names, or NULL */
};

static inline uint32_t
sd_le32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t
sd_le64(const uint8_t *p)
{
	return sd_le32(p) | (uint64_t)sd_le32(p + 4) << 32;
}

/* what a volume's first sector says it is; NULL: none this knows. The name FAT writes is optional: its numbers are not. */
static inline const char *
sd_volume(const uint8_t *s)
{
	const uint32_t bytes = s[11] | (uint32_t)s[12] << 8, cluster = s[13];

	if (s[510] != 0x55 || s[511] != 0xaa || (s[0] != 0xeb && s[0] != 0xe9)) {
		return NULL;
	}
	if (memcmp(s + 3, "EXFAT   ", 8) == 0) {
		return "exFAT";
	}
	if (memcmp(s + 3, "NTFS    ", 8) == 0) {
		return "NTFS";
	}
	if (bytes < 512 || bytes > 4096 || (bytes & (bytes - 1)) || cluster == 0 || (cluster & (cluster - 1)) ||
	    (s[14] | s[15]) == 0 || s[16] == 0 || s[16] > 2 || s[21] < 0xf0) {
		return NULL;
	}
	return (s[17] | s[18]) == 0 && (s[22] | s[23]) == 0 ? "FAT32" : "FAT16";
}

static inline const char *
sd_part_wrong(uint64_t start, uint64_t count, uint64_t sectors)
{
	return start == 0 ? "it starts at 0" : count == 0 ? "it is empty" : start >= sectors ? "it starts past the card's end" :
	       count > sectors - start ? "it ends past the card's end" : NULL;
}

/* A GPT's partitions, through BUFFER; how many, or an error (SD_E_KIND: it is not one) */
static inline int
sd_gpt(struct s10_sd_card *c, uint64_t buffer[64], struct s10_sd_part part[SD_PARTS])
{
	const uint8_t *s = (const uint8_t *)buffer;
	uint64_t at;
	uint32_t entries, size;
	int n = 0, e = sd_read(c, 1, 1, buffer);

	if (e != SD_OK) {
		return e;
	}
	at = sd_le64(s + 72);
	entries = sd_le32(s + 80);
	size = sd_le32(s + 84);
	if (memcmp(s, "EFI PART", 8) != 0 || size < 128 || size > 512 || (size & (size - 1))) {
		return SD_E_KIND;
	}
	for (uint32_t i = 0; i < entries && i < 128 && n < SD_PARTS; i++) {
		const uint8_t *p = s + i * size % 512;

		if (i * size % 512 == 0 && (e = sd_read(c, at + i * size / 512, 1, buffer)) != SD_OK) {
			return e;
		}
		if (sd_le64(p) == 0 && sd_le64(p + 8) == 0) {
			continue;
		}
		part[n] = (struct s10_sd_part){ .type = sd_le32(p), .start = sd_le64(p + 32) };
		part[n].count = sd_le64(p + 40) >= part[n].start ? sd_le64(p + 40) - part[n].start + 1 : 0;
		part[n].wrong = sd_part_wrong(part[n].start, part[n].count, c->sectors);
		n++;
	}
	return n;
}

/*
 * The card's volumes: the whole of it as one, or the partitions of its table (MBR or GPT), each with what its first sector
 * says. How many; 0: a table with nothing in it; an error, SD_E_KIND for a first sector that is neither. BUFFER is left
 * with sector 0 when the answer is 0 or SD_E_KIND.
 */
static inline int
sd_parts(struct s10_sd_card *c, uint64_t buffer[64], struct s10_sd_part part[SD_PARTS])
{
	const uint8_t *s = (const uint8_t *)buffer;
	int n = 0, e = sd_read(c, 0, 1, buffer);

	if (e != SD_OK) {
		return e;
	}
	if (s[510] != 0x55 || s[511] != 0xaa) {
		return SD_E_KIND;
	}
	part[0] = (struct s10_sd_part){ .count = c->sectors, .volume = sd_volume(s) };
	if (part[0].volume != NULL) {
		return 1;
	}
	for (unsigned i = 0; i < 4; i++) {
		const uint8_t *p = s + 446 + 16 * i;

		if (p[4] == SD_TYPE_GPT) {
			/* (the size it has here is all ones on a large card, or on any: it is not looked at) */
			n = sd_gpt(c, buffer, part);
			break;
		}
		if (p[4] != 0) {
			part[n] = (struct s10_sd_part){ .type = p[4], .start = sd_le32(p + 8), .count = sd_le32(p + 12) };
			part[n].wrong = sd_part_wrong(part[n].start, part[n].count, c->sectors);
			n++;
		}
	}
	if (n <= 0 && (e = sd_read(c, 0, 1, buffer)) != SD_OK) {
		return e;
	}
	for (int i = 0; i < n; i++) {
		if (part[i].wrong == NULL) {
			if ((e = sd_read(c, part[i].start, 1, buffer)) != SD_OK) {
				return e;
			}
			part[i].volume = sd_volume(s);
		}
	}
	return n;
}

/* the one to show: the first whole volume iOS knows how to read, but not a GPT's EFI one; -1: none */
static inline int
sd_choose(const struct s10_sd_part *part, int n)
{
	for (int i = 0; i < n; i++) {
		if (part[i].wrong == NULL && part[i].type != SD_TYPE_EFI && part[i].volume != NULL &&
		    strcmp(part[i].volume, "NTFS") != 0) {
			return i;
		}
	}
	return -1;
}

#endif /* HAKIOS_S10_SD_CORE_H */
