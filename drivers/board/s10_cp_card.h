/*
 * Whose SIM it is on the Galaxy S10, for the choice of an APN: the operator's code, how the card's number begins, its two groups.
 * Included by s10_cp_ipc.h. Asked once, when the SIM is open; questions and reads, which change nothing on it.
 *
 * The messages, from this phone's libsec-ril.so (read as data, nothing copied): IpcTxGetImsi, IpcRxMiscImsi, IpcRxNotiICCID,
 * IpcTxGetSimAppsInfo, IpcRxSecSimAppInfo, IpcTxGetRsimWithAid, IpcRxSecRSIM; the files, their folder and the two commands for each,
 * its size and then its bytes: SimManager::StartInternalSimIo and OnInternalSimIoDone.
 *
 * Of the subscriber's number only the operator's code is kept, of the card's number the first digits. Never logged.
 */
#ifndef HAKIOS_S10_CP_CARD_H
#define HAKIOS_S10_CP_CARD_H

#define CP_CARD_WAIT    5000u           /* for one answer */
#define CP_CARD_TIMES   6u              /* the first question, right after the PIN: the SIM may not be ready yet */

/* CARD_SIZE and CARD_BYTES: for each of cp_card_files */
enum cp_card_step { CARD_CODE, CARD_APPS, CARD_FILES, CARD_DONE = CARD_FILES + 6 };

static const uint16_t cp_card_files[3] = { 0x6FAD, 0x6F3E, 0x6F3F };   /* EF_AD: how long the network's code is; EF_GID1; EF_GID2 */

static struct cp_card {
	struct hakios_cp_card give;
	uint32_t step, since, times;
	bool waits, ready;
	uint8_t app, aid_n, aid[16];            /* the card's own phone application; app 0 USIM, 3 the old SIM */
	uint8_t size;
} cp_card = { .give = { .gid_n = { CP_GID_UNKNOWN, CP_GID_UNKNOWN } } };

static void
cp_card_next(uint32_t step)
{
	cp_card.step = step;
	cp_card.waits = false;
}

/* what was asked has no answer: a file is left unknown, without its bytes asked for */
static void
cp_card_none(void)
{
	const uint32_t s = cp_card.step;

	if (s == CARD_CODE && ++cp_card.times < CP_CARD_TIMES) {
		cp_card.waits = false;                  /* once more */
		return;
	}
	cp_card_next(s == CARD_CODE ? CARD_APPS : s == CARD_APPS ? CARD_DONE : ((s - CARD_FILES) | 1) + 1 + CARD_FILES);
}

/* A file's size: of a USIM's answer, tag 80 in 62; of an old SIM's, its bytes 2 and 3 */
static uint32_t
cp_card_size(const uint8_t *d, uint32_t n)
{
	if (n < 4 || d[0] != 0x62) {
		return n < 4 ? 0 : (uint32_t)d[2] << 8 | d[3];
	}
	for (uint32_t at = 2; at + 2 <= n && at + 2 + d[at + 1] <= n; at += 2u + d[at + 1]) {
		if (d[at] == 0x80 && d[at + 1] == 2) {
			return (uint32_t)d[at + 2] << 8 | d[at + 3];
		}
	}
	return 0;
}

static void
cp_card_file(const uint8_t *d, uint32_t n)
{
	const uint32_t file = (cp_card.step - CARD_FILES) / 2;
	const bool bytes = (cp_card.step - CARD_FILES) % 2 != 0;

	if (n < 3 || d[2] > n - 3 || (d[0] != 0x90 && d[0] != 0x91 && d[0] != 0x9F)) {
		if (n >= 2 && file > 0 && ((d[0] == 0x6A && d[1] == 0x82) || (d[0] == 0x94 && d[1] == 4))) {
			cp_card.give.gid_n[file - 1] = 0;       /* "file not found": a SIM without groups */
		}
		cp_card_none();
		return;
	}
	n = d[2];
	d += 3;
	if (!bytes) {
		const uint32_t size = cp_card_size(d, n);

		if (size == 0) {
			cp_card_none();
			return;
		}
		cp_card.size = size < CP_GID_BYTES ? (uint8_t)size : CP_GID_BYTES;
	} else if (file == 0) {
		if (n >= 4 && ((d[3] & 0xF) == 2 || (d[3] & 0xF) == 3)) {
			cp_card.give.code_digits = 3 + (d[3] & 0xF);
		}
	} else if (n <= CP_GID_BYTES) {
		memcpy(cp_card.give.gid[file - 1], d, n);
		cp_card.give.gid_n[file - 1] = (uint8_t)n;
	}
	cp_card_next(cp_card.step + 1);
}

