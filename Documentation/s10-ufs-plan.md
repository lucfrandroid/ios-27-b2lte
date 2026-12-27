# The Galaxy S10's storage in our own kernel, and processor 0 back

Steps (a) and (b) are written and **have not run on the phone**. (c), (d) and (e) are a plan. What no source settles is in
[OPEN_QUESTIONS-ufs.md](OPEN_QUESTIONS-ufs.md).

Sources: **OLD** this port's former kernel (`beyond2lte-ios`: `drivers/ufs/b2l_ufs_*`, `docs/native-ufs-transport.md`,
`build-0012` to `0014`), which read, wrote and flushed this phone's flash; **LOS** LineageOS
android_kernel_samsung_exynos9820, `drivers/scsi/ufs` (GPL-2.0: facts only, no code); **DT** the phone's own device tree;
**FW** this port's UEFI (`UfsDxe.c`, `PlatformUfsLib`). [M] measured on the phone.

## What processor 0 does today

UEFI never exits. Once the kernel runs on another core, the loader stays in one loop on processor 0
(`run_on_other_cpu()`, `arch/arm64/boot/src/othercore_start.c:109`, the loop at 164) and sleeps in `wfe` between two passes, 158 us
at most. So the core is mostly asleep, but nobody else can have it.

| What | Where | On the S10 | Before it can go |
| --- | --- | --- | --- |
| Storage: one request at a time (read; write, flushed and read back; flush) | `block_poll()`, `ufs_service.c:364` | the main job | our own reads, writes and flush: steps (c), (d) |
| USB commands | `usb_poll_command()`, `commands.c:412` | only if the loader's USB driver started the run; the console of a running iOS is the kernel's (`redwood_dwc3.c`, `usb_gadget=5`) | nothing |
| The kernel's heartbeat: 50 s of silence, or 180 s past its time, and it is taken for hung | `othercore_start.c:228` to 246 | yes; then UEFI's list is put back and the loader's prompt returns | a watchdog that restarts a hung phone (the SoC's own, not driven yet), or doing without |
| Waiting for the kernel to come back | `othercore_start.c:199`, `run.c:856` | `loader_return()` ends here | restart instead of return; `panic_twrp=1` and "reboot to TWRP" already restart by the power manager (`usb_tools.c`) and need no loader |
| The run's log written to a partition | `write_logs()`, `logstore.c` | not from the loop: into `dqmdbg` before the kernel starts, and after one that hung or came back (`run.c:789`, 834, 957) | nothing: a restart keeps the log in memory (`ramlog=`), as today |
| Hypervisor watchdog, Qualcomm's charger | `othercore_start.c:216`, 222 | no: `no-hyp-watchdog`, no `uefi-charger` | nothing |
| The page's beat, which the kernel watches | `othercore_start.c:165`; `ufs_watch_loader()`, `ufs.c` | yes | the kernel told that the silence is wanted |
| Sleep | `s10_sleep.c`, OPEN_QUESTIONS-sleep.md | the loop goes on through it, and serves the volume's last writes before it | writes and flush of ours; the flash's own sleep is left out, as today |

Besides the loop, the **memory** of the loader stays in use: every core, also on waking, enters by `secondary_cpu_entry` there
(`psci_smp_start_cpu()`, `arch/arm64/kernel/psci_smp.c`). It must stay reserved whatever processor 0 does.

**Can iOS have the core?** By the design, yes: the loader switches processor 0 off by PSCI when the kernel says that it needs nothing
more, and the kernel starts it like any other (its list of cores skips it today, `run.c:674`). Then there is no way back to the
loader in that run, only a restart. Whether this firmware lets the first core go off and on again is **not known**. If not,
the loop can only be made slower, which saves next to nothing seen from iOS. It is one of the four small cores: what it brings
is to be measured, not promised.

## Which driver, and why

`drivers/board/s10_ufs.c` and `s10_ufs_core.h`, made from OLD. Not `ufshc.c`: it writes a request's lengths in 32-bit words where
this controller takes bytes, has up to 256 KB behind one entry where this one is set to 4 KB, can write, and with `ufs_native=1
ufs_write=1` opens its write window by itself. Making both layouts live in it is more change, in code that works on other
phones. Kept from it: the loader lends the memory, the lists are exchanged with nothing in flight, one question proves the
exchange before the first read, the last check before the doorbell lets only reads pass, and the loader can take the controller back.

