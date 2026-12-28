/* SPDX-License-Identifier: MIT */
/*
 * What iOS' own telephony (CommCenter) asks a modem, answered for the Galaxy S10's (boot argument s10_cell, with
 * drivers/iokit/BoardBaseband.cpp, which carries the frames). iOS speaks QMI, Qualcomm's message format, to it; the S10's modem
 * speaks Samsung's, so what iOS asks is answered here from what the modem last said. Now: the SIM's state, this phone's own IMEI once
 * the modem said it and with s10_cell=2 only ("not ready" before that), and no service.
 *
 * Every other question gets "not supported", among them, on purpose: the SIM's files, Apple's
 * activation of the modem, a connection, and the PIN. The PIN has one door, the app SIM PIN (s10_cp_sim.h): a PIN typed in iOS'
 * own window is refused here without the SIM hearing of it, so it uses no try.
 *
 * Frames: 01 | u16 length | u8 flags | u8 service | u8 client | message. A message of service 0: u8 flags | u8 number | u16 what |
 * u16 length | values; of another: u8 flags | u16 number | u16 what | u16 length | values. A value: u8 kind | u16 length | bytes.
 *
 * The frames, the services and what a modem without a SIM answers are from guacamole's bsd/dev/sweet_abp.c (ios-guacamole), after
 * ios-sweet and ios-redfin:
 *
 * Copyright (c) 2026 Corey Cusick
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files
 * (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge,
 * publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do
 * so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
#ifndef HAKIOS_S10_CP_QMI_H
#define HAKIOS_S10_CP_QMI_H

#define QMI_ROOM                256u            /* no answer is longer */
#define QMI_NOT_SUPPORTED       0x5Eu
#define QMI_NOT_READY           0x34u
#define QMI_NO_MODEM            0xFFFFFFFFu     /* in place of the SIM's word: the modem is off, or said nothing of a SIM */

enum { QMI_CTL = 0x00, QMI_DMS = 0x02, QMI_NAS = 0x03, QMI_UIM = 0x0B };

/* one of CommCenter's connections */
struct qmi_talk {
	uint8_t clients[256];           /* the last client number given, for each service */
	uint8_t sim_client;             /* who wants to hear of the SIM; 0 nobody */
	uint8_t mode;                   /* the radio's mode it asked for, given back; 0 online */
	bool imei_wanted;               /* asked for when it was not known */
};

struct qmi_out {
	uint8_t *b;
	uint32_t n;
};

static void
qmi_value(struct qmi_out *o, uint8_t kind, const void *v, uint32_t n)
{
	if (o->n + 3 + n > QMI_ROOM) {
		return;
	}
	o->b[o->n] = kind;
	o->b[o->n + 1] = (uint8_t)n;
	o->b[o->n + 2] = (uint8_t)(n >> 8);
	memcpy(o->b + o->n + 3, v, n);
	o->n += 3 + n;
}

/* the value KIND of a question, of WANT bytes or more; NULL: none */
static const uint8_t *
qmi_find(const uint8_t *v, uint32_t n, uint8_t kind, uint32_t want)
{
	while (n >= 3) {
		const uint32_t bytes = v[1] | (uint32_t)v[2] << 8;

		if (bytes > n - 3) {
			return NULL;
		}
		if (v[0] == kind) {
			return bytes >= want ? v + 3 : NULL;
		}
		v += 3 + bytes;
		n -= 3 + bytes;
	}
	return NULL;
}

/*
 * The SIM, from cp_sim_state() (tries << 16 | state << 8 | key; Samsung's codes) in the form of UIM's card status: one slot.
 * A state not known is "detected", which iOS takes for "not ready yet". The program's name is a USIM's by the standard (3GPP TS
 * 31.110), not read from the card.
 */
static void
qmi_card(struct qmi_out *o, uint32_t sim)
{
	static const uint8_t usim[7] = { 0xA0, 0x00, 0x00, 0x00, 0x87, 0x10, 0x02 };
	const uint8_t tries = (uint8_t)(sim >> 16), lock = (uint8_t)(sim >> 8), key = (uint8_t)sim;
	const bool there = sim != QMI_NO_MODEM && lock != 0x80 && lock != 0xFF, open = lock == 0 || lock == 0x82 || lock == 0x83;
	uint8_t c[64], *p = c + 9;

	memset(c, 0, sizeof(c));
	memset(c, 0xFF, 8);                     /* the programs in use: none */
	c[8] = 1;                               /* one slot */
	if (!there) {
		qmi_value(o, 0x10, c, 9 + 6);
		return;
	}
	c[0] = c[1] = 0;                        /* the network's: slot 0, program 0 */
	p[0] = 1;                               /* a card */
	p[5] = 1;                               /* one program */
	p += 6;
	p[0] = 2;                               /* a USIM; its state: 7 ready, 2 wants the PIN, 3 the PUK, 5 blocked, 1 detected */
	p[1] = open ? 7 : lock != 3 ? 1 : key == 1 ? 2 : key == 2 ? 3 : key == 5 ? 5 : 1;
	p[2] = open ? 2 : 0;                    /* its network lock: ready, not known */
	p[6] = sizeof(usim);
	memcpy(p + 7, usim, sizeof(usim));
	p += 7 + sizeof(usim) + 1;
	p[0] = p[-14] == 2 ? 1 : p[-14] == 3 ? 4 : p[-14] == 5 ? 5 : 0;         /* the PIN: 1 wanted, 4 blocked, 5 for good */
	p[1] = p[0] == 1 ? tries : 0;
	qmi_value(o, 0x10, c, (uint32_t)(p + 6 - c));
}

