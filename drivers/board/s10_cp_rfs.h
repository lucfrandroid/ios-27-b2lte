/*
 * The files the Galaxy S10's modem asks for on channel 245, answered from memory (s10_cp_ipc.h): its settings (NV), which it
 * reads and writes by place, and files by name, which are not there. NO PARTITION IS READ OR WRITTEN: what the modem writes
 * is kept in a copy in memory, for it to read again, and is lost with it. A read of settings that nobody gave and it never
 * wrote is answered "failed", never with made-up ones.
 *
 * The requests, {length of all, command, number, ...}, as Jesvi, tools/cellular/live-modem.c (MIT) serves them on the
 * Galaxy S20, after postmarketOS' mifmon.c; checked against what this phone's own libsec-ril.so does (class Nv, read as
 * data, nothing copied). On boot-hw77 it read no settings, wrote both halves (0 and 0x80000, one write each), asked to delete a
 * file (0x0B) and to open three.
 */
#ifndef HAKIOS_S10_CP_RFS_H
#define HAKIOS_S10_CP_RFS_H

#define CP_FILES_PART   2044u           /* in one frame of the channel */
#define CP_NV_BYTES     0x100000u       /* the RADIO table's NV */

enum { NV_READ = 1, NV_WRITE = 2, FILE_CLOSE = 6, FILE_STATE = 0x0A, FILE_MKDIR = 0x0C, FILE_OPEN = 0x11, FILE_STATE_2 = 0x13,
	NV_WRITE_ALL = 0x15 };

struct cp_files {
	uint8_t *nv, *known;                    /* CP_NV_BYTES, and a bit for each that is a setting: CP_NV_BYTES / 8 */
	uint8_t *in, *out;                      /* a request and an answer, room bytes each */
	uint32_t room, have;
	uint32_t reads, writes, failed;
};

static inline uint32_t
cp_get(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void
cp_put(uint8_t *p, uint32_t value)
{
	for (unsigned i = 0; i < 4; i++) {
		p[i] = (uint8_t)(value >> 8 * i);
	}
}

static void
cp_files_answer(struct cp_files *f, struct cp_link *l, uint32_t n)
{
	cp_put(f->out, n);
	f->out[4] = f->in[4];
	f->out[5] = f->in[5];
	for (uint32_t at = 0, part; at < n; at += part) {
		part = n - at < CP_FILES_PART ? n - at : CP_FILES_PART;
		if (!cp_send(l, CH_FILES, f->out + at, part)) {
			cp_say("s10_cp: files: an answer of %u bytes stopped at %u\n", n, at);
			return;
		}
	}
}

static void
cp_files_nv(struct cp_files *f, struct cp_link *l, uint32_t n)
{
	const bool write = f->in[4] != NV_READ;
	uint32_t changed = 0, at = n >= 14 ? cp_get(f->in + 6) : 0, bytes = n >= 14 ? cp_get(f->in + 10) : 0;
	bool good = n >= 14 && at <= CP_NV_BYTES && bytes <= CP_NV_BYTES - at && (write ? bytes <= n - 14 : bytes <= f->room - 15);

	for (uint32_t i = at; good && i < at + bytes; i++) {
		if (write) {
			changed += f->nv[i] != f->in[14 + i - at];
			f->nv[i] = f->in[14 + i - at];
			f->known[i / 8] |= 1u << i % 8;
		} else {
			good = (f->known[i / 8] >> i % 8 & 1) != 0;
		}
	}
	cp_say("s10_cp: files: settings %s at %x, %u bytes, %u of them changed: %s\n", write ? "written (memory only)" : "read", at, bytes, changed,
	    good ? "done" : "FAILED");
	*(write ? &f->writes : &f->reads) += 1;
	f->failed += !good;
	if (good && !write) {
		memcpy(f->out + 15, f->nv + at, bytes);
	}
	f->out[6] = good;
	cp_put(f->out + 7, at);
	cp_put(f->out + 11, good ? bytes : 0);
	/* the answer to "write all" has room for 16 bits of the count only */
	cp_files_answer(f, l, f->in[4] == NV_WRITE_ALL ? 13 : good && !write ? 15 + bytes : 15);
}

static void
cp_files_request(struct cp_files *f, struct cp_link *l, uint32_t n)
{
	const uint8_t command = f->in[4];

	if (command == NV_READ || command == NV_WRITE || command == NV_WRITE_ALL) {
		cp_files_nv(f, l, n);
		return;
	}
	/* a name could hold a number that names the phone: not said */
	cp_say("s10_cp: files: command %x, %u bytes\n", command, n);
	memset(f->out, 0, 32);
	if (command == FILE_STATE || command == FILE_STATE_2) {
		cp_put(f->out + 6, UINT32_MAX);
		cp_put(f->out + 28, 2);                 /* ENOENT */
		cp_files_answer(f, l, 32);
		return;
	}
	if (command != FILE_CLOSE && command != FILE_MKDIR) {
		cp_put(f->out + 6, UINT32_MAX);
		cp_put(f->out + 10, command == FILE_OPEN ? 2 : 78);     /* Linux's ENOENT; the S20's ENOSYS */
	}
	cp_files_answer(f, l, 14);
}

/* requests come as a stream, cut anywhere */
static void
cp_files_take(struct cp_files *f, struct cp_link *l, const uint8_t *data, uint32_t n)
{
	if (n > f->room - f->have) {
		cp_say("s10_cp: files: a request too long: dropped\n");
		f->have = 0;
		return;
	}
	memcpy(f->in + f->have, data, n);
	f->have += n;
	while (f->have >= 6) {
		uint32_t want = cp_get(f->in);

		if (want < 6 || want > f->room) {
			cp_say("s10_cp: files: a request of %u bytes: dropped\n", want);
			f->have = 0;
			return;
		}
		if (f->have < want) {
			return;
		}
		cp_files_request(f, l, want);
		f->have -= want;
		memmove(f->in, f->in + want, f->have);
	}
}

#endif /* HAKIOS_S10_CP_RFS_H */
