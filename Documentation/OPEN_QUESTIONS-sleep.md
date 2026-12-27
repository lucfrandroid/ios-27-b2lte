# Open questions: the Galaxy S10's sleep (`syssleep=`)

## What boot-hw60 showed (`syssleep=2`, `kern.hakios.sleep=10`)

- The data volume was written while every program still ran: they write faster than it ends, so 5 s were never enough. It is
  now written once the root domain has stopped the programs (`GenericARMPE::sleepKernel()`), and a sleep whose data are not
  on the flash is given up: the system wakes.
- The recording ends 7.6 s in, at "PMRD: tasks suspend": the sleep went on past the failed write. Whether the processors
  went off and came back is not recorded.
- The phone panicked later, right after the lock screen showed. The text is lost, **the cause is not known**. One panic
  that the code allows there: "Sleep/Wake hang detected", the root domain's own watchdog, 35 s after a wake that does not
  come to its end.
- A forced restart by the keys clears the log in memory. `panic_twrp=1` has a panic restart into TWRP by itself, where
  `/proc/last_kmsg` has it. A phone that hangs without a panic still leaves nothing.

## What boot-hw62 showed (the same, `panic_twrp=1`)

- Given up cleanly, no panic. XNU's own sync did not end in 5 s with the programs running, nor ours in 5 s with them stopped.
- [M] Not blocked: 30 and 60 s later `apfs-commit` and one more kernel thread without a name both ran 700 to 1600 times a
  second. By the code the second is the sleep's flush, which nothing had told to stop: it pushed the files on behind the
  programs. It is stopped now.
- Slow, by the code: the loader serves one request at a time and reads every write back; a commit was nearly all writes
  of one block, 25 to 125 of them ([M] on a Mac, `apfs-wtest`, an empty 64 GiB volume). In the order of their addresses
  they are 2.6 to 4.5 times fewer, the bytes on the volume the same.
- XNU's sync, the committer and the sleep each made a pass of their own over every file, one after the other. Who waits now
  shares the next one. A page written again where it was no longer makes a transaction.
- **Not known: whether 5 s are enough now**, how long a pass and a flush of the flash take on the phone, and whether some
  file is dirty at every pass. `kern.hakios.flush_test=30` runs the flush with the phone awake and logs it (`apfs-rw:`
  lines); the programs write meanwhile, so there it may be told to stop. A sleep given up logs the same lines.

## What boot-hw63 showed (the same)

- [M] Given up at 5 s, but moving: the pass over the files had written 1614 files, 314 page-outs, 95 MB in 3.8 s (25 MB/s,
  12 ms a page-out, one at a time). Awake, `flush_test=30`: 164 MB in 5 s of a pass, not committed in 30 s, the programs
  writing on; the longest pass 62 s, early in the boot.
- So the sleep now waits as long as requests of the volume end (none for 3 s, or 45 s in all: given up), and its pass has
  the writes of up to 16 files under way at once, all waited for before the extents are committed. The root domain's
  watchdog (35 s) is given 90 s for it. A write that failed gives the sleep up too: until now nobody was told.
- **Not known: whether writes at once are faster on this flash.** The log's "N KB in M writes" over its ms, against 25 MB/s,
  says so. If `kern.hakios.ufs_var_loader_writes` grows, they go through the loader one by one and nothing is gained.
- While it writes, up to 45 s, the phone does not answer the power key: the screen is black.

## What boot-hw64 showed (the same, `panic_twrp=1`): the first sleep, then a restart into TWRP by itself

- [M] The data volume was committed in 8065 ms: 168244 KB in 4488 writes, 20.9 MB/s. Sixteen files at once gain nothing over
  one after the other (25 MB/s).
- [M] The last line that left the phone is "IOCPUSleepKernel enter"; it restarted less than some 45 s later. S-Boot found
  INFORM3 = 0x12345674, which `hakios_panic_reset()` writes: a panic, by all appearances, not a watchdog.
- **Its text is lost, the cause is not known.** By the dumps, S-Boot goes on writing its log where the last system left the position, and
  that lay in our ring. Since then `ramlog=` puts it back to the start at every boot (`arch/arm64/kernel/samsung_log.h`).
