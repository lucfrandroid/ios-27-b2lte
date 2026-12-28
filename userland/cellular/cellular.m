/*
 * cellular: our part of mobile data and texts on the Galaxy S10 that has to read and write iOS' files (drivers/board/s10_cp.c does the rest).
 *
 *   /hakios/bin/cellular &         as root, from the boot's job list. Without s10_cp=9 or 10 it ends at once.
 *
 * 1. Once the SIM has said whose it is, the APN for internet is taken from iOS' own carrier settings, as an iPhone does, and given to the
 *    kernel (kern.hakios.cp_apn), which asks for a connection with it only in a start that the owner made. An APN given by hand stays.
 *    No guess: if the settings leave more than one, or need what the SIM did not say, it says so and gives none.
 * 2. en1, the kernel's way to the modem, is made when the network has given an address, and configd makes no service for it: DHCP is asked for.
 * 3. A text that came (only after kern.hakios.cp_sms=1) is written to TEXTS, and only when it is on the flash is the kernel told so.
 *
 * What it prints may be recorded: never an operator, an APN, a number or a text.
 */
#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../../drivers/board/s10_cp_give.h"

#define BUNDLES @"/System/Library/Carrier Bundles/iPhone"
#define TEXTS   @"/private/var/root/texts"

/* YES, NO, or -1: the SIM did not say enough */
static int
fits(NSString *begins, NSString *has, BOOL known)
{
	if (!known) {
		return -1;
	}
	return [has.lowercaseString hasPrefix:begins.lowercaseString];
}

static NSString *
group(const struct hakios_cp_card *card, int which)
{
	NSMutableString *hex = [NSMutableString string];

	for (int i = 0; card->gid_n[which] <= CP_GID_BYTES && i < card->gid_n[which]; i++) {
		[hex appendFormat:@"%02x", card->gid[which][i]];
	}
	return hex;
}

/*
 * A name in the folder is "CODE", then any of "_GID1-HEX", "_GID2-HEX" and "_ID-DIGITS": how the SIM's groups and its card's number begin.
 * nil: not this SIM's. Else its conditions; *unsure when the SIM did not say one of them.
 */
static NSDictionary *
conditions(NSString *name, NSArray *codes, const struct hakios_cp_card *card, BOOL *unsure)
{
	NSArray<NSString *> *parts = [name componentsSeparatedByString:@"_"];
	NSMutableDictionary *found = [NSMutableDictionary dictionary];
	NSString *iccid = @(card->iccid);
	BOOL open = NO;

	if (![codes containsObject:parts[0]]) {
		return nil;
	}
	found[@"code"] = parts[0];
	for (NSString *part in [parts subarrayWithRange:NSMakeRange(1, parts.count - 1)]) {
		const NSRange dash = [part rangeOfString:@"-"];
		int yes;

		if (dash.location == NSNotFound) {
			return nil;
		}
		NSString *what = [part substringToIndex:dash.location], *begins = [part substringFromIndex:dash.location + 1];
		if ([what isEqual:@"ID"]) {
			yes = fits(begins, iccid, iccid.length >= begins.length);
		} else if ([what isEqual:@"GID1"] || [what isEqual:@"GID2"]) {
			const int which = [what isEqual:@"GID2"];

			yes = fits(begins, group(card, which), card->gid_n[which] != CP_GID_UNKNOWN);
		} else {
			return nil;
		}
		if (yes == 0) {
			return nil;
		}
		open |= yes < 0;
		found[what] = begins.lowercaseString;
	}
	*unsure |= open;
	return found;
}

/* b says all that a says, and more */
static BOOL
closer(NSDictionary<NSString *, NSString *> *b, NSDictionary<NSString *, NSString *> *a)
{
	for (NSString *what in a) {
		if (![b[what] hasPrefix:a[what]] || ([what isEqual:@"code"] && ![b[what] isEqual:a[what]])) {
			return NO;
		}
	}
	return ![a isEqual:b];
}

static NSString *
string(NSDictionary *from, NSString *key)
{
	return [from[key] isKindOfClass:[NSString class]] ? from[key] : @"";
}

