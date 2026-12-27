/*
 * Linking the one kernel extension this kernel loads: iOS 27.2's lifs.kext (LifsKext.cpp has why and when). Plain C with no kernel in
 * it, so that workbench/lifs_test.c runs the same code on the Mac over the real file.
 *
 * Everything here is about one file, byte for byte: LIFS_SHA256 is that of the file whose use of the kernel's structures was compared
 * with ours (Documentation/OPEN_QUESTIONS-sdcard.md). The caller checks it first; the offsets below are that file's.
 */
#ifndef LIFS_CORE_H
#define LIFS_CORE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LIFS_FILE_SIZE  379024u
#define LIFS_SHA256     "5a6cdc027ecfbda08f7ce996749af68a01a78e4e6d16a94c56e1f0c1a906ddfb"
/* its segments lie in memory as in the file: text 0x8000 to 0x2c000, data to 0x34000; what follows is only the linker's */
#define LIFS_SPAN       0x34000u
#define LIFS_CODE       0x8000u
#define LIFS_CODE_END   0x2c000u
#define LIFS_CSTRING    0x2764u         /* the constant strings, up to LIFS_CSTRING_END */
#define LIFS_CSTRING_END 0x5177u
#define LIFS_KMOD_INFO  0x2c000u
#define LIFS_INIT       0x30000u        /* three constructors */
#define LIFS_INITS      3u
#define LIFS_VFSOPS     0x31498u        /* its struct vfsops */
#define LIFS_CHAINS     0x34000u        /* LC_DYLD_CHAINED_FIXUPS */
#define LIFS_IMPORTS    510u
#define LIFS_FIXUPS     1088u
#define LIFS_LDAPRS     3u

/* a table of virtual functions of the file, and the kernel class it extends */
enum { LIFS_OSOBJECT, LIFS_OSMETACLASS, LIFS_IOSERVICE, LIFS_IOUSERCLIENT };
static const struct { uint32_t at, end; int parent; } lifs_vtables[] = {
	{ 0x30350, 0x308a8, LIFS_IOSERVICE }, { 0x308a8, 0x30930, LIFS_OSMETACLASS },           /* com_apple_filesystems_lifs */
	{ 0x30930, 0x30f18, LIFS_IOUSERCLIENT }, { 0x30f18, 0x30fa0, LIFS_OSMETACLASS },        /* AppleLIFSUserClient */
	{ 0x31548, 0x315e0, LIFS_OSOBJECT }, { 0x315e0, 0x31668, LIFS_OSMETACLASS },            /* IOCancelationWrapper */
	{ 0x31670, 0x31710, LIFS_OSOBJECT }, { 0x31710, 0x31798, LIFS_OSMETACLASS },            /* IOWrappedMemoryDescriptor */
};

static inline uint32_t
lifs_u32(const uint8_t *p)
{
	uint32_t v;

	__builtin_memcpy(&v, p, sizeof(v));
	return v;
}

/*
 * The chained fixups of `file` applied to its copy `image` (LIFS_SPAN bytes), which will run at `base`: a pointer into the file
 * becomes base + offset, an import the address `find` gives. A signed pointer becomes a plain one: no core of the S10 has pointer
 * authentication. NULL, or what is wrong (*what: which name).
 */
static const char *
lifs_link(const uint8_t *file, uint8_t *image, uint64_t base, uint64_t (*find)(const char *), const char **what)
{
	const uint8_t *head = file + LIFS_CHAINS, *starts = head + lifs_u32(head + 4), *names = head + lifs_u32(head + 12);
	const uint8_t *imports = head + lifs_u32(head + 8);
	unsigned done = 0;

	*what = "";
	/* version 0, 510 imports of 4 bytes, names not compressed */
	if (lifs_u32(head) != 0 || lifs_u32(head + 16) != LIFS_IMPORTS || lifs_u32(head + 20) != 1 || lifs_u32(head + 24) != 0) {
		return "another form of chained fixups";
	}
	for (uint32_t i = 0; i < LIFS_IMPORTS; i++) {
		*what = (const char *)names + (lifs_u32(imports + 4 * i) >> 9);
		if (find(*what) == 0) {
			return "this kernel does not have";
		}
	}
	for (uint32_t s = 0; s < lifs_u32(starts); s++) {
		const uint8_t *seg = starts + lifs_u32(starts + 4 + 4 * s);
		uint16_t page_size, form, pages, first;
		uint64_t at_seg;

		if (seg == starts) {
			continue;
		}
		__builtin_memcpy(&page_size, seg + 4, 2);
		__builtin_memcpy(&form, seg + 6, 2);
		__builtin_memcpy(&at_seg, seg + 8, 8);
		__builtin_memcpy(&pages, seg + 20, 2);
		if (form != 7) {                /* DYLD_CHAINED_PTR_ARM64E_KERNEL */
			return "another form of pointers";
		}
		for (uint32_t p = 0; p < pages; p++) {
			__builtin_memcpy(&first, seg + 22 + 2 * p, 2);
			if (first == 0xffff) {
				continue;
			}
			for (uint64_t at = at_seg + (uint64_t)p * page_size + first, next = 1; next != 0; at += 4 * next) {
				uint64_t v, to;

				if (at < LIFS_CODE_END || at + 8 > LIFS_SPAN) {
					return "a pointer outside of the data";
				}
				__builtin_memcpy(&v, image + at, 8);
				if ((v >> 62) & 1) {
					if ((v & 0xffff) >= LIFS_IMPORTS) {
						return "an import of no name";
					}
					*what = (const char *)names + (lifs_u32(imports + 4 * (v & 0xffff)) >> 9);
					to = find(*what);
				} else {
					to = v >> 63 ? v & 0xffffffff : v & 0x7ffffffffffULL;
					if (to >= LIFS_SPAN) {
						return "a pointer out of the file";
					}
					to += base;
				}
				__builtin_memcpy(image + at, &to, 8);
				next = (v >> 51) & 0x7ff;
				done++;
			}
		}
	}
	*what = "";
	return done == LIFS_FIXUPS ? NULL : "not the number of pointers expected";
}

