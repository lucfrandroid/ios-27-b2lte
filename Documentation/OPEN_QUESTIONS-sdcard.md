# Open questions: the Galaxy S10's SD card (`s10_sd=`)

`s10_sd=1` (`drivers/board/s10_sd.c`, `s10_sd_core.h`) looks at the card and reads its first sectors by the processor. Not
run on the phone yet. There is no block device and nothing that writes.

- **How the bootloader leaves the slot.** On the S20 it leaves the card on and clocked. Here the device tree does not say
  that LDO2 and LDO15 are on at boot. The log's `found:` lines say it. Afterwards both are switched off, as Samsung's
  driver leaves an unused slot, and not put back as found.
- **2.8 V, not the S20's 2.95 V:** both of this phone's rails have that one value in `exynos9820-beyond1lte_eur_open_26.dts`.
- **The controller's source clock.** PLL_MMC at 800 MHz, or CMU_CMU's, or the 26 MHz oscillator: the dividers are safe for
  all of them (808 MHz is the table's highest), so that the last one is only slow. The log says the speed measured.
- **Whether the controller's registers can be read** from our exception level: Samsung's kernel does it without asking the
  secure world, but a refusal would be a panic, at the line after `found: LDO2 …`.
- **Next, `s10_sd=2`:** Samsung's descriptors for the controller's DMA are 64 bits wide and the block goes through its FMP
  (inline encryption), whose set-up by the secure world is not known here. By the processor the S20 reads 16 MB/s.
- A GPT is named, not looked into. A card put in after the start is seen only by `sysctl kern.hakios.sd=1`.
