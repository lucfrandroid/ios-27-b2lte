# The Galaxy S10's modem: the way to mobile data

Steps 1 and 2a (`s10_cp=1`, read only; `s10_cp=2`, the firmware copied into the modem's memory) have run on the phone (boot-hw61,
boot-hw63). Step 2b (`s10_cp=3`, the first start) has run once, on boot-hw64: **the modem's
boot code runs, and the modem switches off again**. Step 2c (`s10_cp=4`, past its boot code) ran on
boot-hw69 and boot-hw72 with mistakes of ours, then right on boot-hw75: **the modem's main program runs, says INIT_START and
PHONE_START, and waits for INIT_END**, which we hold back. It switches off again.

Sources: **LOS** LineageOS android_kernel_samsung_exynos9820, `drivers/misc/modem_v1`, `mcu_ipc`, `cal-if` (GPL-2.0: facts
only, no code); **DT** the phone's own device tree; **LOG** the phone's own kernel log under Samsung's kernel; **S20** Jesvi's
`docs/devices/x1slte/cellular/` and `tools/cellular/` (a Galaxy S20: same Samsung messages, but a modem on PCIe).
**Measured** is what step 1 said on this phone. "Assumed" marks what no source says.

## Rules at every step

- EFS, SEC_EFS, CPEFS and RADIO are never written. The modem writes its own settings while it runs (S20: 154 KB within
  minutes): those requests are answered from a copy in RAM, dropped at power off.
- Only this phone's own calibration. No command that sets NV or the IMEI.
- IMEI, IMSI, ICCID, phone numbers, addresses, operator and cell numbers are masked before they reach a log. The S20's logs
  show where they are: SIM notices (group 05), network notices (08), identity (0a 02, 0a 03).

## For the owner: what starting the modem would do

The decision was asked before step 2b. The answer, as the main session passed it on: start it for a few seconds, up to its first
message, knowing that it may transmit briefly. Reading `nv_data.bin` has **not** been agreed to.

