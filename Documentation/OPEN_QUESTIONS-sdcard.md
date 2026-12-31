# Open questions: the Galaxy S10's SD card (`s10_sd=`)

`s10_sd=1` (`drivers/board/s10_sd.c`, `s10_sd_core.h`) looks at the card and says what is on it. `s10_sd=2` keeps it on and makes
it and its first exFAT or FAT volume `/dev/disk2` and `/dev/disk2s1`, read only, and an external disk to IOKit. No code here
can write to a card.

## Known, from boot-hw59 (`s10_sd=1`)

- The card is found and its first sector read. Before: LDO2 off, LDO15 on, the source is PLL_MMC divided by 16, some 50 MHz.
  The clock to read with is now set from the speed measured: 12.5 MHz there, some 6 MB/s at most on four lines. Going faster
  takes CMU_FSYS1's divider, which nothing here writes.
- "A table without a partition on the card" was said of any table whose entries were dropped, and a GPT's one entry was:
  it says "all of the disk" with a number larger than the card. That was a fault. Whether it is this card's case is not
  known: the log now has every entry, with the reason for one that is not looked into.

## Known, from boot-hw63 (`s10_sd=2`)

- A GPT with one exFAT volume, `/dev/disk2` and `disk2s1`. 1 MB took 724 ms: 1.4 MB/s, where the lines carry about 6.
- Why so slow is **not known**. The processor asked the controller before each 8 bytes whether there were more; it now asks how
  many there are and takes them all. The log's line says which side waits: the FIFO mostly full, the processor is too slow (DMA would be the way);
  mostly empty, the card or its clock is.

## Not known

- What `diskarbitrationd`, which runs on the phone, does with an external disk whose file system it cannot mount.
- A card taken out ends the disk until the next start.
- The controller's DMA is not used: its descriptors go through Samsung's inline encryption, whose set-up is not known here.

## What Files needs (iOS 27.2, from the files of the system; nothing tried)

- Shipped: `com.apple.fskit.exfat.appex` and `com.apple.fskit.msdos.appex` (exFAT, FAT), `fskitd`, `fskit_helper`,
  `userfsd`, `diskarbitrationd`. They read the disk in user space.
- They mount through **`lifs.kext`**, which gives the kernel a file system served by a program. It is in the system volume
  (`/System/Library/Extensions/lifs.kext`, 379 KB). `lifs=1` loads it, and no other extension (`drivers/iokit/LifsKext.cpp`).

## `lifs=1`: what was checked, on the Mac only

- The file is taken by its SHA-256: the one of our image's tree, whose pointer authentication was rewritten there. Another
  file, a missing name or a class whose functions lie elsewhere is refused with one line, "lifs: REFUSED: ...".
- `tools/lifs-check.py`: its 510 imports are in our kernel, and the virtual functions of its 8 classes lie where ours have
  them. To be run again with each kernel. `workbench/lifs_test.c` links the real file with the loader's own code.
- Read side by side with the `lifs.kext` of the KDK of 26.5, which is this XNU's: the same arguments of the vnode and
  volume operations at the same offsets, the same structures. That is reading, not running.
- Three of its instructions (LDAPR) do not exist on the M4 cores and are not emulated in the kernel: made LDAR when loaded.
- A volume's mount is read only, whatever is asked, so is the disk (fskitd's own in memory is not: boot-hw72 below). What it logs is written without its strings.

## `lifs=1`: not known

- It has run since boot-hw69, without a volume mounted yet. A difference that was missed would be a panic. Off by default.
- Whether iOS then mounts the card: `diskarbitrationd` to `userfsd` to `lifs` is what the files suggest. It may wait for a
  user at the console or for the device to be unlocked.
- The way in follows JESVI, who loads iOS 16.5's `lifs.kext` on the S20 (`redwood_kextload.c`, APSL 2.0).

## Why boot-hw69 probed the card and never mounted it

- [M] `disk2s1` was probed with hfs 7 times and apfs 4 times, and ntfs put off 3 times: every media type of iOS' file
  systems, though the partition is `Windows_NTFS`. Our `IOMedia` did not compare the media's keys, so every table matched.
