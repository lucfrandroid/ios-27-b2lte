/* What iOS' telephony asks the Galaxy S10's modem, and what it is answered (drivers/iokit/s10_cp_qmi.h). */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/iokit/s10_cp_qmi.h"

static struct qmi_talk t;
static uint8_t out[QMI_ROOM];
static uint32_t out_n;
static const char *imei;

/* asks, in a buffer of the exact size; true: answered, not refused */
static bool
ask(uint8_t service, uint16_t what, const void *v, uint32_t n, uint32_t sim)
{
	const uint32_t head = service == 0 ? 12 : 13;
	uint8_t *f = calloc(1, head + n), seen = 0xEE;
	uint16_t about = 0;
	bool good = false;

	f[0] = 1;
	f[4] = service;
	f[5] = service == 0 ? 0 : 7;
	f[7] = 0x42;
	f[head - 4] = (uint8_t)what;
	f[head - 3] = (uint8_t)(what >> 8);
	f[head - 2] = (uint8_t)n;
	memcpy(f + head, v, n);
	out_n = qmi_answer(&t, f, head + n, out, sim, imei, &seen, &about, &good);
	assert(out_n >= head + 7 && seen == service && about == what);
	assert(out[1] == out_n - 1 && out[4] == service && out[5] == f[5] && out[7] == 0x42);
	assert(out[head - 2] == out_n - head && out[head] == 2 && out[head + 3] == !good && out[head + 5] == (good ? 0 : service == QMI_DMS && what == 0x25 ? 0x34 : 0x5E));
	free(f);
	return good;
}

/* the card in the last frame, whose values start at AT */
static void
card(uint32_t at, unsigned there, unsigned state, unsigned pin, unsigned tries)
{
	const uint8_t *c = qmi_find(out + at, out_n - at, 0x10, 15);

	assert(c != NULL && c[8] == 1 && c[9] == there);
	assert(c[0] == (there ? 0 : 0xFF) && c[14] == there);
	assert(c + (there ? 15 + 7 + 7 + 7 : 15) == out + out_n);
	if (there) {
		assert(c[15] == 2 && c[16] == state && c[21] == 7);
		assert(c[30] == pin && c[31] == tries);
	}
}

int
main(void)
{
	static const uint8_t pin[] = { 0x01, 1, 0, 0, 0x02, 6, 0, 1, 4, '0', '0', '0', '0' }, all[] = { 0x01, 4, 0, 0xFF, 0, 0, 0 };
	uint8_t service;
	uint16_t what;
	bool good;

	/* the SIM: the modem off, none, wants its PIN, its PUK, blocked, open, not known */
	assert(ask(QMI_UIM, 0x2F, "", 0, QMI_NO_MODEM));
	card(20, 0, 0, 0, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x00FF00));
	card(20, 0, 0, 0, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x008000));
	card(20, 0, 0, 0, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x01030301));
	card(20, 1, 2, 1, 3);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x000302));
	card(20, 1, 3, 4, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x000305));
	card(20, 1, 5, 5, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x04038200));
	card(20, 1, 7, 0, 0);
	assert(ask(QMI_UIM, 0x2F, "", 0, 0x000600));
	card(20, 1, 1, 0, 0);

	/* its changes: told to who asked, no longer once that client is gone. D73AP asks for the extended status alone (boot-hw86) */
	assert(qmi_sim_changed(&t, out, 0) == 0);
	assert(ask(QMI_UIM, 0x2E, "\x01\x04\0\x02\0\0\0", 7, 0) && t.sim_client == 0 && out[23] == 0);
	assert(ask(QMI_UIM, 0x2E, "\x01\x04\0\x04\0\0\0", 7, 0) && t.sim_client == 7 && out[23] == 4);
	assert(qmi_sim_changed(&t, out, 0x01030301) != 0);
	assert(ask(QMI_UIM, 0, "", 0, 0) && t.sim_client == 0);
	assert(ask(QMI_UIM, 0x2E, all, sizeof(all), 0) && t.sim_client == 7);
	out_n = qmi_sim_changed(&t, out, 0x01030301);
	assert(out_n != 0 && out[5] == 7 && out[6] == 4 && out[9] == 0x32);
	card(13, 1, 2, 1, 3);
	assert(ask(QMI_CTL, 0x23, "\x01\x02\0\x0B\x07", 5, 0) && t.sim_client == 0);

	/* clients are numbered from 1, never 0 or FF */
	for (int i = 0; i < 600; i++) {
		assert(ask(QMI_CTL, 0x22, "\x01\x01\0\x03", 4, 0) && t.clients[3] != 0 && t.clients[3] != 0xFF && out[23] == t.clients[3]);
	}
	assert(ask(QMI_CTL, 0x21, "", 0, 0) && ask(QMI_CTL, 0x27, "", 0, 0));

	/* the IMEI, a made up one: for the first SIM's subscription; not known, then asked for again, once, when it is */
	assert(ask(QMI_DMS, 0x54, "\x01\x04\0\x01\0\0\0", 7, 0) && !ask(QMI_DMS, 0x54, "\x01\x04\0\x02\0\0\0", 7, 0) && !ask(QMI_DMS, 0x54, "", 0, 0));
	assert(qmi_started(&t, out) == 0 && !ask(QMI_DMS, 0x25, "", 0, 0) && out_n == 20);
	t.sim_client = 7;
	assert(qmi_started(&t, out) == 12 && out[4] == QMI_CTL && out[6] == 2 && out[8] == 0x27 && out[10] == 0 && t.sim_client == 0);
	assert(qmi_started(&t, out) == 0);
	imei = "490154203237518";
	assert(ask(QMI_DMS, 0x25, "", 0, 0) && out_n == 20 + 3 + 15 && out[20] == 0x11 && out[21] == 15 && memcmp(out + 23, imei, 15) == 0);
	assert(qmi_started(&t, out) == 0);

	/* never: the PIN, the SIM's files, Apple's activation, a connection, a text */
	assert(!ask(QMI_UIM, 0x26, pin, sizeof(pin), 0x01030301));
	assert(!ask(QMI_UIM, 0x20, "", 0, 0));
	assert(!ask(0xE2, 0x01, "", 0, 0) && !ask(0x01, 0x20, "", 0, 0) && !ask(0x05, 0x20, "", 0, 0));

	/* what is not a whole question is not answered, and not read past its end */
	for (uint32_t n = 0; n < 30; n++) {
		uint8_t *f = malloc(n + 1);

		memset(f, 0xFF, n + 1);
		for (unsigned s = 0; s < 256; s += s == 0 ? 11 : 245) {
			for (uint32_t i = 0; i < n; i++) {
				f[i] = i == 0 ? 1 : i == 4 ? (uint8_t)s : i == 6 ? 0 : 0xFF;
			}
			uint8_t *exact = malloc(n == 0 ? 1 : n);

			memcpy(exact, f, n);
			assert(qmi_answer(&t, exact, n, out, 0, NULL, &service, &what, &good) == 0);
			free(exact);
		}
		free(f);
	}
	assert(!ask(QMI_UIM, 0x2E, "\x01\xFF\0\x01", 4, 0) && !ask(QMI_CTL, 0x22, "\x01", 1, 0));
	puts("s10_cp_qmi: ok");
	return 0;
}
