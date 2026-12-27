/*
 * One mobile data connection on the Galaxy S10: the four messages that ask for it, and the modem's answer with an IPv4 address.
 * Included by s10_cp_ipc.h.
 *
 * Every byte from this phone's libsec-ril.so (read as data, nothing copied): IpcTxSetLteAttachProfile, IpcTxPsAttach,
 * IpcTxDefinePdpContext, IpcTxSetPdpContext, IpcRxIpConfiguration, HandleIpAddr, IpcRxGprsCallStatus, IpcRxNetRegState. Their lengths
 * are the Galaxy S20's, and so are the order and the connection's number, 2 (Jesvi, tools/cellular/live-modem.c, MIT).
 *
 * Asked once, and only at home: roaming can cost money. The APN is the owner's; it and the address are never logged.
 * shortcut: a connection that the network ends is not asked for again; do so, further and further apart, once one has been held
 */
#ifndef HAKIOS_S10_CP_DATA_H
#define HAKIOS_S10_CP_DATA_H

#define CP_APN_MOST     100u            /* the library takes 101; one 0 behind it */
#define CP_DATA_CID     2u
#define CP_IPV4         2u              /* DataProtocol 1; 5 is IPv6, 6 both */
#define CP_IP_BYTES     0x9Au           /* of 0d 09, up to the MTU */

struct cp_session {
	uint8_t address[4], dns1[4], dns2[4];   /* in the network's order */
	uint16_t mtu;
};

static struct cp_data {
	char apn[CP_APN_MOST + 1];              /* written by the sysctl before the start only */
	bool home, asked, up;
	struct cp_session session;
} cp_data;

/* letters, digits, points and hyphens. False: not an APN, and nothing is kept */
static bool
cp_apn_set(const char *apn)
{
	uint32_t n = 0;

	for (; apn[n] != 0; n++) {
		const char c = apn[n];

		if (n == CP_APN_MOST || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) {
			return false;
		}
	}
	memset(cp_data.apn, 0, sizeof(cp_data.apn));
	memcpy(cp_data.apn, apn, n);
	return n != 0;
}

/* The messages in their order; m holds 0x151 bytes. Their length, 0 past the last */
static uint32_t
cp_data_message(unsigned step, const char *apn, uint8_t *m)
{
	static const struct { uint16_t length; uint8_t index, first; } message[] = { { 0x151, 0x14, 1 }, { 0xA, 3, 1 }, { 0x95, 1, 1 }, { 0xF8, 4, 1 } };
	uint32_t length;

	if (step >= sizeof(message) / sizeof(message[0])) {
		return 0;
	}
	length = message[step].length;
	memset(m, 0, length);
	m[0] = (uint8_t)length;
	m[1] = (uint8_t)(length >> 8);
	m[4] = 0x0D;
	m[5] = message[step].index;
	m[6] = 3;
	m[7] = message[step].first;
	if (step == 1) {                        /* attach */
		return length;
	}
	m[8] = step == 0 ? 1 : CP_DATA_CID;     /* 1: the attach's own connection */
	if (step != 3) {                        /* 3 names a connection that 2 defined; no user, no password */
		m[9] = CP_IPV4;
		memcpy(m + 10, apn, strlen(apn));
	}
	if (step == 0) {
		m[0x14F] = CP_IPV4;             /* abroad */
	}
	return length;
}

/* the modem's 0d 09. False: not an IPv4 address of ours */
static bool
cp_session_read(const struct cp_ipc *m, struct cp_session *s)
{
	static const uint8_t none[4];
	const uint8_t *d = m->data;

	if (m->group != 0x0D || m->index != 9 || m->type != 3 || m->n < CP_IP_BYTES || d[0] != CP_DATA_CID || (d[1] & 1) == 0 ||
	    memcmp(d + 3, none, 4) == 0) {
		return false;
	}
	memcpy(s->address, d + 3, 4);
	memcpy(s->dns1, d + 7, 4);
	memcpy(s->dns2, d + 11, 4);
	s->mtu = (uint16_t)(d[0x98] | d[0x99] << 8);
	if ((d[2] & 1u << 5) == 0 || s->mtu < 576 || s->mtu > 1500) {   /* bit 13: it says one; the library's own else */
		s->mtu = 1500;
	}
	return true;
}

static void
cp_data_told(struct cp_link *l, uint32_t t, const struct cp_ipc *m)
{
	if (cp_data.up && m->group == 0x0D && m->index == 0x10 && m->type == 3 && m->n >= 2 && m->data[0] == CP_DATA_CID && m->data[1] != 1 &&
	    m->data[1] != 0x0A && m->data[1] != 0x0B) {     /* the library: every other state is "disconnected" */
		cp_data.up = false;
		cp_say("s10_cp: data: %u ms: the connection has ended\n", t);
		cp_carry(l, NULL);
	} else if (m->group == 8 && m->index == 5 && m->n >= 3 && m->data[1] == 3) {   /* registered for data: 2 at home, 6 abroad */
		cp_data.home = m->data[2] == 2;
	} else if (cp_session_read(m, &cp_data.session)) {
		cp_data.up = true;
		cp_say("s10_cp: data: %u ms: the network gave an IPv4 address (not shown) and %s name server, MTU %u\n", t,
		    (cp_data.session.dns1[0] | cp_data.session.dns2[0]) != 0 ? "a" : "NO", cp_data.session.mtu);
		cp_carry(l, &cp_data.session);
	}
}

/* every ms of the talk once the modem is on, when the owner asked for data */
static void
cp_data_step(struct cp_link *l, uint32_t t)
{
	uint8_t m[0x151];
	uint32_t n;

	if (cp_data.asked || !cp_data.home || cp_data.apn[0] == 0) {
		return;
	}
	cp_data.asked = true;
	for (unsigned step = 0; (n = cp_data_message(step, cp_data.apn, m)) != 0; step++) {
		m[2] = ++l->number;
		if (!cp_send(l, CH_IPC0, m, n)) {
			cp_say("s10_cp: data: message %u does not go\n", step);
			return;
		}
	}
	cp_say("s10_cp: data: %u ms: a connection asked for, once\n", t);
}

#endif /* HAKIOS_S10_CP_DATA_H */
