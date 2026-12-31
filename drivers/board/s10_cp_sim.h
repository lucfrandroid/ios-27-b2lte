/*
 * The SIM's PIN on the Galaxy S10: how many tries it has left, and one try, of digits the owner types on the phone itself.
 * Included by s10_cp_ipc.h, which has cp_send() and cp_ask().
 *
 * The messages, from this phone's libsec-ril.so (read as data, nothing copied): IpcTxSetPinStatus, IpcRxSecPinStatus,
 * IpcTxGetSimLockInfo, IpcRxSecLockInfo, IpcSimCache::GenerateSimStatusWithAppsInfo.
 *
 * The digits are only ever here, for the moment between the sysctl that brings them and the modem that takes them. They are not
 * logged, nor how many they are; nothing gives them back. They come from our app SIM PIN or from iOS' own window (iokit/Kernel/BoardBaseband.cpp),
 * through the same door: whoever is first. A PIN that is refused costs one of three tries, so:
 *   one try for each start of the phone, sent or not known to be; nothing here says it again;
 *   none unless the SIM asks for its PIN (not its PUK) and said within the last CP_SIM_FRESH ms that 3 tries or more are left.
 * PUK, a change of PIN and network locks have no code here.
 */
#ifndef HAKIOS_S10_CP_SIM_H
#define HAKIOS_S10_CP_SIM_H

#define CP_SIM_FRESH    12000u
#define CP_SIM_EVERY    5000u
#define CP_PIN_TRIES    3u
#define CP_PIN_LOOK     2000u           /* between two looks at what became of it */
#define CP_PIN_WAIT     30000u          /* then nobody knows; iOS waits 43 s for its answer */
#define SIM_LOCK_PIN    3u              /* its state, byte 7: LockType 3 */
#define SIM_KEY_PIN     1u              /* byte 8: LockKey 1, the PIN; 2 is the PUK, 5 blocked */
#define SIM_PIN1        3u              /* IpcTxSetPinStatus: PinType 1 */

enum cp_door { DOOR_SHUT, DOOR_OPEN, DOOR_TAKING, DOOR_FULL, DOOR_SPENT };

static struct cp_sim {
	uint32_t door;                          /* enum cp_door; the sysctl's thread and the talk's both change it, by compare and swap */
	uint32_t count;
	uint8_t digits[8];
	uint8_t lock, key, tries;               /* what the SIM said; lock 0xFF: nothing yet */
	uint32_t tries_at;                      /* ms of the talk; meaningful with tries != 0 */
	uint32_t result;                        /* enum hakios_cp_pin: of the one try */
	uint32_t sent_at, looked_at, sent_tries;
	uint32_t slot, slot_bytes, slot_end;    /* the ring's buffer that held them, until it is wiped */
} cp_sim = { .lock = 0xFF };

/* memset() may be left out by the compiler where nothing reads the bytes again */
static void
cp_wipe(void *p, uint32_t n)
{
	for (volatile uint8_t *b = p; n > 0; n--) {
		*b++ = 0;
	}
}

static bool
cp_door(uint32_t from, uint32_t to)
{
	return __sync_bool_compare_and_swap(&cp_sim.door, from, to);
}

static bool
cp_pin_asked(uint32_t t)
{
	return cp_sim.lock == SIM_LOCK_PIN && cp_sim.key == SIM_KEY_PIN && cp_sim.tries >= CP_PIN_TRIES && t - cp_sim.tries_at <= CP_SIM_FRESH;
}

/* The digits, from the sysctl. False: the door is not open. *good: they are 4 to 8 digits; if not the door stays open, no try is used */
static bool
cp_pin_take(const uint8_t *digits, uint32_t n, bool *good)
{
	*good = n >= 4 && n <= sizeof(cp_sim.digits);
	for (uint32_t i = 0; *good && i < n; i++) {
		*good = digits[i] >= '0' && digits[i] <= '9';
	}
	if (!*good) {
		return cp_sim.door == DOOR_OPEN;
	}
	if (!cp_door(DOOR_OPEN, DOOR_TAKING)) {
		return false;
	}
	memcpy(cp_sim.digits, digits, n);
	cp_sim.count = n;
	cp_sim.result = CP_PIN_WAITS;
	if (!cp_door(DOOR_TAKING, DOOR_FULL)) {         /* the talk ended meanwhile */
		cp_wipe(cp_sim.digits, sizeof(cp_sim.digits));
		cp_sim.result = CP_PIN_NOT_SENT;
		return false;
	}
	return true;
}

/* The try is over, by what the SIM says after it: open; or fewer tries, or its PUK wanted. The same tries as before prove nothing yet */
static void
cp_pin_judge(void)
{
	const bool open = cp_sim.lock == 0 || cp_sim.lock == 0x82 || cp_sim.lock == 0x83;

	if (cp_sim.result != CP_PIN_WAITS || cp_sim.sent_tries == 0) {
		return;
	}
	if (open || (cp_sim.lock == SIM_LOCK_PIN && cp_sim.key != SIM_KEY_PIN) || (cp_sim.tries != 0 && cp_sim.tries < cp_sim.sent_tries)) {
		cp_sim.result = open ? CP_PIN_RIGHT : CP_PIN_WRONG;
		cp_say("s10_cp: PIN: %s\n", open ? "right: the SIM is open" : "WRONG: the SIM has a try less");
	}
}