static uint32_t
qmi_close(struct qmi_out *o, uint8_t service, uint8_t client, uint8_t flags, uint16_t number, uint16_t what)
{
	uint8_t *b = o->b;
	const uint32_t head = service == QMI_CTL ? 12 : 13;

	b[0] = 1;
	b[1] = (uint8_t)(o->n - 1);
	b[2] = (uint8_t)((o->n - 1) >> 8);
	b[3] = 0x80;                            /* from the modem */
	b[4] = service;
	b[5] = client;
	b[6] = flags;
	b[7] = (uint8_t)number;
	if (service != QMI_CTL) {
		b[8] = (uint8_t)(number >> 8);
	}
	b[head - 4] = (uint8_t)what;
	b[head - 3] = (uint8_t)(what >> 8);
	b[head - 2] = (uint8_t)(o->n - head);
	b[head - 1] = (uint8_t)((o->n - head) >> 8);
	return o->n;
}

/* what is not asked: the SIM's state changed. The frame's length; 0: nobody wants to hear it */
static uint32_t
qmi_sim_changed(const struct qmi_talk *t, uint8_t b[QMI_ROOM], uint32_t sim)
{
	struct qmi_out o = { b, 13 };

	if (t->sim_client == 0) {
		return 0;
	}
	qmi_card(&o, sim);
	return qmi_close(&o, QMI_UIM, t->sim_client, 4, 0, 0x32);
}

/*
 * The IMEI is known now, and it was asked for before: iOS asks again when the modem says that it started, which it did (control's
 * "sync", at which libATCommandStudio gives every client a new number and starts it afresh). The frame's length; 0: nobody waits.
 */
static uint32_t
qmi_started(struct qmi_talk *t, uint8_t b[QMI_ROOM])
{
	struct qmi_out o = { b, 12 };

	if (!t->imei_wanted) {
		return 0;
	}
	t->imei_wanted = false;
	t->sim_client = 0;                      /* it asks again, with its new number */
	return qmi_close(&o, QMI_CTL, 0, 2, 0, 0x27);
}

static bool
qmi_control(struct qmi_talk *t, struct qmi_out *o, uint16_t what, const uint8_t *v, uint32_t n)
{
	static const uint8_t services[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x09, 0x0A, 0x0B, 0x0C, 0x10, 0x1A, 0x22, 0x24,
		                            0x2A, 0x2B, 0x30 };
	uint8_t list[1 + 5 * sizeof(services)];
	const uint8_t *asked;

	switch (what) {
	case 0x21:                              /* which services are there, each 1.64 */
		list[0] = sizeof(services);
		for (uint32_t i = 0; i < sizeof(services); i++) {
			const uint8_t one[5] = { services[i], 1, 0, 0x40, 0 };

			memcpy(list + 1 + 5 * i, one, sizeof(one));
		}
		qmi_value(o, 0x01, list, sizeof(list));
		return true;
	case 0x22:                              /* a client's number, for a service */
		if ((asked = qmi_find(v, n, 0x01, 1)) == NULL) {
			return false;
		}
		if (++t->clients[asked[0]] == 0xFF) {
			t->clients[asked[0]] = 1;
		}
		qmi_value(o, 0x01, (const uint8_t[2]){ asked[0], t->clients[asked[0]] }, 2);
		return true;
	case 0x23:                              /* given back */
		if ((asked = qmi_find(v, n, 0x01, 2)) == NULL) {
			return false;
		}
		if (asked[0] == QMI_UIM && asked[1] == t->sim_client) {
			t->sim_client = 0;
		}
		qmi_value(o, 0x01, asked, 2);
		return true;
	case 0x26:                              /* the link's form: as asked */
		if ((asked = qmi_find(v, n, 0x10, 2)) != NULL) {
			qmi_value(o, 0x10, asked, 2);
		}
		return true;
	default:
		return true;
	}
}

