/*
 * The Galaxy S10's own reads of its flash (drivers/board/s10_ufs.c, as it is), against a controller and a flash made here that
 * read the request in Samsung's layout by numbers of their own: the bytes asked for and no others; no register written by the
 * look, and later only the request list's five; no command but READ(10) and TEST UNIT READY; the firmware's list back after
 * every way out; and nothing sent at all when the controller is not as expected.
 *
 *   s10_ufs_test SCENARIO
 */
#include "fakekernel.h"
#define HAKIOS_MMIO_TEST 1
#include "board/s10_ufs.c"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %d: %s\n", __LINE__, #c); } } while (0)

#define HC      0x13D60000u
#define FLASH   (64 * 4096)

static uint32_t reg[0x3000 / 4], writes, rings, refusals, taken, in_flag, ins, outs, cnr;
static uint8_t flash[FLASH], lent_area[0x4000] __attribute__((aligned(0x4000)));
static uint32_t old_list[8] __attribute__((aligned(4096)));
static uint8_t old_command[4096] __attribute__((aligned(4096)));
static bool hang, stop_sticks, list_ignored, attention, own_memory;
static uint8_t ocs, status_byte, wrong_tag;
static uint32_t residual, error_status;
static struct hakios_board s10 = { .name = "beyond1lte" };

const struct hakios_board *hakios_board(void) { return &s10; }
vm_offset_t ml_io_map(vm_offset_t pa, vm_size_t size) { (void)size; return pa; }
vm_offset_t ml_io_map_unmappable(vm_offset_t pa, vm_size_t size, unsigned int flags) { (void)size; (void)flags; return pa; }
uint64_t kvtophys(vm_offset_t va) { return va; }
boolean_t pmap_valid_address(uint64_t pa) { (void)pa; return own_memory; }
boolean_t ml_set_interrupts_enabled(boolean_t on) { (void)on; return FALSE; }

/* the controller does slot 0's request, reading it byte by byte as Samsung's does: every length and place in bytes */
static void
serve(void)
{
	const uint8_t *list = (const uint8_t *)((uint64_t)reg[0x54 / 4] << 32 | reg[0x50 / 4]);
	uint32_t d[8];
	uint8_t *c, *answer;

	memcpy(d, list, sizeof(d));
	c = (uint8_t *)((uint64_t)d[5] << 32 | d[4]);
	answer = c + (d[6] >> 16);
	CHECK((d[6] & 0xFFFF) == 1024 && d[6] >> 16 == 1024);
	CHECK((d[0] & 1u << 26) == 0 || (d[0] >> 25 & 3) == 2);         /* never data to the device */
	CHECK((d[0] >> 25 & 1) == 0 && c[0] == 1 && (c[1] & 0x20) == 0 && c[3] == 0);
	CHECK(c[16] == 0x28 || c[16] == 0x00);
	memset(answer, 0, 32);
	if (c[16] == 0x28) {
		uint32_t lba = (uint32_t)c[18] << 24 | c[19] << 16 | c[20] << 8 | c[21], blocks = c[23] << 8 | c[24];
		uint32_t want = (uint32_t)c[12] << 24 | c[13] << 16 | c[14] << 8 | c[15], at = 0;

		CHECK(want == blocks * 4096 && (d[7] & 0xFFFF) == blocks * 16 && d[7] >> 16 == 2048 && blocks <= 16);
		for (uint32_t i = 0; i < blocks; i++) {
			uint32_t p[4];

			memcpy(p, c + 2048 + 16 * i, 16);
			CHECK(p[2] == 0 && p[3] == 4095);
			if (((uint64_t)lba + i + 1) * 4096 <= FLASH) {
				memcpy((void *)((uint64_t)p[1] << 32 | p[0]), flash + (lba + i) * 4096, 4096);
			}
			at += 4096;
		}
		CHECK(at == want);
	}
	answer[0] = 0x21;
	answer[2] = c[2];
	answer[3] = wrong_tag;
	answer[7] = attention ? 2 : status_byte;
	answer[15] = (uint8_t)residual;
	attention = false;
	((uint8_t *)(uintptr_t)list)[8] = ocs;
	reg[0x58 / 4] = 0;
	reg[0x20 / 4] |= 1 | error_status;
}

uint32_t
hakios_test_rd(vm_offset_t a)
{
	if (a == 0x13C10700) {
		return 0xC00000;
	}
	CHECK(a >= HC && a < HC + 0x3000);
	CHECK(a - HC < 0x38 || a - HC > 0x48);          /* reading these clears them */
	return reg[(a - HC) / 4];
}