**It may transmit.**
- On the Galaxy S20 the modem switched its radio on and joined LTE by itself, with no command to do so ("The CP powers RF and
  camps on LTE by itself after PWR_UP (stock NV behaviour)", S20 `download-plan.md`, 13 November). It had its settings and had
  finished the start-up dialogue.
- On the S10 nobody has looked. Stopping at the modem's first message, INIT_START, before the dialogue is finished,
  should keep it silent. That is **assumed**, from the order of the messages.
- Taking the SIM out does not make sure of silence: a modem without one may still look for a network for emergency calls.
- If it transmits, it is Samsung's signed firmware, as under Android. With this phone's own calibration that is its normal
  behaviour. **Without its calibration, power and frequency are not guaranteed.** Only a shielded box excludes a transmission.

**What it needs from EFS.** One file, `nv_data.bin` (1 MB): the modem's settings and calibration. It also holds the
phone's identity (IMEI). It would be read once, read-only, kept in RAM and never logged. EFS is never written. A first run that stops
at INIT_START could be tried without the file; whether the modem then gets that far is not known.

**What can go wrong.**
- The phone freezes or restarts: likely at some point, and a restart clears everything in the modem's memory.
- The secure firmware refuses the start, or closes the modem's memory: nothing then goes further until a restart.
- The modem does not stop when asked: the phone must be restarted, and it may be on until then.
- The modem writes elsewhere in memory than its own: the secure firmware should prevent it (assumed). If not, a crash, and in the
  worst case damaged data in iOS' own files.
- Battery drain and heat while it runs: not measured.
- Damage to the IMEI or the calibration: these are in EFS, which we do not write, and which the modem can only change through us.

**The choices.** (1) Do not start it: mobile data stops here. (2) Start it up to INIT_START, a few seconds, accepting that a
short transmission is possible. (3) The same in a shielded box.

## Step 1: `s10_cp=1`, read only (run on boot-hw61)

`sysctl kern.hakios.cp=1`. No refusal by EL3, no restart.

| Read | Measured |
| --- | --- |
| PMU 0x15860000 + 0x3000, 0x3004, 0x3024 | 0, 0, 0xc: the modem is off. (0x3014 is left out: Samsung reads it only by a secure call) |
| Mailbox 0x15920000, shared words 0 to 9 | all 0; no interrupt masked or pending |
| 0xF0000000, 0xB900000 bytes | apart from the kernel, the drivers' low memory, the storage page, the RAM log, the screen and the loader's payload |
| RADIO | 52428800 bytes, 6 entries, the table below |
| Its memory | readable. RADIO's table and BOOT at its start, as in the partition. MAIN and VSS not whole |

| Section | In RADIO | Bytes | Its address | Its place in the memory | CRC |
| --- | --- | --- | --- | --- | --- |
| TOC | 0 | 0x410 | 0x40008000 | 0x8000 | has none |
| BOOT | 0x420 | 0x1ff0 | 0x40000000 | 0 | good |
| MAIN | 0x2420 | 0x262d250 | 0x40010000 | 0x10000 | good |
| VSS | 0x262f680 | 0x5dfbc0 | 0x47800000 | 0x7800000 | good |
| NV | not there (EFS) | 0x100000 | 0x45600000 | 0x5600000 | has none |
| OFFSET | 0x7aa00 | 0x85600 | 0 | not loaded | has none |

"Its place" is the address less BOOT's, as Samsung's `cbd` does it. VSS agrees: Samsung's kernel printed 0x7800000 for it (LOG).

What that does not say:
- **Why MAIN and VSS are not whole.** The likely reason is that S-Boot copies only the start of RADIO (assumed). That something of
  ours wrote there is unlikely: the UEFI firmware images in use reserve all of 0xF0000000 + 0xB900000 (checked in the built
  `SILICIUM_UEFI-hakios*.fd`), so neither UEFI nor the loader is given memory there.
- **The memory map** in BOOT, which Samsung's kernel found good, was refused by step 1's reader. The reader was too strict: it
  wanted every part inside the window, and ZMC is outside. Read on boot-hw63: VSS 0x7800000, L2B 0x8000000, IPC 0xB200000, VPA
  0xB700000, LOG 0xB900000 (0x2000000 bytes), ZMC 0x50000000 (0x1600000 bytes). But for ZMC, which it skips, Samsung's kernel
  printed the same (LOG).

**A loader built without `firmware.sh`'s flags puts its payload at 0xF0000000, in the modem's memory.**

## Step 2a: `s10_cp=2`, the firmware in place (run on boot-hw63)

Measured: EL3 lets the memory be written; MAIN at 0xF0010000 and VSS at 0xF7800000 read back with their CRC; no restart.

`sysctl kern.hakios.cp=2`, on demand and never at the start:

1. It repeats step 1's checks and refuses unless the modem is off, its memory is apart from ours, and MAIN and VSS have
   their CRC in RADIO.
2. It refuses if the two destinations change within 2 s (something would be using them), then writes one word in each and reads it back.
3. It copies MAIN and VSS to their places and checks the CRC of what is there.

It leaves BOOT and the table where S-Boot put them: the places do not meet. NV is not filled in. A restart undoes all of it.

## Step 2b: `s10_cp=3`, the first start (run once on boot-hw64)

Measured: EL3 finds the firmware good (answer 0); its boot state is 1 at the first look after its processor is let go; with "BOOT" in the
shared memory it says nothing for 5 s, as expected without the boot words; off again (PMU). In that run NV's place held zeros.

`sysctl kern.hakios.cp=3`, once per start of the phone. LOS paths are under `drivers/misc/modem_v1/` unless said.

| # | Step | From |
| --- | --- | --- |
| 0 | Step 2a's checks; the firmware's own map must stay in memory we know. BOOT to 0, the table to 0x8000, MAIN, VSS; NV's place blank (all ones), so that nothing old is taken for settings | cbd's rule for places (above) |
| 1 | SMC 0x82001011 (0): the crypto block's clock | `link_device_shmem.c` `shmem_security_request()` |
| 2 | Power: CP_CTRL_S bit 3 by SMC 0x82000700 (3 reads, 4 writes), PMU + 0x3000 bit 0, wait for + 0x3004 bit 0 and + 0x3024 bit 4 | the same, which calls `cal_cp_init()` before the check on this chip; `cal-if/pmucal_cp.c`, `pmucal_cp_exynos9820.h` |
| 3 | SMC 0x82000700 (0xF0000000, BOOT's size, MAIN's size), then (8, 0, 0) while it answers 0x100; the clock off | the same; `mcu_ipc/shm_ipc.c` `shm_get_security_param2()`, `3()` |
| 4 | The mailbox's 64 words cleared; word 2: active, revision, slots, panel | `modem_ctrl_s5000ap.c` `init_mailbox_regs()`, `s5000ap_on()` |
| 5 | `AP2CP_CFG` (0x15020000) = 1: its processor runs | `s5000ap_on()`; the address: DT |
| 6 | Wait 2 s for a boot state in word 3 | `s5000ap_boot_on()` |
| 7 | The rings emptied, "BOOT" at + 0xB200000, then word 2 bit 1 (our status 1); wait 5 s for a message in word 1 | `shmem_start_download()`, `s5000ap_modem_boot_confirm()`: one ioctl |
| 8 | Always: interrupt 1, 10 ms, PMU + 0x3020 bit 16, + 0x3000 bit 0 to 0, wait for + 0x3004 bit 0 to be 0 | `s5000ap_off()` |

A watchdog does step 8 after 15 s if the sequence hangs. Nothing is answered to the modem. The log gets its state, its
message's number and how far its rings moved, never what is in them. The only words sent are "BOOT" and our state.

What keeps the modem to its memory: EL3 programs its window (a comment in Samsung's driver for the Exynos 9810,
`modem_ctrl_ss310ap.c`; nothing in the source says it for the 9820). **This kernel cannot check it.** What it checks is that all the
ranges in the firmware's map are apart from ours: 0xF0000000 to 0xFD900000 with the log, and ZMC, which Samsung's kernel has at
0xD0000000 (LOG, `zmb_addr`). That the modem's 0x50000000 is that place is assumed from the equal sizes.

Not settled by the source:
- The phone's revision: Samsung reads GPIOs; here it is what S-Boot told Android on this phone (26).

## Step 2c: `s10_cp=4`, past its boot code (done on boot-hw75)

**First run: no answer to 0x900D, by our own mistake.** The word was put in the wrong place. The older rings have two layouts in
Samsung's source; the one used here needs `CONFIG_MODEM_IF_LEGACY_QOS`, which this phone's kernels do not have:

| | Wrong (hw69) | Right |
| --- | --- | --- |
| to the modem: head, tail, buffer | 40, 44, 0x100000 | **24, 28, 0x3000** (0x1FD000 bytes) |
| from it: head, tail, buffer | 48, 52, 0x200000 | **32, 36, 0x200000** |

Proved three ways: the configuration inside the Android kernel this phone ran (backup of 3 November), the code of that same kernel,
which has all of these numbers, and LOS `link_device_memory.h`. The modem never had a word to answer.

**Second run, boot-hw72, the right ring: the word is not read.** Head 8, tail 0 after 8 s, nothing raised, its state still 2.

**Why, read in the modem's own boot code** (BOOT of this phone's RADIO, CRC 14a24dbe, 8 KB of ARM code; facts only, never
committed). What it does, in order:

1. Clocks, then a few lines of text on its serial port, copied at + 0xC00 of the shared memory (a count, then up to 500 characters).
2. It clears then sets bit 1 of word 3. This is our "state 2": it is live, and it means "waiting for you".
3. **It waits, without end, for bit 1 of word 2, our status.** We never set it: this is where it stood on hw64, hw69 and hw72.
4. It reads the word at 0 of the shared memory, **once**: "BOOT" goes on, "PMUD" is the way to a crash dump, anything else stops it.
5. It takes the word at 32 (head of the ring from it) as where to write next, wipes BOOT in the main memory (it runs from its own), then polls head
   24 against tail 28 of the ring to it, buffer 0x3000. It wants 0x900D, answers 0xA00D at 0x200000, head 32, with 0x83 in word 1 and
   an interrupt; then 0x9F00, 0xAF00.
6. It jumps to MAIN, 0x40010000.

It sees the shared memory at 0x4B200000: its 0x40000000 is our 0xF0000000, so ours at + 0xB200000 is the same place. It never
looks at the word at 4 (access), nor at 0x50000000, and nothing in it depends on mode 2 or on when the power came.

Samsung's kernel sets that bit in the ioctl DL_START, right after `shmem_start_download()`, with a second call,
`s5000ap_modem_boot_confirm()`: seen in the machine code of the kernel this phone ran. We had missed that second call. The other
registers, values and their order are the same as ours there; it differs in the power and the mode 2 request, which it makes before the
sections are written. BOOT does not care; whether MAIN does is not known.

**Third run, boot-hw75, with that bit: it works.** 0xA00D and 0xAF00 at once, then MAIN: INIT_START 660 ms later, PHONE_START 1 ms after our
rings, then again every 86 ms for as long as we held INIT_END back (about 10 s). With blank settings; no file asked for, no message.

PHONE_START is that wait: Samsung's handler (machine code of this phone's kernel) empties the older rings at the first one only,
says INIT_END at once if RIL has opened its two channels, else when it does, and says it again to at most 4 more. `s10_cp=6` does the
same, then stops a modem that still repeats. The settings are in the modem's memory before EL3's check, long before INIT_START.

Read in this phone's own `cbd` (from its VENDOR, build of 2021-12-31): facts only, nothing copied. It knows several modems and
none by the name "S5000". The path taken here is its "ss310" one, over shared memory: this phone's `init.baseband.rc` starts
`cbd -d -tss310 -bm -mm` (m: shared memory, for the start and after it).

| What was open | In `cbd` |
| --- | --- |
| The boot words, on channel 215 | **0x900D, answered 0xA00D; then 0x9F00, answered 0xAF00.** The same as on the S7 and S9. It waits up to 30 s for each |
| The order | reset only if the modem was running; security request in mode 2; the sections written; security request in mode 0 with BOOT's and MAIN's sizes; MODEM_ON; BOOT_ON; DL_START; the two words; BOOT_OFF, which waits 15 s for PHONE_START |
| Mode 2 | always asked, called "non-secure mode" in its log. We leave it out: the memory took the firmware without it |
| Is NV needed | **It always writes one**: `nv_data.bin` from EFS, after RIL has checked it (it waits 5 s for that) or, with no such file, a new one of 0x100000 bytes, **all ones**. So a blank NV is something Samsung starts the modem with. How far the modem goes with it is not known |

`sysctl kern.hakios.cp=4`, in place of 3 and like it once per start of the phone, does step 2b to its 7th line, then:

1. The two words, 8 s at most for each answer. They go in the raw rings (LOS `xmit_udl()`), each in a frame of 8 bytes.
2. On INIT_START: the packet engine's table in the spare memory, the rings, then PIF_INIT_DONE.
3. On PHONE_START: the older rings reset. **INIT_END is not said**: after it the S20's modem turned its radio on by itself.
4. Meanwhile, for 10 s: files answered from memory, messages counted by group, index, type and length. Then off, as in 2b.

It can transmit in that time as in 2b, though nothing asks it to. Code: `drivers/board/s10_cp_ipc.h`, `s10_cp_rfs.h`; tested only
against a modem played by `workbench/s10_cp_ipc_test.c`.

## Step 2d: `s10_cp=5`, `6`, `7` (5 good on boot-hw76, 6 on boot-hw77)

Each needs the owner's yes. `kern.hakios.cp=N`; 6 and 7 take the place of 3 and 4, once per start of the phone.