/*
 * LDAPR (ARMv8.3) made LDAR, the same load ordered more strictly: Samsung's M4 lacks the first, and the kernel does such an
 * instruction only for programs (a64emu.c), so in here it would be a panic. How many there were.
 */
static unsigned
lifs_rewrite_ldapr(uint8_t *image)
{
	unsigned n = 0;

	for (uint32_t at = LIFS_CODE; at < LIFS_CODE_END; at += 4) {
		uint32_t in = lifs_u32(image + at);

		if ((in & 0x3ffffc00u) == 0x38bfc000u) {
			in = (in & 0xc00003ffu) | 0x08dffc00u;
			__builtin_memcpy(image + at, &in, 4);
			n++;
		}
	}
	return n;
}

/*
 * Every function its classes take over from the kernel's must lie where our class has it, or IOKit would call another one. `parents`:
 * our tables by the enum above. The offset of the first that does not; 0: all do.
 */
static uint32_t
lifs_vtables_differ(const uint8_t *image, uint64_t base, const uint64_t *const parents[4])
{
	for (unsigned t = 0; t < sizeof(lifs_vtables) / sizeof(lifs_vtables[0]); t++) {
		for (uint32_t at = lifs_vtables[t].at + 16; at < lifs_vtables[t].end; at += 8) {
			uint64_t to;

			__builtin_memcpy(&to, image + at, 8);
			/* (its own function in place of ours, or the end) */
			if (to != 0 && (to < base || to >= base + LIFS_SPAN) && to != parents[lifs_vtables[t].parent][(at - lifs_vtables[t].at) / 8]) {
				return at;
			}
		}
	}
	return 0;
}

/*
 * What the file has to say, for our log: its text with the numbers in it, and of the strings only its own constant ones (`image` at
 * `base`), which are names of its functions. Any other may be the name of a file, a volume or an attribute, and no such name goes in a log.
 */
static void
lifs_format(char *out, size_t size, const char *format, va_list arguments, uint64_t base)
{
	size_t n = 0;
#define LIFS_PUT(c) do { if (n + 1 < size) { out[n++] = (c); } } while (0)

	for (const char *f = format; *f != 0; f++) {
		unsigned longs = 0;
		bool precision = false;

		if (*f != '%') {
			LIFS_PUT(*f == '\n' ? ' ' : *f);
			continue;
		}
		if (*++f == '%') {
			LIFS_PUT('%');
			continue;
		}
		if (*f == '{') {                /* %{public}s */
			while (*f != 0 && *f++ != '}') {
			}
		}
		for (; *f != 0 && __builtin_strchr("#0123456789.*-+ lzh", *f) != NULL; f++) {
			longs += *f == 'l' || *f == 'z';
			if (*f == '*') {
				(void)va_arg(arguments, int);
				precision = true;
			}
		}
		if (*f == 0) {
			break;
		}
		if (*f == 's') {
			const char *s = va_arg(arguments, const char *);
			uint64_t at = (uint64_t)(uintptr_t)s - base;

			for (s = !precision && at >= LIFS_CSTRING && at < LIFS_CSTRING_END ? s : "(a name)"; *s != 0; s++) {
				LIFS_PUT(*s);
			}
		} else if (*f == 'p') {
			(void)va_arg(arguments, void *);
			LIFS_PUT('*');
		} else {
			uint64_t v = longs != 0 ? va_arg(arguments, uint64_t) : (uint64_t)va_arg(arguments, unsigned);
			unsigned radix = *f == 'x' || *f == 'X' ? 16 : 10, k = 0;
			char digits[20];

			if (*f == 'd' || *f == 'i') {
				int64_t i = longs != 0 ? (int64_t)v : (int64_t)(int32_t)v;

				if (i < 0) {
					LIFS_PUT('-');
					v = -(uint64_t)i;
				}
			}
			do {
				digits[k++] = "0123456789abcdef"[v % radix];
			} while ((v /= radix) != 0);
			while (k != 0) {
				LIFS_PUT(digits[--k]);
			}
		}
	}
	while (n != 0 && out[n - 1] == ' ') {
		n--;
	}
	out[n] = 0;
#undef LIFS_PUT
}

/*
 * The one mount that may be written: fskitd's own file system in memory (FPnfsMemFS), where it makes a folder for each
 * volume before it mounts the volume there. No disk is behind it. A volume is mounted below it, never at this path.
 */
static inline bool
lifs_is_fskitd_root(const char *mounted_on)
{
	return __builtin_strcmp(mounted_on, "/private/var/mobile/Library/LiveFiles") == 0;
}

#endif /* LIFS_CORE_H */
