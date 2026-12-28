# Open questions: the Galaxy S10's modem

For `drivers/board/s10_cp*`. The way and what is known: [s10-modem-plan.md](s10-modem-plan.md). LOS, S20: the sources named there.

- **Does it transmit after INIT_END, by itself?** The S20's does, LTE included. Assumed so here. No message has been found that the S20 took
  to keep it off: `01 07`, radio power, was refused there. In this phone's library that message is of another type (1, execute).
- **The packet memory.** That the modem's 0x50000000 is our 0xD0000000 is assumed from equal sizes; `s10_cp=4` relies on it first.
- **What it asks for besides settings.** The S20's opened `FLL.bin`, which lies in EFS. This one opened three files and asked to delete
  one; the log does not say their names. We answer "not there", and to the deletion "not possible".
- **Its question `26 01`**, for the phone's own certificate, is left without an answer. What the modem does without: not known; it came on and heard a network.
- **The refusal `80 01`** of a question `04 0e` that nobody asked, on boot-hw77: not explained.
- **Settings that it writes are lost** when it is switched off: they stay in memory, and nothing in EFS changes. On boot-hw77 it wrote
  106,630 bytes at 0x80000 and 76,044 at 0, once, some 5 s after it was on. This phone's library knows two parts at just these places, each with a header: a
  count of writes, a count of items, a size. Its boot program sends two, "CAL" (calibration) and "REG" (registration); which is at which
  place is not settled. So it looks like both parts saved whole, as Android would put them in `nv_data.bin`. Lost, it starts again from the owner's file, as it
  did on that run. What the writes change is not known: the log now says how many bytes differ. Not known to be harmless over many
  starts: if it keeps a network's security counters there and not on the SIM, the first registration of a start could be refused once.
- **Speeds.** It asks for processor, memory and bus speeds (words 5 to 7). We tell it that there are none to choose from and answer
  nothing. Whether LTE keeps up with the memory's speed as it is: not known.
- **Mode 2** of the security request, which `cbd` makes first, is left out. EL3 took the firmware without it. Only EL3's code would say
  what it does, or that it writes nothing that lasts. The modem's boot code does not need it; its main program is not known to.
- **The word at 4 of the shared memory** read 0x2002 on boot-hw72. Neither we, nor Samsung's kernel, nor the
  modem's boot code write it before INIT_START. Probably left in RAM; nobody reads it then.
- **JSON.** This phone's library can send some commands as JSON, if the modem lists them (`IpcTxCfgGetSupportJsonCmdList`). Whether this
  one does: not known. The three questions of `s10_cp=7` are in the older form.
- **SIM status.** The S20 refused the question `05 01`, and told the state by itself. This phone's library has the same question.
- **The codes**, from the library. SIM state: `00` or `82` ready; `83` ready too, told once, when the library starts its texts and phone book; `80` no card, `03 01` wants its PIN, `03 02` its PUK, `03 05` blocked.
  Registration: 2 at home, 3 searching, 4 or 9 refused, 6 abroad, 1 or 8 not registered and not searching, 7 (and 10) limited service: a
  cell is heard, the phone is not registered on it. Kind of network: `21` is 4G. Domain: `01` calls and data together, `02` calls, `03` data.
- **Why it stayed at state 7** on boot-hw79, for four minutes, the SIM open and the signal good. Nothing said a refusal in the form that the library reads as
  one. The likely reason is that nobody gave it an APN for the attach nor asked for the attach, which the library does at once, without
  waiting for a registration; `s10_cp=9` now does. Not proven. Else: the cell is of another operator, or a setting below.
- **Settings that Android may send and we do not.** The networks allowed (`08 0a`) and the automatic choice (`08 02`) come from Android's own settings, which are not
  in the library: it reads the first and sets it only if it differs. "Data allowed" is skipped by the library on a phone with one SIM. `0d 1d`,
  data on or off, goes only to AT&T and Japan. `s10_cp=9` reads `08 0a`, `08 02` and `08 08` once and logs one byte of each; nothing is set. In `08 0a`: 1 is 2G, 2 is 3G, 8 is 4G, added up.
- **The SIM's own program** (`0e 03`, type 1): a command of the card's that wants an answer, its "terminal response". Android's own program gives it; the library only
  does for a list of events (command `05`). Not answered here; the log now names the command by its number. Whether anything waits for it: not known.
- **The tries left**: settled on boot-hw78. `05 08`, asked with 1 and 3, is answered `00 03 01 03`: the PIN, 3 tries.
- **The SIM's groups and code length** are read from its files (`05 05`, as the library does): never run. If the modem refuses, and iOS' settings
  have several carriers for the operator's code, no APN is chosen, and the log says so.
- **How iOS itself matches a carrier's name** is not documented: that "GID1-…", "GID2-…" and "ID-…" are beginnings, and that the closest name wins, is
  deduced from the names. A wrong match would only give a wrong APN, which the network refuses.
