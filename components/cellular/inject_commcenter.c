/*
 * libhakios-commcenter.dylib: in CommCenter, iOS' telephony, on the Galaxy S10 with s10_cell=1 (drivers/iokit/BoardBaseband.cpp).
 *
 * CommCenter takes the modem's maker from the phone's model alone (libTelephonyUtilDynamic's table): N104AP, the identity here, has
 * Intel's, and with it libBasebandManagerICE and its ARI, which never opens the two QMI pipes. Here, for this program only, that table
 * is asked for D73AP: Qualcomm's, libBasebandManager, QMI. It is the model with which ios-guacamole's answers, ours too, were seen to
 * give "No SIM" on this iOS. The model's name in its search for carrier updates, the one use found outside the phone, stays the phone's own.
 *
 * CommCenter starts an iPhone's modem by giving it its firmware. The S10's has its own and is started by the kernel, so CommCenter
 * takes the way it has for a modem that needs none ("Faking bootup"): the one yes or no that decides it,
 * capabilities::abs::shouldBoot() in libTelephonyCapabilities, says no. That it is this one, ios-guacamole found (MIT, Copyright (c)
 * 2026 Corey Cusick), whose kernel changes it; here it is found by its name, and left alone unless its code is the one read in
 * 24B119: a value worked out once, then given back.
 *
 * And one request is not made: CommCenter asks mobileactivationd for a certificate of the device from Apple (DeviceIdentity's "BAA"),
 * whose options name the device's identifiers and hardware. This phone has none to give that would be true: it is told that
 * there is no certificate, as without a network, and what needs one (a baseband ticket, some carriers' services) does without.
 *
 * Nothing else of CommCenter is changed: nothing is made up for Apple, and its activation is as it finds it.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <fcntl.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "log_mask.h"

/* to the console: so many at its start, then two a second, saved up to so many: a modem turned on ten minutes later is still told of */
#define LINES           1500
#define LINES_SAVED     600
#define MAKER_QUALCOMM  1

/* its connections' and its own programs' set-up: 56 % of boot-hw86's lines */
static const char *const chatter[] = { "[DATA.Connection.", "[Data.Connection.", "[DATA.PDP", "[DATA.TechContext", "[DATA.pkt", "[DATA.Collocation",
	"[xpc", "] added observer", "initializing network policy", "is not ready to be updated" };

static bool
says_little(const char *line)
{
	for (size_t i = 0; i < sizeof(chatter) / sizeof(chatter[0]); i++) {
		if (strstr(line, chatter[i]) != NULL) {
			return true;
		}
	}
	return false;
}

/* With OS_ACTIVITY_DT_MODE (boot-arg exec_env) os_log writes to the standard error, values hidden elsewhere too: only log_mask()'s go on */
static void *
say_masked(void *in)
{
	char line[1024], last[1024] = "", out[260];
	FILE *f = fdopen((int)(intptr_t)in, "r");
	const int console = open("/dev/console", O_WRONLY | O_NOCTTY);

	time_t then = time(NULL);
	long left = LINES;

	/* read to the end whatever happens: a full pipe would stop CommCenter */
	while (f != NULL && fgets(line, sizeof(line), f) != NULL) {
		const time_t now = time(NULL);

		line[strcspn(line, "\n")] = 0;
		if (left < LINES_SAVED && now > then) {
			left = now - then > LINES_SAVED || left + 2 * (now - then) > LINES_SAVED ? LINES_SAVED : left + 2 * (now - then);
		}
		then = now;
		if (console < 0 || left <= 0 || !log_mask(line) || says_little(line) || strcmp(line, last) == 0) {
			continue;
		}
		memcpy(last, line, sizeof(last));
		left--;
		const int n = snprintf(out, sizeof(out), "cc: %.240s\n", line);
		(void)write(console, out, (size_t)n);
	}
	return NULL;
}

__attribute__((constructor(101))) static void
say_what_it_does(void)
{
	int fd[2];
	pthread_t t;

	if (getenv("OS_ACTIVITY_DT_MODE") == NULL || pipe(fd) != 0) {
		return;
	}
	if (pthread_create(&t, NULL, say_masked, (void *)(intptr_t)fd[0]) != 0) {
		close(fd[0]);
		close(fd[1]);
		return;
	}
	pthread_detach(t);
	dup2(fd[1], STDERR_FILENO);
	close(fd[1]);
	setvbuf(stderr, NULL, _IOLBF, 0);
}

