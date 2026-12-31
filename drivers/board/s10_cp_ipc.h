/*
 * What the Galaxy S10's processor and its modem say to each other once the modem's boot code is done: the rings in the
 * shared memory, the handshake, and the modem's requests for files (s10_cp_rfs.h). Apart from the kernel so that a host
 * test plays the modem (workbench/s10_cp_ipc_test.c). The file that includes this one defines the functions s10_cp_start.h
 * names, and cp_carry(), cp_go_on() and cp_now_ms() below.
 *
 * Layout and order from LOS (s10_cp_start.h): include/sbd.h, link_device_memory_sbd.c, link_device_shmem.c, sipc5.h,
 * link_rx_pktproc.h, link_rx_zerocopy.c, mcu_ipc/shm_ipc.c; the channels from this phone's device tree (mif_pdata/iodevs).
 * The boot words, and that nothing else is said before the handshake: this phone's own cbd, its Shannon 310 path, the one for
 * a modem in shared memory (read as data, nothing copied).
 * How another S5000's modem really behaves: Jesvi, tools/cellular/live-modem.c (MIT), on the Galaxy S20.
 *
 * What the modem writes is never trusted: every index and length is checked against our own copy of the layout, and a
 * frame is copied out before it is read.
 */
#ifndef HAKIOS_S10_CP_IPC_H
#define HAKIOS_S10_CP_IPC_H

#include "s10_cp_start.h"

#define BOX_CLEAR       0x0Cu           /* INTCR0. LOS regs-mcu_ipc.h, both */
#define BOX_THEIRS      0x28u           /* INTSR1: what we raised and it has not cleared */
#define CP_IPC_BYTES    0x500000u       /* the firmware's map, .IPC */
#define CP_SPARE_BYTES  0x1600000u      /* and .ZMC */
#define BOOT_TEXT       0xC00u          /* cp_boot_text(); the rings' description comes over it later */
#define BOOT_TEXT_MOST  500u
#define SBD_AT          0x800u          /* DESC_RGN_OFFSET */
#define SBD_BUFFERS     0x10000u        /* BUFF_RGN_OFFSET */
#define SBD_MOST        32u             /* MAX_LINK_CHANNELS */
#define CP_FRAME        0x1000u         /* the largest buffer of a ring */
#define IPC_MAGIC       0xAAu           /* MEM_IPC_MAGIC */
#define CP_DATA_THERE   0x81u           /* valid, MASK_SEND_DATA: the rings hold something */
/* the spare memory: packet descriptors, packets, then the buffers of the ring of channel 11 (shm_ipc.c) */
#define PKT_AT_CP       0x50000000u     /* where the modem sees it */
#define PKT_RING        0x100u
#define PKT_COUNT       8192u
#define PKT_ONE         24u
#define PKT_DATA        0x100000u
#define PKT_MAPPED      0x34000u        /* the descriptors: all of the spare memory that is touched without data */
#define ZERO_COPY       (CP_SPARE_BYTES - 0x500000u)
#define ZERO_COPY_ONE   2048u
#define ZERO_COPY_FROM  0x4E00000u      /* from the rings' start to the spare memory, as the modem sees both */

enum { CP_UP, CP_DOWN };
enum { CH_BOOT = 215, CH_IPC0 = 235, CH_FILES = 245, CH_PACKETS = 11 };

