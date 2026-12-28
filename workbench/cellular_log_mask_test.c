/* What passes of CommCenter's words to the phone's log, and what does not (components/cellular/log_mask.h). Every value is made up */
#include <assert.h>
#include <stdio.h>
#include "../components/cellular/log_mask.h"

#define H "2026-12-28 09:00:00.123456+0100 CommCenter[40:123] "

static void
is(const char *in, const char *out)
{
	char b[2048];

	snprintf(b, sizeof(b), "%s", in);
	const bool said = log_mask(b);

	if (said != (out != NULL) || (said && strcmp(b, out) != 0)) {
		printf("\"%s\" gives \"%s\"\n", in, said ? b : "(nothing)");
		assert(0);
	}
}

int
main(void)
{
	char big[1500];

	is(H "[abm] Booting -> Booted", "[abm] Booting -> Booted");
	is(H "open failed: 0xe00002c7, try 2", "open failed: 0xe00002c7, try 2");
	is(H "got 0xe0000123456789", "got #");
	is(H "IMSI: 001010123456789", NULL);
	is(H "Carrier is Example", NULL);
	is(H "value 001010123456789.", "value #.");
	is(H "value 0010-1012", "value #-#");
	is(H "key a1b2c3d4", "key #");
	is(H "typed 1234", "typed #");
	is(H "typed 0x31323334", "typed #");
	is(H "bytes 31 32 33 34", "bytes #");
	is(H "bytes 31:32", "bytes #");
	is(H "called \"Jo's phone\" now", "called # now");
	is(H "called 'Jo", "called #");
	is(H "doesn't wait", "doesn't wait");
	is(H "for Zo\xc3\xab", "for Zo#");
	is("    value = 7;", NULL);
	is("hakios: commcenter: radio 12", "hakios: commcenter: radio 12");
	is("", NULL);
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = 0;
	is(big, NULL);
	puts("cellular log mask: ok");
	return 0;
}
