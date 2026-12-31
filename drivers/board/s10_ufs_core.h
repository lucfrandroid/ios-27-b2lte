/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The Galaxy S10's (Exynos 9820) UFS host controller, READ ONLY: the request in Samsung's layout, the one doorbell, the
 * answer, and the exchange of the firmware's request list for ours and back. From this port's former kernel
 * (beyond2lte-ios, drivers/ufs/b2l_ufs_protocol.h and b2l_ufs_transport.c, same author), where it carried a root file system
 * on this phone; its writes, flush and free choice of command were left behind. NO WRITE CAN BE MADE HERE:
 * s10_ufs_build() takes a place and a length, never a command, and makes READ(10) or TEST UNIT READY.
 *
 * Who includes this gives: uf_rd(offset), uf_wr(offset, value) on the controller's registers, uf_vs(offset) reads Samsung's,
 * uf_now() in us, uf_pause(), uf_mask() and uf_unmask() (interrupts), uf_taken_back() (the loader wants the controller), and
 * uf_sync(done): the request's memory out to the controller, or back from it.
 */
#pragma once

#define UF_CAP          0x00u
#define UF_VER          0x08u
#define UF_AHIT         0x18u
#define UF_IS           0x20u
#define UF_IE           0x24u
#define UF_HCS          0x30u
#define UF_HCE          0x34u           /* 0x38 to 0x48, the link's errors, are cleared by reading: never read here */
#define UF_UTRIACR      0x4Cu
#define UF_UTRLBA       0x50u
#define UF_UTRLBAU      0x54u
#define UF_UTRLDBR      0x58u
#define UF_UTRLRSR      0x60u
#define UF_UTRLCNR      0x64u
#define UF_UTMRLBA      0x70u
#define UF_UTMRLBAU     0x74u
#define UF_UTMRLDBR     0x78u
#define UF_UTMRLRSR     0x80u

#define UF_VS_TXPRDT    0x00u           /* Samsung's own, from controller + 0x1100 (ufs-exynos.h) */
#define UF_VS_RXPRDT    0x04u
#define UF_VS_NEXUS     0x40u           /* a bit a slot: 1, it holds a SCSI command */
#define UF_VS_TNEXUS    0x44u
#define UF_VS_REORDER   0x60u
#define UF_VS_BURST     0x6Cu
#define UF_VS_CLKSTOP   0xB0u
#define UF_VS_FORCE_HCS 0xB4u
#define UF_VS_ACG       0xFCu

#define UF_IS_DONE      1u              /* a request with the interrupt bit is done */
#define UF_IS_FATAL     (1u << 2 | 1u << 7 | 1u << 11 | 1u << 16 | 1u << 17)
#define UF_TIMEOUT_US   5000000u
#define UF_STOP_US      5000u

#define UF_BLOCK        4096u
#define UF_MOST         16u             /* blocks a request: 64 KB, as the former kernel's */
#define UF_UPIU         1024u           /* ALIGNED_UPIU_SIZE of ufshci.h */

struct s10_ufs_utrd {                   /* lengths and places in BYTES, not JEDEC's 32-bit words (UFSHCD_QUIRK_PRDT_BYTE_GRAN) */
	uint32_t dw[4], command_lo, command_hi;
	uint16_t response_bytes, response_at, prdt_bytes, prdt_at;
};
struct s10_ufs_prdt { uint32_t lo, hi, zero, last; };
struct s10_ufs_ucd {
	uint8_t command[UF_UPIU], response[UF_UPIU];
	struct s10_ufs_prdt prdt[UF_MOST];              /* one entry a 4 KB page: PRDT_SET_SIZE(12) */
};
_Static_assert(sizeof(struct s10_ufs_utrd) == 32 && sizeof(struct s10_ufs_ucd) == 2304, "as the controller reads them");

struct s10_ufs_list { uint32_t lo, hi; };

/* A request put together: BLOCKS from LBA of unit LUN to DATA_PA, or with 0 blocks "are you ready" */
static inline bool
s10_ufs_build(struct s10_ufs_utrd *t, struct s10_ufs_ucd *u, uint64_t ucd_pa, uint64_t data_pa, uint8_t lun, uint32_t lba,
    uint32_t blocks)
{
	uint32_t bytes = blocks * UF_BLOCK;

	if (lun > 7 || blocks > UF_MOST || (blocks != 0 && blocks - 1 > UINT32_MAX - lba) || (ucd_pa & 127) || (data_pa & 4095)) {
		return false;
	}
	memset(t, 0, sizeof(*t));
	memset(u, 0, sizeof(*u));
	t->dw[0] = (blocks ? 2u << 25 : 0) | 1u << 24;  /* from the device, or no data; says when it is done */
	t->dw[2] = 0xF;                                 /* not answered */
	t->command_lo = (uint32_t)ucd_pa;
	t->command_hi = (uint32_t)(ucd_pa >> 32);
	t->response_bytes = UF_UPIU;
	t->response_at = UF_UPIU;
	t->prdt_bytes = (uint16_t)(blocks * sizeof(struct s10_ufs_prdt));
	t->prdt_at = blocks ? 2 * UF_UPIU : 0;
	u->command[0] = 0x01;                           /* a SCSI command, slot 0 */
	u->command[1] = blocks ? 0x40 : 0;              /* R, never W */
	u->command[2] = lun;
	u->command[14] = (uint8_t)(bytes >> 8);
	u->command[13] = (uint8_t)(bytes >> 16);
	if (blocks != 0) {
		u->command[16] = 0x28;                  /* READ(10); all zeros is TEST UNIT READY */
		for (int i = 0; i < 4; i++) {
			u->command[18 + i] = (uint8_t)(lba >> (24 - 8 * i));
		}
		u->command[24] = (uint8_t)blocks;
	}
	for (uint32_t i = 0; i < blocks; i++) {
		uint64_t pa = data_pa + (uint64_t)i * UF_BLOCK;

		u->prdt[i].lo = (uint32_t)pa;
		u->prdt[i].hi = (uint32_t)(pa >> 32);
		u->prdt[i].last = UF_BLOCK - 1;
	}
	return true;
}