- By the code of diskarbitrationd (0x10000f8a0, `DAProbe.c`), a matching media type with `autodiskmount` false takes the
  disk's "mount by itself" away. hfs.fs has two (`Apple_Boot` and its GUID). The mount then ends in ECANCELED without a line.
- `IOMedia::matchPropertyTable()` (`drivers/iokit/BoardMedia.cpp`) compares them now. With it, by Apple's own tables, the
  partition matches ntfs (put off) and exFAT alone, and neither takes the mount away.

## Why boot-hw70 got to the mount and lost it

- [M] " Mount options nodev,noowners,nosuid,rdonly", then `userfsd` starts UVFSService for the partition, and its connection
  breaks 1.7 s later. No crash: the kernel logs one for every signal that dumps core.
- By UVFSService's code: it asks `userfs_helper` for `/dev/rdisk2s1` to read and write (0x100003500) and tries again to read
  only when the error is 13, EACCES (0x10000368c). Any other error ends it: `notifyMainServiceAndExit`, `exit()`. Our disk
  answered EROFS, 30. It answers EACCES now (`disk_open()`, `s10_sd.c`).
- By the same code, the first mount makes no check (0x100004504), and the other path, the only one that may repair, leaves it
  out for a disk opened to read only (0x100006070): a dirty volume is not repaired.
- Proved on boot-hw72: "open:error:13", then opened to read, and the exFAT volume loaded.

## Why boot-hw72 loaded the volume and did not mount it

- [M] fskitd: "Failed to make mount path: ... Code=30 Read-only file system", and diskarbitrationd has the same 30 (0x1E).
  Taking the volume out again (ejectVolume, ejectDisk, UVFSService's exit) is only what follows.
- The folder is made in `/private/var/mobile/Library/LiveFiles`, fskitd's own file system in memory, which goes through `lifs`
  too. Our loader forced it read only as it does a card: the fault was ours. It is mounted as fskitd asks now
  (`lifs_is_fskitd_root()`), and it alone, by its path. Every other mount, so every volume, is still forced read only, and
  the card's driver still has no write command.
- **Not known: what comes after the folder.** Next is the mount of the volume through `lifs`, the first of its kind here (a
  panic there is possible), then the file provider (`userfs_provider`) that Files shows it by.

## Why boot-hw73 mounted the volume and panicked

- [M] fskitd's file system in memory is mounted to read and write, and the volume's mount succeeds for fskitd and
  diskarbitrationd. 5 to 20 ms later: `backtrace.c:84`, assertion failed, in fskitd.
- By the panic's stack: a file is looked up, the volume's trigger mounts it in the kernel, `lifs` prepares an
  `IOMemoryDescriptor`, and `upl_create()` records who asked for the pages (`UPL_DEBUG`, on in a development kernel). The
  record keeps 32-bit offsets from the kernel's text. `lifs` is in `kernel_map`, 0xb3766180c away on that boot: no fit.
- A frame out of reach is recorded as `_backtrace_packed_out_of_reach` now, Apple's own answer on x86_64
  (`kernel/patches/0004-mach.patch`). All packed backtraces go through that one function: pages' requests and commits, zone
  logging, VM objects.
- Not chosen: `lifs` within 2 GB of the kernel. With this phone's memory `kernel_map` begins beyond that, so it would take a
  place in the kernel's image with its pages made executable. Nor `UPL_DEBUG` off: it changes a structure's size and leaves
  the other users of the same record.
- Read for a second trap of the kind: the read-write lock's debug entry (`lock_rw.c`) keeps the same 32 bits without a check,
  so a panic text may name a wrong caller there, no more. Allocation tags and task references by caller find no kext for
  `lifs` and take their default. `VM_KERNEL_UNSLIDE` and telemetry are 64-bit. `lifs`' own logs go through our loader.
- **Not known: whether the kernel's mount of the volume ends well,** then reads and paging through `lifs`.