/* The internet APNs of one bundle, in the kernel's form (cp_apn_read), into all */
static void
internet(NSString *folder, NSString *name, NSMutableSet *all, BOOL *only6)
{
	NSString *path = [[folder stringByAppendingPathComponent:name] stringByAppendingPathComponent:@"carrier.plist"];
	NSDictionary *carrier = [NSDictionary dictionaryWithContentsOfFile:path];
	NSDictionary *others = carrier[@"MVNOOverrides"];
	NSArray *apns = carrier[@"apns"];

	/* the same bundle for several SIMs: some have their own part */
	for (NSString *one in [others isKindOfClass:[NSDictionary class]] ? others : @{}) {
		NSDictionary *part = others[one];

		if (![part isKindOfClass:[NSDictionary class]] || ![part[@"SupportedSIMs"] isKindOfClass:[NSArray class]]) {
			continue;
		}
		for (NSString *sim in part[@"SupportedSIMs"]) {
			if ([sim isKindOfClass:[NSString class]] && [sim caseInsensitiveCompare:name] == NSOrderedSame &&
			    part[@"OverrideConfiguration"][@"apns"] != nil) {
				apns = part[@"OverrideConfiguration"][@"apns"];
			}
		}
	}
	/* some have a list for each kind of network, of which we do not know the numbers: all are looked at, and have to agree */
	NSMutableArray<NSDictionary *> *flat = [NSMutableArray array];
	for (NSDictionary *a in [apns isKindOfClass:[NSArray class]] ? apns : @[]) {
		[flat addObjectsFromArray:[a[@"configuration"] isKindOfClass:[NSArray class]] ? a[@"configuration"] : @[ a ]];
	}
	for (NSDictionary *a in flat) {
		NSString *apn = string(a, @"apn"), *user = string(a, @"username"), *password = string(a, @"password");
		NSNumber *protocols = a[@"AllowedProtocolMask"];

		if (([a[@"type-mask"] unsignedLongLongValue] & 1) == 0 || apn.length == 0) {    /* 1: internet */
			continue;
		}
		if (protocols != nil && (protocols.intValue & 1) == 0) {                        /* 1 IPv4, 2 IPv6: we have the first */
			*only6 = YES;
			continue;
		}
		/* no kind of password said: PAP, the default of Apple's own configuration profiles */
		[all addObject:user.length + password.length == 0 ? apn : [NSString stringWithFormat:@"%@\n%@\n%@\n%@", apn, user, password,
		    [string(a, @"auth_type") isEqual:@"CHAP"] ? @"C" : @"P"]];
	}
}

/* the APN, or nil and why not */
static NSString *
choose(NSString *folder, const struct hakios_cp_card *card, NSString **why)
{
	NSArray *names = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:folder error:nil];
	NSString *code = @(card->code);
	NSMutableDictionary<NSString *, NSDictionary *> *fit = [NSMutableDictionary dictionary];
	NSMutableSet *all = [NSMutableSet set];
	BOOL unsure = NO, only6 = NO;

	if (names == nil) {
		*why = @"iOS' carrier settings are not there";
		return nil;
	}
	if (code.length < 5) {
		*why = @"the SIM did not say its operator's code";
		return nil;
	}
	/* a code of 5 or 6 digits: which, the SIM says; if it did not, both are looked for */
	NSArray *codes = card->code_digits != 0 ? @[ [code substringToIndex:MIN(card->code_digits, code.length)] ] : @[ [code substringToIndex:5], code ];
	for (NSString *name in names) {
		NSDictionary *c = conditions(name, codes, card, &unsure);

		if (c != nil) {
			fit[name] = c;
		}
	}
	if (unsure) {
		*why = @"several carriers share this operator's code, and the SIM did not say which it is";
		return nil;
	}
	for (NSString *name in fit) {
		BOOL best = YES;

		for (NSString *other in fit) {
			best &= !closer(fit[other], fit[name]);
		}
		if (best) {
			const NSUInteger before = all.count;
			BOOL six = NO;

			internet(folder, name, all, &six);
			only6 |= six && all.count == before;
		}
	}
	if (all.count == 1 && !only6) {
		return all.anyObject;
	}
	*why = fit.count == 0 ? @"iOS has no settings for this operator" : only6 ? @"this operator's internet is IPv6 alone, which we do not have" :
	    all.count == 0 ? @"iOS' settings for this operator name no APN for internet" : @"iOS' settings leave more than one APN: none is chosen";
	return nil;
}