static const struct cp_channel {
	uint16_t ch;
	struct { uint16_t count, bytes; } ring[2];
} cp_channels[] = {
	{ 35, { { 16, 0x800 }, { 16, 0x800 } } }, { CH_IPC0, { { 16, 0x1000 }, { 32, 0x1000 } } },
	{ 236, { { 16, 0x1000 }, { 32, 0x1000 } } }, { CH_FILES, { { 16, 0x800 }, { 512, 0x800 } } },
	{ 1, { { 32, 0x800 }, { 64, 0x800 } } }, { 25, { { 16, 0x800 }, { 16, 0x800 } } },
	{ 28, { { 16, 0x800 }, { 128, 0x800 } } }, { 244, { { 16, 0x800 }, { 32, 0x800 } } },
	/* packets, urgent and others; the last one's buffers hold where in the spare memory a packet goes, not the packet */
	{ 10, { { 256, 0x800 }, { 256, 0x800 } } }, { CH_PACKETS, { { 512, 0x800 }, { 1024, 8 } } },
};
#define CP_CHANNELS     (sizeof(cp_channels) / sizeof(cp_channels[0]))

struct cp_link {
	uint8_t *ipc, *spare;                   /* mapped not cached: all of it, and PKT_MAPPED of it, all of it for data */
	struct cp_ring { uint32_t rp, wp, sizes, data; } ring[CP_CHANNELS][2];  /* offsets from ipc */
	uint32_t frames, refused;
	uint32_t otp[2];                        /* this chip's, for the modem's converter: cp_before_end() */
	uint8_t number;                         /* of our last message */
	uint8_t frame[CP_FRAME];
	struct { uint32_t rear, ring, in, out, dropped, full; } net;    /* s10_cp_net.h: the next in the engine, in the last ring; counts */
	bool carried;                           /* cp_carry() took the packets: this file leaves them alone */
	uint8_t packet[2048];
};

struct cp_session;
/* a connection is there: its packets go to and from iOS from now on. NULL: no longer, and nobody reads or sends them on return */
static void cp_carry(struct cp_link *l, const struct cp_session *s);
/* each second of the talk. False: it is to end */
static bool cp_go_on(void);
/* a clock */
static uint32_t cp_now_ms(void);

static inline uint16_t
cp_half(const uint8_t *p)
{
	return *(const volatile uint16_t *)(const void *)p;
}

static inline void
cp_set_half(uint8_t *p, uint32_t value)
{
	*(volatile uint16_t *)(void *)p = (uint16_t)value;
}

static inline void
cp_set_word(uint8_t *p, uint32_t value)
{
	*(volatile uint32_t *)(void *)p = value;
}

/* init_sbd_link(), init_sbd_ipc(), and setup_zerocopy_adaptor() for the last ring. False: it does not fit */
static bool
cp_rings_make(struct cp_link *l)
{
	const uint32_t channel = SBD_AT + 12, ring = channel + SBD_MOST * 16, index = ring + SBD_MOST * 40;
	uint32_t at = index + 8 * CP_CHANNELS, data = SBD_BUFFERS;

	for (uint32_t i = SBD_AT; i < SBD_BUFFERS; i += 4) {
		cp_set_word(l->ipc + i, 0);
	}
	for (unsigned id = 0; id < CP_CHANNELS; id++) {
		for (unsigned dir = CP_UP; dir <= CP_DOWN; dir++) {
			const uint32_t count = cp_channels[id].ring[dir].count, bytes = cp_channels[id].ring[dir].bytes;
			struct cp_ring *r = &l->ring[id][dir];
			uint8_t *d = l->ipc + ring + (id * 2 + dir) * 20;

			if (count * 8 > SBD_BUFFERS - at || count * bytes > CP_IPC_BYTES - data) {
				return false;
			}
			*r = (struct cp_ring){ index + 2 * (id + CP_CHANNELS * dir * 2), index + 2 * (id + CP_CHANNELS * (dir * 2 + 1)),
				at + count * 4, data };
			for (uint32_t i = 0; i < count; i++) {
				cp_set_word(l->ipc + at + i * 4, data + i * bytes);
			}
			cp_set_half(d, cp_channels[id].ch);
			cp_set_half(d + 4, dir);
			cp_set_half(d + 6, 1);                  /* signaling */
			cp_set_word(d + 8, CP_DATA_THERE);      /* by this message */
			cp_set_half(d + 12, count);
			cp_set_half(d + 14, id);
			cp_set_half(d + 16, bytes);
			cp_set_word(l->ipc + channel + (id * 2 + dir) * 8, ring + (id * 2 + dir) * 20);
			cp_set_word(l->ipc + channel + (id * 2 + dir) * 8 + 4, at);
			at += count * 8;
			data += count * bytes;
			if (cp_channels[id].ch == CH_PACKETS && dir == CP_DOWN) {
				for (uint32_t i = 0; i < count; i++) {
					cp_set_word(l->ipc + r->data + i * 8, ZERO_COPY_FROM + ZERO_COPY + i * ZERO_COPY_ONE);
					cp_set_word(l->ipc + r->data + i * 8 + 4, 0);
				}
				cp_set_half(l->ipc + r->rp, count - 1);
			}
		}
	}
	cp_set_word(l->ipc + SBD_AT + 4, CP_CHANNELS);
	cp_set_word(l->ipc + SBD_AT + 8, index);
	cp_set_word(l->ipc + SBD_AT, 1);                /* version */
	return true;
}

