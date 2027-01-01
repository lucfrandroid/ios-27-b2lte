/*
 * The Galaxy S10's (beyond1lte) battery, READ ONLY: the MAX77705's fuel gauge (0x36) and charger (0x69), every 15 seconds,
 * handed to board/battery.c (hakios_battery_report()), and by it to the power source Darwin reads by itself
 * (BoardBattery.cpp): the status bar, the lock screen, Settings, and kern.hakios.battery_*.
 *
 * Ported from the old iOS port (beyond2lte-ios-refactor, drivers/battery/B2LBattery.h, BSD-2-Clause, B1L-0354/0355), which
 * read these registers on the phone; what they mean is Samsung's max77705_fuelgauge.c and max77705_charger.c, read as data.
 * The registers that are cleared by reading them are not among these. NOTHING IS WRITTEN TO THE GAUGE, and to the charger one
 * thing, with s10_battery=2: its watchdog is answered. S-Boot leaves that watchdog on; unanswered it switches the charger off
 * some minutes after the start (charger state b), cable or not. Voltage and currents stay as S-Boot set them. It is answered
 * only while the battery's thermistor is read and says 0 to 45 degrees, so that whatever stops this thread, the thermistor or
 * the kernel also stops the charging. The other thing written is the USB-C port's D+/D- switch, below.
 *
 * The bus (gpm12-0 SCL, gpm13-0 SDA, by hand) is also the vibration motor's (s10_haptic.c): one lock, held for one message.
 *
 * Boot-arg:
 *   s10_battery=1   on (default off: nothing read). The loader's battery=0 stays: that is a Qualcomm phone's.
 *   s10_battery=2   also the battery's temperature, and the charger kept on by it
 */
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/systm.h>
#include "kernel.h"
#include "board.h"
#include "log.h"
#include "s10_i2c.h"
#include "s10_power_calc.h"

#define GAUGE           0x36
#define CHARGER         0x69
#define EVERY_MS        15000

static const struct {
	uint8_t address, reg, bytes;
} regs[BAT_REGS] = {
	[BAT_STATUS] = { GAUGE, 0x00, 2 }, [BAT_REPCAP] = { GAUGE, 0x05, 2 }, [BAT_SOC] = { GAUGE, 0x06, 2 },
	[BAT_TEMP] = { GAUGE, 0x08, 2 }, [BAT_VCELL] = { GAUGE, 0x09, 2 }, [BAT_AVG] = { GAUGE, 0x0b, 2 },
	[BAT_CONFIG] = { GAUGE, 0x1d, 2 }, [BAT_FULL] = { GAUGE, 0x35, 2 }, [BAT_INT_OK] = { CHARGER, 0xb2, 1 },
	[BAT_DTLS1] = { CHARGER, 0xb4, 1 },
};

/*
 * The ADC (Samsung's exynos_adc.c, "v3"; device tree adc@15C40000) and its clock in CMU_CMGP (cal-if's cmucal-sfr.c). The
 * battery's thermistor is input 4 (io-channels of the battery's node, "adc-temp"). The device tree names no sensor hub to
 * share it with. Its interrupt is not taken: it is looked at.
 */
#define ADC_PA          0x15C40000ULL
#define ADC_CON1        0x00u           /* bit 0 starts, 2 then 1 reset it */
#define ADC_CON2        0x04u           /* bits 6:4 the time, 3:0 the input */
#define ADC_DAT         0x08u
#define ADC_INT_EN      0x10u
#define ADC_INT_ST      0x14u
#define ADC_BATTERY     4u
#define CMU_CMGP_PA     0x15C00000ULL
#define CMU_ADC_GATE    0x2004u         /* bit 20: by hand, bit 21: then open */
#define CMU_ADC_QCH     0x3008u
#define CHG_CNFG_06     0xBDu           /* bits 1:0 WDTCLR: 01 answers the watchdog */

static uint32_t battery_level;          /* the boot-arg */
static volatile uint8_t *adc;

