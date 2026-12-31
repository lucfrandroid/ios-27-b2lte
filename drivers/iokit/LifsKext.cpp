/*
 * Apple's lifs.kext, loaded by this kernel at run time: boot-arg lifs=1 (off without it). iOS shows an SD card in Files through file
 * systems that run as programs (userfsd, fskitd), and lifs is the part of that inside the kernel. This kernel loads no extensions; it
 * loads this one, from the system volume, and no other: only a file that is byte for byte the one of iOS 27.2 (24B119, as our image
 * carries it) whose use of the kernel's structures was compared with ours. Anything else is refused with one line in the log.
 *
 * What makes it safe to call: the file's SHA-256; every name it imports found in this kernel (by the kernel's own link); the classes it
 * extends of the size it was built for, and their virtual functions each in the place it has them. tools/lifs-check.py compares the
 * rest on the build machine (the length of those tables, which this code cannot see).
 *
 * Its mounts are read only, whatever is asked, but for fskitd's own in memory (lifs_is_fskitd_root()). What it logs goes through lifs_format() (lifs_core.h): no names.
 *
 * The way in (text made executable, the classes registered under the kernel's own OSKext, the personality given to IOKit) is that of
 * Jesvi-iOS, xnu/files/bsd/dev/redwood_kextload.c and xnu/files/iokit/Kernel/RedwoodKextLoad.cpp, Apple Public Source License 2.0
 * (LICENSES/other/APSL-2.0). Changed: chained fixups, no allocation views to place (this XNU does without, kalloc_type_impl_external()),
 * the checks, read only.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOCatalogue.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/crypto/sha2.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <vm/vm_kern_xnu.h>
#include "lifs_core.h"

#define LIFS_PATH "/System/Library/Extensions/lifs.kext/lifs"

extern "C" {
extern vnode_t rootvnode;
errno_t vnode_size(vnode_t vp, off_t *size, vfs_context_t context);
int hakios_kernel_text(vm_offset_t va, vm_size_t size);        /* arch/arm64/kernel/vm_bsd.c */
void hakios_lifs_init(void);
#define LIFS_SYM(name) extern char lifs_at_##name[] __asm("_" #name);
#include "lifs_syms.h"
#undef LIFS_SYM
extern const uint64_t lifs_vt_metaclass[] __asm("__ZTV11OSMetaClass");
}

static const struct { const char *name; const void *at; } lifs_syms[] = {
#define LIFS_SYM(name) { "_" #name, lifs_at_##name },
#include "lifs_syms.h"
#undef LIFS_SYM
};
_Static_assert(sizeof(lifs_syms) / sizeof(lifs_syms[0]) == LIFS_IMPORTS, "a name an import");

/* what the file was built for: its own members begin after these */
_Static_assert(sizeof(IOService) == 0x88 && sizeof(IOUserClient) == 0xd8 && sizeof(OSObject) == 0x10 && sizeof(OSMetaClass) == 0x28,
    "the classes lifs extends");
_Static_assert(sizeof(struct vfsops) == 0xa0 && offsetof(struct vfsops, vfs_mount) == 0 && sizeof(struct vfs_fsentry) == 0x40 &&
    sizeof(struct vnode_fsparam) == 0x58 && sizeof(kmod_info_t) == 0xc4, "the kernel's structures lifs fills in");

static uint64_t lifs_base;

static void
lifs_say(const char *format, va_list arguments)
{
	static SInt32 said;
	char line[200];

	/* shortcut: the first 300 lines of a start, so that a failing request cannot fill the log; a rate, if they are ever not enough */
	if (OSIncrementAtomic(&said) < 300) {
		lifs_format(line, sizeof(line), format, arguments, lifs_base);
		IOLog("lifs> %s\n", line);
	}
}

/* in place of the kernel's printf, IOLog and os_log for lifs */
extern "C" void lifs_printf(const char *format, ...);
void
lifs_printf(const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	lifs_say(format, arguments);
	va_end(arguments);
}

