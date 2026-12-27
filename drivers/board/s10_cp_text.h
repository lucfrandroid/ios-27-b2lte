/*
 * Texts that arrive on the Galaxy S10: held here until a program has kept them, and only then is the network told that they arrived.
 * Included by s10_cp_ipc.h. Off until the owner turns it on (kern.hakios.cp_sms=1): the modem is then not told that we take texts.
 *
 * The messages, from this phone's libsec-ril.so (read as data, nothing copied): IpcTxSetDeviceReady, IpcRxIncomingMsg,
 * IpcTxDeliveryReport. A text that nobody kept is not acknowledged, so the network sends it again later.
 * Nothing of a text is ever logged. Sending one has no code here.
 */
#ifndef HAKIOS_S10_CP_TEXT_H
#define HAKIOS_S10_CP_TEXT_H

#define CP_TEXTS        8u

enum cp_text_state { TEXT_NONE, TEXT_HELD, TEXT_KEPT };

static struct cp_texts {
	uint32_t on;                                    /* the owner's word */
	uint32_t number;
	bool asks, answered;                            /* the modem asked whether we take texts; it was told yes */
	struct {
		uint32_t state;                         /* NONE to HELD and KEPT to NONE by the talk, HELD to KEPT by the sysctl */
		struct hakios_cp_text text;
	} slot[CP_TEXTS];
} cp_texts;

static void
cp_text_told(uint32_t t, const struct cp_ipc *m)
{
	const uint8_t *d = m->data;

	if (m->group != 4) {
		return;
	}
	if (m->index == 7) {
		cp_texts.asks |= m->type == 3;
		return;
	}
	if (m->index != 2 || m->type != 3) {
		return;
	}
	if (cp_texts.on == 0 || m->n < 7 || d[0] != 2 || d[5] == 0 || d[5] > m->n - 6) {      /* 2: not CDMA */
		cp_say("s10_cp: text: %u ms: one came, NOT taken: %s\n", t, cp_texts.on == 0 ? "not turned on" : "not of a form we know");
		return;
	}
	for (unsigned i = 0; i < CP_TEXTS; i++) {
		struct hakios_cp_text *to = &cp_texts.slot[i].text;

		if (__atomic_load_n(&cp_texts.slot[i].state, __ATOMIC_ACQUIRE) == TEXT_NONE) {
			*to = (struct hakios_cp_text){ .version = CP_GIVE_VERSION, .number = ++cp_texts.number, .kind = d[1], .reference = d[4],
				.n = d[5] };
			memcpy(to->bytes, d + 6, d[5]);
			__atomic_store_n(&cp_texts.slot[i].state, TEXT_HELD, __ATOMIC_RELEASE);
			cp_say("s10_cp: text: %u ms: one came, held until it is kept\n", t);
			return;
		}
	}
	cp_say("s10_cp: text: %u ms: one came, NOT taken: %u wait to be kept\n", t, CP_TEXTS);
}

/* the oldest that is held. False: none */
static bool
cp_text_oldest(struct hakios_cp_text *text)
{
	int oldest = -1;

	for (int i = 0; i < (int)CP_TEXTS; i++) {
		if (__atomic_load_n(&cp_texts.slot[i].state, __ATOMIC_ACQUIRE) == TEXT_HELD &&
		    (oldest < 0 || cp_texts.slot[i].text.number < cp_texts.slot[oldest].text.number)) {
			oldest = i;
		}
	}
	if (oldest >= 0) {
		*text = cp_texts.slot[oldest].text;
	}
	return oldest >= 0;
}

/* the program has it on the flash. False: no such text is held */
static bool
cp_text_kept(uint32_t number)
{
	for (unsigned i = 0; i < CP_TEXTS; i++) {
		if (cp_texts.slot[i].text.number == number && __sync_bool_compare_and_swap(&cp_texts.slot[i].state, TEXT_HELD, TEXT_KEPT)) {
			return true;
		}
	}
	return false;
}

/* every ms of the talk once the modem is on, when the owner asked for data */
static void
cp_text_step(struct cp_link *l, uint32_t t)
{
	if (cp_texts.on != 0 && cp_texts.asks && !cp_texts.answered) {
		uint8_t m[7] = { sizeof(m), 0, ++l->number, 0, 4, 7, 3 };

		cp_texts.answered = true;
		cp_say("s10_cp: text: %u ms: %s\n", t, cp_send(l, CH_IPC0, m, sizeof(m)) ? "the modem may bring texts" : "the modem takes no message");
	}
	for (unsigned i = 0; i < CP_TEXTS; i++) {
		if (__atomic_load_n(&cp_texts.slot[i].state, __ATOMIC_ACQUIRE) == TEXT_KEPT) {
			uint8_t m[12] = { sizeof(m), 0, ++l->number, 0, 4, 6, 1, 2, 0, 0, cp_texts.slot[i].text.reference, 0 };

			cp_say("s10_cp: text: %u ms: kept; %s\n", t, cp_send(l, CH_IPC0, m, sizeof(m)) ? "the network is told" :
			    "the network can NOT be told, and will send it again");
			cp_wipe(&cp_texts.slot[i].text, sizeof(cp_texts.slot[i].text));
			__atomic_store_n(&cp_texts.slot[i].state, TEXT_NONE, __ATOMIC_RELEASE);
		}
	}
}

#endif /* HAKIOS_S10_CP_TEXT_H */