| Needed | What is known | From |
| --- | --- | --- |
| Registers | controller 0x13D60000, Samsung's own 0x13D61100, UniPro 0x13D50000, encryption 0x13D70000, PHY 0x13D64000 | DT `ufs@0x13D60000` |
| Request | lengths and places in bytes; command 1024, answer 1024, then the list of pages; type 0; interrupt bit set | OLD; LOS `UFSHCD_QUIRK_PRDT_BYTE_GRAN`, `ALIGNED_UPIU_SIZE` |
| Pages | 16 bytes an entry, at most 4096 bytes each; both PRDT sizes set to 12 | OLD, FW; LOS `ufs-exynos.c` |
| Byte order | 0xA in register 0x60, set by the firmware; read and required, never written | OLD, FW, LOS |
| Slot kinds | register 0x40: a slot's bit 1 for SCSI. The firmware leaves all ones; required for slot 0, never written | FW, LOS |
| Encryption | entries with their upper words 0 passed on this phone; the block at 0x13D70000 is not touched | OLD |
| SMMU | none named in the node | DT |
| Caches | the controller is coherent (`dma-coherent`, 0x13C10700 bits 22 and 23); as OLD, lines are cleaned and dropped all the same | DT, OLD |
| End of a request | polled, as OLD and FW. The interrupt is SPI 249, for step (c) if polling costs too much | OLD, DT |
| Clocks, link, power | the firmware's, left running at gear 3, rate B, two lanes. No link command, no gating, no reset | FW |
| Clearing a slot | Samsung's chip wants a 1 for the slot, not a 0. We never clear one | LOS `UFSHCD_QUIRK_BROKEN_REQ_LIST_CLR` |

OLD did not have: a loader that stays and needs its list back, more than one request at a time, sleep.

## The steps

Rules at every step: writes only in the window of userdata that `ufs_window.h` checks against the GPT. EFS, SEC_EFS, CPEFS, RADIO
and everything else: never. No format, unmap, purge, query, firmware or RPMB command, ever.

### (a) The controller looked at: `ufs_native=2`

Reads registers, writes none, sends nothing. Works with the loader of today.

```
s10_ufs: CAP ... VER ... HCE ... HCS ... IS ... IE ..., aggregation ..., idle timer ...
s10_ufs: requests ...:... doorbell 00000000 run 00000001 done ...; tasks ...:... doorbell 00000000 run ...
s10_ufs: Samsung's: pages out 0000000c in 0000000c, byte order 0000000a, SCSI slots ffffffff tasks ..., burst ..., clocks ..., coherency ...
s10_ufs: as expected; nothing was written
ufs: the storage is read and written through the loader
```

`NOT as expected: ...` says what differs; then (b) would refuse as well. Way back: leave the argument out.

### (b) Reads next to the loader's, compared: `ufs_native=1 ufs_native_check=1`

Needs a loader built since `soc.dtsi` has `ufs`, in its firmware (`device/samsung/beyond1lte/image/firmware.sh`). Before anything is mounted: the lines of (a), then
the partition table and 32 MB, 256 blocks and 32 odd pieces of userdata read both ways and compared, the list given back, and iOS starts as usual.
Only READ(10) and "are you ready" are sent.

```
ufs: native: ... is LUN 0: its GPT header read both ways is the same
ufs: native check: userdata spread megabytes: 32 span(s), 33554432 bytes from 0: the same (fnv ... / ...); loader ... ms, here ... ms (switches included)
ufs: native check: userdata scattered blocks: 256 span(s), 1048576 bytes from ...: the same ...
ufs: native check: userdata unaligned pieces: 32 span(s), ... the same ...
ufs: native check done: ... spans, ... bytes, 0 NOT THE SAME, 0 failed reads; through the loader ... ms, through this kernel's own driver ... ms (list switches included)
s10_ufs: ... requests answered; our list is out
ufs: the storage is read and written through the loader
```

With the old loader: `s10_ufs: no read of ours: the loader lends no memory for it`, and nothing is sent. `the storage is asked
for nothing more until the phone restarts` means a read did not end, or the list did not go back: iOS will not start; restart by the
keys and leave the argument out. Nothing on the flash has changed.

### (c) Reads for real

To write: a lock around the one buffer, or several slots; `ufs_native_on` allowed here; the loader's list put in around each of its writes, as
`ufs_write_restore()` does for `ufshc.c`. **Until (d), every write costs two exchanges of lists**: with iOS writing all the time this may be slower than today, so (c) is for measuring.
Test: `ufs_bench` and the start's time, both ways, three times. Expected: a line with MB/s each way. If ours is not
faster with one request of 64 KB, several slots come first. Way back: the argument out.

### (d) Writes, in the window only. **Not before the owner has said yes to it, in so many words**

To write: WRITE(10) and SYNCHRONIZE CACHE from OLD, with the window checked a second time at the last check before the doorbell.
First run: `ufs_write_test=1`, which writes only the blocks kept for it past the data volume, reads back through the loader, and tries
the writes that must be refused. Then the volume, with a backup of what matters taken before. Then the sleep and the restart, which wait for the last write
and its flush. Way back: the argument out; the volume's format does not change. A mistake here can lose the
owner's data: that is the question to put to them.

### (e) Processor 0

After several days of (d) without an error. (1) Behind an argument, the loader leaves its loop when the kernel says so, and switches its core
off by PSCI; the kernel says what the firmware answers and whether the core's power went. The kernel then restarts instead of
returning, everywhere `loader_return()` is called. (2) The kernel starts processor 0 as its eighth core. (3) The hardware watchdog, so that
a hung phone still restarts by itself. Expected: 8 processors in `sysctl hw.ncpu`, and the multi-core figure before and after.
Way back: the argument out.