| N | What it does | Transmits | SIM |
| --- | --- | --- | --- |
| 5 | Reads `nv_data.bin` out of EFS into memory, **read only**, checks the sum Samsung keeps beside it, forgets it. The modem stays off | no | no |
| 6 | Starts the modem with these settings, says INIT_END, listens for 20 s | **yes, assumed** | no |
| 7 | The same for 60 s, and asks four things every 10 s: SIM state, tries left for its PIN, registration for calls, for data | **yes, assumed** | **yes** |

6 and 7 refuse without whole settings: without its calibration nobody knows how the modem transmits. Before INIT_END they leave what
Samsung's kernel leaves in the shared memory (LOS `shmem_init_comm()`): a table of speeds, empty here, and 28 bits of the chip's OTP for the
modem's converter. The log shows a message's group, index, type and length, and of five known ones the first bytes: SIM state, kind and
state of registration, signal, power, refusals. Never the area or the cell, which come after.

Good signs: 5, `their sum is good`. 6, `PWR_UP: it is on`. 7, `registration` and `signal`.

On boot-hw76, 5 read the settings and their sum was good. 6 got INIT_END through: the modem sent its first message, 17 bytes, whose copy made
our kernel fault (unaligned access to its memory), since fixed.

On boot-hw77, 6 went through, without a SIM: on (PWR_UP), 123 frames, none refused, off cleanly. What it said, by this phone's library:

| Message | What it is | Wants an answer |
| --- | --- | --- |
| `01 01`, `01 07` | it is on; its power state | no |
| `05 01` = `80 00`, `05 07` | no card; the kind of card | no |
| `08 05`, `08 03`, `08 27` | registration (calls refused, data not registered: as expected without a card); the network it serves on; which slot has which mode | no |
| `07 01`, `07 06` | signal for the bars, every 2 s; signal in dBm | no |
| `27 01` | radio kind and band in use | no |
| `0d 0f` | the USB modem's lines | no |
| `13 05` | a factory notice; the library has no function for it that was found | not known to |
| `26 01`, type 1 | it asks for the phone's own certificate (`DAK/sakeccert0.der` in EFS). Android confirms, then sends the file, or a dummy without one | **yes; not answered here, on purpose**: it names the phone. The modem went on without it |
| `80 01` about `04 0e` | a refusal of a question on broadcast texts that we never asked | no |

It wrote both halves of its settings once, after 5 s, and read none: see the open questions.

On boot-hw78, 8 ran for its five minutes with the owner's SIM: `SIM state 03 01`, it wants its PIN; the tries, asked every 5 s, answered
`00 03 01 03`: the PIN has 3. The app opened its entry at 7 s and showed the tries. No PIN was typed in time, none sent. New there:

- `0b 0d`, a notice, once, at 46 s, 230 bytes: service mode, "big data info": a text of statistics that Samsung's library only logs and hands
  to a statistics app of Android's. It wants no answer and does not matter here. It may describe the network: its content is not logged.
- Files command 11 (hexadecimal) is "open a file by its name"; 22 bytes, since the name is short. Answered "not there", as the three before
  it, and the modem went on. Its name is not logged. Only if something were found missing would the names be worth a look.

On boot-hw79, 8 took the owner's PIN: one try, accepted (`80 01` = `05 01 03 00 80`), the SIM open 0.3 s later. Then `21 03 07` until the end: 4G,
limited service, not registered; the signal between -79 and -85 dBm. What 9 lacked, by the library: the attach's APN `0d 14` and the attach `0d 03`
go out before any registration, not after it as 9 did, which would have waited for ever. Now 9 sends these two first, once the network
heard is of the SIM's own country, and the connection, `0d 01` and `0d 04`, once at home. New messages: `08 07` the bands,
`0e 03` a command of the SIM's own program, `04 07`, `04 0c`, `06 05` texts and phone book ready.

The run ended by the watchdog, not by a fault: it counted waits of 1 ms, which last longer, so its 300 s outlasted the watchdog's 335.
It now goes by the clock; the times in the logs before this are too short by the same share, about a quarter.

## What others have: custom ROMs, open projects

**Custom ROMs** (LineageOS, TWRP) have the kernel's side in source, which is what step 2b follows. The rest, the boot words and all
the messages, is in two closed programs of Samsung's that they copy from the stock firmware: `cbd` and `libsec-ril.so`.

They were copied, read only, from the phone's own VENDOR partition, to read facts from: `/vendor/bin/cbd`,
`/vendor/lib64/libsec-ril.so` and `/vendor/etc/init/init.baseband.rc`. That partition holds no personal data. Never committed.

| Project | Licence | Fits this phone? |
| --- | --- | --- |
| libsamsung-ipc (Replicant, postmarketOS) | LGPL-2.1 in a mirror's COPYING, but GPL-3.0-or-later in the headers read: settle it before taking any code | Message groups and numbers yes, as a guide. No S9, S10 or S20 found. The mirror read has two devices of 2010; the original site and postmarketOS' pages did not answer |
| Jesvi (Galaxy S20) | MIT for the messages; `tools/cellular` | **The closest.** The S9's library and the S20's use the same family, "IPC 4.1"; so does the S10's (`IpcProtocol41…` in its library). Sizes differ between phones |
| Tony Garnock-Jones' S7 scripts | not read | The boot order and words. Texts are not shown to work there |

## SMS

