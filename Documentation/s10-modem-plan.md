# The Galaxy S10's modem: the way to mobile data

Step 1 (`s10_cp=1`, read only) has run on the phone (boot-hw61). Step 2a (`s10_cp=2`, the firmware copied into the modem's
memory) is written and has **not** run. Nothing here has started the modem, and no code here can.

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

A decision to take before step 2b. Nothing starts without it.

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
  wanted every part inside the window, and one (ZMC) may well be outside. Changed; to be seen at the next `kern.hakios.cp=1`.
- **Whether the memory can be written.** Reading is not writing: step 2a says it.

**A loader built without `firmware.sh`'s flags puts its payload at 0xF0000000, in the modem's memory.**

## Step 2a: `s10_cp=2`, the firmware in place (written, not run)

`sysctl kern.hakios.cp=2`, on demand and never at the start:

1. It repeats step 1's checks and refuses unless the modem is off, its memory is apart from ours, and MAIN and VSS have
   their CRC in RADIO.
2. It refuses if the two destinations change within 2 s (something would be using them), then writes one word in each and reads it back.
3. It copies MAIN and VSS to their places and checks the CRC of what is there.

It leaves BOOT and the table where S-Boot put them: the places do not meet. NV is not filled in. A restart undoes all of it.

Can that memory be written safely? As far as can be told from here, yes. Samsung's own kernel lets `cbd` write it from the
same privilege level before the secure call, the modem is off, and it is reserved in UEFI. What is left is that EL3 may refuse a
write until asked (mode 2 of SMC 0x82000700, which Samsung uses before a second load). Then the phone restarts, or the word does
not stay and the step refuses. Neither touches the storage.

Kept for later, because they belong with the secure call: BOOT to 0 and the table to 0x8000 (**assumed**: from its address), NV to
0x5600000, then SMC 0x82001011 (0), SMC 0x82000700 (0 | 0xF0000000, BOOT's size, MAIN's size), while it answers 0x100
SMC 0x82000700 (8, 0, 0), 4096 times at most, and SMC 0x82001011 (1). That call does not start the modem, by Samsung's driver.
Doubts: whether the hypervisor lets it through, and whether EL3 then closes the memory to us.

## Step 2b: the start (not written; needs the decision above)

1. Clear the shared words; word 2 = our state (phone active, board revision, SIM slots).
2. Memory + 0xB200000: the word "BOOT" (0x424F4F54), access 1. `AP2CP_CFG` = 1, read back.
3. Wait at most 2 s for a boot state other than 0 in word 3, then at most 15 s for INIT_START (0xC1) in word 1.
4. Do **not** answer PIF_INIT_DONE nor INIT_END. Stop: interrupt 1 (wake), 10 ms, PMU + 0x3020 bit 16, + 0x3000 bit 0 to
   0, wait for + 0x3004 bit 0 to be 0. A modem that does not go off is said in the log, and the phone is restarted.

Between 2 and 3 Samsung's `cbd` also talks on the boot channel (215). Which messages the S10's needs is **not known**: the
S9's and the S20's differ. It is the most likely place to be stuck.

## Step 3: from INIT_START to an internet connection

| Part | What it is | From Jesvi | Assumed work |
| --- | --- | --- | --- |
| Transport | Rings in 5 MB at + 0xB200000: description at + 0x800, its channels in the device tree, buffers from + 0x10000; interrupts by the mailbox (SPI 0x29) | The method and the frame format (SIPC5, MIT). **Not** its data receive path: the S20 has a packet engine in its own memory, the S10 receives in ring 0 (1024 descriptors of 8 bytes) | 1 to 2 weeks |
| Modem's files | Channel 245: it reads and writes its NV | `live-modem.c`'s server, `cell-provision.c`'s read of `nv_data.bin` out of EFS (MIT): EFS read only, copy in RAM | 2 to 4 days |
| SIM | Channel 235, group 05: the modem reports the SIM itself; PIN entry is needed if the SIM has one (Jesvi has none) | Message formats | 2 to 4 days |
| Registration | Groups 01 and 08: radio on, network, signal | `01 07` execute, `02 02` on, `01` off; notices `08 05` | 3 to 5 days |
| Data | Group 0d: attach profile `0d 14`, attach `0d 03`, define `0d 01`, activate `0d 04`; answer `0d 09`: address, DNS, MTU | The order, and connection number 2, number 1 being the attach. **Sizes change with the firmware** (S20: 330, 142, 241 bytes): take the S10's from its own `libsec-ril.so` | 1 to 2 weeks |
| Interface | Packets to and from iOS | `drivers/board/cell.c` (`en1`, answers DHCP itself), IPv4 only; or Jesvi's tunnel plus `configd` keys, which carries IPv6 | 3 to 5 days |
| iOS' side | Bars, data switch, APN | Its hooks in SpringBoard, Settings and CommCenter (MIT); a file for the APN | 1 week |

About **5 to 8 weeks** after step 2b works, if nothing blocks. SMS and calls come after and are not in this count. No
estimate is worth much before INIT_START has been seen.

Licences: Jesvi's `tools/cellular` is MIT except `s5123-phy-evt1.h`, `s5123-live-link.h`, `live-pcie.c` and `phy-plan.py`
(GPL-2.0), which are about PCIe and useless here. Its `ims-call.h`, `ims-media.h` and several scripts name no licence: ask before
taking them. Its kernel files are under Apple's APSL.

## Where the code should live

The transport and the files server in the kernel (`drivers/board/s10_cp*.c`): they need the memory, the interrupt and the sleep
notice. SIM, registration and data in a daemon on `/dev/hakios-cp`, which can be restarted without the phone.

## Open questions

- Does the modem keep the phone from sleeping, and what does it draw? It asks for memory and bus speeds through words 5 to 7;
  HakiOS does not answer them.
- A crash of the modem: Samsung restarts it from step 2a. The interrupt that announces one is not found yet (SPI 0x177 in
  the device tree is CP2AP_WAKEUP, the modem waking the processor).
- Which band and power limits the owner's carrier needs are in the modem's own settings. Nothing here changes them.