__attribute__((constructor(102))) static void
modem_is_spoken_to_in_qmi(void)
{
	void *lib = dlopen("/usr/lib/libTelephonyUtilDynamic.dylib", RTLD_LAZY);
	const void *(*model)(void) = lib != NULL ? (const void *(*)(void))dlsym(lib, "TelephonyCapabilitiesGetHardwareModel") : NULL;
	void (*set)(const char *) = lib != NULL ? (void (*)(const char *))dlsym(lib, "TelephonyCapabilitiesSetHardwareModelFromString") : NULL;
	int (*work_out)(const void *) = lib != NULL ? (int (*)(const void *))dlsym(lib, "TelephonyRadiosDetermineRadio") : NULL;
	int (*maker)(void) = lib != NULL ? (int (*)(void))dlsym(lib, "TelephonyRadiosGetRadioVendor") : NULL;
	void *names = dlopen("/usr/lib/libTelephonyCapabilities.dylib", RTLD_LAZY);
	struct string { char is[24]; } (*name)(void) = names != NULL ? (struct string (*)(void))dlsym(names, "_ZN12capabilities2ct10deviceNameEv") : NULL;
	int before;

	if (model == NULL || set == NULL || work_out == NULL || maker == NULL) {
		fprintf(stderr, "hakios: commcenter: the modem's maker cannot be set: no QMI\n");
		return;
	}
	before = maker();               /* first, so that what is worked out once is not worked out again after us */
	if (name != NULL) {
		(void)name();           /* worked out once, so before the change: the model named to Apple's servers stays the phone's */
	}
	set("D73AP");
	(void)work_out(model());
	fprintf(stderr, "hakios: commcenter: the modem's maker was %d, is %d%s\n", before, maker(), maker() == MAKER_QUALCOMM ? "" : ": no QMI");
}

__attribute__((constructor)) static void
modem_needs_no_firmware(void)
{
	/* adrp x8; add x8; ldaprb w8, [x8]; tbz w8, #0, first time; adrp x8; ldrb w0, [x8, the value]; ret */
	static const uint32_t code[7] = { 0x90000008, 0x91000108, 0x38bfc108, 0x36000088, 0x90000008, 0x39400100, 0xd65f03c0 };
	static const uint32_t fixed[7] = { 0x9f00001f, 0xffc003ff, ~0u, ~0u, 0x9f00001f, 0xffc003ff, ~0u };
	static const uint32_t no[2] = { 0x52800000, 0xd65f03c0 };       /* mov w0, #0; ret */
	void *lib = dlopen("/usr/lib/libTelephonyCapabilities.dylib", RTLD_LAZY);
	void *at = lib != NULL ? dlsym(lib, "_ZN12capabilities3abs10shouldBootEv") : NULL;
	uint32_t *w = at != NULL ? (uint32_t *)ptrauth_strip(at, ptrauth_key_function_pointer) : NULL;
	vm_address_t page = (vm_address_t)w & ~(vm_page_size - 1);
	vm_size_t len = ((vm_address_t)w + sizeof(no) + vm_page_size - 1 - page) & ~(vm_page_size - 1);
	bool same = w != NULL;

	for (int i = 0; i < 7 && same; i++) {
		same = (w[i] & fixed[i]) == code[i];
	}
	if (!same || vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS) {
		fprintf(stderr, "hakios: commcenter: shouldBoot() %s: left alone\n", same ? "cannot be written" : "is not the one known");
		return;
	}
	memcpy(w, no, sizeof(no));
	vm_protect(mach_task_self(), page, len, 0, VM_PROT_READ | VM_PROT_EXECUTE);
	sys_icache_invalidate(w, sizeof(no));
	fprintf(stderr, "hakios: commcenter: the modem needs no firmware\n");
}

typedef void (^certificate_told)(CFTypeRef key, CFArrayRef certificates, CFErrorRef error);
extern void DeviceIdentityIssueClientCertificateWithCompletion(dispatch_queue_t queue, CFDictionaryRef options, certificate_told told) __attribute__((weak_import));

static void
no_certificate(dispatch_queue_t queue, __unused CFDictionaryRef options, certificate_told told)
{
	fprintf(stderr, "hakios: commcenter: a certificate of the device wanted from Apple: not asked for\n");
	dispatch_async(queue != NULL ? queue : dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
		CFErrorRef error = CFErrorCreate(NULL, CFSTR("hakios"), 1, NULL);

		told(NULL, NULL, error);
		CFRelease(error);
	});
}

__attribute__((used)) static struct {
	const void *ours, *theirs;
} interposed[] __attribute__((section("__DATA,__interpose"))) = {
	{ (const void *)no_certificate, (const void *)DeviceIdentityIssueClientCertificateWithCompletion },
};
