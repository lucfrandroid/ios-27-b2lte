/*
 * disk0: the storage iOS has, as IOKit names it. On an iPhone the IOStorage family publishes the flash as IOMedia
 * objects, the whole of it as "disk0"; MobileGestalt's DiskUsage (libMobileGestalt, iOS 27.2) takes
 * TotalDiskCapacity from it -- IOServiceGetMatchingService(IOBSDNameMatching("disk0")), its kIOMediaSizeKey ("Size")
 * as a 64-bit number -- and Settings' About shows that as the capacity ("Zero KB" when it is not there: -1).
 *
 * Here iOS's storage is the partition darwin (board/ufs.c, /dev/ufs_darwin): the system volume, the data
 * volume and what the kernel keeps between them all lie in it, so it is iOS's whole disk, and it is published as
 * disk0, with the properties an IOMedia of a whole disk has (no partitions of its own are published).
 *
 * There is no IOStorage family in this kernel: IOMedia is declared here, so that matching by the class
 * (IOServiceMatching("IOMedia")) finds it as well as matching by the BSD name.
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <sys/errno.h>

/* (declared for C in board/ufs.c, which the IOKit side's include paths do not reach) */
extern "C" int hakios_media_publish(const char *bsd_name, uint64_t bytes, uint32_t block_size, int major, int minor);

class IOMedia : public IOService
{
	OSDeclareDefaultStructors(IOMedia);

public:
	virtual bool matchPropertyTable(OSDictionary * table, SInt32 * score) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IOMedia, IOService);

/*
 * The media's own keys are compared here, as IOStorageFamily's IOMedia does: IOService's matching passes over keys it does
 * not know. Without it every file system's media type matched every disk (diskarbitrationd, IOServiceMatchPropertyTable()),
 * and hfs.fs' Apple_Boot, "autodiskmount" false, had the SD card never mounted.
 */
bool
IOMedia::matchPropertyTable(OSDictionary * table, SInt32 * score)
{
	static const char * const keys[] = {
		"Content", "Content Hint", "Ejectable", "Leaf", "Preferred Block Size", "Removable", "Size", "UUID", "Whole", "Writable",
	};

	if (!IOService::matchPropertyTable(table, score)) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		if (!compareProperty(table, keys[i])) {
			return false;
		}
	}
	return true;
}

int
hakios_media_publish(const char *bsd_name, uint64_t bytes, uint32_t block_size, int major, int minor)
{
	IOMedia * made = OSTypeAlloc(IOMedia);
	IOService * platform = IOService::getPlatform();

	if (made == NULL || platform == NULL || !made->init()) {
		OSSafeReleaseNULL(made);
		return ENOMEM;
	}
	made->setName("HakiOS Media");
	made->setProperty(kIOBSDNameKey, bsd_name);
	made->setProperty(kIOBSDMajorKey, (unsigned long long)major, 32);
	made->setProperty(kIOBSDMinorKey, (unsigned long long)minor, 32);
	made->setProperty(kIOBSDUnitKey, 0ULL, 32);
	made->setProperty("Size", bytes, 64);
	made->setProperty("Preferred Block Size", (unsigned long long)block_size, 64);
	made->setProperty("Whole", true);
	made->setProperty("Leaf", false);
	made->setProperty("Writable", true);
	made->setProperty("Removable", false);
	made->setProperty("Ejectable", false);
	made->setProperty("Open", true);
	made->setProperty("Content", "GUID_partition_scheme");
	made->setProperty("Content Hint", "");
	if (!made->attach(platform)) {
		made->release();
		return ENXIO;
	}
	if (!made->start(platform)) {
		made->detach(platform);
		made->release();
		return ENXIO;
	}
	made->registerService();
	made->release();        /* (the registry holds it) */
	IOLog("media: %s, %llu bytes in blocks of %u (MobileGestalt's TotalDiskCapacity)\n", bsd_name, bytes, block_size);
	return 0;
}

/*
 * A card in the phone's slot (drivers/board/s10_sd.c), as iOS looks for an external disk: an IOBlockStorageDevice whose
 * "Protocol Characteristics" say External, the whole card's IOMedia under it, its volume's under that. "SATA" because
 * userfsd is started (its launchd job, iOS 27.2) for USB, PCI-Express and SATA, and for no memory card. Read only.
 * An IOMediaIcon, on the device or its media: diskarbitrationd makes no disk without one (DADiskCreateFromIOMedia()).
 */