void
hakios_test_wr(vm_offset_t a, uint32_t v)
{
	uint32_t o = (uint32_t)(a - HC);

	writes++;
	switch (o) {
	case 0x20:
		CHECK(v == 1);
		reg[o / 4] &= ~v;
		break;
	case 0x50: case 0x54:
		CHECK((reg[0x60 / 4] & 1) == 0 && reg[0x58 / 4] == 0);
		if (!list_ignored) {
			reg[o / 4] = v;
		}
		break;
	case 0x58:
		CHECK(v == 1 && (reg[0x60 / 4] & 1) && in_flag && !taken);
		CHECK(((uint64_t)reg[0x54 / 4] << 32 | reg[0x50 / 4]) == (uintptr_t)lent_area);
		rings++;
		reg[o / 4] = 1;
		if (!hang) {
			serve();
		}
		break;
	case 0x60:
		if (!stop_sticks) {
			reg[o / 4] = v;
		}
		break;
	default:
		CHECK(!"a register that is not the request list's");
	}
}

static struct ufshc_loader offer;

static void
start(void)
{
	for (uint32_t i = 0; i < FLASH; i++) {
		flash[i] = (uint8_t)(i * 7 + i / 4096 * 31 + i / 255);
	}
	reg[0] = 1u << 24 | 0x1F;
	reg[0x30 / 4] = 0x10F;
	reg[0x34 / 4] = 1;
	reg[0x50 / 4] = (uint32_t)(uintptr_t)old_list;
	reg[0x54 / 4] = (uint32_t)((uintptr_t)old_list >> 32);
	reg[0x60 / 4] = reg[0x80 / 4] = 1;
	reg[0x1100 / 4] = reg[0x1104 / 4] = 12;
	reg[0x1140 / 4] = 0xFFFFFFFF;
	reg[0x1160 / 4] = 0xA;
	old_list[0] = 0x05000000;                       /* the firmware's last request: a read */
	old_list[4] = (uint32_t)(uintptr_t)old_command;
	old_list[5] = (uint32_t)((uintptr_t)old_command >> 32);
	old_command[0] = 1;
	old_command[1] = 0x40;
	old_command[16] = 0x28;
	offer = (struct ufshc_loader){ .hc_pa = HC, .area_pa = (uintptr_t)lent_area, .area_size = sizeof(lent_area),
		.uefi_lo = reg[0x50 / 4], .uefi_hi = reg[0x54 / 4], .take_back = &taken, .list_in = &in_flag, .switched_in = &ins,
		.switched_out = &outs, .cnr_at_switch = &cnr };
}

static bool
firmware_in(void)
{
	return reg[0x50 / 4] == (uint32_t)(uintptr_t)old_list && reg[0x54 / 4] == (uint32_t)((uintptr_t)old_list >> 32) &&
	       (reg[0x60 / 4] & 1) && !in_flag && !s10_ufs_list_in();
}

static void
look(void)
{
	offer = (struct ufshc_loader){ 0 };             /* a loader that knows nothing of the controller */
	CHECK(s10_ufs_probe(&offer, false));
	CHECK(!s10_ufs_probe(&offer, true));
	CHECK(s10_ufs_switch_out() == 0);
	s10_ufs_quiesce();
	CHECK(writes == 0 && rings == 0);
}

static void
unexpected(void)
{
	static const struct { uint32_t at, value; } wrong[] = { { 0, 0 }, { 0x34, 0 }, { 0x30, 1 }, { 0x20, 1u << 16 }, { 0x60, 0 },
		{ 0x58, 1 }, { 0x78, 1 }, { 0x1100, 0 }, { 0x1104, 16 }, { 0x1160, 0 }, { 0x1140, 0 } };

	for (unsigned i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
		uint32_t kept = reg[wrong[i].at / 4];

		reg[wrong[i].at / 4] = wrong[i].value;
		CHECK(!s10_ufs_probe(&offer, true));
		reg[wrong[i].at / 4] = kept;
	}
	own_memory = true;
	CHECK(!s10_ufs_probe(&offer, true));
	own_memory = false;
	offer.uefi_lo ^= 0x1000;
	CHECK(!s10_ufs_probe(&offer, true));
	offer.uefi_lo ^= 0x1000;
	CHECK(s10_ufs_probe(&offer, true));
	old_command[16] = 0x2A;                         /* the firmware's last request a write: it could run again */
	CHECK(s10_ufs_switch_in() != 0);
	old_command[16] = 0x28;
	taken = 1;
	CHECK(s10_ufs_switch_in() != 0);
	CHECK(writes == 0 && rings == 0 && firmware_in());
}

