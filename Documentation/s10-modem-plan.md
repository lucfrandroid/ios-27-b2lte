# The Galaxy S10's modem: the way to mobile data

Desk work. Only `s10_cp=1` (below, step 1) is written, and it has not run on the phone. Nothing here has started the modem.

Sources: **LOS** LineageOS android_kernel_samsung_exynos9820, `drivers/misc/modem_v1`, `mcu_ipc`, `cal-if` (GPL-2.0: facts
only, no code); **DT** the phone's own device tree; **LOG** the phone's own kernel log under Samsung's kernel; **S20** Jesvi's
`docs/devices/x1slte/cellular/` and `tools/cellular/` (a Galaxy S20: same Samsung messages, but a modem on PCIe).
"Assumed" marks what no source says.

## Rules at every step

- EFS, SEC_EFS, CPEFS and RADIO are never written. The modem writes its own settings while it runs (S20: 154 KB within
  minutes): those requests are answered from a copy in RAM, dropped at power off.
- Only this phone's own calibration. No command that sets NV or the IMEI.
- IMEI, IMSI, ICCID, phone numbers, addresses, operator and cell numbers are masked before they reach a log. The S20's logs
  show where they are: SIM notices (group 05), network notices (08), identity (0a 02, 0a 03).

## Starting the modem can make it transmit

This is the decision to take before step 2b.

- **S20, seen on the phone:** "The CP powers RF and camps on LTE by itself after PWR_UP (stock NV behaviour)"
  (`download-plan.md`, 13 November). Nobody had sent it a power-on command. It had its settings (NV) and had finished the start-up
  dialogue with the processor (INIT_END).
- **S10:** nobody has looked. The modem's cores run as soon as `AP2CP_CFG` (0x15020000) is 1. Its first message,
  INIT_START, comes before the dialogue is finished, so a run that stops at INIT_START should be silent. **That is assumed,
  from the order of the messages; it is not proven.**

So the code must stop before `AP2CP_CFG`. To go past it, one of these: the owner accepts a possible short transmission with
the phone's own calibration, as when the phone runs Android; or the phone is in a shielded box. A missing SIM does not
silence a modem: without one it may still camp for emergency calls.

## Step 1: `s10_cp=1`, read only (written)

| Read | What it tells |
| --- | --- |
| PMU 0x15860000 + 0x3000, 0x3004, 0x3024 | is the modem powered. 0x3014 is left out: only EL3 may read it (LOS `pmucal_cp.c`) |
| Mailbox 0x15920000, shared words 0 to 9 | has it already said something |
| Kernel, low memory, storage page, RAM log, screen, payload against 0xF0000000 + 0xB900000 | is its memory free |
| RADIO's first 512 bytes, then each section | names, sizes, CRC |
| Its memory, last | is the firmware S-Boot copied there still whole: if so, nothing of ours writes there |

By the addresses we know, its memory is free: the loader for the S10 takes its payload at 0x8E000000 (`firmware.sh`) and not at
the loader's default, which is 0xF0000000. **A loader built without `firmware.sh`'s flags would overwrite the modem's
memory.** The RAM log starts at 0xFD910000, after the modem's log (0xFB900000 + 0x2000000).

## Step 2a: `s10_cp=2`, load and check, no start (not written)

1. Refuse unless step 1's checks pass in the same boot: modem off, table good, every CRC good.
2. Copy BOOT, MAIN and VSS to 0xF0000000 + (their address - BOOT's address), as Samsung's `cbd` does; read back, CRC.
3. SMC 0x82001011 (0): the crypto block's clock on. SMC 0x82000700 (mode 0 | 0xF0000000, BOOT's size, MAIN's size); while it
   answers 0x100, SMC 0x82000700 (8, 0, 0), 4096 times at most. SMC 0x82001011 (1).
4. Log the answer. Stop. `AP2CP_CFG` and the PMU are not written.

Known doubts: whether the hypervisor lets these calls through; whether EL3 then closes the memory to us (the log must be
out before the call, and nothing of the kernel may read there afterwards); whether a second call in one boot needs the
"again" mode (2) first, as Samsung does after a crash.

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

- Does S-Boot leave the whole firmware in the modem's memory? Samsung's kernel found its table there (LOG: boot offset 0x420,
  memory map good). Step 1 says it.
- Does the modem keep the phone from sleeping, and what does it draw? It asks for memory and bus speeds through words 5 to 7;
  HakiOS does not answer them.
- A crash of the modem: Samsung restarts it from step 2a. The interrupt that announces one is not found yet (SPI 0x177 in
  the device tree is CP2AP_WAKEUP, the modem waking the processor).
- Which band and power limits the owner's carrier needs are in the modem's own settings. Nothing here changes them.
