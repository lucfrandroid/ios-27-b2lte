/*
 * drivers/board/s10_sd_core.h on a computer, against a controller and a card made here: a card is found, its size and first
 * sector are read, no command that writes is ever sent, the clock stays under the card's limits, and a card that is
 * missing, locked, silent or too fast ends the search.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t reg[0x80];
static uint64_t clock_us;
static unsigned failures, fifo_at, fifo_words, polls, stops;
static uint32_t source_khz = 800000, status, sent;
static uint8_t disk[4096][512];
static bool idle_bit_ok, selected, wide, app;

/* the card */
static struct { bool absent, v1, locked, silent_data; unsigned busy, bad_reads; uint32_t csd[4]; } card;

#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t
card_khz(void)
{
	uint32_t in = source_khz / ((reg[0xa8 / 4] >> 24 & 7) + 1), n = reg[8 / 4];

	return n ? in / (2 * n) : in;
}

static void
command(uint32_t c)
{
	unsigned index = c & 63;
	uint32_t a = reg[0x28 / 4], *r = &reg[0x30 / 4];
	bool is_app = app;

	if (c & 1u << 21) {
		return;
	}
	CHECK(reg[0x10 / 4] == 1);              /* the clock runs */
	CHECK((c & 1u << 29) && !(c & 1u << 10));       /* never "write" */
	CHECK(card_khz() <= (selected ? 25000u : 400u) || source_khz > 808000);
	sent |= 1u << (index & 31);
	clock_us += ((c & 1u << 15) ? 128 : 48) * 1000 / card_khz();
	app = false;
	status = 1u << 2;
	if (index == 0) {
		idle_bit_ok = (c & 1u << 15) != 0;
		return;
	}
	if (card.absent || (index == 8 && card.v1)) {
		status |= 1u << 8;
		return;
	}
	r[0] = 0x900;
	switch (index) {
	case 8: r[0] = a & 0xfff; break;
	case 55: app = true; break;
	case 41:
		CHECK(is_app && (a & 0x00ff8000) == 0x18000 && (a >> 30 & 1) == !card.v1);
		r[0] = 0x00ff8000 | (card.busy ? 0 : 1u << 31 | (card.v1 ? 0 : 1u << 30));
		card.busy -= card.busy != 0;
		break;
	case 2: r[3] = 0x03534453; r[2] = 0x43313647; r[1] = 0x80123456; r[0] = 0x7801234f; break;
	case 3: r[0] = 0xb3680500; break;
	case 9: CHECK(a == 0xb3680000); memcpy(r, card.csd, 16); break;
	case 7: CHECK(a == 0xb3680000); r[0] |= card.locked ? 1u << 25 : 0; break;
	case 6: CHECK(is_app && a == 2); wide = true; break;
	case 16: CHECK(a == 512); selected = true; break;
	case 17: case 18:
		CHECK(wide && reg[0x18 / 4] == 1 && reg[0x1c / 4] == 512 && (c & 1u << 9));
		CHECK(index == 17 ? reg[0x20 / 4] == 512 && !(c & 1u << 12) : reg[0x20 / 4] % 512 == 0 && (c & 1u << 12));
		fifo_at = (card.v1 ? a / 512 : a) * 64;
		fifo_words = card.silent_data ? 0 : reg[0x20 / 4] / 8;
		status |= card.silent_data ? 0 : 1u << 3 | (index == 18 ? 1u << 14 : 0);
		if (card.bad_reads != 0) {
			card.bad_reads--;
			status |= 1u << 7;      /* a block's CRC is wrong */
		}
		break;
	case 12: CHECK((c & 1u << 14) && !(c & 1u << 13)); fifo_words = 0; stops++; break;
	default: CHECK(!"a command nobody expects");
	}
}

static uint32_t
sd_rd(uint32_t o)
{
	polls++;
	switch (o) {
	case 0x44: return status;
	case 0x48: return fifo_words ? (fifo_words < 5 ? fifo_words : 5) << 17 : 1u << 2;
	case 0x6c: return 0x5342270a;
	case 0x70: return 0x08e42541;
	case 0x00: case 0x2c: return 0;
	}
	return reg[o / 4];
}