static void
reads(void)
{
	static uint8_t got[FLASH + 2];
	uint64_t seed = 1;

	attention = true;                               /* the first question may be answered with news */
	CHECK(s10_ufs_probe(&offer, true) && writes == 0);
	CHECK(s10_ufs_read(0, 0, got, 1) != 0 && rings == 0);
	CHECK(s10_ufs_switch_in() == 0 && s10_ufs_list_in() && ins == 1 && rings == 2);
	for (int i = 0; i < 400; i++) {
		uint64_t at, n;

		seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
		at = (seed >> 20) % (FLASH - 1);
		n = 1 + (seed >> 40) % (FLASH - at);
		memset(got, 0xEE, sizeof(got));
		CHECK(s10_ufs_read(0, at, got + 1, n) == 0);
		CHECK(memcmp(got + 1, flash + at, n) == 0 && got[0] == 0xEE && got[n + 1] == 0xEE);
	}
	CHECK(s10_ufs_read(8, 0, got, 4096) != 0);
	CHECK(s10_ufs_read(0, 4096ULL << 32, got, 4096) != 0);
	ocs = 7;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0);
	ocs = 0;
	status_byte = 2;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0);
	status_byte = 0;
	wrong_tag = 1;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0);
	wrong_tag = 0;
	residual = 1;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0);
	residual = 0;
	CHECK(s10_ufs_read(0, 0, got, 4096) == 0);
	CHECK(s10_ufs_switch_out() == 0 && firmware_in() && outs == 1);
	CHECK(s10_ufs_switch_in() == 0);
	taken = 1;                                      /* the loader takes the controller back: not one more ring */
	writes = 0;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0 && writes == 0);
	taken = 0;
	error_status = 4;                               /* an error, but it ended: no more rings, and the list still goes back */
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0);
	rings = 0;
	CHECK(s10_ufs_read(0, 0, got, 4096) != 0 && rings == 0);
	s10_ufs_quiesce();
	CHECK(firmware_in() && s10_ufs_read(0, 0, got, 1) != 0 && s10_ufs_switch_in() != 0);
}

static void
no_proof(void)
{
	CHECK(s10_ufs_probe(&offer, true));
	status_byte = 2;                                /* never ready: the list goes back out */
	CHECK(s10_ufs_switch_in() != 0 && firmware_in());
	status_byte = 0;
	stop_sticks = true;                             /* the list does not stop: left as it was */
	CHECK(s10_ufs_switch_in() != 0);
	CHECK(reg[0x50 / 4] == (uint32_t)(uintptr_t)old_list && (reg[0x60 / 4] & 1));
}

static void
ignored(void)
{
	CHECK(s10_ufs_probe(&offer, true));
	list_ignored = true;
	CHECK(s10_ufs_switch_in() != 0 && rings == 0 && firmware_in());
}

static void
stuck(void)
{
	uint8_t got;

	CHECK(s10_ufs_probe(&offer, true) && s10_ufs_switch_in() == 0);
	hang = true;
	CHECK(s10_ufs_read(0, 0, &got, 1) != 0);
	rings = 0;
	CHECK(s10_ufs_list_in() && s10_ufs_switch_out() != 0 && s10_ufs_read(0, 0, &got, 1) != 0 && s10_ufs_switch_in() != 0);
	CHECK(rings == 0 && in_flag == 1);              /* the loader still reads that the list is in, and takes it back */
}

/* the last check before the doorbell, over every command there is */
static void
only_reads(void)
{
	uint8_t c[32] = { 1 };
	unsigned passed = 0;

	for (unsigned op = 0; op < 256; op++) {
		c[16] = (uint8_t)op;
		passed += s10_ufs_only_reads(2u << 25, c);
		CHECK(!s10_ufs_only_reads(1u << 25, c) && !s10_ufs_only_reads(3u << 25, c) && !s10_ufs_only_reads(2u << 28, c));
		c[1] = 0x20;
		CHECK(!s10_ufs_only_reads(2u << 25, c));
		c[1] = 0;
		c[0] = 0x16;                            /* a query */
		CHECK(!s10_ufs_only_reads(2u << 25, c));
		c[0] = 1;
	}
	CHECK(passed == 5);
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } all[] = { { "look", look }, { "unexpected", unexpected },
		{ "reads", reads }, { "no_proof", no_proof }, { "ignored", ignored }, { "stuck", stuck }, { "only_reads", only_reads } };

	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
		if (argc < 2) {
			printf("%s\n", all[i].name);
		} else if (strcmp(argv[1], all[i].name) == 0) {
			start();
			all[i].run();
			printf("%s: %s\n", all[i].name, failures ? "FAILED" : "ok");
			return failures != 0;
		}
	}
	return argc >= 2;
}