/* the SIM's state or its tries, when the message is one of these */
static void
cp_sim_told(uint32_t t, const struct cp_ipc *m)
{
	if (m->group == 5 && m->index == 1 && m->n >= 2) {
		if (cp_sim.lock != m->data[0] || cp_sim.key != m->data[1]) {
			cp_sim.tries = 0;               /* they were of the state before */
		}
		cp_sim.lock = m->data[0];
		cp_sim.key = m->data[1];
	} else if (m->group == 5 && m->index == 8 && m->type == 2 && m->n >= 4 && m->data[1] == SIM_LOCK_PIN) {
		cp_sim.tries = m->data[2] == SIM_KEY_PIN ? m->data[3] : 0;
		cp_sim.tries_at = t;
	} else {
		return;
	}
	cp_pin_judge();
}

/* its state, and how many tries its PIN has left: questions, which use none */
static bool
cp_sim_ask(struct cp_link *l)
{
	return cp_ask(l, 5, 1, NULL, 0) && cp_ask(l, 5, 8, (const uint8_t *)"\x01\x03\0\0\0\0\0\0", 9);
}

/* The ring's buffer still holds the digits after the modem read them. By force: the modem is off, or will not read them */
static void
cp_pin_wipe_slot(struct cp_link *l, bool force)
{
	const unsigned id = cp_channel_id(CH_IPC0);

	if (cp_sim.slot_bytes != 0 && (force || cp_half(l->ipc + l->ring[id][CP_UP].rp) == cp_sim.slot_end)) {
		cp_wipe(l->ipc + cp_sim.slot, cp_sim.slot_bytes);
		cp_sim.slot_bytes = 0;
	}
}

/* Once: the door is spent before the message goes, whatever becomes of it */
static void
cp_pin_send(struct cp_link *l, uint32_t t)
{
	const unsigned id = cp_channel_id(CH_IPC0);
	uint8_t m[0x1A] = { sizeof(m), 0, 0, 0, 5, 1, 3, SIM_PIN1 };
	const bool may = cp_pin_asked(t);
	bool sent = false;

	if (!cp_door(DOOR_FULL, DOOR_SPENT)) {
		return;
	}
	if (may) {
		const uint32_t in = cp_half(l->ipc + l->ring[id][CP_UP].wp);

		m[2] = ++l->number;
		m[8] = (uint8_t)cp_sim.count;
		memcpy(m + 10, cp_sim.digits, cp_sim.count);
		cp_sim.slot = l->ring[id][CP_UP].data + in * cp_channels[id].ring[CP_UP].bytes;
		cp_sim.slot_bytes = sizeof(m) + 4;
		cp_sim.slot_end = (in + 1) % cp_channels[id].ring[CP_UP].count;
		cp_sim.sent_at = cp_sim.looked_at = t;
		cp_sim.sent_tries = cp_sim.tries;
		sent = cp_send(l, CH_IPC0, m, sizeof(m));
	}
	cp_wipe(cp_sim.digits, sizeof(cp_sim.digits));
	cp_sim.count = 0;
	cp_wipe(m, sizeof(m));
	if (!sent) {
		cp_sim.result = CP_PIN_NOT_SENT;
	}
	cp_say("s10_cp: PIN: %s\n", sent ? "sent, once; no other try before the phone restarts" :
	    may ? "NOT sent: the modem takes no message" : "NOT sent: the SIM no longer says that it wants it with 3 tries left");
}

/* every ms of the talk once the modem is on, when the owner asked for a try */
static void
cp_pin_step(struct cp_link *l, uint32_t t)
{
	cp_pin_wipe_slot(l, false);
	if (cp_pin_asked(t)) {
		if (cp_door(DOOR_SHUT, DOOR_OPEN)) {
			cp_say("s10_cp: PIN: the SIM asks for it, %u tries left: the app may take it now\n", cp_sim.tries);
		}
	} else if (cp_door(DOOR_OPEN, DOOR_SHUT)) {
		cp_say("s10_cp: PIN: not taken any more: SIM state %x %x, tries left %u\n", cp_sim.lock, cp_sim.key, cp_sim.tries);
	}
	if (cp_sim.door == DOOR_FULL) {
		cp_pin_send(l, t);
	}
	if (cp_sim.result == CP_PIN_WAITS && cp_sim.sent_tries != 0) {
		if (t - cp_sim.sent_at >= CP_PIN_WAIT) {
			cp_sim.result = CP_PIN_UNKNOWN;
			cp_say("s10_cp: PIN: the SIM does not say what became of it\n");
		} else if (t - cp_sim.looked_at >= CP_PIN_LOOK) {
			cp_sim.looked_at = t;
			(void)cp_sim_ask(l);
		}
	}
}

/* the talk is over and the modem off: no digit stays anywhere, and none is taken */
static void
cp_pin_end(struct cp_link *l)
{
	for (unsigned ms = 0; cp_sim.door == DOOR_TAKING && ms < 1000; ms++) {
		cp_wait_ms(1);
	}
	(void)__sync_lock_test_and_set(&cp_sim.door, DOOR_SPENT);
	cp_wipe(cp_sim.digits, sizeof(cp_sim.digits));
	cp_sim.count = 0;
	if (cp_sim.result == CP_PIN_WAITS) {
		cp_sim.result = cp_sim.sent_tries != 0 ? CP_PIN_UNKNOWN : CP_PIN_NOT_SENT;
	}
	cp_pin_wipe_slot(l, true);
}

/* for the app: the door, and the tries, state and key the SIM said */
static uint32_t
cp_sim_state(void)
{
	return cp_sim.door << 24 | (uint32_t)cp_sim.tries << 16 | (uint32_t)cp_sim.lock << 8 | cp_sim.key;
}

#endif /* HAKIOS_S10_CP_SIM_H */
