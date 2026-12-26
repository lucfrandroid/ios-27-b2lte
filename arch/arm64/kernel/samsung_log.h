/*
 * Samsung's kept log (debug-snapshot.c, sec_debug_last_kmsg.c, exynos9820), for ramlog= on the Galaxy S10: S-Boot and then
 * Linux write it from the position in the header's word, a physical address, and go round to its start at its end. Linux
 * copies it into /proc/last_kmsg as it starts, 0.05 s in: up to the position alone, or, with the "Full" mark in the last
 * 8 bytes, the whole of it from the position round. The word was wherever the last system left it: boot-hw64's lay in
 * the ring of loader_return.c, and S-Boot's 45 KB then lay over a panic's text.
 */
#ifndef HAKIOS_SAMSUNG_LOG_H
#define HAKIOS_SAMSUNG_LOG_H

#include <stdint.h>
#include <stdbool.h>

#define SAMSUNG_LOG_HEADER      0xfd900000u     /* the header, 64 KB; the log follows it */
#define SAMSUNG_LOG_AT          0xfd910000u
#define SAMSUNG_LOG_SIZE        0x200000u
#define SAMSUNG_LOG_POSITION    0x200u          /* in the header: DSS_OFFSET_LAST_LOGBUF */
#define SAMSUNG_LOG_FULL_AT     (SAMSUNG_LOG_SIZE - 8)
#define SAMSUNG_LOG_FULL        0x0000000a6c6c7546ull   /* SEC_LKMSG_MAGICKEY, "Full\n" */

/*
 * The next writers start at the log's start, and /proc/last_kmsg has all of it. False, and nothing is written, if the
 * word is no position in the log: then it is not what it is taken for. WAS: what it was.
 */
static inline bool
samsung_log_rewind(volatile uint32_t *position, volatile uint64_t *full, uint32_t *was)
{
	*was = *position;
	if (*was < SAMSUNG_LOG_AT || *was > SAMSUNG_LOG_AT + SAMSUNG_LOG_SIZE) {
		return false;
	}
	*position = SAMSUNG_LOG_AT;
	*full = SAMSUNG_LOG_FULL;
	return true;
}

#endif /* HAKIOS_SAMSUNG_LOG_H */