extern "C" void lifs_os_log(void *dso, void *log, uint8_t type, const char *format, ...);
void
lifs_os_log(__unused void *dso, __unused void *log, uint8_t type, const char *format, ...)
{
	va_list arguments;

	if (type == 0 || type >= 0x10) {        /* the default ones, errors, faults: not info and debug, one a request */
		va_start(arguments, format);
		lifs_say(format, arguments);
		va_end(arguments);
	}
}

static uint64_t
lifs_find(const char *name)
{
	if (strcmp(name, "__os_log_internal") == 0) {
		return (uint64_t)&lifs_os_log;
	}
	if (strcmp(name, "_printf") == 0 || strcmp(name, "_IOLog") == 0) {
		return (uint64_t)&lifs_printf;
	}
	for (unsigned i = 0; i < LIFS_IMPORTS; i++) {
		if (strcmp(name, lifs_syms[i].name) == 0) {
			return (uint64_t)lifs_syms[i].at;
		}
	}
	return 0;
}

static int (*lifs_mount)(struct mount *, vnode_t, user_addr_t, vfs_context_t);

/* its vfs_mount: a volume read only from before it looks, and no way to turn that round later */
static int
lifs_mount_read_only(struct mount *mp, vnode_t device, user_addr_t data, vfs_context_t context)
{
	const bool root = lifs_is_fskitd_root(vfs_statfs(mp)->f_mntonname);
	int error;

	if (vfs_iswriteupgrade(mp)) {
		return EROFS;
	}
	if (!root) {
		vfs_setflags(mp, MNT_RDONLY);
	}
	error = lifs_mount(mp, device, data, context);
	IOLog("lifs: a mount, %s, %s: %d\n", root ? "fskitd's own in memory" : "a volume",
	    vfs_isrdonly(mp) ? "read only" : "read and write", error);
	return error;
}

/* the file, if it is the one: NULL, or why not */
static const char *
lifs_read(vnode_t vp, uint8_t *file, vfs_context_t context)
{
	uint8_t sum[SHA256_DIGEST_LENGTH];
	char hex[2 * SHA256_DIGEST_LENGTH + 1];
	off_t size = 0;
	int resid = 0;
	SHA256_CTX sha;

	if (vnode_size(vp, &size, context) != 0 || size != LIFS_FILE_SIZE) {
		return "not the file of 27.2 (its size)";
	}
	if (vn_rdwr(UIO_READ, vp, (caddr_t)file, LIFS_FILE_SIZE, 0, UIO_SYSSPACE, 0, vfs_context_ucred(context), &resid,
	    vfs_context_proc(context)) != 0 || resid != 0) {
		return "cannot be read";
	}
	SHA256_Init(&sha);
	SHA256_Update(&sha, file, LIFS_FILE_SIZE);
	SHA256_Final(sum, &sha);
	for (unsigned i = 0; i < sizeof(sum); i++) {
		snprintf(hex + 2 * i, 3, "%02x", sum[i]);
	}
	return strcmp(hex, LIFS_SHA256) == 0 ? NULL : "not the file of 27.2 (its SHA-256)";
}