Yes: texts have their own message group, 04, apart from data.

- Receiving (S20 code, MIT): the modem says `04 07`, ready, and is answered `04 07` once; a text comes as `04 02` with a plain PDU
  and is acknowledged with `04 06`, or the network sends it again. Jesvi's `sms-pdu.h` decodes it.
- **That path never carried a text on the S20:** its operator, Jio, only delivers over IMS. The code exists, unproven.
- Sending is `04 01`, execute. From `libsec-ril.so`, after the 7 bytes that start every message: kind of network (2 for GSM and
  what followed it), one byte that is not settled ("more to come" is assumed), domain, length, then the service centre and the PDU.
- That library also agrees with the S20's code on `04 02` (kind, type, 2 bytes, reference, length, PDU), on `04 06` and `04 07`.
- Needs: SIM and registration. No data connection, no APN, no IMS where the operator still delivers texts by the network's
  own signalling (2G, 3G, or "SMS over SGs" on LTE).

**Depends on the operator:** exactly that last point. The owner's operator is not known here. An operator that only does texts
over IMS makes them as large a job as on the S20: a data connection first, then a program that speaks SIP.

**First visible proof:** receiving one text can come before data, one step after registration. Tried as soon as the phone is
registered, it costs about a day, whatever the answer.

## iOS' side

CommCenter expects an Apple baseband: a `baseband` node in the device tree, the services AppleBaseband and AppleIPAppender in
the kernel, interfaces `pdp_ip0`, and a modem that speaks Apple's own protocol: Intel's (ARI) for the iPhone 11 we
present. None of it is documented. To answer it, a modem of that kind would have to be written in software: months, uncertain
(`s10-hardware-research.md` 2.2). So, first:

- **Data:** leave CommCenter aside. `en1` by `drivers/board/cell.c`: iOS treats it as a USB Ethernet adapter. No hook at all.
- **SMS:** hook, as Jesvi does: `sms_bridge.m` in `imagent` puts texts into Messages and takes out those to send. It is written for
  iOS 16.5 and its IMS program: to be adapted to 27.2 and to group 04. Before that, a text shown by a small tool is proof enough.

### iOS' own telephony: the SIM seen by iOS itself

The owner's choice since boot-hw81/82: iOS finds the SIM and behaves as on an iPhone; `en1` alone is not the goal. Three ways,
looked at in 24B119 (this phone's cache and CommCenter) and in ports that run it:

| Way | What the owner sees | What is missing | Risk | Estimate (a guess) |
| --- | --- | --- | --- | --- |
| A driver of ours inside CommCenter | everything, in the end | its radio modules are large undocumented C++ (`libCommCenterCommandDrivers`: ARI, `...MCommandDrivers`: QMI); no simulator among them; nobody found who did it | CommCenter only | weeks at least |
| A stand-in for its XPC service | bars, operator, "no SIM" | Scion's `telephonyd` answers some 384 methods with "no SIM", for 16.5; each screen's state would be made up by us: no Apple PIN sheet, no carrier bundle, no real `pdp_ip0` | SpringBoard waits on its answers | 1 to 2 weeks, cosmetic |
| **Apple's CommCenter, spoken to in QMI** | what an iPhone shows: SIM, PIN sheet, operator, bars, then data and texts | a translator from QMI to Samsung's messages, one service at a time | CommCenter may start over and over: heat; not the home screen, as far as the other ports saw | first proof written; then below |

The third is chosen. Two ports run it on iOS 27: guacamole (OnePlus 7 Pro) shows "No SIM" with a stable CommCenter, its kernel answering;
hakios-alioth27 (Redmi K40, the identity we present) has, by its notes, both SIMs, the operator's name in Settings and
registration, with a real Qualcomm modem. The identity's own modem is Intel's (ARI, less known): CommCenter picks the maker from the phone's
model, not from `baseband-chipset`, so our library shows it, and it alone, an iPhone 14 Pro's (`components/cellular/inject_commcenter.c`).

**First proof** (`s10_cell=1`, off by default; run in boot-hw86, "No Service"): `drivers/iokit/BoardBaseband.cpp` shows CommCenter a modem,
`s10_cp_qmi.h` answers it, and the SIM's state is the one the modem last gave: absent, wants its PIN (with the tries left), wants its PUK,
blocked, open. Modem off: no SIM. All else is answered "not supported": the SIM's files, the network, data, texts. The PIN typed in
iOS' own sheet was refused then without reaching the SIM. CommCenter's job has
`_LimitLoadToBootarg`, which iOS 27's launchd obeys: without `s10_cell` it is not loaded, and the kernel shows nothing. (launchd looks at the name only: leave the argument out, `s10_cell=0` is not enough.)

In the images: `CELL_JOBS=s10_cell` and `INJECT_MORE="/hakios/lib/libhakios-commcenter.dylib CommCenter"` in the environment of
`darwin/userland/root26-darwin.sh` (after `inj26.sh`), then the system image with those jobs (`mkimage26.py`): launchd takes its jobs from there.

**What boot-hw86 taught.** With a SIM open, iOS showed nothing new: D73AP asks to hear of the SIM's changes by bit 4 (extended status, QMI UIM
`2e`), our answer knew bit 1 only, so no change was ever told. Corrected. "Online to Shutdown" is CommCenter's own first state, said before its
first question to us. `02 54` is not the serial numbers but "this client is for subscription 1"; refused, CommCenter never asked `02 25`, the numbers.