/* setup_pktproc(): the ring where the modem puts the packets it receives */
static void
cp_packets_make(struct cp_link *l)
{
	const uint32_t info[5] = { PKT_AT_CP | PKT_RING, PKT_COUNT, PKT_AT_CP | PKT_DATA, 0, 0 };

	for (uint32_t i = 0; i < PKT_RING + PKT_COUNT * PKT_ONE; i += 4) {
		cp_set_word(l->spare + i, i < sizeof(info) ? info[i / 4] : 0);
	}
	l->net.rear = l->net.ring = 0;
}

static void
cp_tell(uint32_t message)
{
	__sync_synchronize();
	cp_wr(CP_BOX, BOX_WORD(0), message);
	cp_wr(CP_BOX, BOX_RAISE, 1);
}

/* where both sides are, in numbers that name nobody: the rings' heads and tails, the mailbox, the interrupts of both */
static void
cp_look(const char *when)
{
	cp_say("s10_cp: %s: magic %x access %x, commands up %x %x down %x %x, raw up %x %x down %x %x\n", when, cp_rd(CP_IPC, 0),
	    cp_rd(CP_IPC, 4), cp_rd(CP_IPC, 8), cp_rd(CP_IPC, 12), cp_rd(CP_IPC, 16), cp_rd(CP_IPC, 20), cp_rd(CP_IPC, RAW_UP_HEAD),
	    cp_rd(CP_IPC, RAW_UP_TAIL), cp_rd(CP_IPC, RAW_DOWN_HEAD), cp_rd(CP_IPC, RAW_DOWN_TAIL));
	cp_say("s10_cp: %s: words %x %x %x %x, speeds %x %x %x, pending %x here, %x there\n", when, cp_rd(CP_BOX, BOX_WORD(0)),
	    cp_rd(CP_BOX, BOX_WORD(1)), cp_rd(CP_BOX, BOX_WORD(2)), cp_rd(CP_BOX, BOX_WORD(3)), cp_rd(CP_BOX, BOX_WORD(5)),
	    cp_rd(CP_BOX, BOX_WORD(6)), cp_rd(CP_BOX, BOX_WORD(7)), cp_rd(CP_BOX, BOX_PENDING), cp_rd(CP_BOX, BOX_THEIRS));
}

/*
 * What the modem's boot code printed: it keeps its first 500 characters at + 0xC00, their count then the text (read in the code
 * itself). Its build date, the chip's version and letters for its steps; nothing that names a phone.
 */
