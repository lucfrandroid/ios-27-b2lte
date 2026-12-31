/* What CommCenter says of itself, made fit for the phone's log: nothing in it may name the SIM, the operator, the owner or the phone */
#ifndef HAKIOS_CELLULAR_LOG_MASK_H
#define HAKIOS_CELLULAR_LOG_MASK_H
#include <ctype.h>
#include <stdbool.h>
#include <string.h>

/* The line is not printed at all if it speaks of one of these */
static const char *const mask_words[] = {
	"imsi", "imei", "iccid", "meid", "msisdn", "phone number", "phonenumber", "phone_number", "ph#", "operator", "carrier",
	"plmn", "mcc", "mnc", " spn", "gid1", "gid2", "ecid", "udid", "chipid", "serial", "csn", "ssid", "device name", "devicename",
	"username", "account", "ticket", "nonce", "certificate", "token", "pincode", "pin code", "puk code", "latitude", "longitude", "cell id",
	"cellid", "address", "contact", "message body", "sip:", "tel:", "@",
	/* which programs the owner uses, and when */
	"bundleid", "foreground app", "screen app", "front app", "frontapp", "frontmost", "app:", "client [",
};

/*
 * `line`, ended by a zero, is changed in place; false: not to be printed. Only the lines that os_log starts (a date, ... "] ") and ours
 * pass: what follows on other lines may be a value whose name was on the one before. A word with three digits or more, a run of bytes
 * in hexadecimal and what is in quotes become '#', and so does a program's name of the form a.b.c outside
 * the "[...]" a line begins with; an IOKit error (0xe and seven digits) stays. A line that still has 14 digits or more, one or two at a
 * time, is not printed: a number such as the IMEI may be in it, taken apart.
 */
static bool
log_mask(char *line)
{
	char low[1024], *w = line;
	size_t n = strlen(line);

	if (n >= sizeof(low)) {
		return false;
	}
	for (size_t i = 0; i <= n; i++) {
		low[i] = (char)tolower((unsigned char)line[i]);
	}
	for (size_t i = 0; i < sizeof(mask_words) / sizeof(mask_words[0]); i++) {
		if (strstr(low, mask_words[i]) != NULL) {
			return false;
		}
	}
	if (strncmp(line, "hakios: ", 8) != 0) {
		const char *from = strstr(line, "] ");

		if (n < 5 || line[0] != '2' || line[1] != '0' || line[4] != '-' || from == NULL) {
			return false;
		}
		memmove(line, from + 2, strlen(from + 2) + 1);
	}
	const char *const text = line[0] == '[' && strchr(line, ']') != NULL ? strchr(line, ']') : line;        /* it stays: it is written behind r */

	for (char *r = line; *r != 0;) {
		size_t len = 0, digits = 0, hex = 0;

		if (*r == '"' || (*r == '\'' && !isalnum((unsigned char)(r == line ? ' ' : r[-1])))) {
			char *end = strchr(r + 1, *r);

			*w++ = '#';
			r = end != NULL ? end + 1 : r + strlen(r);
			continue;
		}
		while (isalnum((unsigned char)r[len])) {
			digits += isdigit((unsigned char)r[len]) != 0;
			hex += isxdigit((unsigned char)r[len]) != 0;
			len++;
		}
		if (r >= text && len != 0) {
			size_t end = len, dots = 0;

			while (isalnum((unsigned char)r[end]) || r[end] == '-' || r[end] == '_' || (r[end] == '.' && isalnum((unsigned char)r[end + 1]))) {
				dots += r[end++] == '.';
			}
			if (dots >= 2) {
				*w++ = '#';
				r += end;
				continue;
			}
		}
		if (len == 0) {
			if ((unsigned char)*r >= 0x80) {        /* a name in another alphabet */
				while ((unsigned char)*r >= 0x80) {
					r++;
				}
				*w++ = '#';
			} else {
				*w++ = *r++;
			}
			continue;
		}
		if (len == 2 && hex == 2 && (r[2] == ' ' || r[2] == ':') && isxdigit((unsigned char)r[3]) && isxdigit((unsigned char)r[4]) &&
		    !isalnum((unsigned char)r[5])) {
			*w++ = '#';                             /* bytes: the rest of the line with them */
			break;
		}
		if (digits >= 3 && !(len == 10 && hex == 9 && strncmp(r, "0xe", 3) == 0)) {
			*w++ = '#';
		} else {
			memmove(w, r, len);
			w += len;
		}
		r += len;
	}
	*w = 0;
	n = 0;
	for (const char *r = line; *r != 0; r++) {
		n += strncmp(r, "0xe", 3) != 0 && isdigit((unsigned char)*r) != 0;
	}
	return n < 14;
}
#endif
