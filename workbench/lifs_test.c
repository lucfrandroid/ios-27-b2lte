/*
 * drivers/iokit/lifs_core.h over the real lifs.kext, on the Mac: lifs_test FILE [OUT]. The file is Apple's and not here: the one of
 * the image tree, System/Library/Extensions/lifs.kext/lifs. OUT: the linked image, for tools/lifs-check.py to compare.
 *   cc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -Idrivers/iokit workbench/lifs_test.c -o /tmp/lifs_test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lifs_core.h"

#define BASE    0xfffffe1000000000ULL
#define CHECK(c) do { if (!(c)) { printf("lifs_test: line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static const char *names[] = {
#define LIFS_SYM(name) "_" #name,
#include "lifs_syms.h"
};
static const char *missing = "";

/* import N of the list lies at 0xffffff0000000000 + 0x1000 N */
static uint64_t
find(const char *name)
{
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strcmp(name, names[i]) == 0 && strcmp(name, missing) != 0) {
			return 0xffffff0000000000ULL + 0x1000 * i;
		}
	}
	return 0;
}

static const char *
said(const uint8_t *image, const char *format, ...)
{
	static char out[64];
	va_list arguments;

	va_start(arguments, format);
	lifs_format(out, sizeof(out), format, arguments, (uint64_t)(uintptr_t)image);
	va_end(arguments);
	return out;
}

int
main(int argc, char **argv)
{
	uint8_t *file = calloc(1, LIFS_FILE_SIZE + 1), *image = malloc(LIFS_SPAN), *bad = malloc(LIFS_FILE_SIZE);
	const char *what = "";
	FILE *f;

	CHECK(argc >= 2 && (f = fopen(argv[1], "rb")) != NULL);
	CHECK(fread(file, 1, LIFS_FILE_SIZE + 1, f) == LIFS_FILE_SIZE);
	fclose(f);

	memcpy(image, file, LIFS_SPAN);
	const char *wrong = lifs_link(file, image, BASE, find, &what);
	if (wrong != NULL) {
		printf("lifs_test: %s %s\n", wrong, what);
		return 1;
	}
	CHECK(lifs_rewrite_ldapr(image) == LIFS_LDAPRS && lifs_rewrite_ldapr(image) == 0);
	if (argc > 2) {
		CHECK((f = fopen(argv[2], "wb")) != NULL && fwrite(image, 1, LIFS_SPAN, f) == LIFS_SPAN && fclose(f) == 0);
	}

	/* a class of the kernel's with one function elsewhere: seen (every table made as the file expects it, then one changed) */
	static uint64_t ours[4][256];
	const uint64_t *const parents[4] = { ours[0], ours[1], ours[2], ours[3] };
	for (unsigned t = 0; t < sizeof(lifs_vtables) / sizeof(lifs_vtables[0]); t++) {
		for (uint32_t at = lifs_vtables[t].at; at < lifs_vtables[t].end; at += 8) {
			uint64_t to;

			memcpy(&to, image + at, 8);
			if (to < BASE || to >= BASE + LIFS_SPAN) {
				ours[lifs_vtables[t].parent][(at - lifs_vtables[t].at) / 8] = to;
			}
		}
	}
	CHECK(lifs_vtables_differ(image, BASE, parents) == 0);
	for (unsigned i = 40; i < 60; i++) {
		if (ours[LIFS_IOSERVICE][i] != 0) {
			ours[LIFS_IOSERVICE][i] += 4;
			break;
		}
	}
	CHECK(lifs_vtables_differ(image, BASE, parents) != 0);

	/* a name the kernel lacks, and a damaged file: refused, nothing written outside (the sanitizer watches) */
	missing = "_vnode_create_ext";
	CHECK(find(missing) == 0);
	missing = names[7];
	memcpy(image, file, LIFS_SPAN);
	CHECK(lifs_link(file, image, BASE, find, &what) != NULL && strcmp(what, missing) == 0);
	missing = "";
	srand(1);
	for (int i = 0; i < 2000; i++) {
		memcpy(bad, file, LIFS_FILE_SIZE);
		for (int k = 0; k < 40; k++) {
			bad[LIFS_CODE_END + rand() % (LIFS_SPAN - LIFS_CODE_END)] = (uint8_t)rand();
		}
		memcpy(image, bad, LIFS_SPAN);
		(void)lifs_link(bad, image, BASE, find, &what);
	}

	/* no name in the log, and the arguments after it still the right ones */
	memcpy(image, file, LIFS_SPAN);
	CHECK(strcmp(said(image, "%s: open %{public}s %d %#llx%%\n", (const char *)image + LIFS_CSTRING, "holiday.jpg", -5, 0xabcULL),
	    said(image, "%s: open (a name) -5 abc%%", (const char *)image + LIFS_CSTRING)) == 0);
	CHECK(strcmp(said(image, "%.*s %u %p", 3, "abc", 7u, (void *)image), "(a name) 7 *") == 0);
	CHECK(strlen(said(image, "%0100d%s%s%s%s%s%s%s%s", 1, "", "", "", "", "", "", "", "")) == 63);

	/* written: fskitd's file system in memory, and no volume mounted below it */
	CHECK(lifs_is_fskitd_root("/private/var/mobile/Library/LiveFiles"));
	CHECK(!lifs_is_fskitd_root("/private/var/mobile/Library/LiveFiles/com.apple.filesystems.userfsd/0"));
	CHECK(!lifs_is_fskitd_root("/private/var/mobile/Library/LiveFile") && !lifs_is_fskitd_root(""));
	printf("lifs_test: ok\n");
	return 0;
}