static void
cp_boot_text(void)
{
	uint32_t n = cp_rd(CP_IPC, BOOT_TEXT), used = 0;
	char line[81];

	cp_say("s10_cp: its boot code printed %u characters\n", n);
	for (uint32_t i = 0; i < n && i < BOOT_TEXT_MOST; i++) {
		char c = (char)(cp_rd(CP_IPC, BOOT_TEXT + 4 + (i & ~3u)) >> (i & 3) * 8);

		if (c >= ' ' && c <= '~') {
			line[used++] = c;
		}
		if (used > 0 && (c == '\n' || used == sizeof(line) - 1 || i + 1 == n || i + 1 == BOOT_TEXT_MOST)) {
			line[used] = 0;
			cp_say("s10_cp:   | %s\n", line);
			used = 0;
		}
	}
}

/*
 * One boot word, and the answer it must have. Before the rings above exist, channel 215 goes through the older raw rings. No
 * interrupt goes with it: LOS link_device_shmem.c xmit_udl() raises none.
 */
static bool
cp_boot_word(struct cp_link *l, uint32_t word, uint32_t want, uint32_t ms)
{
	uint32_t in = cp_rd(CP_IPC, RAW_UP_HEAD), answer[2];
	bool taken = false;

	cp_look("before a boot word");
	if (in > RAW_UP_BYTES - 8 || (in & 7) != 0) {
		return false;
	}
	/* 0xFC: the boot channel's frames are filled up to 8 bytes (LINK_ATTR_BOOT_ALIGNED), and 8 it is */
	cp_set_word(l->ipc + RAW_UP + in, 0xFC | CH_BOOT << 8 | 8 << 16);
	cp_set_word(l->ipc + RAW_UP + in + 4, word);
	__sync_synchronize();
	in = (in + 8) % RAW_UP_BYTES;
	cp_wr(CP_IPC, RAW_UP_HEAD, in);
	for (uint32_t t = 0; t < ms && !cp_given_up(); t++, cp_wait_ms(1)) {
		uint32_t head = cp_rd(CP_IPC, RAW_DOWN_HEAD), tail = cp_rd(CP_IPC, RAW_DOWN_TAIL);

		if (!taken && cp_rd(CP_IPC, RAW_UP_TAIL) == in) {
			taken = true;
			cp_say("s10_cp: boot word %x: look %u: the modem has read it\n", word, t);
		}
		if (head == tail) {
			continue;
		}
		if (head >= RAW_DOWN_BYTES || tail > RAW_DOWN_BYTES - 8 || (tail & 7) != 0 || (head - tail) % RAW_DOWN_BYTES < 8) {
			cp_look("a ring that makes no sense");
			return false;
		}
		__sync_synchronize();
		memcpy(answer, l->ipc + RAW_DOWN + tail, 8);
		cp_wr(CP_IPC, RAW_DOWN_TAIL, (tail + 8) % RAW_DOWN_BYTES);
		cp_say("s10_cp: boot word %x: look %u: frame %x, answer %x\n", word, t, answer[0], answer[1]);
		return (answer[0] & 0xFFFFFFFB) == (0xF8 | CH_BOOT << 8 | 8 << 16) && answer[1] == want;
	}
	cp_say("s10_cp: boot word %x: no answer, %s\n", word, taken ? "but the modem has read it" : "and the modem has NOT read it");
	cp_look("after it");
	return false;
}

/* cbd: the firmware is all there, then the end of the boot. It waits 30 s for each; the modem is stopped before that here */
static bool
cp_boot_words(struct cp_link *l)
{
	bool good = cp_boot_word(l, 0x900D, 0xA00D, 8000) && cp_boot_word(l, 0x9F00, 0xAF00, 8000);

	cp_boot_text();
	return good;
}

static inline unsigned
cp_channel_id(uint16_t ch)
{
	unsigned id = 0;

	while (id < CP_CHANNELS && cp_channels[id].ch != ch) {
		id++;
	}
	return id;
}

/* n bytes to or from the shared memory. Not memcpy: its accesses are not aligned for every n, and this mapping faults on them */
static void
cp_copy(volatile uint8_t *to, const volatile uint8_t *from, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		to[i] = from[i];
	}
}

