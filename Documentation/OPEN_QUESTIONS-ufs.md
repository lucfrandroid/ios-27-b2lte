# Open questions: the Galaxy S10's storage by our own driver (`ufs_native=`)

The plan and the sources' short names: [s10-ufs-plan.md](s10-ufs-plan.md). None of this has run on the phone in this kernel.

- **The last 16 bytes of the page list's length.** Samsung's driver adds 16 to it on this very chip (LOS `ufshcd.c`,
  `CONFIG_SOC_EXYNOS9820`). OLD and FW do not and read well. Why Samsung does is not known. We do as OLD.
- **The request's type.** Samsung's driver writes 1 (UFS storage), OLD and FW write 0. Both work.
- **The loader's way to take the controller back** writes 0 to UTRLCLR to clear a request that does not end (`hc_take_back()`). By
  LOS this chip wants a 1 for each slot, so that write probably clears nothing. The list is stopped right after, which by
  the standard drops what is in it; not tried here. It matters only after a kernel that hung with a read in flight.
- **Where the firmware's own command lies.** It is read before each exchange, to be sure that it is a read. That its memory is outside the
  kernel's is checked; that UEFI keeps it there is by its code.
- **UEFI for the first 24 s** still takes its interrupts on processor 0. By its code nothing there uses the storage by itself while the kernel's
  list is in. Not measured.
- **Unit 0.** The firmware names no unit number. The first one it lists is taken for LUN 0, and is believed only if its table's header
  reads the same both ways.
- **Speed.** Not known. One request of at most 64 KB at a time, as the loader's driver; the gain may lie only in several at once. That all
  32 slots work with the firmware's settings has never been tried.
- **Encryption (FMP).** What the block at 0x13D70000 is set to is not known. OLD read both partition tables with their sums right and
  ran a file system with it untouched.
- **Error recovery.** A request that does not end is not recovered: that needs a reset of the link, which nothing here does.
- **Sleep.** The controller's and the flash's own sleep (hibernation, clock gating) is Samsung's driver's; the firmware uses none, nor do we.
  What the two draw meanwhile is not measured.
- **Processor 0.** Whether PSCI on this phone takes CPU_OFF from the first core, and CPU_ON for it later, is not known. Nor how much
  power its loop costs today, nor what an eighth core brings.
- **A hung phone without the loader.** The SoC's watchdogs are not driven by this port.