/* One conversion, or -1 */
static int
adc_read(unsigned input)
{
	int value = -1;

	s10_wr(adc, ADC_CON1, 1u << 2);
	s10_wr(adc, ADC_CON1, 1u << 1);
	s10_wr(adc, ADC_CON2, 6u << 4 | input);
	s10_wr(adc, ADC_INT_EN, 1);
	s10_wr(adc, ADC_CON1, s10_rd(adc, ADC_CON1) | 1);
	for (unsigned i = 0; i < 100 && value < 0; i++) {
		spin_us(10);
		if (s10_rd(adc, ADC_INT_ST) & 1) {
			value = (int)(s10_rd(adc, ADC_DAT) & 0xfff);
			s10_wr(adc, ADC_INT_ST, 1);
		}
	}
	s10_wr(adc, ADC_CON2, s10_rd(adc, ADC_CON2) & ~(7u << 4));
	s10_wr(adc, ADC_INT_EN, 0);
	return value;
}

/* The mean of five without the highest and the lowest, as Samsung's; -1 if one of them failed */
static int
battery_adc(void)
{
	int all = 0, most = 0, least = 0xfff;

	for (unsigned i = 0; i < 5; i++) {
		int v = adc_read(ADC_BATTERY);

		if (v < 0) {
			return -1;
		}
		all += v;
		most = MAX(most, v);
		least = MIN(least, v);
	}
	return (all - most - least) / 3;
}

static struct s10_i2c bus = { .off = { 0x180, 0x1A0 }, .pin = { 0, 0 } };       /* gpm12-0, gpm13-0 */

static int
look(uint16_t out[BAT_REGS])
{
	for (unsigned i = 0; i < BAT_REGS; i++) {
		uint8_t in[2] = { 0, 0 };
		int e;

		lck_mtx_lock(&hakios_s10_max_lock);
		e = s10_i2c_transfer(&bus, regs[i].address, &regs[i].reg, 1, in, regs[i].bytes);
		lck_mtx_unlock(&hakios_s10_max_lock);
		if (e != S10_I2C_OK) {
			return e;
		}
		out[i] = (uint16_t)(in[0] | in[1] << 8);
	}
	return S10_I2C_OK;
}

/*
 * THE USB-C PORT'S SWITCH. D+ and D- reach the SoC through the chip's MUIC, whose firmware (0x25) opens and closes them as
 * the boot, TWRP or its own charger detection had it last: left open, the Mac sees no device until the cable is plugged in
 * again. Samsung's driver closes it on every attach; the USB console (redwood_dwc3.c) asks for it while no host talks.
 * An opcode goes to 0x21 with its data and 0 to 0x41; its answer waits at 0x51, the opcode first. CONTROL1: 0x05 reads it,
 * 0x06 writes it; 0 is open, 9 the SoC's USB (max77705-muic.h's COM_OPEN and COM_USB; the S9's port does the same).
 */
#define MUIC            0x25
#define SWITCH_OPEN     0x00
#define SWITCH_USB      0x09

static int
max_transfer(uint8_t address, const uint8_t *out, unsigned out_count, uint8_t *in, unsigned in_count)
{
	int e;

	lck_mtx_lock(&hakios_s10_max_lock);
	e = s10_i2c_transfer(&bus, address, out, out_count, in, in_count);
	lck_mtx_unlock(&hakios_s10_max_lock);
	return e;
}

static void
switch_write(uint8_t value)
{
	const uint8_t op[] = { 0x21, 0x06, value }, end[] = { 0x41, 0 };

	if (max_transfer(MUIC, op, sizeof(op), NULL, 0) == S10_I2C_OK) {
		(void)max_transfer(MUIC, end, sizeof(end), NULL, 0);
	}
}