/* n bytes to the modem on a channel, in one frame. False: they do not fit a frame, or no room came within a second */
static bool
cp_send(struct cp_link *l, uint16_t ch, const uint8_t *data, uint32_t n)
{
	unsigned id = cp_channel_id(ch);

	if (id == CP_CHANNELS || n > cp_channels[id].ring[CP_UP].bytes - 4u) {
		return false;
	}
	for (unsigned ms = 0; ms < 1000 && !cp_given_up(); ms++, cp_wait_ms(1)) {
		const struct cp_ring *r = &l->ring[id][CP_UP];
		const uint32_t count = cp_channels[id].ring[CP_UP].count, in = cp_half(l->ipc + r->wp), out = cp_half(l->ipc + r->rp);
		uint8_t *to = l->ipc + r->data + in * cp_channels[id].ring[CP_UP].bytes;

		if (in >= count || out >= count) {
			return false;
		}
		if ((in + 1) % count == out) {
			continue;
		}
		to[0] = 0xF8;                           /* SIPC5, no option */
		to[1] = (uint8_t)ch;
		cp_set_half(to + 2, n + 4);
		cp_copy(to + 4, data, n);
		cp_set_word(l->ipc + r->sizes + in * 4, n + 4);
		__sync_synchronize();
		cp_set_half(l->ipc + r->wp, (in + 1) % count);
		cp_tell(CP_DATA_THERE);
		return true;
	}
	return false;
}

/*
 * The next frame of a channel, its header taken off, into l->frame: its bytes, 0 when there is none. One that makes no sense
 * is counted and passed over.
 * shortcut: a frame longer than one buffer is refused; put its parts together should the modem ever send one
 */
static uint32_t
cp_receive(struct cp_link *l, unsigned id)
{
	const struct cp_ring *r = &l->ring[id][CP_DOWN];
	const uint32_t count = cp_channels[id].ring[CP_DOWN].count, room = cp_channels[id].ring[CP_DOWN].bytes;

	for (uint32_t most = count; most > 0; most--) {
		uint32_t in = cp_half(l->ipc + r->wp), out = cp_half(l->ipc + r->rp), n = 0;

		if (in >= count || out >= count || in == out) {
			return 0;
		}
		__sync_synchronize();
		cp_copy(l->frame, l->ipc + r->data + out * room, 4);
		/* its own length: the ring's was not reliable on the S20 */
		n = l->frame[2] | (uint32_t)l->frame[3] << 8;
		if ((l->frame[0] & 0xFB) == 0xF8 && l->frame[1] == (uint8_t)cp_channels[id].ch && n > 4 && n <= room) {
			n -= 4;
			cp_copy(l->frame, l->ipc + r->data + out * room + 4, n);
			l->frames++;
		} else {
			n = 0;
			l->refused++;
		}
		__sync_synchronize();
		cp_set_half(l->ipc + r->rp, (out + 1) % count);
		if (n != 0) {
			return n;
		}
	}
	return 0;
}

/* one message of the modem's IPC 4.1: {length, its number, the number it answers, group, index, type}, then n bytes */
struct cp_ipc {
	uint8_t group, index, type;
	uint32_t n;
	const uint8_t *data;
};

static bool
cp_ipc_read(const uint8_t *p, uint32_t n, struct cp_ipc *m)
{
	uint32_t length = n < 7 ? 0 : p[0] | (uint32_t)p[1] << 8;

	if (length < 7 || length > n) {
		return false;
	}
	*m = (struct cp_ipc){ p[4], p[5], p[6], length - 7, p + 7 };
	return true;
}

#include "s10_cp_rfs.h"

/*
 * What LOS shmem_init_comm() puts in the shared memory before INIT_END: the table of the processor's speeds the modem may ask
 * for, here with none in it, as Samsung's own is without CONFIG_ECT (we answer no such request); and 28 bits of the chip's OTP
 * for the modem's converter (CONFIG_CP_ETDAC_OTP_WA, which this phone's kernels have).
 */
