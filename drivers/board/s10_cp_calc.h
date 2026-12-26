/*
 * The Galaxy S10 modem's sums (s10_cp.c), apart from the kernel so that they are tested on a host
 * (workbench/s10_cp_calc_test.c): the firmware's table of contents, the memory map inside the firmware, which ranges of
 * memory meet, the mailbox's messages. Layouts as Samsung's modem_v1 driver has them (LineageOS
 * android_kernel_samsung_exynos9820, GPL-2.0: read as data, nothing copied) and as Jesvi's tools/cellular/shannon.py
 * reads the Galaxy S20's table (MIT).
 */
#ifndef HAKIOS_S10_CP_CALC_H
#define HAKIOS_S10_CP_CALC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CP_TOC_BYTES    512u
#define CP_TOC_ENTRIES  (CP_TOC_BYTES / 32)
#define CP_MAP_IN_BOOT  0xA0u           /* the memory map, in the BOOT section */
#define CP_MAP_BYTES    (16u + 10 * 12)

struct cp_toc_entry {
	char name[12];
	uint32_t offset, load, size, crc, id;
};

enum cp_place { CP_IN_PARTITION, CP_ELSEWHERE, CP_BAD };

/* its entries, 0 if this is no table: it starts with an entry for itself and ends at an empty one or after 512 bytes */
static inline unsigned
cp_toc_read(const uint8_t *bytes, struct cp_toc_entry entry[CP_TOC_ENTRIES])
{
	unsigned n = 0;

	_Static_assert(sizeof(struct cp_toc_entry) == 32, "an entry is 32 bytes");
	if (memcmp(bytes, "TOC", 4) != 0) {
		return 0;
	}
	for (; n < CP_TOC_ENTRIES && bytes[n * 32] != 0; n++) {
		memcpy(&entry[n], bytes + n * 32, 32);
		entry[n].name[11] = 0;
		for (char *c = entry[n].name; *c != 0; c++) {
			if (*c < ' ' || *c > '~') {
				return n;               /* what follows the table is not part of it */
			}
		}
	}
	return n;
}

static inline const struct cp_toc_entry *
cp_toc_find(const struct cp_toc_entry *entry, unsigned n, const char *name)
{
	for (unsigned i = 0; i < n; i++) {
		if (strcmp(entry[i].name, name) == 0) {
			return &entry[i];
		}
	}
	return NULL;
}

/* the modem's settings (NV) have an entry without an offset: they are in EFS, which nothing here reads */
static inline enum cp_place
cp_toc_place(const struct cp_toc_entry *e, uint64_t partition)
{
	if (e->offset == 0 || e->size == 0) {
		return CP_ELSEWHERE;
	}
	return e->offset <= partition && e->size <= partition - e->offset ? CP_IN_PARTITION : CP_BAD;
}

static inline bool
cp_ranges_meet(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size)
{
	return a_size != 0 && b_size != 0 && (a <= b ? b - a < a_size : a - b < b_size);
}

struct cp_map {
	uint32_t version, dram, extra, count;
	struct {
		char tag[5];
		uint32_t at, size;
	} part[10];
};

/*
 * Where in the modem's memory a section goes: as far from its start as its address is from BOOT's. From `first` on (what
 * S-Boot left there is before it), and all of it within `room`.
 */
static inline bool
cp_load_offset(const struct cp_toc_entry *e, const struct cp_toc_entry *boot, uint32_t first, uint32_t room, uint32_t *at)
{
	if (e->size == 0 || e->load < boot->load) {
		return false;
	}
	*at = e->load - boot->load;
	return *at >= first && *at <= room && e->size <= room - *at;
}

/* The memory map in the firmware, whose parts may be outside the window. Tags are text stored as big-endian words. */
static inline bool
cp_map_read(const uint8_t *bytes, struct cp_map *map)
{
	memset(map, 0, sizeof(*map));
	memcpy(map, bytes, 16);
	if (map->count == 0 || map->count > 10) {
		return false;
	}
	for (uint32_t i = 0; i < map->count; i++) {
		uint32_t word[3];

		memcpy(word, bytes + 16 + i * 12, 12);
		for (unsigned c = 0; c < 4; c++) {
			char letter = (char)(word[0] >> (24 - 8 * c));

			map->part[i].tag[c] = letter >= ' ' && letter <= '~' ? letter : '.';
		}
		map->part[i].at = word[1];
		map->part[i].size = word[2];
	}
	return true;
}

/*
 * Does the memory map keep the modem to the ranges we know: its window with the log behind it (`near` bytes), and ZMC, of
 * `spare` bytes at most, which Samsung's kernel puts in the spare memory (shm_ipc.c, CONFIG_CP_LINEAR_WA)?
 */
static inline bool
cp_map_within(const struct cp_map *map, uint32_t near, uint32_t spare)
{
	for (uint32_t i = 0; i < map->count; i++) {
		if (strcmp(map->part[i].tag + 1, "ZMC") == 0 ? map->part[i].at != 0x50000000 || map->part[i].size > spare :
		    map->part[i].at > near || map->part[i].size > near - map->part[i].at) {
			return false;
		}
	}
	return map->dram <= near;
}

/* a message in the mailbox: 0x80 it is one, 0x40 a command (else what has data waiting), and the command's number */
static inline const char *
cp_message_name(uint32_t message)
{
	if ((message & 0xC0) != 0xC0) {
		return (message & 0x80) != 0 ? "data" : "none";
	}
	switch (message & 0x3F) {
	case 0x1: return "INIT_START";
	case 0x2: return "INIT_END";
	case 0x7: return "CRASH_RESET";
	case 0x8: return "PHONE_START";
	case 0x9: return "CRASH_EXIT";
	case 0xB: return "NV_REBUILDING";
	case 0xE: return "SILENT_NV_REBUILD";
	case 0xD: return "PIF_INIT_DONE";
	default: return "a command";
	}
}

#endif /* HAKIOS_S10_CP_CALC_H */
