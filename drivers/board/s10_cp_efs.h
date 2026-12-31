/*
 * The Galaxy S10 modem's own settings, nv_data.bin, out of the phone's EFS partition (an ext4), READ ONLY, into memory. They hold
 * its calibration, and the phone's IMEI: nothing of what is read is ever said, and there is no code here that writes. Taken for
 * good only with the sum Samsung keeps beside them. The file that includes this one defines first:
 *
 *   int cp_efs_read(uint64_t at, uint8_t *out, uint32_t n)         bytes of EFS; 0: they are there
 *   void cp_md5(const uint8_t *data, uint32_t n, const char *salt, uint32_t salt_n, uint8_t sum[16])      of both, joined
 *
 * The file system's reading after Jesvi, tools/cellular/cell-provision.c (MIT). The sum (MD5 of the file and a fixed text, in
 * hexadecimal in nv_data.bin.md5): this phone's libsec-ril.so, Nv::ComputeChecksum, read as data.
 */
#ifndef HAKIOS_S10_CP_EFS_H
#define HAKIOS_S10_CP_EFS_H

#define EFS_BLOCK       4096u
/* names' types, a journal not played back, extents, 64 bits, flexible groups, where the sums start from (none is checked) */
#define EFS_KNOWN       0x22C6u

struct cp_efs {
	uint32_t block, groups_at, per_group, inode_bytes, group_bytes;
	uint8_t inode[256], node[EFS_BLOCK], data[EFS_BLOCK];
};

static inline uint32_t
cp_efs_half(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8;
}

static bool
cp_efs_open(struct cp_efs *e)
{
	uint8_t *s = e->data;
	uint32_t features;

	if (cp_efs_read(1024, s, 1024) != 0 || cp_efs_half(s + 56) != 0xEF53 || cp_get(s + 24) > 2) {
		return false;
	}
	features = cp_get(s + 96);
	e->block = 1024u << cp_get(s + 24);
	e->groups_at = cp_get(s + 20) + 1;
	e->per_group = cp_get(s + 40);
	e->inode_bytes = cp_efs_half(s + 88);
	e->group_bytes = (features & 0x80) != 0 ? cp_efs_half(s + 254) : 32;
	return (features & ~EFS_KNOWN) == 0 && (features & 0x40) != 0 && e->per_group != 0 && e->inode_bytes >= 128 && e->inode_bytes <= 1024 &&
	    e->group_bytes >= 32 && e->group_bytes <= 1024;
}

/* an inode into e->inode, and its size; 0: not one with extents, or not read */
static uint64_t
cp_efs_inode(struct cp_efs *e, uint32_t number)
{
	uint8_t group[64] = { 0 };
	uint64_t table;

	if (number == 0 || cp_efs_read((uint64_t)e->groups_at * e->block + (uint64_t)((number - 1) / e->per_group) * e->group_bytes, group,
	    e->group_bytes < 64 ? 32 : 64) != 0) {
		return 0;
	}
	table = cp_get(group + 8) | (e->group_bytes >= 64 ? (uint64_t)cp_get(group + 0x28) << 32 : 0);
	/* (a wrong place beyond the partition is refused by its reader) */
	if (table > UINT32_MAX || cp_efs_read(table * e->block + (uint64_t)((number - 1) % e->per_group) * e->inode_bytes, e->inode,
	    e->inode_bytes < 256 ? 128 : 256) != 0 || (cp_get(e->inode + 32) & 0x80000) == 0) {
		return 0;
	}
	return cp_get(e->inode + 4) | (uint64_t)cp_get(e->inode + 108) << 32;
}