static void
cp_before_end(struct cp_link *l)
{
	static const char table[40] = "CT0\0\4\0\0\0CL0\0\0\0\0\0CL1\0\0\0\0\0MIF\0\0\0\0\0INT";
	uint32_t word;

	for (uint32_t i = 0; i < sizeof(table); i += 4) {
		memcpy(&word, table + i, 4);
		cp_set_word(l->ipc + RINGS_END + i, word);
	}
	cp_set_word(l->ipc + SBD_AT - 8, 0xEDAC);
	cp_set_word(l->ipc + SBD_AT - 4, (l->otp[1] & 0xFFF) << 16 | l->otp[0] >> 16);
}

/* one message, and what may be said of an answer: never a number that names the phone, its owner, a network or a place */
static bool
cp_ask(struct cp_link *l, uint8_t group, uint8_t index, const uint8_t *data, uint32_t n)
{
	uint8_t m[16] = { (uint8_t)(7 + n), 0, ++l->number, 0, group, index, 2 };     /* 2: a question, which changes nothing */

	if (n > sizeof(m) - 7) {
		return false;
	}
	if (n != 0) {
		memcpy(m + 7, data, n);
	}
	return cp_send(l, CH_IPC0, m, 7 + n);
}

#include "s10_cp_give.h"
#include "s10_cp_share.h"
#include "s10_cp_sim.h"
#include "s10_cp_card.h"
#include "s10_cp_imei.h"
#include "s10_cp_service.h"
#include "s10_cp_data.h"
#include "s10_cp_text.h"
#include "s10_cp_net.h"

/*
 * SIM state; a lock of the SIM: how many follow, which, its key, tries left (IpcRxSecLockInfo); registration: kind of network, domain, state (its area and cell come after them: left out); signal; power; which
 * message was refused. Places: this phone's libsec-ril.so, IpcRxSecPinStatus, IpcRxNetRegState, IpcRxPwrState; the signal's and
 * the refusal's: Jesvi's live-modem.c and notes, on the S20
 */
static void
cp_told(uint32_t t, const struct cp_ipc *m)
{
	static const struct { uint8_t group, index, bytes; const char *name; } known[] = { { 5, 1, 2, "SIM state" },
		{ 5, 8, 4, "SIM lock, tries left last" },
		{ 8, 5, 3, "registration" }, { 7, 6, 1, "signal, -dBm" }, { 1, 7, 1, "power" }, { 0x80, 1, 5, "answer to" },
		{ 0x0D, 0x10, 3, "connection, its state, cause" }, { 8, 0x0A, 1, "networks allowed" }, { 8, 2, 1, "choice of network" },
		{ 8, 8, 1, "domain" } };
	const char *name = "message";
	char hex[16] = "";
	uint32_t shown = 0;

	for (unsigned i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		if (m->group == known[i].group && m->index == known[i].index) {
			name = known[i].name;
			shown = known[i].bytes < m->n ? known[i].bytes : m->n;
		}
	}
	for (uint32_t i = 0; i < shown; i++) {
		hex[i * 3] = ' ';
		hex[i * 3 + 1] = "0123456789abcdef"[m->data[i] >> 4];
		hex[i * 3 + 2] = "0123456789abcdef"[m->data[i] & 0xF];
	}
	cp_say("s10_cp: talk: %u ms: %s %02x %02x type %u, %u bytes%s\n", t, name, m->group, m->index, m->type, m->n, hex);
	if (m->group == 8 && m->index == 5 && m->n > 10 && m->data[10] != 0) {          /* between the cell and its area: only this byte */
		cp_say("s10_cp: talk: %u ms: registration: refused, cause %u\n", t, m->data[10]);
	} else if (m->group == 0x0E && m->index == 3 && m->type == 1 && m->n > 8) {      /* IpcRxSatProactiveCmd; length, D0, length, 81 03 */
		cp_say("s10_cp: talk: %u ms: the SIM's own program wants: command %02x, not answered\n", t, m->data[m->data[3] == 0x81 ? 8 : 7]);
	}
}