static bool
qmi_service(struct qmi_talk *t, struct qmi_out *o, uint8_t service, uint8_t client, uint16_t what, const uint8_t *v, uint32_t n, uint32_t sim, const char *imei)
{
	static const uint8_t nowhere[5] = { 0, 2, 2, 0, 0 };    /* not registered, calls and data detached, no radio in use */
	const uint8_t *asked;

	if (what == 0) {                        /* start afresh */
		if (service == QMI_UIM && client == t->sim_client) {
			t->sim_client = 0;
		}
		return true;
	}
	switch ((uint32_t)service << 16 | what) {
	case QMI_UIM << 16 | 0x2E:              /* tell me when it changes */
		if ((asked = qmi_find(v, n, 0x01, 4)) == NULL) {
			return false;
		}
		/* 1 the card's status, 4 the same extended: a model that may have two SIMs, D73AP, asks for 4 alone and takes either */
		t->sim_client = (asked[0] & 5) != 0 ? client : 0;
		qmi_value(o, 0x10, (const uint8_t[4]){ (uint8_t)(asked[0] & 5) }, 4);      /* and of nothing else */
		return true;
	case QMI_UIM << 16 | 0x2F:
		qmi_card(o, sim);
		return true;
	case QMI_DMS << 16 | 0x23:              /* the modem's version: ours, there is no other to give */
		qmi_value(o, 0x01, "HAKIOS-S10", 10);
		return true;
	case QMI_DMS << 16 | 0x54:              /* this client is for the first SIM's subscription, 1; there is no other modem */
		return (asked = qmi_find(v, n, 0x01, 4)) != NULL && asked[0] == 1;
	case QMI_DMS << 16 | 0x25:              /* the phone's numbers: its IMEI, and only that one is known */
		if (imei == NULL) {
			t->imei_wanted = true;
			return false;
		}
		t->imei_wanted = false;
		qmi_value(o, 0x11, imei, (uint32_t)strlen(imei));
		return true;
	case QMI_DMS << 16 | 0x2D:
		qmi_value(o, 0x01, &t->mode, 1);
		return true;
	case QMI_DMS << 16 | 0x2E:              /* the mode wanted: kept, the modem is not told */
		if ((asked = qmi_find(v, n, 0x01, 1)) == NULL) {
			return false;
		}
		t->mode = asked[0];
		return true;
	case QMI_NAS << 16 | 0x24:
		qmi_value(o, 0x01, nowhere, sizeof(nowhere));
		return true;
	case QMI_DMS << 16 | 0x01:              /* "tell me when": taken, nothing comes */
	case QMI_NAS << 16 | 0x02:
	case QMI_NAS << 16 | 0x03:
	case QMI_NAS << 16 | 0x4D:              /* the cells: none */
		return true;
	default:
		return false;
	}
}

/* IMEI: 15 digits, or NULL when not known. The answer to a frame, in B, which the caller wipes; its length, 0 for none. *service, *what: what it asked; *good: answered, not refused */
static uint32_t
qmi_answer(struct qmi_talk *t, const uint8_t *f, uint32_t n, uint8_t b[QMI_ROOM], uint32_t sim, const char *imei, uint8_t *service, uint16_t *what, bool *good)
{
	const uint8_t result[4] = { 0 };
	uint8_t refused[4] = { 1, 0, QMI_NOT_SUPPORTED, 0 };
	const uint32_t head = n > 4 && f[4] == QMI_CTL ? 12 : 13;
	struct qmi_out o = { b, head + 7 };     /* the values after the result, which comes first */
	uint32_t bytes;

	if (n < head || f[0] != 1 || (f[6] & (head == 12 ? 3 : 6)) != 0) {       /* short, not a frame, not a question */
		return 0;
	}
	*service = f[4];
	*what = (uint16_t)(f[head - 4] | f[head - 3] << 8);
	bytes = f[head - 2] | (uint32_t)f[head - 1] << 8;
	if (bytes > n - head) {
		return 0;
	}
	*good = *service == QMI_CTL ? qmi_control(t, &o, *what, f + head, bytes) :
	    qmi_service(t, &o, *service, f[5], *what, f + head, bytes, sim, imei);
	if (!*good) {
		o.n = head + 7;
		refused[2] = *service == QMI_DMS && *what == 0x25 ? QMI_NOT_READY : QMI_NOT_SUPPORTED;
	}
	b[head] = 2;
	b[head + 1] = 4;
	b[head + 2] = 0;
	memcpy(b + head + 3, *good ? result : refused, 4);
	return qmi_close(&o, *service, f[5], *service == QMI_CTL ? 1 : 2,
	    (uint16_t)(*service == QMI_CTL ? f[7] : f[7] | f[8] << 8), *what);
}

#endif /* HAKIOS_S10_CP_QMI_H */
