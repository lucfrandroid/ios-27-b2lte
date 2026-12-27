/*
 * The Exynos 9820's power-management registers around a core's CPU_OFF and CPU_ON, as Samsung's kernel writes them
 * (drivers/soc/samsung/cal-if/exynos9820/flexpmu_cal_cpu_exynos9820.h: core00_off .. core21_on and _status; the hint
 * beside them, pmucal_powermode.c and flexpmu_cal_powermode_exynos9820.h). Without them the firmware's power manager is
 * not told that a core goes, and one that has gone may stay powered. Every core's are the same, at its own bits.
 *
 * The including file gives s10_sleep_rd(address) and s10_sleep_wr(address, value): workbench/s10_sleep_test.c plays them.
 * Each function is for the core it is about, one core at a time (the registers of the second block are shared).
 */
#ifndef HAKIOS_S10_SLEEP_H
#define HAKIOS_S10_SLEEP_H

#include <stdbool.h>
#include <stdint.h>

#define S10_PMU         0x15860000u
#define S10_PMU_SIZE    0x2000u
#define S10_INTR        0x15870000u     /* the interrupts between the cores and the power manager */
#define S10_INTR_SIZE   0x1000u

#define S10_CPU_INFORM(n)       (S10_PMU + 0x0860 + 4 * (n))
#define S10_CPU_INFORM_C2       1u      /* the core alone goes, not its cluster */
#define S10_GRP1_PEND           (S10_INTR + 0x0108)
#define S10_GRP1_CLEAR          (S10_INTR + 0x010c)
#define S10_GRP2_ENABLE         (S10_INTR + 0x0200)
#define S10_GRP2_PEND           (S10_INTR + 0x0208)
#define S10_GRP2_CLEAR          (S10_INTR + 0x020c)
#define S10_CORE_STATUS(n)      (S10_PMU + s10_core_at[n])              /* bit 0: powered */
#define S10_CORE_INT_EN(n)      (S10_PMU + s10_core_at[n] + 0x40)

#define S10_CORES       8
static const uint16_t s10_core_at[S10_CORES] = { 0x1004, 0x1084, 0x1104, 0x1184, 0x1304, 0x1384, 0x1504, 0x1584 };

/* Samsung's number of the core the firmware's PSCI knows by this one (the four A55, the two A75, the two M4); -1: none */
static inline int
s10_core_of(uint32_t psci_id)
{
	return psci_id < 6 ? (int)psci_id : psci_id == 0x100 ? 6 : psci_id == 0x101 ? 7 : -1;
}

static inline void
s10_sleep_update(uint32_t address, uint32_t mask, uint32_t value)
{
	s10_sleep_wr(address, (s10_sleep_rd(address) & ~mask) | value);
}

static inline void
s10_core_off(int n)
{
	uint32_t bit = 1u << n;

	s10_sleep_wr(S10_CPU_INFORM(n), S10_CPU_INFORM_C2);
	s10_sleep_update(S10_GRP2_ENABLE, bit, bit);
	s10_sleep_wr(S10_GRP1_CLEAR, s10_sleep_rd(S10_GRP1_PEND) & bit);
	s10_sleep_wr(S10_GRP1_CLEAR, s10_sleep_rd(S10_GRP1_PEND) & (bit << 8));
	s10_sleep_update(S10_CORE_INT_EN(n), 1u << 3, 1u << 3);
}

static inline void
s10_core_on(int n)
{
	uint32_t bit = 1u << n;

	s10_sleep_wr(S10_CPU_INFORM(n), 0);
	s10_sleep_update(S10_GRP2_ENABLE, bit, 0);
	s10_sleep_wr(S10_GRP2_CLEAR, s10_sleep_rd(S10_GRP2_PEND) & bit);
	s10_sleep_update(S10_CORE_INT_EN(n), 1u << 3, 0);
}

static inline bool
s10_core_powered(int n)
{
	return (s10_sleep_rd(S10_CORE_STATUS(n)) & 1) != 0;
}

/*
 * syssleep=3: whether iOS may sleep by itself now. Only off the cable (CABLE 0; -1, not known, counts as one): nobody
 * answers the charger's watchdog in the sleep. And not sooner than this after the last one began, or was given up, as each
 * writes some 200 MB. NOW and LAST in seconds of a counter that goes on in the sleep; LAST 0: none yet.
 */
#define S10_SLEEP_APART_S       900

static inline bool
s10_sleep_may(int cable, int64_t now, int64_t last)
{
	return cable == 0 && (last == 0 || now - last >= S10_SLEEP_APART_S);
}

#endif /* HAKIOS_S10_SLEEP_H */