- **The kind of password** is missing from all but one of iOS' entries: PAP is taken, the default Apple documents for configuration profiles.
- **The attach** uses the internet APN; a few carriers have another one for it (`AttachAPN`), not used.
- **What `04 07` changes** in the modem, once answered, is not known. How long the network waits for `04 06` neither: the daemon looks every 2 s.
- **After a wrong PIN** the modem may answer with the state or with a refusal, `80 01`: not known. The tries are asked again, not deduced.
- **The app's one call.** That iOS lets a sideloaded app write a sysctl of ours is assumed from others open to everyone. If not, the app says error 1 and no try is used.
- **A picture of the PIN's keys.** The app stops while iOS says that the screen is recorded. The kernel's own touch and screen traces are
  not seen by it: they must be off when the PIN is typed.
- **Connection notices.** `0d 10` as the connection's state is taken from the order of the library's functions, not read directly.
- **The packet engine.** Version 1, read in the S10's own kernel; never run here. Which ring the packets up take: Samsung's kernel uses channel 11's
  for most and 10's for urgent ones; the S20's modem sent only those of the latter, so all go there.
- **A connection's channel** for packets: 9 + its number, 11 for ours, as on the S20. If the log counts packets "dropped", look there first.
- **The modem and the phone's sleep.** Not tried. `s10_cp=10` is refused where iOS may sleep by itself; before that is lifted, the sleep's code has to
  ask whether the modem is on, and what the modem does while the memory sleeps has to be known.
- **A connection that the network ends** is not asked for again before the next start of the phone.
- **A restart of the phone with the modem on** (`s10_cp=10`): not tried. `kern.hakios.cp=0` first.
- **CommCenter.** `com.apple.CommCenter.plist` is loaded only with a `baseband` node in the device tree, `CommCenter-noncellular` only without
  one (`_LimitLoadToDeviceTree`, `_LimitLoadFromDeviceTree`). With `s10_cell=1` it runs with ours
  (`s10-modem-plan.md`, "iOS' own telephony"). Not known until it has run:
  - whether it stays up, and what it draws; each start of it is a few lines `s10_cell:` in the log;
  - whether iOS says "SIM locked" or "ready" while the SIM's files are refused: it may want the ICCID first;
  - `baseband-chipset` = `mav20` is **not** enough (boot-hw85: CommCenter up, no QMI pipe opened, "Searching"). The modem's maker comes from
    the model alone: `__TelephonyRadiosDetermineRadio` (0x1a8cc1bb0) turns `HWModelStr` into a product and a radio, N104AP into Intel's, and
    AppleBasebandManager loads the library of that maker (0x257748fb0): `libBasebandManagerICE`, which speaks ARI. Our library now
    has that table asked for D73AP, in CommCenter only: it speaks QMI (boot-hw86). Not known: what else D73's radio changes in it (bands, two
    SIMs, eSIM), whether abm-helper and WirelessRadioManagerd, still told N104AP, mind, and what took 14 s of processor in boot-hw85;
  - what it logs: masked by `components/cellular/log_mask.h`, 1500 lines at its start without the chattiest parts, then two a second;
  - whether a pipe told "the modem started" (QMI control `27`, for the IMEI) is taken as well as its code says: every client gets a new number
    and asks again. Once for each start of the modem, never run;
  - which value names a subscription in `09 44`, `05 4c`: not read; they stay refused. In `03 45` 0 is the first SIM;
  - an operator's name and mobile data by iOS' own way both wait for the modem's activation by Apple (`s10-modem-plan.md`, "Activation"): not made up;
  - the SIM's files (`0b 20`, `21`, `24`): refused. The ICCID would let CommCenter keep the PIN and give it again by itself (read in its code); the
    IMSI names the owner. Both are the owner's to decide; the harmless ones (service table, operator's name, groups) are not written;
  - the PUK's tries: the modem was not asked, iOS is told 0;
  - whether the signal's first byte is the RSSI on 4G too: taken so, as its library does;
  - what it asks Apple's servers. Read in its code: a certificate of the device, with its identifiers, by way of mobileactivationd, before a
    baseband ticket and before it registers for pushes: our library answers "none" and nothing is sent. Not followed to the end: eSIM and
    carrier assets (MobileAsset), pushes through apsd;
  - the application's identifier in the card status is the standard's prefix, not this SIM's.
- **Who gets the IMEI once CommCenter has it** (`s10_cell=2`). It writes it to its own file on the phone (`/cc/prefs-nb/imeis`), Settings shows
  it, and MobileGestalt gives it to those iOS allows. mobileactivationd puts it, with the UDID, in a report to Apple
  (`tbsc.apple.com/ingest/register`, "in-field collection") that it sends **by itself**, as a background activity of iOS'
  own; nothing of ours starts, changes or stops it. Not known: when, and whether its conditions are met here. By their strings, akd,
  findmydeviced, ind, itunesstored and identityservicesd name it in requests too; not followed: whether any goes without an account or a SIM.
  Also not followed: CommCenter's push registration, plans and entitlements, which hold the IMEI.
- **A second IMEI.** The S10 with two SIM slots has one; the library has a mark for it (value 7) but how it is asked for is not known. Not given.
- **The IMEI with the modem off** is not known: it is in EFS only, in the modem's own encoding. Not decoded.
- **After it is off**, the settings copied to 0xF5600000 stay in RAM until the phone restarts: that memory is not written again,
  since EL3 may keep it shut after a start.
