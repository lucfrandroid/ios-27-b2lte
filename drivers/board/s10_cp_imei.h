/*
 * This phone's own IMEI on the Galaxy S10, asked of its modem for iOS' telephony (drivers/iokit/BoardBaseband.cpp). Included by
 * s10_cp_ipc.h. A question of type 2, which reads; the message that sets one is another (BuildIpcMiscSetSerialNumber) and is not here.
 *
 * The message, from this phone's libsec-ril.so (read as data, nothing copied): BuildIpcMiscMobileEquipmentSerialNumber, group 0A,
 * index 3, one byte: which number, 1 the IMEI; BuildRilDataMiscMobileEquipmentSerialNumber: which, how many characters, the characters;
 * OnGetDevInfoDone: 15 characters, or 17, the last two then being the software's version.
 *
 * In memory only and wiped with the modem's end. Never logged: only whether it is known, and of an answer that is none, its form.
 */
#ifndef HAKIOS_S10_CP_IMEI_H
#define HAKIOS_S10_CP_IMEI_H

#define CP_IMEI_DIGITS  15u
#define CP_IMEI_WAIT    5000u           /* from one question to the next: a modem that has just started may not know it yet */
#define CP_IMEI_TIMES   6u

static struct {
	char digits[CP_IMEI_DIGITS + 1];
	uint32_t since, times;
	bool waits, over, ready;
} cp_imei;

/* 15 digits, not all the same, whose last is the check digit of the others (3GPP TS 23.003, annex B) */
static bool
cp_imei_right(const uint8_t *d)
{
	uint32_t sum = 0;
	bool differ = false;

	for (uint32_t i = 0; i < CP_IMEI_DIGITS; i++) {
		uint32_t v = d[i] - (uint32_t)'0';

		if (v > 9) {
			return false;
		}
		differ |= d[i] != d[0];
		v = i % 2 != 0 ? v * 2 : v;
		sum += v / 10 + v % 10;
	}
	return differ && sum % 10 == 0;
}

/* how a number that is none looks, without a digit of it: how long, how many digits it begins with, whether another character follows the 15 */
static void
cp_imei_shape(uint32_t t, const struct cp_ipc *m)
{
	const uint32_t room = m->n - 2, n = m->data[1] < room ? m->data[1] : room;
	uint32_t digits = 0;

	while (digits < n && m->data[2 + digits] >= '0' && m->data[2 + digits] <= '9') {
		digits++;
	}
	cp_say("s10_cp: %u ms: IMEI: an answer that is none: kind %u, says %u characters, %u are there, begins with %u digits, %s\n", t,
	    m->data[0], m->data[1], room, digits, digits < CP_IMEI_DIGITS ? "too few" : cp_imei_right(m->data + 2) ? "the check digit is right" :
	    "the check digit is wrong");
}

static void
cp_imei_told(uint32_t t, const struct cp_ipc *m)
{
	const uint8_t *d = m->data;

	if (!cp_imei.waits || cp_imei.over) {
		return;
	}
	if (m->group == 0x0A && m->index == 3 && m->type == 2 && m->n >= 2) {
		const uint8_t *more = d + 2 + CP_IMEI_DIGITS;
		const bool whole = d[1] <= m->n - 2, longer = whole && d[1] == CP_IMEI_DIGITS + 2 && more[0] >= '0' && more[0] <= '9' &&
		    more[1] >= '0' && more[1] <= '9';

		if (d[0] <= 1 && whole && (d[1] == CP_IMEI_DIGITS || longer || (d[1] > CP_IMEI_DIGITS && more[0] == 0)) && cp_imei_right(d + 2)) {
			cp_imei.over = true;
			memcpy(cp_imei.digits, d + 2, CP_IMEI_DIGITS);
			__atomic_store_n(&cp_imei.ready, true, __ATOMIC_RELEASE);
			cp_say("s10_cp: %u ms: IMEI known\n", t);
		} else {
			cp_imei_shape(t, m);
		}
	} else if (m->group == 0x80 && m->index == 1 && m->n >= 5 && d[0] == 0x0A && d[1] == 3 && (d[3] | d[4] << 8) != 0x8000) {
		cp_say("s10_cp: %u ms: IMEI: refused, %04x\n", t, d[3] | d[4] << 8);
	}
}

/* every ms of the talk once the modem is on */
static void
cp_imei_step(struct cp_link *l, uint32_t t)
{
	if (cp_imei.over || (cp_imei.waits && t - cp_imei.since < CP_IMEI_WAIT)) {
		return;
	}
	if (cp_imei.times++ == CP_IMEI_TIMES) {
		cp_imei.over = true;
		cp_say("s10_cp: %u ms: IMEI not known: asked %u times\n", t, CP_IMEI_TIMES);
		return;
	}
	cp_imei.waits = true;
	cp_imei.since = t;
	(void)cp_ask(l, 0x0A, 3, (const uint8_t *)"\1", 1);
}

/* the modem is off */
static void
cp_imei_end(void)
{
	__atomic_store_n(&cp_imei.ready, false, __ATOMIC_RELEASE);
	cp_wipe(&cp_imei, sizeof(cp_imei));
}

/* False: not known, and TO is empty */
static bool
cp_imei_give(char to[CP_IMEI_DIGITS + 1])
{
	bool good = __atomic_load_n(&cp_imei.ready, __ATOMIC_ACQUIRE);

	memcpy(to, cp_imei.digits, sizeof(cp_imei.digits));
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	good = good && __atomic_load_n(&cp_imei.ready, __ATOMIC_RELAXED);       /* still: it is not being wiped */
	if (!good) {
		cp_wipe(to, CP_IMEI_DIGITS + 1);
	}
	return good;
}

#endif /* HAKIOS_S10_CP_IMEI_H */