/* the file's block number "want" (of the inode in e->inode) into out; zeros where it has a hole */
static bool
cp_efs_block(struct cp_efs *e, uint32_t want, uint8_t *out)
{
	const uint8_t *node = e->inode + 40;
	uint32_t room = 60, above = 5;

	for (;;) {
		uint32_t entries = cp_efs_half(node + 2), depth = cp_efs_half(node + 6), first, count;
		const uint8_t *found = NULL;
		uint64_t place;

		if (cp_efs_half(node) != 0xF30A || entries > (room - 12) / 12 || depth >= above) {
			return false;
		}
		for (uint32_t i = 0; i < entries && cp_get(node + 12 + 12 * i) <= want; i++) {
			found = node + 12 + 12 * i;
		}
		if (found != NULL && depth != 0) {
			place = cp_get(found + 4) | (uint64_t)cp_efs_half(found + 8) << 32;
			if (place > UINT32_MAX || cp_efs_read(place * e->block, e->node, e->block) != 0) {
				return false;
			}
			node = e->node;
			room = e->block;
			above = depth;
			continue;
		}
		first = found != NULL ? cp_get(found) : 0;
		count = found != NULL ? cp_efs_half(found + 4) : 0;     /* more than 32768: not written yet, zeros */
		if (count > 32768 || want - first >= count) {
			memset(out, 0, e->block);
			return true;
		}
		place = (cp_get(found + 8) | (uint64_t)cp_efs_half(found + 6) << 32) + (want - first);
		return place <= UINT32_MAX && cp_efs_read(place * e->block, out, e->block) == 0;
	}
}

/* the first n bytes of a file of EFS' top directory. Its size; 0: it is not there, or not read */
static uint64_t
cp_efs_file(struct cp_efs *e, const char *name, uint8_t *out, uint32_t n)
{
	uint64_t size = cp_efs_inode(e, 2);
	uint32_t number = 0, length = (uint32_t)strlen(name);

	for (uint32_t b = 0; number == 0 && b < 1024 && (uint64_t)b * e->block < size; b++) {
		if (!cp_efs_block(e, b, e->data)) {
			return 0;
		}
		for (uint32_t at = 0, step; number == 0 && at + 8 <= e->block; at += step) {
			step = cp_efs_half(e->data + at + 4);
			if (step < 8 || step > e->block - at) {
				return 0;
			}
			if (e->data[at + 6] == length && length + 8 <= step && memcmp(e->data + at + 8, name, length) == 0) {
				number = cp_get(e->data + at);
			}
		}
	}
	size = cp_efs_inode(e, number);
	for (uint32_t done = 0; done < n && done < size; done += e->block) {
		if (!cp_efs_block(e, done / e->block, e->data)) {
			return 0;
		}
		memcpy(out + done, e->data, n - done < e->block ? n - done : e->block);
	}
	return size;
}

/* true: nv, CP_NV_BYTES, holds the phone's settings, whole. Says how it went, and nothing of what is in them */
static bool
cp_settings_read(struct cp_efs *e, uint8_t *nv)
{
	static const char salt[] = "Samsung_Android_RIL";       /* without its last 0: seen on this phone's own files */
	uint8_t sum[16], text[32];
	uint32_t blank = 0;
	uint64_t size;
	bool same = true;

	if (!cp_efs_open(e)) {
		cp_say("s10_cp: settings: EFS is not read, or is no file system we know\n");
		return false;
	}
	size = cp_efs_file(e, "nv_data.bin", nv, CP_NV_BYTES);
	if (size != CP_NV_BYTES) {
		cp_say("s10_cp: settings: nv_data.bin is not there, not read, or not %x bytes: %llx\n", CP_NV_BYTES, (unsigned long long)size);
		return false;
	}
	for (uint32_t i = 0; i < CP_NV_BYTES; i++) {
		blank += nv[i] == 0xFF || nv[i] == 0;
	}
	if (blank == CP_NV_BYTES) {
		cp_say("s10_cp: settings: nv_data.bin is blank\n");
		return false;
	}
	if (cp_efs_file(e, "nv_data.bin.md5", text, sizeof(text)) < sizeof(text)) {
		cp_say("s10_cp: settings: read, but without their sum beside them: not used\n");
		return false;
	}
	cp_md5(nv, CP_NV_BYTES, salt, sizeof(salt) - 1, sum);
	for (unsigned i = 0; i < 32; i++) {
		uint8_t digit = sum[i / 2] >> (i % 2 == 0 ? 4 : 0) & 0xF;

		same &= (text[i] | 0x20) == (digit < 10 ? '0' + digit : 'a' + digit - 10);
	}
	cp_say("s10_cp: settings: %x bytes read, their sum is %s\n", CP_NV_BYTES, same ? "good" : "WRONG: not used");
	return same;
}

#endif /* HAKIOS_S10_CP_EFS_H */