extern "C" int hakios_media_publish_card(unsigned unit, uint64_t bytes, uint64_t part_start, uint64_t part_bytes, const char *content,
    int major);

class IOBlockStorageDevice : public IOService
{
	OSDeclareDefaultStructors(IOBlockStorageDevice);
};

OSDefineMetaClassAndStructors(IOBlockStorageDevice, IOService);

static IOService *
cardMedia(IOService *parent, unsigned unit, int major, int minor, uint64_t base, uint64_t bytes, const char *content)
{
	IOMedia * made = OSTypeAlloc(IOMedia);
	char name[24];

	if (made == NULL || !made->init()) {
		OSSafeReleaseNULL(made);
		return NULL;
	}
	snprintf(name, sizeof(name), "disk%u%s", unit, minor ? "s1" : "");
	made->setName("HakiOS SD Card Media");
	made->setProperty(kIOBSDNameKey, name);
	made->setProperty(kIOBSDMajorKey, (unsigned long long)major, 32);
	made->setProperty(kIOBSDMinorKey, (unsigned long long)minor, 32);
	made->setProperty(kIOBSDUnitKey, (unsigned long long)unit, 32);
	made->setProperty("Base", base, 64);
	made->setProperty("Size", bytes, 64);
	made->setProperty("Preferred Block Size", 512ULL, 64);
	made->setProperty("Whole", minor == 0);
	made->setProperty("Leaf", minor != 0);
	made->setProperty("Writable", false);
	made->setProperty("Removable", true);
	made->setProperty("Ejectable", true);
	made->setProperty("Open", false);
	made->setProperty("Content", content);
	made->setProperty("Content Hint", content);
	if (minor != 0) {
		made->setProperty("Partition ID", 1ULL, 32);
	}
	if (!made->attach(parent)) {
		made->release();
		return NULL;
	}
	made->registerService();
	made->release();        /* (the registry holds it) */
	return made;
}

int
hakios_media_publish_card(unsigned unit, uint64_t bytes, uint64_t part_start, uint64_t part_bytes, const char *content, int major)
{
	IOBlockStorageDevice * device = OSTypeAlloc(IOBlockStorageDevice);
	OSDictionary * protocol = OSDictionary::withCapacity(2), * icon = OSDictionary::withCapacity(2);
	const OSString * kind = OSString::withCString("SATA"), * place = OSString::withCString("External");
	const OSString * bundle = OSString::withCString("com.apple.iokit.IOStorageFamily"), * file = OSString::withCString("Removable.icns");
	IOService * platform = IOService::getPlatform(), * whole = NULL;
	int error = ENOMEM;

	if (device != NULL && protocol != NULL && kind != NULL && place != NULL && platform != NULL && icon != NULL &&
	    bundle != NULL && file != NULL && device->init()) {
		protocol->setObject("Physical Interconnect", kind);
		protocol->setObject("Physical Interconnect Location", place);
		icon->setObject("CFBundleIdentifier", bundle);
		icon->setObject("IOBundleResourceFile", file);
		device->setName("HakiOS SD Card");
		device->setProperty("IOMediaIcon", icon);
		device->setProperty("Protocol Characteristics", protocol);
		device->setProperty("Physical Interconnect Location", "External");
		device->setProperty("removable", true);
		error = ENXIO;
		if (device->attach(platform)) {
			device->registerService();
			whole = cardMedia(device, unit, major, 0, 0, bytes, "FDisk_partition_scheme");
			error = whole != NULL && cardMedia(whole, unit, major, 1, part_start, part_bytes, content) != NULL ? 0 : ENXIO;
		}
	}
	OSSafeReleaseNULL(kind);
	OSSafeReleaseNULL(place);
	OSSafeReleaseNULL(bundle);
	OSSafeReleaseNULL(file);
	OSSafeReleaseNULL(icon);
	OSSafeReleaseNULL(protocol);
	OSSafeReleaseNULL(device);      /* (the registry holds it) */
	return error;
}