**The IMEI** (`s10_cell=2` only; the owner agreed). The modem is asked for it once it is on (`s10_cp_imei.h`: IPC `0a 03`, a question), it is
checked, kept in memory, wiped with the modem's end, and never logged. If CommCenter asked too early it was told "not ready"; when the number
is known, that pipe is told that the modem started (QMI control `27`), and CommCenter begins afresh and asks again. One IMEI is given: the
first. Who else gets it, and who sends it: `OPEN_QUESTIONS-modem.md`.

**What boot-hw87 showed.** iOS went from no SIM to "SIM locked", showed its own PIN sheet, and took the SIM as ready once the app had opened it.

**The PIN from iOS' sheet** (`0b 26`, from boot-hw88's build on). It goes through the app's one door (`s10_cp_sim.h`): one send for each start of the phone, app and
iOS together, only while the SIM wants its PIN with 3 tries left. iOS waits 43 s for this answer, so it is held until the SIM says what became
of it (30 s at most): right, or wrong (`0C`), with the tries really left. Any other request gets "denied" (`52`) at once. In its code CommCenter
does not ask again after a failure. After a success it *does* keep the PIN, by the card's number (ICCID), and gives it by itself to a SIM that
is locked again; without the number it neither keeps nor gives it. So **the ICCID is not to be given to iOS** without the owner's yes to that.

**Registration and signal** (from the same build on), from what the modem said last (`s10_cp_service.h`): `03 45` (0 is the first SIM), notices `03 4e` and `03 51`,
answers `03 4d` and `03 4f`. The modem's states as iOS' service: 2, 32, 34 at home, and 6 abroad: service; 7 and 10 (emergency calls only)
and 4 and 9 (denied, marked as forbidden): **limited**, neither calls nor data; everything else: none. The network's code is given, its area and cell
are not. No bars on UMTS: the form of its Ec/N0 is not settled.

**Beside CommCenter, `s10_cp=9` and `10` only attach** (`s10_cell` set): no connection is asked for and `en1` is not used, so iOS gets no way out
beside its own. The attach is what registers on 4G, so it is needed to see "at home"; level 8 stays limited.

**Still "not supported", by what each holds back** (message numbers from `libCommCenterMCommandDrivers`):

| For | Questions |
| --- | --- |
| No SIM, SIM locked | none left known: `0b 2e`, `0b 2f`, `02 54`, `02 25` are answered |
| SIM ready | `0b 20`, `0b 21`, `0b 24`: the SIM's files |
| Operator's name | `03 44`; iOS may know the name from the network's code |
| Registration | `03 33`, `03 34`: the choice of network, never passed on; `03 24` is answered "not registered" (iOS did not ask it) |
| Data | `01 af`, `01 a2`, `01 20`, `2a 24`, `2a 25`, `2a 27`, `2a 38` |
| Texts | `05 4c`, then the rest of WMS |
| Not to be answered | `e2 b001`, `e2 b00c`: Apple's activation of the modem |

**Activation: iOS' own way to "service" and to data stops here.** Registering needs none (boot-hw88: CommCenter reached `kRegisteredHome` on LTE,
and stayed there until the modem was switched off). What follows does, read in CommCenter 24B119:

- the operator's name is not worked out while the baseband is "not activated" or not "service provisioned" (0x10157513c, the two "Operator name
  change aborted" lines), so the status has no name to show. That this is all "No Service" is made of was not seen on the phone;
- mobile data is "attached" only when the modem says so *and* the state is provisioned (0x101572e68). In boot-hw88 it stayed `kUnknown`.

The modem tells both in one message, the indication of `e2 b00c` (`bsp::ActivationRegister`, 0x24c07f2b8), after it took Apple's ticket (`e2 b00d`).
The Shannon has no such thing; an answer from the kernel would be a made-up activation. None is given: `b001`, `b00c` stay "not supported".
The SIM's own files (ICCID, IMSI) do not change this, so they are not given to iOS either.

**Next, in this order**, each from real values of the modem:

1. SIM files (ICCID, IMSI: given to iOS, never logged): "SIM ready", the carrier bundle and its APN. 3 to 5 days
2. The PIN from iOS' sheet: written, to be tested
3. Network: registration and bars (QMI NAS): written, to be tested; the operator's name if iOS does not find it
4. Data (QMI WDS) by `pdp_ip0`. 1 to 2 weeks
5. Texts (QMI WMS). 1 week, if the operator sends them without IMS

**`pdp_ip0` instead of `en1`: yes.** `if_functional_type()` calls an interface cellular when its type is `IFT_CELLULAR`; Scion's Galaxy S9 makes one on
iOS 27 (name `pdp_ip`, family `IFNET_FAMILY_CELLULAR`, raw IPv4, point to point) and packets went both ways. It has no Ethernet header, no ARP
and no DHCP, so it is a second way out of `cell.c` and not a flag on `en1`; its address comes from CommCenter (step 4). Without CommCenter
iOS would still say "no SIM". Not written.

## The quickest road

Working time of an agent and the owner's tests, if nothing blocks. These are guesses; the code of A to E exists.