/* On the flash, whole, under a name made of its contents, so that the same text sent again is kept once. NO: it is not kept */
static BOOL
keep(NSString *folder, const struct hakios_cp_text *text)
{
	uint8_t all[1 + CP_TEXT_BYTES] = { text->kind }, sum[CC_SHA256_DIGEST_LENGTH];
	const size_t n = 1 + (size_t)text->n;
	NSMutableString *name = [NSMutableString string];
	BOOL good;
	int fd;

	memcpy(all + 1, text->bytes, text->n);
	CC_SHA256(all, (CC_LONG)n, sum);
	for (int i = 0; i < 12; i++) {
		[name appendFormat:@"%02x", sum[i]];
	}
	NSString *to = [folder stringByAppendingPathComponent:name], *half = [to stringByAppendingString:@".part"];
	if (mkdir(folder.fileSystemRepresentation, 0700) != 0 && errno != EEXIST) {
		return NO;
	}
	if ((fd = open(half.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600)) < 0) {
		return NO;
	}
	good = write(fd, all, n) == (ssize_t)n && fcntl(fd, F_FULLFSYNC) == 0;
	good = close(fd) == 0 && good && rename(half.fileSystemRepresentation, to.fileSystemRepresentation) == 0;
	if (!good) {
		unlink(half.fileSystemRepresentation);
		return NO;
	}
	fd = open(folder.fileSystemRepresentation, O_RDONLY);           /* its name too */
	good = fd >= 0 && fcntl(fd, F_FULLFSYNC) == 0;
	if (fd >= 0) {
		close(fd);
	}
	return good;
}

#ifndef CELLULAR_TEST
static void
give_apn(const struct hakios_cp_card *card)
{
	char set[16] = "";
	size_t n = sizeof(set) - 1;
	NSString *why = nil, *apn;

	if (sysctlbyname("kern.hakios.cp_apn", set, &n, NULL, 0) == 0 && strcmp(set, "set") == 0) {
		printf("cellular: an APN was given by hand: it stays\n");
		return;
	}
	apn = choose(BUNDLES, card, &why);
	if (apn == nil) {
		printf("cellular: no APN given: %s\n", why.UTF8String);
	} else if (sysctlbyname("kern.hakios.cp_apn", NULL, NULL, (void *)apn.UTF8String, strlen(apn.UTF8String)) != 0) {
		printf("cellular: the kernel does not take the APN: %s\n", strerror(errno));
	} else {
		printf("cellular: the APN is taken from iOS' settings for this SIM's operator\n");
	}
}

/* en1 stays once made, and so does configd's service for it: once is enough */
static BOOL
configure(void)
{
	char *arguments[] = { "/hakios/bin/net_test", "dhcp", "en1", NULL };
	int error, status = -1;
	pid_t child;

	if ((error = posix_spawn(&child, arguments[0], NULL, NULL, arguments, NULL)) != 0) {
		printf("cellular: net_test does not start: %s\n", strerror(error));
		return NO;
	}
	return waitpid(child, &status, 0) == child && status == 0;
}

int
main(void)
{
	BOOL given = NO, failed = NO, configured = NO;

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (;; sleep(2)) {
		@autoreleasepool {
			struct hakios_cp_card card;
			struct hakios_cp_text text;
			size_t n = sizeof(card);

			if (!given) {
				if (sysctlbyname("kern.hakios.cp_card", &card, &n, NULL, 0) == 0) {
					given = YES;
					if (n == sizeof(card) && card.version == CP_GIVE_VERSION) {
						give_apn(&card);
					}
					memset_s(&card, sizeof(card), 0, sizeof(card));
				} else if (errno != EAGAIN) {
					printf("cellular: nothing to do: %s\n", strerror(errno));       /* no modem, or not s10_cp=9 */
					return 0;
				}
			}
			if (!configured && if_nametoindex("en1") != 0) {
				configured = configure();
			}
			n = sizeof(text);
			if (sysctlbyname("kern.hakios.cp_text", &text, &n, NULL, 0) == 0 && n == sizeof(text) && text.version == CP_GIVE_VERSION) {
				if (keep(TEXTS, &text)) {
					(void)sysctlbyname("kern.hakios.cp_text", NULL, NULL, &text.number, sizeof(text.number));
					failed = NO;
				} else if (!failed) {
					printf("cellular: a text can not be kept: %s; the network is not told, and sends it again\n", strerror(errno));
					failed = YES;
				}
				memset_s(&text, sizeof(text), 0, sizeof(text));
			}
		}
	}
}
#endif
