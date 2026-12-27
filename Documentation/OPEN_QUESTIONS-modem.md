# Open questions: the Galaxy S10's modem

For `drivers/board/s10_cp*`. The way and what is known: [s10-modem-plan.md](s10-modem-plan.md). LOS, S20: the sources named there.

- **Does it transmit after INIT_END, by itself?** The S20's does, LTE included. Assumed so here. No message has been found that the S20 took
  to keep it off: `01 07`, radio power, was refused there. In this phone's library that message is of another type (1, execute).
- **The packet memory.** That the modem's 0x50000000 is our 0xD0000000 is assumed from equal sizes; `s10_cp=4` relies on it first.
- **What it asks for besides settings.** The S20's opened `FLL.bin`, which lies in EFS. We answer "not there".
- **Settings that it writes are lost** when it is switched off: they stay in memory. The S20's wrote 154 KB within minutes. Whether
  starting it each time from the same file harms anything is not known; nothing in EFS changes.
- **Speeds.** It asks for processor, memory and bus speeds (words 5 to 7). We tell it that there are none to choose from and answer
  nothing. Whether LTE keeps up with the memory's speed as it is: not known.
- **Why the modem does not read the first boot word** (boot-hw72). Its code sets its state, then never moves the ring's tail.
  Two differences from Samsung's order are left: power and mode 2 before the sections are written. See step 2c of the plan.
- **Mode 2** of the security request, which `cbd` makes first, is left out. EL3 took the firmware without it. Only EL3's code would say
  what it does, or that it writes nothing that lasts.
- **The word at 4 of the shared memory** read 0x2002 on boot-hw72. Neither we nor Samsung's kernel write it before INIT_START. Whether the
  modem did, or S-Boot left it: the next `s10_cp=4` says.
- **JSON.** This phone's library can send some commands as JSON, if the modem lists them (`IpcTxCfgGetSupportJsonCmdList`). Whether this
  one does: not known. The three questions of `s10_cp=7` are in the older form.
- **SIM status.** The S20 refused the question `05 01`, and told the state by itself. This phone's library has the same question.
- **The codes** of SIM state and registration are shown as numbers. What each means has not been taken from the library yet.
- **The packet engine.** The S10's kernel has version 1 (8192 descriptors of 24 bytes); the S20's receive code is for version 2.
- **CommCenter.** `com.apple.CommCenter.plist` is loaded only with a `baseband` node in the device tree, `CommCenter-noncellular` only without
  one (`_LimitLoadToDeviceTree`, `_LimitLoadFromDeviceTree`). What it then does without Apple's baseband driver has not been looked at.
- **After it is off**, the settings copied to 0xF5600000 stay in RAM until the phone restarts: that memory is not written again,
  since EL3 may keep it shut after a start.
