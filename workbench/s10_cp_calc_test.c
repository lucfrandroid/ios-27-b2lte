/* The Galaxy S10 modem's sums (drivers/board/s10_cp_calc.h): the firmware's table, its memory map, ranges, messages. */
#include <assert.h>
#include <stdio.h>
#include "../drivers/board/s10_cp_calc.h"

static void
put(uint8_t *at, uint32_t value)
{
	memcpy(at, &value, 4);
}

static void
put_entry(uint8_t *toc, unsigned n, const char *name, uint32_t offset, uint32_t load, uint32_t size)
{
	memset(toc + n * 32, 0, 32);
	memcpy(toc + n * 32, name, strlen(name));
	put(toc + n * 32 + 12, offset);
	put(toc + n * 32 + 16, load);
	put(toc + n * 32 + 20, size);
}

int
main(void)
{
	uint8_t toc[CP_TOC_BYTES] = { 0 }, raw[CP_MAP_BYTES] = { 0 };
	struct cp_toc_entry entry[CP_TOC_ENTRIES];
	struct cp_map map;

	assert(cp_toc_read(toc, entry) == 0);
	put_entry(toc, 0, "TOC", 0, 0, 0x420);
	put_entry(toc, 1, "BOOT", 0x420, 0x40000000, 0x1000);
	put_entry(toc, 2, "NV", 0, 0x40100000, 0x100000);
	put_entry(toc, 3, "MAIN", 0x2000, 0x40010000, 0xFFFFF000);
	assert(cp_toc_read(toc, entry) == 4);
	assert(cp_toc_find(entry, 4, "BOOT") == &entry[1] && cp_toc_find(entry, 4, "BOO") == NULL);
	assert(cp_toc_place(&entry[1], 0x1420) == CP_IN_PARTITION && cp_toc_place(&entry[1], 0x141F) == CP_BAD);
	assert(cp_toc_place(&entry[2], 1 << 20) == CP_ELSEWHERE && cp_toc_place(&entry[3], 52428800) == CP_BAD);
	toc[4 * 32] = 0xC5;                     /* a signature right after the last entry */
	assert(cp_toc_read(toc, entry) == 4);
	for (unsigned i = 1; i < CP_TOC_ENTRIES; i++) {
		put_entry(toc, i, "TWELVELETTER", 1, 2, 3);
	}
	assert(cp_toc_read(toc, entry) == CP_TOC_ENTRIES && strlen(entry[15].name) == 11);

	/* where sections go: the phone's own table (boot-hw61) */
	{
		const struct cp_toc_entry boot = { "BOOT", 0x420, 0x40000000, 0x1FF0, 1, 1 };
		struct cp_toc_entry e = { "MAIN", 0x2420, 0x40010000, 0x262D250, 1, 2 };
		uint32_t at = 0;

		assert(cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at) && at == 0x10000);
		e.load = 0x40002000;            /* over the BOOT that S-Boot left */
		assert(!cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at));
		e.load = 0x3FFFFFFF;
		assert(!cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at));
		e = (struct cp_toc_entry){ "VSS", 0x262F680, 0x47800000, 0x5DFBC0, 1, 3 };
		assert(cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at) && at == 0x7800000);
		e.size = 0x800001;
		assert(!cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at));
		e.size = 0xFFFFFFFF;
		assert(!cp_load_offset(&e, &boot, 0x2410, 0x8000000, &at));
	}

	/* the modem's window against its neighbours */
	assert(!cp_ranges_meet(0xF0000000, 0xB900000, 0xFB900000, 0x2000000));
	assert(cp_ranges_meet(0xF0000000, 0xB900000, 0xFB8FFFFF, 1) && cp_ranges_meet(0xFB8FFFFF, 1, 0xF0000000, 0xB900000));
	assert(cp_ranges_meet(0xF0000000, 0xB900000, 0x80000000, 0x100000000) && !cp_ranges_meet(0xF0000000, 0xB900000, 0xF0000000, 0));
	assert(cp_ranges_meet(~0ull - 1, 2, ~0ull, 1));

	/* as the phone's kernel printed it, its first two parts */
	put(raw, 0x4D454D30);                   /* "MEM0" */
	put(raw + 4, 0x7800000);
	put(raw + 8, 0x4100000);
	put(raw + 12, 2);
	put(raw + 16, 0x00565353);              /* "\0VSS" */
	put(raw + 20, 0x7800000);
	put(raw + 24, 0x800000);
	put(raw + 28, 0x00495043);
	put(raw + 32, 0xB200000);
	put(raw + 36, 0x500000);
	assert(cp_map_read(raw, &map) && map.count == 2 && map.dram == 0x7800000);
	assert(strcmp(map.part[0].tag, ".VSS") == 0 && strcmp(map.part[1].tag, ".IPC") == 0 && map.part[1].at == 0xB200000);
	assert(cp_map_within(&map, 0xD900000, 0x1600000) && !cp_map_within(&map, 0xB6FFFFF, 0x1600000));
	put(raw + 28, 0x005A4D43);              /* "\0ZMC", as on the phone (boot-hw63) */
	put(raw + 32, 0x50000000);
	put(raw + 36, 0x1600000);
	assert(cp_map_read(raw, &map) && cp_map_within(&map, 0xD900000, 0x1600000) && !cp_map_within(&map, 0xD900000, 0x15FFFFF));
	put(raw + 32, 0x60000000);
	assert(cp_map_read(raw, &map) && !cp_map_within(&map, 0xD900000, 0x1600000));
	put(raw + 12, 11);
	assert(!cp_map_read(raw, &map));

	assert(strcmp(cp_message_name(0xC1), "INIT_START") == 0 && strcmp(cp_message_name(0xC8), "PHONE_START") == 0);
	assert(strcmp(cp_message_name(0), "none") == 0 && strcmp(cp_message_name(0x83), "data") == 0);
	puts("s10_cp_calc_test: the table, the map, the ranges and the messages: good");
	return 0;
}
