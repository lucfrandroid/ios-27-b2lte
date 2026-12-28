/*
 * libhakios-commcenter.dylib: in CommCenter, iOS' telephony, on the Galaxy S10 with s10_cell=1 (drivers/iokit/BoardBaseband.cpp).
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
#include <ptrauth.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