/* CONTROL1 as the firmware says it; -1: no answer in 100 ms */
static int
switch_read(void)
{
	const uint8_t op[] = { 0x21, 0x05 }, end[] = { 0x41, 0 }, at = 0x51;
	uint8_t answer[2] = { 0, 0 };

	if (max_transfer(MUIC, op, sizeof(op), NULL, 0) != S10_I2C_OK || max_transfer(MUIC, end, sizeof(end), NULL, 0) != S10_I2C_OK) {
		return -1;
	}
	for (unsigned i = 0; i < 10; i++) {
		sleep_ms(10);
		if (max_transfer(MUIC, &at, 1, answer, 2) == S10_I2C_OK && answer[0] == 0x05) {
			return answer[1];
		}
	}
	return -1;
}

static bool
watchdog_answer(void)
{
	const uint8_t at = CHG_CNFG_06;
	uint8_t out[2] = { CHG_CNFG_06, 0 };

	if (max_transfer(CHARGER, &at, 1, &out[1], 1) != S10_I2C_OK) {
		return false;
	}
	out[1] = (out[1] & ~3u) | 1;
	return max_transfer(CHARGER, out, sizeof(out), NULL, 0) == S10_I2C_OK;
}

static void
adc_open(void)
{
	volatile uint8_t *cmu = (volatile uint8_t *)ml_io_map(CMU_CMGP_PA, 0x4000);
	uint32_t gate, qch;

	if (cmu == NULL) {
		return;
	}
	gate = s10_rd(cmu, CMU_ADC_GATE);
	qch = s10_rd(cmu, CMU_ADC_QCH);
	hakios_say("s10_battery: the thermistor's ADC: clock gate %08x, QCH %08x\n", gate, qch);
	if ((gate & 1u << 20) == 0 || (gate & 1u << 21) != 0) {        /* (closed by hand: a read would not come back) */
		adc = (volatile uint8_t *)ml_io_map(ADC_PA, 0x1000);
	}
}

/* The gauge at the two ends of a sleep (GenericARMPE::sleepKernel()): its charge says what the sleep used */
extern void psci_sleep_say(const char *what);
void hakios_s10_battery_sleep(const char *when);
void
hakios_s10_battery_sleep(const char *when)
{
	struct s10_battery_view v;
	uint16_t r[BAT_REGS];
	char line[120];

	if (bus.pins == NULL) {
		return;                         /* no s10_battery= */
	}
	if (look(r) == S10_I2C_OK && s10_battery_view(r, &v)) {
		snprintf(line, sizeof(line), "battery %s: %d of %d mAh, %d %%, %d mV, %d mA, %s", when, v.charge_mah, v.full_mah,
		    v.percent, v.mv, v.ma, v.external ? "on a cable" : "on battery");
	} else {
		snprintf(line, sizeof(line), "battery %s: not read", when);
	}
	psci_sleep_say(line);
}

int redwood_max77705_usb_cable(void);
int
redwood_max77705_usb_cable(void)
{
	uint8_t ok = 0;

	if (bus.pins == NULL || max_transfer(CHARGER, &regs[BAT_INT_OK].reg, 1, &ok, 1) != S10_I2C_OK) {
		return -1;
	}
	return (ok & 0x40) != 0;                /* the cable's input is good */
}

void redwood_max77705_usb_reopen(void);
void
redwood_max77705_usb_reopen(void)
{
	const uint8_t at = 0x08;                /* BC_STATUS: bit 7 VBUS, bits 1:0 the charger's kind (1: a computer) */
	uint8_t bc = 0;
	int was, now = -1;

	if (bus.pins == NULL) {
		sleep_ms(1000);
		return;
	}
	was = switch_read();
	(void)max_transfer(MUIC, &at, 1, &bc, 1);
	switch_write(SWITCH_OPEN);
	sleep_ms(1000);
	for (unsigned i = 0; i < 4 && now != SWITCH_USB; i++) {
		switch_write(SWITCH_USB);
		sleep_ms(50);
		now = switch_read();
	}
	hakios_say("usb: the port's switch was %#x (9: joined, 0: open, -1: no answer), now %#x; BC_STATUS %#x\n", was, now, bc);
}

