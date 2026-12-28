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
	/* which programs are used */
	is(H "[cu.policy] Process screen app: org.example.diary", NULL);
	is(H "[ul] BundleID: org.example.diary is no longer a foreground app", NULL);
	is(H "[ct.server] Client [diary (81)] (cid=4) registered", NULL);
	is(H "[stw.ctr] [Frontmost] Apps changed", NULL);
	is(H "[pkt] for org.example.my-diary: allowed", "[pkt] for #: allowed");
	is(H "[pkt] org.example.diary", "[pkt] #");
	is(H "[sim.deact.tracker.1] waits... done", "[sim.deact.tracker.1] waits... done");
	is(H "doesn't wait", "doesn't wait");
	is(H "for Zo\xc3\xab", "for Zo#");
	/* an IMEI, a made up one, in every form: as it is, in groups, BCD as in the card's and the modem's files, hexadecimal, digit by digit */
	is(H "imei 490154203237518", NULL);
	is(H "is 490154203237518", "is #");
	is(H "is 49-015420-323751-8", "is 49-#-#-8");
	is(H "is 0x490154203237518f", "is #");
	is(H "is 4a09514002237315f8", "is #");
	is(H "is <490154 20323751 8f>", "is <# # 8f>");
	is(H "is 4a 09 51 40 02 23 73 15 f8", "is #");
	is(H "is 34 39 30 31 35 34 32 30", "is #");
	is(H "is 4, 9, 0, 1, 5, 4, 2, 0, 3, 2, 3, 7, 5, 1, 8", NULL);
	is(H "is 52, 57, 48, 49, 53, 52, 50, 48", NULL);
	is("    value = 7;", NULL);
	is("hakios: commcenter: radio 12", "hakios: commcenter: radio 12");
	is("", NULL);
	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = 0;
	is(big, NULL);
	puts("cellular log mask: ok");
	return 0;
}
