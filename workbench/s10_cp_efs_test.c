/*
 * The Galaxy S10 modem's settings out of an ext4 (drivers/board/s10_cp_efs.h), from a small one made here with made-up bytes. With
 * a file as argument, from that one: an ext4 of mke2fs -d with a nv_data.bin and its nv_data.bin.md5.
 */
#include <assert.h>
#include <CommonCrypto/CommonDigest.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CP_NV_BYTES     0x100000u
#define BLOCKS          400u

static uint8_t *disk;
static size_t disk_bytes;
static char lines[2000];

static int
cp_efs_read(uint64_t at, uint8_t *out, uint32_t n)
{
	if (at > disk_bytes || n > disk_bytes - at) {
		return 22;
	}
	memcpy(out, disk + at, n);
	return 0;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static void
cp_md5(const uint8_t *data, uint32_t n, const char *salt, uint32_t salt_n, uint8_t sum[16])
{
	CC_MD5_CTX c;

	CC_MD5_Init(&c);
	CC_MD5_Update(&c, data, n);
	CC_MD5_Update(&c, salt, salt_n);
	CC_MD5_Final(sum, &c);
}
#pragma clang diagnostic pop

static void
cp_say(const char *format, ...)
{
	size_t used = strlen(lines);
	va_list list;

	va_start(list, format);
	vsnprintf(lines + used, sizeof(lines) - used, format, list);
	va_end(list);
}

static uint32_t
cp_get(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void
put(size_t at, unsigned bytes, uint64_t value)
{
	for (unsigned i = 0; i < bytes; i++) {
		disk[at + i] = (uint8_t)(value >> 8 * i);
	}
}

#include "../drivers/board/s10_cp_efs.h"

#define AT(block)       ((size_t)(block) * 4096)
#define INODE(n)        (AT(4) + ((n) - 1) * 256u)

static void
header(size_t at, unsigned entries, unsigned depth)
{
	put(at, 2, 0xF30A);
	put(at + 2, 2, entries);
	put(at + 6, 2, depth);
}

static void
extent(size_t at, uint32_t first, uint32_t count, uint32_t place)
{
	put(at, 4, first);
	put(at + 4, 2, count);
	put(at + 8, 4, place);
}

static size_t
name(size_t at, uint32_t inode, const char *text, uint32_t step)
{
	put(at, 4, inode);
	put(at + 4, 2, step);
	disk[at + 6] = (uint8_t)strlen(text);
	memcpy(disk + at + 8, text, strlen(text));
	return at + step;
}

/* superblock, groups (1), inodes (4), top directory (10), a node of the settings' tree (11), their sum (12), the settings (20..) */
static void
make(void)
{
	uint8_t *nv = disk + AT(20), sum[16];
	size_t at;

	memset(disk, 0, disk_bytes);
	put(1024 + 24, 4, 2);
	put(1024 + 40, 4, 64);
	put(1024 + 56, 2, 0xEF53);
	put(1024 + 88, 2, 256);
	put(1024 + 96, 4, 0x2C2);
	put(1024 + 254, 2, 64);
	put(AT(1) + 8, 4, 4);
	put(INODE(2) + 4, 4, 4096);
	put(INODE(2) + 32, 4, 0x80000);
	header(INODE(2) + 40, 1, 0);
	extent(INODE(2) + 52, 0, 1, 10);
	at = name(AT(10), 2, ".", 12);
	at = name(at, 0, "nv_data.bin", 24);                    /* one that was deleted */
	at = name(at, 12, "nv_data.bin.md5", 24);
	name(at, 13, "nv_data.bin", 4096 - 60);
	/* the settings: 100 blocks, 6 that are a hole, 10 not written yet, the rest elsewhere; a tree of two floors */
	put(INODE(13) + 4, 4, CP_NV_BYTES);
	put(INODE(13) + 32, 4, 0x80000);
	header(INODE(13) + 40, 1, 1);
	put(INODE(13) + 52 + 4, 4, 11);
	header(AT(11), 3, 0);
	extent(AT(11) + 12, 0, 100, 20);
	extent(AT(11) + 24, 106, 32768 + 10, 300);
	extent(AT(11) + 36, 116, 140, 140);
	for (uint32_t i = 0; i < CP_NV_BYTES; i++) {            /* (blocks 20 to 275: 120 to 135 are in no file) */
		nv[i] = (uint8_t)(i * 13 + i / 4096 + 1);
	}
	memset(disk + AT(300), 0x55, AT(10));
	uint8_t *whole = calloc(1, CP_NV_BYTES);
	memcpy(whole, nv, AT(100));
	memcpy(whole + AT(116), disk + AT(140), AT(140));
	cp_md5(whole, CP_NV_BYTES, "Samsung_Android_RIL", 19, sum);
	free(whole);
	put(INODE(12) + 4, 4, 32);
	put(INODE(12) + 32, 4, 0x80000);
	header(INODE(12) + 40, 1, 0);
	extent(INODE(12) + 52, 0, 1, 12);
	for (unsigned i = 0; i < 16; i++) {
		char two[3];

		snprintf(two, sizeof(two), i % 2 == 0 ? "%02X" : "%02x", sum[i]);
		memcpy(disk + AT(12) + i * 2, two, 2);
	}
}

static bool
read_it(uint8_t *nv, const char *said)
{
	static struct cp_efs e;
	bool good;

	lines[0] = 0;
	good = cp_settings_read(&e, nv);
	assert(strstr(lines, said) != NULL);
	return good;
}

int
main(int argc, char **argv)
{
	uint8_t *nv = malloc(CP_NV_BYTES);

	if (argc > 1) {
		FILE *f = fopen(argv[1], "rb");

		assert(f != NULL && fseek(f, 0, SEEK_END) == 0);
		disk_bytes = (size_t)ftell(f);
		disk = malloc(disk_bytes);
		rewind(f);
		assert(fread(disk, 1, disk_bytes, f) == disk_bytes);
		(void)read_it(nv, "settings");
		fputs(lines, stdout);
		return 0;
	}
	disk_bytes = AT(BLOCKS);
	disk = malloc(disk_bytes);
	make();
	assert(read_it(nv, "sum is good"));
	assert(memcmp(nv, disk + AT(20), AT(100)) == 0 && nv[AT(100)] == 0 && nv[AT(106)] == 0 && memcmp(nv + AT(116), disk + AT(140), AT(140)) == 0);
	/* one bit of the settings, or of their sum */
	disk[AT(50) + 7] ^= 1;
	assert(!read_it(nv, "WRONG: not used"));
	make();
	disk[AT(12) + 3] ^= 1;
	assert(!read_it(nv, "WRONG: not used"));
	/* another size, blank, no sum, no file */
	make();
	put(INODE(13) + 4, 4, CP_NV_BYTES - 1);
	assert(!read_it(nv, "not 100000 bytes: fffff"));
	make();
	memset(disk + AT(20), 0xFF, AT(270));
	assert(!read_it(nv, "blank"));
	make();
	disk[AT(10) + 36 + 8] = 'x';
	assert(!read_it(nv, "without their sum"));
	make();
	disk[AT(10) + 60 + 8] = 'x';
	assert(!read_it(nv, "not there"));
	/* no ext4, one with what we do not know, a tree that goes round, an entry of no length, places outside */
	put(1024 + 56, 2, 0);
	assert(!read_it(nv, "no file system we know"));
	make();
	put(1024 + 96, 4, 0x102C2);
	assert(!read_it(nv, "no file system we know"));
	make();
	header(AT(11), 1, 1);
	put(AT(11) + 12 + 4, 4, 11);
	assert(!read_it(nv, "not read"));
	make();
	put(AT(10) + 4, 2, 0);
	assert(!read_it(nv, "not read"));
	make();
	put(AT(11) + 12 + 8, 4, 0xFFFFFFF0);
	assert(!read_it(nv, "not read"));
	make();
	put(AT(11) + 2, 2, 0xFFFF);
	assert(!read_it(nv, "not read"));
	puts("s10_cp_efs: good");
	return 0;
}