extern void hakios_s10_sleep_look(int cable);  /* s10_sleep.c */

static void
s10_battery_thread(__unused void *arg, __unused wait_result_t result)
{
	struct s10_battery_view v, said = { .percent = -1 };
	unsigned failures = 0;
	bool may = false, told = false;

	if (battery_level >= 2) {
		adc_open();
	}
	for (;; sleep_ms(EVERY_MS)) {
		uint16_t r[BAT_REGS];
		int e = look(r), raw = -1, temperature = S10_NO_TEMPERATURE;

		if (e != S10_I2C_OK || !s10_battery_view(r, &v)) {
			failures++;
			hakios_s10_sleep_look(-1);
			hakios_say("s10_battery: %s, status %04x VCELL %04x SOC %04x: not believed (%u in a row)\n", s10_i2c_error(e),
			    e == S10_I2C_OK ? r[BAT_STATUS] : 0, e == S10_I2C_OK ? r[BAT_VCELL] : 0, e == S10_I2C_OK ? r[BAT_SOC] : 0,
			    failures);
			if (e == S10_I2C_HELD || failures >= 5) {
				hakios_say("s10_battery: given up: iOS keeps the last level\n");
				break;
			}
			continue;
		}
		failures = 0;
		if (battery_level >= 2) {
			bool was = may;

			raw = adc != NULL ? battery_adc() : -1;
			temperature = s10_battery_decidegrees(raw);
			if (temperature != S10_NO_TEMPERATURE) {
				v.centi_c = temperature * 10;
			}
			may = s10_battery_may_charge(temperature, may || !told);
			if (may && v.external && !watchdog_answer()) {
				hakios_say("s10_battery: the charger's watchdog was not answered\n");
			}
			if (may != was || !told) {
				hakios_say("s10_battery: the battery is at %d tenths of a degree (ADC %d): the charger %s\n", temperature,
				    raw, may ? "is kept on" : "is left to its watchdog, which stops it");
			}
			told = true;
		}
		struct hakios_battery_state b = {
			.size = sizeof(b), .percent_hundredths = v.percent * 100, .voltage_uv = v.mv * 1000, .current_ua = v.ma * 1000,
			.temperature_hundredths = v.centi_c, .present = 1, .external = v.external, .status = v.status,
			.charge_uah = v.charge_mah * 1000, .full_uah = v.full_mah * 1000,
			.design_uah = 3400000,                  /* battery,battery_full_capacity of the phone's device tree */
		};
		hakios_battery_report(&b);
		hakios_s10_sleep_look(v.external);
		if (v.percent != said.percent || v.external != said.external || v.status != said.status) {
			hakios_say("s10_battery: %d %%, %d mV, %d mA, %s, charger state %x; %d of %d mAh; temperature register %04x, "
			    "CONFIG %04x: %d hundredths of a degree\n", v.percent, v.mv, v.ma, !v.external ? "on battery" : v.status == 4 ? "full" : "on a cable",
			    r[BAT_DTLS1] & 0xf, v.charge_mah, v.full_mah, r[BAT_TEMP], r[BAT_CONFIG],
			    v.centi_c);
			said = v;
		}
	}
	thread_terminate(current_thread());
}

void hakios_s10_battery_init(void);
void
hakios_s10_battery_init(void)
{
	const struct hakios_board *b = hakios_board();
	thread_t thread;

	if (!PE_parse_boot_argn("s10_battery", &battery_level, sizeof(battery_level)) || battery_level == 0 || b == NULL || b->name == NULL ||
	    (strcmp(b->name, "beyond1lte") != 0 && strcmp(b->name, "beyond2lte") != 0)) {
		return;
	}
	bus.pins = (volatile uint8_t *)ml_io_map(S10_ALIVE_PINS, 0x1000);
	if (bus.pins != NULL && kernel_thread_start(s10_battery_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "s10-battery");
		thread_deallocate(thread);
	}
}