static void
cp_card_told(const struct cp_ipc *m)
{
	const uint8_t *d = m->data;

	if (m->group == 5 && m->index == 0x0C && m->type == 3 && m->n >= 1 && d[0] <= m->n - 1) {     /* two digits a byte, the low one first */
		for (uint32_t i = 0; i < CP_ICCID_DIGITS && i / 2 < d[0]; i++) {
			const uint8_t digit = d[1 + i / 2] >> (i % 2 * 4) & 0xF;

			if (digit > 9) {
				break;
			}
			cp_card.give.iccid[i] = (char)('0' + digit);
		}
	}
	if (!cp_card.waits) {
		return;
	}
	if (m->group == 0x80 && m->index == 1 && m->n >= 5 && (d[3] | d[4] << 8) != 0x8000) {         /* refused */
		/* (the operator's code: not at once, it is asked for again when its time is over) */
		if (cp_card.step != CARD_CODE && d[0] == 5 && d[1] == (cp_card.step == CARD_APPS ? 0x0F : 5)) {
			cp_card_none();
		}
	} else if (cp_card.step == CARD_CODE && m->group == 0x0A && m->index == 2 && m->type == 2) {
		bool good = m->n >= 7 && d[0] >= 6 && d[0] <= 15;

		for (uint32_t i = 0; good && i < 6; i++) {
			good = d[1 + i] >= '0' && d[1 + i] <= '9';
		}
		if (good) {
			memcpy(cp_card.give.code, d + 1, 6);
			cp_card_next(CARD_APPS);
		}
	} else if (cp_card.step == CARD_APPS && m->group == 5 && m->index == 0x0F && m->type == 2 && m->n >= 1) {
		const uint8_t *app = NULL;

		/* one record is 24 bytes: its kind, its name's length, its name, its PINs' states */
		for (uint32_t i = 0; i < d[0] && 1 + (i + 1) * 24 <= m->n; i++) {
			const uint8_t *a = d + 1 + i * 24;

			if (a[0] == 0 || (a[0] == 3 && app == NULL)) {
				app = a;
			}
		}
		if (app == NULL || app[1] > sizeof(cp_card.aid)) {
			cp_card_none();
			return;
		}
		cp_card.app = app[0];
		cp_card.aid_n = app[1];
		memcpy(cp_card.aid, app + 2, app[1]);
		cp_card_next(CARD_FILES);
	} else if (cp_card.step >= CARD_FILES && m->group == 5 && m->index == 5 && m->type == 2) {
		cp_card_file(d, m->n);
	}
}

/* a file's size (GET RESPONSE after its selection), or its first bytes (READ BINARY) */
static bool
cp_card_ask_file(struct cp_link *l)
{
	const uint16_t file = cp_card_files[(cp_card.step - CARD_FILES) / 2];
	const bool bytes = (cp_card.step - CARD_FILES) % 2 != 0;
	uint8_t m[0x2C] = { sizeof(m), 0, ++l->number, 0, 5, 5, 2, bytes ? 0xB0 : 0xC0, cp_card.app, cp_card.aid_n };

	memcpy(m + 0xA, cp_card.aid, cp_card.aid_n);
	m[0x1A] = (uint8_t)file;
	m[0x1B] = (uint8_t)(file >> 8);
	m[0x1C] = 2;                            /* its folder: 3F00, then 7FFF of a USIM, 7F20 of an old SIM */
	m[0x1E] = 0x3F;
	m[0x1F] = cp_card.app == 0 ? 0xFF : 0x20;
	m[0x20] = 0x7F;
	m[0x2B] = bytes ? cp_card.size : 0xF;
	return cp_send(l, CH_IPC0, m, sizeof(m));
}

/* every ms of the talk once the modem is on, when the owner asked for data */
static void
cp_card_step(struct cp_link *l, uint32_t t)
{
	if (cp_card.ready || (cp_card.step == CARD_CODE && !cp_card.waits && cp_sim.lock != 0 && cp_sim.lock != 0x82 && cp_sim.lock != 0x83)) {
		return;
	}
	if (cp_card.waits && t - cp_card.since >= CP_CARD_WAIT) {
		cp_card_none();
	}
	if (cp_card.waits) {
		return;
	}
	if (cp_card.step >= CARD_DONE) {
		cp_say("s10_cp: SIM: %u ms: its operator's code is %s, for the choice of an APN (not shown)\n", t,
		    cp_card.give.code[0] != 0 ? "read" : "NOT read");
		cp_card.give.version = CP_GIVE_VERSION;
		if (cp_card.give.code_digits == 5) {
			cp_card.give.code[5] = 0;               /* it is the subscriber's */
		}
		__atomic_store_n(&cp_card.ready, true, __ATOMIC_RELEASE);
		return;
	}
	cp_card.waits = true;
	cp_card.since = t;
	if (!(cp_card.step == CARD_CODE ? cp_ask(l, 0x0A, 2, NULL, 0) : cp_card.step == CARD_APPS ? cp_ask(l, 5, 0x0F, NULL, 0) :
	    cp_card_ask_file(l))) {
		cp_say("s10_cp: SIM: a question does not go\n");
	}
}

/* the modem is off */
static void
cp_card_end(void)
{
	__atomic_store_n(&cp_card.ready, false, __ATOMIC_RELEASE);
	cp_wipe(&cp_card.give, sizeof(cp_card.give));
}

#endif /* HAKIOS_S10_CP_CARD_H */