/*
 * What a slot in memory holds only reads: asked of our own right before the doorbell, and of the firmware's slot 0, which is
 * what would run were the controller to take no notice of our list. DW0 the descriptor's first word, C the command's 32 bytes.
 */
static inline bool
s10_ufs_only_reads(uint32_t dw0, const volatile uint8_t *c)
{
	uint32_t way = dw0 >> 25 & 3;

	if ((way != 0 && way != 2) || (dw0 >> 28) > 1 || c[0] != 0x01 || (c[1] & 0x20) || c[2] > 7 || (c[4] & 0xF)) {
		return false;
	}
	/* TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY(10), READ(10) */
	return c[16] == 0x00 || c[16] == 0x03 || c[16] == 0x12 || c[16] == 0x25 || c[16] == 0x28;
}

/* Why the answer is no good, or NULL */
static inline const char *
s10_ufs_answer_wrong(const struct s10_ufs_utrd *t, const struct s10_ufs_ucd *u)
{
	const uint8_t *r = u->response;

	return (t->dw[2] & 0xFF) != 0 ? "the controller gave the request up" :
	       r[0] != 0x21 || r[2] != u->command[2] || r[3] != 0 ? "an answer to something else" :
	       r[6] != 0 || r[7] != 0 ? "the storage refused" :
	       (r[1] & 0x60) || (r[12] | r[13] | r[14] | r[15]) ? "another length than asked for" : NULL;
}

/* Why the controller is not as the firmware leaves it and as the former kernel needed it, or NULL. Reads only. */
static inline const char *
s10_ufs_state_wrong(struct s10_ufs_list firmware)
{
	return (uf_rd(UF_HCE) & 1) == 0 ? "the controller is off" :
	       (uf_rd(UF_HCS) & 7) != 7 ? "no device, or its lists are not ready" :
	       (uf_rd(UF_CAP) & 1u << 24) == 0 ? "no 64-bit addresses" :
	       (uf_rd(UF_IS) & UF_IS_FATAL) != 0 ? "an error status" :
	       uf_rd(UF_UTRLBA) != firmware.lo || uf_rd(UF_UTRLBAU) != firmware.hi ? "the list is not the firmware's" :
	       (uf_rd(UF_UTRLRSR) & 1) == 0 ? "the list is stopped" :
	       uf_rd(UF_UTRLDBR) != 0 || uf_rd(UF_UTMRLDBR) != 0 ? "a request in flight" :
	       uf_vs(UF_VS_TXPRDT) != 12 || uf_vs(UF_VS_RXPRDT) != 12 ? "the data's pages are not described 4 KB each" :
	       uf_vs(UF_VS_REORDER) != 0xA ? "another byte order" :
	       (uf_vs(UF_VS_NEXUS) & 1) == 0 ? "slot 0 is not set for SCSI commands" : NULL;
}

/* The list stopped, another put in, started: true when it reads back so. Interrupts masked, nothing in flight. */
static inline bool
s10_ufs_put_list(struct s10_ufs_list l)
{
	uint64_t t = uf_now();

	uf_wr(UF_UTRLRSR, 0);
	while ((uf_rd(UF_UTRLRSR) & 1) != 0) {
		if (uf_now() - t > UF_STOP_US) {
			uf_wr(UF_UTRLRSR, 1);           /* (as it was: running, its list untouched) */
			return false;
		}
	}
	uf_wr(UF_UTRLBA, l.lo);
	uf_wr(UF_UTRLBAU, l.hi);
	uf_wr(UF_UTRLRSR, 1);
	return uf_rd(UF_UTRLBA) == l.lo && uf_rd(UF_UTRLBAU) == l.hi && (uf_rd(UF_UTRLRSR) & 1) != 0;
}

/* The request in T and U rung and waited for. NULL, or why not; *STUCK: it never ended, and its memory is the controller's still */
static inline const char *
s10_ufs_run(struct s10_ufs_list ours, const struct s10_ufs_utrd *t, const struct s10_ufs_ucd *u, bool *stuck)
{
	uint64_t start;
	bool rung;

	uf_sync(false);
	uf_mask();
	rung = !uf_taken_back() && uf_rd(UF_UTRLBA) == ours.lo && uf_rd(UF_UTRLBAU) == ours.hi && (uf_rd(UF_UTRLRSR) & 1) != 0 &&
	    uf_rd(UF_UTRLDBR) == 0 && (uf_rd(UF_IS) & UF_IS_FATAL) == 0 && s10_ufs_only_reads(t->dw[0], u->command);
	if (rung) {
		uf_wr(UF_IS, UF_IS_DONE);
		uf_wr(UF_UTRLDBR, 1);
	}
	uf_unmask();
	if (!rung) {
		return "not rung: the controller is not ours, not idle, or the request is not a read";
	}
	for (start = uf_now(); (uf_rd(UF_UTRLDBR) & 1) != 0; uf_pause()) {
		if (uf_now() - start > UF_TIMEOUT_US) {
			*stuck = true;
			return "no end to it";
		}
	}
	uf_sync(true);
	uf_wr(UF_IS, UF_IS_DONE);
	/* (it ended, so the list can go back; nothing more is rung with the error there) */
	if ((uf_rd(UF_IS) & UF_IS_FATAL) != 0) {
		return "an error status";
	}
	return s10_ufs_answer_wrong(t, u);
}