/*
 * From the end of the boot words on, for ms at most: the handshake, then the modem's files served and its messages counted.
 * A message's contents are never said: they may name the phone, its owner or a network. Only files are answered.
 * CP_END: INIT_END is said, after which the modem works by itself, its radio too (Jesvi, on the S20); CP_HOLD stops short of
 * that. CP_ASK: also its IMEI, once (s10_cp_imei.h), and every 10 s once it is on, questions: the SIM's state and its PIN's tries, the registration for calls and for
 * data. CP_PIN: also, the SIM's own every 5 s, and one PIN taken from the owner (s10_cp_sim.h).
 * CP_DATA: also, whose SIM it is (s10_cp_card.h), one connection asked for (s10_cp_data.h), its packets carried (s10_cp_net.h), and
 * texts taken if the owner turned that on (s10_cp_text.h). CP_STAY: also, no end but the
 * owner's; after CP_SAID_MS its messages are not said any more and the questions come once a minute, so no PIN is taken then.
 * *state: how far it went. True: the modem did not say that it crashed.
 */
enum cp_talk { TALK_NOTHING, TALK_RINGS, TALK_UP, TALK_ON };
enum cp_much { CP_HOLD, CP_END, CP_ASK, CP_PIN, CP_DATA, CP_STAY };

#define CP_SAID_MS      300000u

#define CP_ENDS         5u              /* LOS cmd_phone_start_handler(): INIT_END, then again for 4 more */

static void
cp_said_again(uint32_t message, uint32_t times)
{
	if (times != 0) {
		cp_say("s10_cp: talk: %x (%s) said %u times more\n", message, cp_message_name(message), times);
	}
}

