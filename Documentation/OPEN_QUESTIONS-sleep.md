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
- hw64's panic may be the same one: not known.

## What boot-hw70 showed (the same): it slept and woke

| [M] Time | Step |
|---|---|
| 202.623 s | asked for; the programs are told |
| 207.627 s | the programs are stopped (5.0 s: most likely XNU's own sync, whose wait seems to end there; not proven) |
| 220.550 s | the volume is committed: 12923 ms, 272860 KB in 7027 writes, 21 MB/s |
| 220.557 s | asleep, every other core off (mask 0x0): `CPU_OFF` does take their power |
| 230.558 s | the test's 10 s are over, after 200 looks |
| 230.635 s | the programs go on, all cores back: 77 ms |

- The screen came back on the power key, Wi-Fi's counters moved, the USB console answered, no panic.
- iOS had asked for a wake 177 s later. So the way of a timed wake is there, but no sleep has ended by one yet.
- After the wake the sensor hub stopped answering (`s10_ssp: command a1: no answer`, then standby for the rest of the run).
  It has done so without a sleep too, so the sleep is not shown to be the cause.

## Plan: the sleep in daily use

`syssleep` stays off by default. **Written after boot-hw72, compiled, not run on the phone:** the power key during the volume's
write (4.1), the gauge's lines (5.2) and `syssleep=3` (1). The rest of this section is not written.

What to look at with `syssleep=3`:

- The log says each change: "iOS may sleep by itself", "stays awake: a cable is in", "... the last sleep is too recent",
  "... the charger does not answer". It is looked at every 15 s, so a cable put in just before a sleep can be missed.
- Once allowed, the root domain looks again: its idle timer starts if powerd has nothing that holds the phone awake.
  **Not known: whether iOS holds it awake while the screen is on and nobody touches it.** First test, then: screen on, off
  the cable, untouched for five minutes.
- Not known: whether powerd asks again for a sleep it was refused, when it does not leave it to the idle timer. If not,
  the phone stays awake until the screen goes off the next time.
- A sleep ended by a maintenance wake after some 3 minutes leaves the phone awake, screen off, until the 15 are over. If the
  log shows that often, the maintenance wake should be put off instead, once it is known that no alarm comes that way.
- A sleep given up by the power key counts for the 15 minutes too: it has written as well.

### 1. iOS sleeps by itself, screen off

- `syssleep=1` already accepts powerd's requests. **It has never run on this phone.** By the note in `0003-iokit.patch`,
  they come within seconds of the screen going off.
- The screen goes off by the side key only: `inject_backlight.c` puts the idle timer off by a day. That stays until the
  sleep can be trusted.
- `syssleep=3`: as 1, but refused with a cable in, or when the charger cannot be read. In
  `checkSystemSleepAllowed()`, next to the two conditions there, from the last reading of `s10_battery.c` (every 15 s, so
  it can be 15 s old). It also needs `s10_battery=` on. Why not on a cable:
  the charger's watchdog is not answered in the sleep, and charging stops after some minutes.
- **A least time between two sleeps started by iOS, 15 minutes at first.** Each sleep wrote 168 to 273 MB in our tests. With
  a timed wake every 177 s that would be up to some 5 GB an hour (a worst case: right after a wake there should be less to
  write, not measured). The flash wears and the battery pays for it. Better later: skip the pass if little is dirty.

### 2. What wakes it

| Wake | Today | To do |
|---|---|---|
| Power key | works, seen within 50 ms | nothing |
| Alarm | powerd's time is followed, by the counter; never seen to end a sleep | test: an alarm 3 minutes ahead |
| Cable | no | see below; until then the power key |
| Message, call, notification | no | Wi-Fi's host-wake line and the modem's mailbox: later, one at a time |

- Cable: the MAX77705's interrupt line is GPA1 bit 6, active low. At boot `s10_ssp` read GPA1 as 0x10, that is **bit 6
  already low**: by all appearances an interrupt nobody has cleared (our driver leaves the registers that clear on reading
  alone). As it is, the line would wake the phone at once or never. First step: read the line awake with the cable in and
  out. Reading the charger itself in the sleep is no way out: its bus is driven by a thread that sleeps.

### 3. What still runs in the sleep

- Our last core: 20 looks a second in WFI. Little; a longer tick makes the key slower, so it stays until measured.
- The loader's core 0: awake every 158 us, all the time. It serves USB and watches the heartbeat. Off the cable it could
  look far less often; that is a change of the loader, after the first measurement.
- Powered, as nobody tells them: panel (black, not off), touch, GPU, Wi-Fi, Bluetooth, sensor hub, amplifiers. Panel off
  and touch asleep come first, then the GPU. Each needs its own way back, so one per build.
- The system sleep of Samsung's kernel (PSCI 0x400) is not part of this plan: most blocks lose their state.

### 4. The black screen with a dead key (18 s on hw70: 5.0 + 12.9)

1. The power key gives the sleep up. The wait of the flush (`sleep_flush_ends()`, every 10 ms) looks at the key; pressed,
   it takes the way of a flush out of time: stopped, the sleep counts as a wake. Small, and the first to do. To check: the
   keys' thread also posts that press, and iOS must not take the two as on and off again.
2. Write before the programs are stopped: start the flush when the screen goes off, so that little is left. More bytes in
   all, as the programs write on.
3. Find where the 5.0 s go. They come before our flush, so step 1 does not shorten them.

### 5. Measuring the drain

The gauge counts the charge (`of 2869 mAh` when full). `s10_battery` logs a line with the mAh when the percent or the
cable changes, not at each reading. So:

1. **Baseline, possible on boot-hw70 as it is:** 40 to 80 %, screen off by the side key, wait 5 minutes, unplug, one hour,
   plug in, log. The mAh of "on battery" minus those of the last line on battery. Take it over 1 % steps if the last line
   is old.
2. **Asleep:** the same hour. The log has the gauge just before the volume is written and once the processors are back:
   "sleep: battery before: N of M mAh", "battery after". With `syssleep=2`: `kern.hakios.sleep=3600`, unplug at once.
3. Same radios, same place, same start of the charge, each twice. Note how many sleeps there were, how long, and the MB
   written. Only then is there a number for what the sleep saves.

### 6. Proposed for the image after boot-hw72

- **Boot with `syssleep=2`, with two small additions:** the power key gives up a flush (4.1), the gauge's line before and
  after (5.2). Tests in this order: 60 s; the key during the flush; an alarm 3 minutes ahead during a sleep of 600 s; one
  hour off the cable.
- **`syssleep=3` is written in the same build but not given**, and goes on in the one after it if those four pass. A sleep that iOS
  starts itself, several times an hour, on a way that has worked once, is too early.

Risks: a phone that does not wake (power key held to restart; the log may be lost; what was written before the sleep is
committed); no message, call or notification while it sleeps; Wi-Fi may have to join again, a download or a call over the
network breaks; music with the screen off should hold the sleep off through powerd, not tested; heat and wear from the
writes if the least time between sleeps is wrong.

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

- Whether Samsung's PSCI answers AFFINITY_INFO: not asked any more in the sleep, the power manager's status is read instead.
- What the devices do when nobody looks at them for minutes. Nothing tells them: Wi-Fi's receive buffers fill and stay full
  until the wake; Bluetooth's chip is held by the UART's RTS; the sensor hub and the touch chip go on as they are; the GPU,
  the video decoder and the amplifiers stay as their drivers left them. A transfer cut in the middle by the sleep goes on
  after it, as the kernel's clock stands still meanwhile.
- An alarm wakes the system by the counter, through powerd's wake settings, not by the PMIC's clock. A message or a call
  does not wake it: Wi-Fi's host-wake line is not looked at.
- What it saves: see the plan's measurement.