- S-Boot prints which cores had power when the reset came (`CPU_SEQ_STATUS`, `PMUDBG_CL*`; in older logs, of kernels on one
  core, the others are off there). [M] After this panic all eight had it. So no core was off and lost: either it panicked
  before one went, or they were back, or `CPU_OFF` does not take their power (then `CPU_ON` is refused on waking, and the
  scheduler panics a second after the wait for the core). A `CPU_OFF` that comes back is now logged.
- Read, and nothing found that must panic: the GIC-400's way (`gic_v3_irq.c` has its own for the sleep, no GICv3 register is
  touched), the power manager's writes against Samsung's table, the loader's entry for `CPU_ON` (in the loader's own memory,
  which core 0 runs from), the loader's watch (the heartbeat goes on in the sleep), the clock (it stands still for every
  processor), the root domain's watchdog (stopped before the last core, 35 s anew from the wake).

## What boot-hw69 showed (the same): the panic's text

- [M] The volume committed in 7743 ms (170588 KB in 4159 writes), then "cpu 6 to go" and `ml_cpu_down: cpu_signal of cpu 0
  failure 5`. The first processor to go hands its timers to the boot processor, cpu 0, which took no signals.
- The cause, by the code: a processor takes signals once it has handled its first, which it sends itself. On a GICv2 the
  driver looked the addressee up by the `cpu_phys_id` noted when that processor set its interrupts up. The boot processor
  does so before `ml_processor_register()` gives it one, so 0 was noted and every signal to it was dropped without a word,
  the first included. The GICv3 has no such list, which is why the other phone slept. [M] In the panic's dump cpu 0 alone
  has no registers: it did not take that signal either.
- The driver asks `cpu_data` at each signal now (`gic_v3_irq.c`; the scenario `v2_signals_the_boot_core` fails without it).
- By the code this held from every boot, not only in the sleep: cpu 0 never went into WFI when idle (`cpu_idle()`), and took
  no cross-call. **Not measured: what the fix changes awake** (heat, battery, speed).
- hw64's panic may be the same one: not known. The cores' way off and back has still never run on this phone.

## Before that

The generic part (`arch/arm64/kernel/psci_smp.c`) slept seven times in a row on
another phone, with a GICv3 and Qualcomm's firmware; the S10 has a GIC-400 and Samsung's.

## What happens today with the screen off (from the code; no log of ours has a minute of it)

- `syssleep` is off: powerd's requests to sleep are refused, and the cores idle in WFI, powered.
- The panel stays on, black, at its darkest AOR (`s10_backlight.c`: off is not in its closed list of commands).
- Drivers that look by themselves go on whether the screen is on or not. From `shaders/hw52/user.txt` (screen on), wakes a
  second: touch 256, Bluetooth 198, sensor hub 137, `cpu-park` 114, USB network 104, speaker 93, keys 59, backlight 19.
  Together a few percent of one core, but no core sleeps long. The sleep stops them all at once: they are threads.
- Core 0 is the loader's (storage, USB, the watch on the kernel's heartbeat). It wakes every 158 us and stays as it is.

## Not known

- Whether `CPU_OFF` takes the power off a core here, and `CPU_ON` gives it back. Samsung's kernel writes the power manager's
  registers first (`drivers/board/s10_sleep.h`), so ours does; the log's mask says which cores kept their power.
- Whether Samsung's PSCI answers AFFINITY_INFO: not asked any more in the sleep, the power manager's status is read instead.
- What the devices do when nobody looks at them for minutes. Nothing tells them: Wi-Fi's receive buffers fill and stay full
  until the wake; Bluetooth's chip is held by the UART's RTS; the sensor hub and the touch chip go on as they are; the GPU,
  the video decoder and the amplifiers stay as their drivers left them. A transfer cut in the middle by the sleep goes on
  after it, as the kernel's clock stands still meanwhile.
- An alarm wakes the system by the counter, through powerd's wake settings, not by the PMIC's clock. A message or a call
  does not wake it: Wi-Fi's host-wake line is not looked at.
- What it saves: to be measured, the battery's level over an hour with and without.