static bool
cp_talk(struct cp_link *l, struct cp_files *files, uint32_t ms, enum cp_much much, enum cp_talk *state)
{
	const uint32_t from = cp_now_ms();
	uint32_t asked = 0, asked_sim = 0, ends = 0, last = 0, same = 0, step = 1, second = 0;
	bool alive = true;

	*state = TALK_NOTHING;
	/* by the clock: 1 ms waits last longer, and 300000 of them outlasted the watchdog (boot-hw79) */
	for (uint32_t t = 0; t < ms && !cp_given_up(); cp_wait_ms(step), t = cp_now_ms() - from) {
		/* shortcut: looked at every 10 ms once it stays on; the mailbox's interrupt instead, when the battery's use is measured */
		step = much == CP_STAY && *state == TALK_ON ? 10 : 1;
		if (t - second >= 1000) {
			second = t;
			if (!cp_go_on()) {
				cp_say("s10_cp: talk: %u ms: told to stop\n", t);
				break;
			}
		}
		if ((cp_rd(CP_BOX, BOX_PENDING) & 1u << 16) != 0) {
			uint32_t message;

			cp_wr(CP_BOX, BOX_CLEAR, 1u << 16);
			message = cp_rd(CP_BOX, BOX_WORD(1)) & 0xFF;
			if ((message & 0xC0) == 0xC0 && message == last) {
				same++;
			} else if ((message & 0xC0) == 0xC0) {
				cp_said_again(last, same);
				last = message;
				same = 0;
				cp_say("s10_cp: talk: %u ms: %x (%s)\n", t, message, cp_message_name(message));
			}
			if (message == 0xC7 || message == 0xC9) {
				alive = false;
				break;
			}
			if (message == 0xC1) {                          /* cmd_init_start_handler() */
				*state = TALK_NOTHING;
				cp_carry(l, NULL);
				cp_packets_make(l);
				if (!cp_rings_make(l)) {
					break;
				}
				files->have = 0;
				*state = TALK_RINGS;
				cp_tell(0xCD);
			} else if (message == 0xC8 && *state != TALK_NOTHING) { /* cmd_phone_start_handler() */
				if (*state == TALK_RINGS) {             /* shmem_reset_ipc_link() */
					cp_set_word(l->ipc + 4, 0);
					cp_set_word(l->ipc, 0);
					for (uint32_t at = 8; at < RINGS_END; at += 4) {
						cp_set_word(l->ipc + at, 0);
					}
					cp_set_word(l->ipc, IPC_MAGIC);
					cp_set_word(l->ipc + 4, 1);
				}
				*state = *state == TALK_ON ? TALK_ON : TALK_UP;
				/*
				 * It says so every 86 ms until INIT_END comes (boot-hw75). Said again to it 4 times, as Samsung's handler
				 * does; a modem that still repeats does not take it, and is stopped
				 */
				if (much != CP_HOLD && ends == CP_ENDS) {
					cp_say("s10_cp: talk: %u ms: INIT_END said %u times and not taken\n", t, ends);
					break;
				}
				if (much != CP_HOLD) {
					if (ends++ == 0) {
						cp_before_end(l);
					}
					cp_tell(0xC2);
				}
			}
		}
		for (unsigned id = 0; id < CP_CHANNELS && *state != TALK_NOTHING; id++) {
			const uint16_t ch = cp_channels[id].ch;
			struct cp_ipc m;

			if (ch == CH_URGENT || ch == CH_PACKETS) {
				if (ch == CH_PACKETS && !l->carried) {
					(void)cp_packets_in(l, NULL);   /* dropped: their buffers are the modem's again */
				}
				continue;
			}
			for (uint32_t n, most = cp_channels[id].ring[CP_DOWN].count; most > 0 && (n = cp_receive(l, id)) != 0; most--) {
				if (ch == CH_FILES) {
					cp_files_take(files, l, l->frame, n);
				} else if ((ch == CH_IPC0 || ch == CH_IPC0 + 1) && cp_ipc_read(l->frame, n, &m)) {
					if (t < CP_SAID_MS) {
						cp_told(t, &m);
					}
					cp_sim_told(t, &m);
					cp_card_told(&m);
					cp_imei_told(t, &m);
					cp_service_told(&m);
					cp_text_told(t, &m);
					cp_data_told(l, t, &m);
					if (m.group == 1 && m.index == 1 && *state == TALK_UP) {
						*state = TALK_ON;       /* PWR_UP: it takes messages from here on */
						asked = asked_sim = t;
					}
				}
			}
		}
		if (*state != TALK_ON) {
			continue;
		}
		if (much >= CP_ASK) {
			cp_imei_step(l, t);
		}
		if (much >= CP_PIN) {
			cp_pin_step(l, t);
		}
		if (much >= CP_DATA) {
			cp_card_step(l, t);
			cp_data_step(l, t);
			cp_text_step(l, t);
		}
		if (much >= CP_ASK && t - asked_sim >= (t >= CP_SAID_MS ? 60000 : much >= CP_PIN ? CP_SIM_EVERY : 10000)) {
			asked_sim = t;
			if (!cp_sim_ask(l)) {
				cp_say("s10_cp: talk: a question does not go\n");
			}
		}
		if (much >= CP_ASK && t - asked >= (t >= CP_SAID_MS ? 60000u : 10000u)) {
			asked = t;
			if (!cp_ask(l, 8, 5, (const uint8_t *)"\xFF\x02", 2) || !cp_ask(l, 8, 5, (const uint8_t *)"\xFF\x03", 2) ||
			    (much >= CP_DATA ? !cp_data_ask(l) : !cp_ask(l, 8, 3, NULL, 0))) {
				cp_say("s10_cp: talk: a question does not go\n");
			}
		}
	}
	cp_said_again(last, same);
	cp_carry(l, NULL);
	return alive;
}

#endif /* HAKIOS_S10_CP_IPC_H */