static const char *
lifs_start(const uint8_t *file, const char **what)
{
	const uint64_t *const parents[] = {
		(const uint64_t *)lifs_find("__ZTV8OSObject"), lifs_vt_metaclass,
		(const uint64_t *)lifs_find("__ZTV9IOService"), (const uint64_t *)lifs_find("__ZTV12IOUserClient"),
	};
	vm_offset_t base = 0;
	const char *wrong;
	kmod_info_t *info;
	OSDictionary *personality;
	OSArray *all;
	void *classes;
	int result;

	if (kmem_alloc(kernel_map, &base, LIFS_SPAN, (kma_flags_t)(KMA_ZERO | KMA_KOBJECT), VM_KERN_MEMORY_KEXT) != KERN_SUCCESS) {
		return "no memory";
	}
	memcpy((void *)base, file, LIFS_SPAN);
	wrong = lifs_link(file, (uint8_t *)base, base, lifs_find, what);
	if (wrong == NULL && lifs_rewrite_ldapr((uint8_t *)base) != LIFS_LDAPRS) {
		wrong = "not the instructions expected";
	}
	if (wrong == NULL && lifs_vtables_differ((const uint8_t *)base, base, parents) != 0) {
		wrong = "a class of ours has its functions in other places";
	}
	if (wrong == NULL && hakios_kernel_text(base + LIFS_CODE, LIFS_CODE_END - LIFS_CODE) != 0) {
		wrong = "its text cannot be made executable";
	}
	if (wrong != NULL) {
		kmem_free(kernel_map, base, LIFS_SPAN);
		return wrong;
	}
	lifs_base = base;

	struct vfsops *ops = (struct vfsops *)(base + LIFS_VFSOPS);
	lifs_mount = ops->vfs_mount;
	ops->vfs_mount = lifs_mount_read_only;

	/* from here on its code runs, and its memory stays */
	IOLog("lifs: linked at %#lx, %u pointers; its classes\n", (unsigned long)base, LIFS_FIXUPS);
	classes = OSMetaClass::preModLoad(kOSKextKernelIdentifier);
	if (classes == NULL) {
		return "no room for its classes";
	}
	for (unsigned i = 0; i < LIFS_INITS; i++) {
		((void (*const *)(void))(base + LIFS_INIT))[i]();
	}
	if (OSMetaClass::postModLoad(classes) != kOSReturnSuccess) {
		return "its classes are not taken";
	}
	info = (kmod_info_t *)(base + LIFS_KMOD_INFO);
	info->address = base;
	info->size = LIFS_SPAN;
	result = info->start(info, NULL);
	if (result != KERN_SUCCESS) {
		return "its start failed";
	}

	/* its Info.plist's IOKitPersonalities; the owner is the kernel, or IOKit would ask user space to load the extension */
	personality = OSDictionary::withCapacity(6);
	personality->setObject("CFBundleIdentifier", OSString::withCString(kOSKextKernelIdentifier));
	personality->setObject("IOClass", OSString::withCString("com_apple_filesystems_lifs"));
	personality->setObject("IOMatchCategory", OSString::withCString("com_apple_filesystems_lifs"));
	personality->setObject("IOProviderClass", OSString::withCString("IOResources"));
	personality->setObject("IOResourceMatch", OSString::withCString("IOBSD"));
	personality->setObject("IOUserClientClass", OSString::withCString("AppleLIFSUserClient"));
	all = OSArray::withObjects((const OSObject **)&personality, 1);
	return gIOCatalogue->addDrivers(all, true) ? NULL : "IOKit does not take it";
}

static void
lifs_thread(__unused void *argument, __unused wait_result_t result)
{
	vfs_context_t context = vfs_context_kernel();
	const char *wrong = "not on the system volume", *what = "";
	uint8_t *file = (uint8_t *)IOMallocData(LIFS_FILE_SIZE);
	vnode_t vp = NULLVP;

	/* (the system volume comes some seconds into the start) */
	for (int i = 0; i < 120 && file != NULL; i++) {
		if (rootvnode != NULLVP && vnode_open(LIFS_PATH, FREAD, 0, 0, &vp, context) == 0) {
			wrong = lifs_read(vp, file, context);
			vnode_close(vp, FREAD, context);
			if (wrong == NULL) {
				wrong = lifs_start(file, &what);
			}
			break;
		}
		IOSleep(1000);
	}
	if (file != NULL) {
		IOFreeData(file, LIFS_FILE_SIZE);
	}
	if (wrong != NULL) {
		IOLog("lifs: REFUSED: %s %s\n", wrong, what);
	} else {
		IOLog("lifs: loaded and started, volumes read only\n");
	}
	thread_terminate(current_thread());
}

void
hakios_lifs_init(void)
{
	uint32_t on = 0;
	thread_t thread;

	/* lifs=1: iOS 27.2's lifs.kext is loaded from the system volume, for an SD card in Files (with s10_sd=2) */
	if (PE_parse_boot_argn("lifs", &on, sizeof(on)) && on == 1 && kernel_thread_start(lifs_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
