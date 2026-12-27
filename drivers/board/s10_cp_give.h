/*
 * What the Galaxy S10's modem driver hands to our small daemon, userland/cellular, and to nobody else: two structures, read by root
 * through sysctls that no listing shows. Plain C, included by both sides. None of it goes to a log, on either side.
 */
#ifndef HAKIOS_S10_CP_GIVE_H
#define HAKIOS_S10_CP_GIVE_H

#include <stdint.h>

#define CP_GIVE_VERSION 1u
#define CP_GID_BYTES    16u
#define CP_GID_UNKNOWN  0xFFu
#define CP_ICCID_DIGITS 13u             /* as many as the longest name of a carrier bundle has; not the whole number */
#define CP_TEXT_BYTES   255u

/* kern.hakios.cp_card: what a carrier's settings are chosen by. EAGAIN until the SIM has said it */
struct hakios_cp_card {
	uint32_t version;
	uint8_t code_digits;                    /* 5 or 6, how many of code are the operator's; 0: the SIM did not say */
	uint8_t gid_n[2];                       /* bytes of its groups 1 and 2; 0: it has none; CP_GID_UNKNOWN: it did not say */
	uint8_t gid[2][CP_GID_BYTES];
	char code[7];                           /* country and network. Empty: the SIM did not say */
	char iccid[CP_ICCID_DIGITS + 1];        /* how its card's number begins */
};

/* kern.hakios.cp_text: the oldest text that is not kept yet; EAGAIN: none. Its number written back: it is kept, tell the network */
struct hakios_cp_text {
	uint32_t version, number;
	uint8_t kind, reference, n;
	uint8_t bytes[CP_TEXT_BYTES];           /* the centre's number, then the text's own bytes, as the modem gave them */
};

#endif /* HAKIOS_S10_CP_GIVE_H */