| Step | What the owner sees | SIM | It transmits | Estimate |
| --- | --- | --- | --- | --- |
| A. `s10_cp=3`, the first start | log lines: runs, stops | no | should not, could | **done** |
| B. `cbd` and `libsec-ril.so` copied, read | nothing | no | no | **done** |
| C. `s10_cp=4`: the boot words; its message INIT_START | a log line | no | should not, could | **done** |
| D. `s10_cp=5`, `6`: settings given from RAM, files server, rings; INIT_END | its version, "no SIM" | no | **yes, from here on**: the S20's did by itself | written, to be tested. **Needs the owner's yes for `nv_data.bin`** |
| E. `s10_cp=7`: SIM and registration | the operator is found | **yes** | yes | written, to be tested |
| F. One text received | the text, in a small tool | yes | yes | 1 day if the operator delivers it this way; else later, over IMS |
| G. Data connection, `en1` | a page loads with Wi-Fi off | yes | yes | 1 to 2 weeks |
| H. Texts in Messages, sending | Messages works | yes | yes | 1 to 2 weeks |
| Later | bars, data switch, IPv6, calls | yes | yes | not estimated |

A SIM put in before E changes nothing. A SIM with its PIN turned off saves writing the PIN's entry.

Sizes of whole messages in this phone's `libsec-ril.so`, the 7 bytes at their start counted (its older path; with some modems it
sends JSON instead, and which of the two this one takes is not settled):

| Message | Bytes |
| --- | --- |
| `01 07` execute, radio power | 9: `02 02` on, `01 00` off |
| `0d 1d` set, mobile data on or off | 9 |
| `0d 03` set, attach | 10 |
| `0d 01` set, define a connection | 149 |
| `0d 04` set, activate | 248 |
| `0d 1b` set, data profile | 203 |
| `0d 25` set, list of profiles | 327 |
| `0d 09` notice, addresses | connection at 7, which are given at 8 (2 bytes), IPv4 address at 0xA, two DNS at 0xE and 0x12, MTU at 0x9F |

## The shortest path: PIN, data, texts

What is already written is marked so; "written" means compiled and tested against a modem played on the Mac, never run on the phone.
Each step's own test takes about a minute once the image is on. The hours are an agent's guesses, without the waits for tests.

| Step | One minute of test | Good sign | It sends | State, work left |
| --- | --- | --- | --- | --- |
| 1a. `s10_cp=7`, a SIM in | `kern.hakios.cp=7`, the log | `SIM lock, tries left last … 01 03 01 03`: 3 tries | registers, if there is no PIN | written |
| 1b. `s10_cp=8`, the PIN | `kern.hakios.cp=8`, the app SIM PIN: type, unlock | `PIN: sent, once`, then `SIM state` other than `03 01`, then `registration … 02` | registers | written |
| 2a. `s10_cp=9`, an address | `kern.hakios.cp=9`, the PIN; the APN comes by itself | `the attach asked for`, `registration … 21 03 02`, `the network gave an IPv4 address` | **attach, one connection** | written |
| 2b. Packets to iOS | the same run, Wi-Fi off, a page | the page; `net: en1 … link … up`, `DHCP … an offer` | **what iOS sends**, for 5 minutes at most | written |
| 2c. The modem stays on | `s10_cp=10` in place of 9, `kern.hakios.cp=0` to end it | still a page after 10 minutes | same | written, **without the phone's sleep**: refused with `syssleep=1` or `3` |
| 3a. A text received | `kern.hakios.cp_sms=1` in a run of 9 or 10, then send one to the phone | `text: … kept; the network is told`, a file in `/private/var/root/texts` | an acknowledgement | written, without a view; if the operator delivers it this way |
| 3b. A text sent | one to the owner's other phone | it arrives | **a text, one per order** | half a day after 3a |
| 3c. In Messages | a conversation | both ways | the owner's texts | 1 to 2 weeks, uncertain |

**The PIN** (`drivers/board/s10_cp_sim.h`, `userland/sim-pin`). The owner types it on the phone, in a small app of ours with its own keys.
The app makes one call, the sysctl `kern.hakios.cp_pin`, which can be written and not read; the kernel takes it from that app only. It is
never in the log, a file, a boot argument or on USB, and is wiped from the app, the kernel and the modem's ring once the modem has it. The kernel sends it
once for each start of the phone, and only if the SIM asks for its PIN and has said in the last 12 s that 3 tries or more are left. A
wrong PIN leaves 2, and then nothing here tries again: the owner's way back to 3 is a good PIN in another phone.
There is no code for PUK, a change of PIN or network locks. `kern.hakios.cp_sim` tells the app the state and the tries.

**Data** (`drivers/board/s10_cp_data.h`). The attach once, on a network of the SIM's own country; the connection once, when registered at
home for data (state 2), never abroad (6): roaming can cost money.
IPv4 only; an operator that gives IPv6 only answers without one, and that is seen in 2a. Packets (`drivers/board/s10_cp_net.h`)
go up as they are on channel 10's ring, and come down through the packet engine, version 1, as this phone's own kernel reads it.
`drivers/board/cell.c` now takes a way out other than the Qualcomm one, and does not log the addresses on this phone. The first run with
data is also the first with packets: there is no level that asks for an address only.