static void
sd_wr(uint32_t o, uint32_t v)
{
	reg[o / 4] = v;
	if (o == 0x44) {
		status &= ~v;
	} else if (o == 0x2c) {
		command(v);
	}
}

static uint64_t
sd_fifo(void)
{
	uint64_t v;

	memcpy(&v, &disk[0][0] + 8 * (size_t)fifo_at++, 8);
	fifo_words--;
	return v;
}

static uint64_t sd_now(void) { return clock_us; }
static void sd_pause(uint32_t us) { clock_us += us; }

#include "../drivers/board/s10_sd_core.h"

static int
find(struct s10_sd_card *c)
{
	int e;

	memset(c, 0, sizeof(*c));
	selected = wide = app = false;
	fifo_words = 0;
	e = sd_controller();
	return e == SD_OK ? sd_find(c) : e;
}

int
main(void)
{
	static const uint32_t csd_64g[4] = { 0x0a404001, 0xdb377f80, 0x5b590001, 0x400e0032 };
	struct s10_sd_card c;
	struct s10_sd_part p[SD_PARTS];
	static uint64_t out[64], many[SD_BLOCKS * 64];
	uint8_t *s = disk[0], *v = disk[2048];

	/* CSD 2.0: C_SIZE 0x1db37 = 121655 -> 121656 x 512 KB */
	memcpy(card.csd, csd_64g, 16);
	card.busy = 3;
	CHECK(find(&c) == SD_OK && idle_bit_ok && c.blocks && c.sectors == 121656ull * 1024);
	CHECK(c.find_khz > 300 && c.find_khz <= 400);
	CHECK(sd_field(c.cid, 120, 8) == 3 && sd_field(c.cid, 96, 8) == 'S' && sd_field(c.cid, 12, 8) == 0x12);

	/* a table: an exFAT volume, and one that goes past the card's end */
	s[510] = 0x55; s[511] = 0xaa;
	memcpy(s + 446, (const uint8_t[16]){ 0, 0, 0, 0, 7, 0, 0, 0, 0, 8, 0, 0, 0, 0, 0x10, 0 }, 16);
	memcpy(s + 462, (const uint8_t[16]){ 0, 0, 0, 0, 12, 0, 0, 0, 0, 8, 0, 0, 0xff, 0xff, 0xff, 0xff }, 16);
	v[0] = 0xeb; v[510] = 0x55; v[511] = 0xaa;
	memcpy(v + 3, "EXFAT   ", 8);
	CHECK(sd_parts(&c, out, p) == 2 && p[0].type == 7 && p[0].start == 2048 && p[0].count == 0x100000 && p[0].wrong == NULL);
	CHECK(strcmp(p[0].volume, "exFAT") == 0 && p[1].type == 12 && p[1].wrong != NULL && p[1].volume == NULL);
	CHECK(sd_choose(p, 2) == 0 && sd_choose(p + 1, 1) == -1);

	/* many sectors at once, right after an error and across it */
	for (unsigned i = 0; i < 512 * SD_BLOCKS; i++) {
		((uint8_t *)disk)[3000 * 512 + i] = (uint8_t)(i * 31 >> 3);
	}
	CHECK(sd_read(&c, 3000, SD_BLOCKS, many) == SD_OK && memcmp(many, disk[3000], sizeof(many)) == 0 && stops == 0);
	memset(many, 0, sizeof(many));
	card.bad_reads = 1;
	CHECK(sd_read(&c, 3000, 5, many) == SD_OK && memcmp(many, disk[3000], 5 * 512) == 0 && stops == 1);
	card.bad_reads = 2;
	CHECK(sd_read(&c, 3000, 5, many) == SD_E_ERROR);
	CHECK(sd_read(&c, c.sectors, 1, out) == SD_E_KIND && sd_read(&c, c.sectors - 1, 2, out) == SD_E_KIND);
	CHECK(sd_read(&c, 0, SD_BLOCKS + 1, out) == SD_E_KIND && sd_read(&c, 0, 0, out) == SD_E_KIND);
	card.silent_data = true;
	CHECK(sd_parts(&c, out, p) == SD_E_TIMEOUT);
	card.silent_data = false;

	/* a GPT behind its MBR, whose one entry is as long as can be: an EFI volume, not chosen, then one of data */
	memset(s + 446, 0, 64);
	memcpy(s + 446, (const uint8_t[16]){ 0, 0, 2, 0, 0xee, 0xff, 0xff, 0xff, 1, 0, 0, 0, 0xff, 0xff, 0xff, 0xff }, 16);
	CHECK(sd_parts(&c, out, p) == SD_E_KIND);       /* (no GPT there) */
	memcpy(disk[1], "EFI PART", 8);
	disk[1][72] = 2; disk[1][80] = 128; disk[1][84] = 128;
	memcpy(disk[2], (const uint8_t[4]){ 0x28, 0x73, 0x2a, 0xc1 }, 4);
	disk[2][33] = 1; disk[2][41] = 2;               /* 256 to 512 */
	memcpy(disk[3], (const uint8_t[4]){ 0xa2, 0xa0, 0xd0, 0xeb }, 4);       /* the fifth */
	disk[3][33] = 8; disk[3][41] = 0x10;            /* 2048 to 4096 */
	memcpy(disk[256], (const uint8_t[]){ 0xeb, 0x58, 0x90, 'B', 'S', 'D', ' ', ' ', '4', '.', '4', 0, 2, 1, 32, 0, 2, 0, 0, 0, 0, 0xf0 }, 22);
	disk[256][510] = 0x55; disk[256][511] = 0xaa;
	CHECK(sd_parts(&c, out, p) == 2 && p[0].type == SD_TYPE_EFI && p[0].start == 256 && p[0].count == 257);
	CHECK(strcmp(p[0].volume, "FAT32") == 0 && p[1].start == 2048 && p[1].count == 2049 && sd_choose(p, 2) == 1);

	/* a table with nothing in it; a card that is one FAT volume, its name not written; neither */
	memset(s + 446, 0, 64);
	CHECK(sd_parts(&c, out, p) == 0);
	memcpy(s, disk[256], 512);
	CHECK(sd_parts(&c, out, p) == 1 && p[0].type == 0 && p[0].start == 0 && p[0].count == c.sectors && sd_choose(p, 1) == 0);
	s[17] = 2; s[22] = 9;
	CHECK(strcmp(sd_volume(s), "FAT16") == 0);
	s[510] = 0;
	CHECK(sd_parts(&c, out, p) == SD_E_KIND);

	CHECK(sd_read_div(23) == 0 && sd_read_div(39) == 0 && sd_read_div(40) == 1 && sd_read_div(399) == 6);

	/* the bootloader's clock is the oscillator: slow, and found all the same */
	source_khz = 26000;
	CHECK(find(&c) == SD_OK);
	/* ... or faster than the table knows */
	source_khz = 1200000;
	CHECK(find(&c) == SD_E_CLOCK);
	source_khz = 808000;

	/* 2 GB, version 1: C_SIZE 3751, C_SIZE_MULT 7, READ_BL_LEN 10; addressed by the byte */
	card.v1 = true;
	memcpy(card.csd, (const uint32_t[4]){ 0, 0xc0000000u | 7u << 15, 10u << 16 | 3751u >> 2, 0 }, 16);
	CHECK(find(&c) == SD_OK && !c.blocks && c.sectors == 3752ull * 1024);
	CHECK(sd_read(&c, 2048, 1, out) == SD_OK && memcmp(out, v, 512) == 0);
	card.v1 = false;
	card.csd[3] = 0x80000000;               /* a CSD of version 3 */
	CHECK(find(&c) == SD_E_KIND);
	memcpy(card.csd, csd_64g, 16);
	card.locked = true;
	CHECK(find(&c) == SD_E_CARD && c.step == 7);
	card.locked = false;
	card.absent = true;
	CHECK(find(&c) == SD_E_NOANSWER);
	card.absent = false;
	card.busy = 1000;
	CHECK(find(&c) == SD_E_TIMEOUT && c.step == 41);

	CHECK((sent & (1u << 24 | 1u << 25)) == 0);
	fprintf(stderr, "s10_sd_test: %s\n", failures ? "FAILED" : "ok");
	return failures != 0;
}