**The APN, by itself** (`drivers/board/s10_cp_card.h`, `userland/cellular`). Once the SIM is open, the kernel asks it for its operator's code, how the
card's number begins and its two groups, and gives them to root alone, by `kern.hakios.cp_card`, which no listing shows. The daemon
`cellular` looks for them among the names in iOS' own `Carrier Bundles`, takes the entry for internet (user, password, PAP or CHAP too)
and writes `kern.hakios.cp_apn`. The closest name wins; if the settings still leave more than one APN, or the SIM did not say what is
needed, it says so and gives none. One written by hand before stays. On iOS 27.2's own folder, with a made-up card for each of its 1,916
names: 1,838 give an APN, 66 have none for internet, 6 are IPv6 alone, 6 leave more than one. The log says only that an APN was found.

**Texts** (`drivers/board/s10_cp_text.h`, the same daemon). A text acknowledged and not kept is lost, so nothing is acknowledged before it is
kept: the kernel holds up to 8; the daemon writes each to a file that only root reads, down to the flash, then tells the kernel, which tells
the network. Off until the owner writes `kern.hakios.cp_sms=1`: until then the modem is not told that we take texts. The file is the kind, one byte,
then the centre and the PDU. A text's bytes never go to the log. From this phone's library: `04 07` answered once; `04 02` brings kind of
network (2) at 7, reference at 0xB, length at 0xC, then the service centre and the PDU at 0xD; the good report is `04 06`, execute, 12 bytes: 2,
0, 0, the reference, 0. A small view of ours is much sooner than Messages, which needs a hook in `imagent` made for iOS 27.2.

**From the owner:**

- The operator only if the log says that no APN could be chosen.
- Is the SIM's PIN on? How many tries has it, as far as they know? Is the SIM a card, not an eSIM?
- Does another phone with this SIM receive texts with 4G calls (VoLTE) turned off? If yes, the operator does not need IMS for them.
- A yes for each: 7, 8 (one try), 9 (attach and a connection), 3a, and each text sent.

**What depends on the operator:** texts by the network's older signalling (step 3a) or only over IMS, which is weeks of work (a second
connection and a program that speaks SIP); IPv4; whether it allows a second connection on the attach's APN, as the S20's did.

Changing the operator's settings, the bands, network locks, IMEI or NV is no part of this, nor are emergency calls.

## Step 3: from INIT_START to an internet connection

| Part | What it is | From Jesvi | Assumed work |
| --- | --- | --- | --- |
| Transport | Rings in 5 MB at + 0xB200000: description at + 0x800, its channels in the device tree, buffers from + 0x10000; interrupts by the mailbox (SPI 0x29) | The method and the frame format (SIPC5, MIT). **Not** its data receive path: to be compared: LOS builds the S10 with `CONFIG_CP_PKTPROC`, a packet engine like the S20's, in the spare memory (0xD0000000) | 1 to 2 weeks |
| Modem's files | Channel 245: it reads and writes its NV. The requests and answers of the S10's library are the S20's; at most 0x80000 bytes in one | `live-modem.c`'s server, `cell-provision.c`'s read of `nv_data.bin` out of EFS (MIT): EFS read only, copy in RAM | 2 to 4 days |
| SIM | Channel 235, group 05: the modem reports the SIM itself; PIN entry is needed if the SIM has one (Jesvi has none) | Message formats | 2 to 4 days |
| Registration | Groups 01 and 08: radio on, network, signal | `01 07` execute, `02 02` on, `01` off; notices `08 05` | 3 to 5 days |
| Data | Group 0d: attach profile `0d 14`, attach `0d 03`, define `0d 01`, activate `0d 04`; answer `0d 09`: address, DNS, MTU | The order, and connection number 2, number 1 being the attach. The sizes in this phone's library are the S20's (330, 142, 241 bytes after the first 7) | 1 to 2 weeks |
| Interface | Packets to and from iOS | `drivers/board/cell.c` (`en1`, answers DHCP itself), IPv4 only: written; or Jesvi's tunnel plus `configd` keys, which carries IPv6 | 3 to 5 days |
| iOS' side | Bars, data switch, APN | Its hooks in SpringBoard, Settings and CommCenter (MIT); a file for the APN | 1 week |

Those are a careful first count of the parts; the table above orders them for the quickest proof. No estimate is worth much before
INIT_START has been seen.

Licences: Jesvi's `tools/cellular` is MIT except `s5123-phy-evt1.h`, `s5123-live-link.h`, `live-pcie.c` and `phy-plan.py`
(GPL-2.0), which are about PCIe and useless here. Its `ims-call.h`, `ims-media.h` and several scripts name no licence: ask before
taking them. Its kernel files are under Apple's APSL.

## Where the code should live

The transport and the files server in the kernel (`drivers/board/s10_cp*.c`): they need the memory, the interrupt and the sleep
notice. SIM, registration and data in a daemon on `/dev/hakios-cp`, which can be restarted without the phone.

## Open questions

More in [OPEN_QUESTIONS-modem.md](OPEN_QUESTIONS-modem.md).

- Does the modem keep the phone from sleeping, and what does it draw? It asks for memory and bus speeds through words 5 to 7;
  HakiOS does not answer them.
- A crash of the modem: Samsung restarts it from step 2a. The interrupt that announces one is not found yet (SPI 0x177 in
  the device tree is CP2AP_WAKEUP, the modem waking the processor).
- Which band and power limits the owner's carrier needs are in the modem's own settings. Nothing here changes them.
