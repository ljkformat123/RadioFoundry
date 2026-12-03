// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Millisecond clock from the DWT cycle counter, so it runs before the scheduler and inside critical sections.
// The 32-bit cycle counter wraps every 59 s at 72 MHz; every read folds the cycles since the last one into microsecond
// and millisecond counts (32 bits, the remainders carried: no 64-bit division), and the RTOS tick hook reads it every
// millisecond, so no wrap is missed.
#include "config.h"
#include "platform.h"
#include "hal_time.h"
#include "hal_watchdog.h"
#if CONFIG_WATCHDOG && CONFIG_CRASH_LOG
#include "app/watchdog.h"
#endif
#include "FreeRTOS.h"
#include "task.h"

static uint32_t last;		// the cycle count at the last read
static uint32_t now_us, us_cycles;	// microseconds, and the cycles past the last one
static uint32_t now_ms, ms_us;	// milliseconds, and the microseconds past the last one

// Folds the cycles since the last call in (interrupts off: any task or interrupt may read the clock)
static void fold(void)
{
	uint32_t primask = __get_PRIMASK();
	__disable_irq();
	uint32_t per_us = SystemCoreClock / 1000000u;
	uint32_t now = DWT->CYCCNT;
	uint32_t d = now - last;
	last = now;
	uint32_t q = d / per_us;
	uint32_t r = d % per_us + us_cycles;
	if (r >= per_us) {
		r -= per_us;
		q++;
	}
	now_us += q;
	us_cycles = r;
	uint32_t t = ms_us + q;
	now_ms += t / 1000u;
	ms_us = t % 1000u;
	__set_PRIMASK(primask);
}

void stm32_time_init(void)
{
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	last = 0;
	now_us = us_cycles = now_ms = ms_us = 0;
}

uint32_t hal_millis(void)
{
	fold();
	return now_ms;
}

uint32_t hal_micros(void)
{
	fold();
	return now_us;
}

void hal_delay_us(uint32_t n)
{
	uint32_t per_us = SystemCoreClock / 1000000u;
	while (n > 0) {
		uint32_t step = n < 1000u ? n : 1000u;	// in steps: the count can't overflow, and the fold sees every wrap
		uint32_t start = DWT->CYCCNT;
		while (DWT->CYCCNT - start < step * per_us) {
		}
		n -= step;
		fold();
	}
}

void hal_delay_ms(uint32_t ms)
{
	if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		vTaskDelay(pdMS_TO_TICKS(ms));
#if CONFIG_WATCHDOG
	} else if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED) {
		for (uint32_t i = 0; i < ms; i++) {	// start-up: no idle task yet, so the waits feed the watchdog
			hal_delay_us(1000u);
			hal_watchdog_feed();
		}
#endif
	} else {
		hal_delay_us(ms * 1000u);
	}
}

// The ST HAL's time base: no timer of its own
HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
	(void)TickPriority;
	return HAL_OK;
}

uint32_t HAL_GetTick(void)
{
	return hal_millis();
}

void HAL_Delay(uint32_t Delay)
{
	hal_delay_ms(Delay);
}

void vApplicationTickHook(void)
{
	fold();
	stm32_irq_stack_check();
}

// The tick interrupt: the hang check first (crash-log.md 1.1), here rather than in the tick hook, which xTaskResumeAll
// also calls from a task for ticks that came while the scheduler was suspended; the check needs the interrupted
// task's frame on the PSP
void xPortSysTickHandler(void);
void SysTick_Handler(void);
void SysTick_Handler(void)
{
#if CONFIG_WATCHDOG && CONFIG_CRASH_LOG
	watchdog_tick();
#endif
	xPortSysTickHandler();
}


// --- The wall clock (hal_time.h, core/clock/clock.h) ---
// The backup-domain RTC (the F4's version 2: BCD time and date registers) counts at 1 Hz from the 32.768 kHz crystal
// the clock set-up already starts (system_uvf.c .lse, "a missing crystal only costs the RTC"), so it keeps the time
// while the set is off as long as VBAT holds the backup domain — the backup cell the DM-1701 schematic shows. LSI
// stands in when the crystal is missing or dead. RTC_BKP0R says the domain has been set up and its count is live; a
// flat backup cell clears it, and the next start seeds the count from the last time saved in settings.
#define WALL_MAGIC	0x52545354u		// "RTST"
#define WALL_MAGIC_INV	(~WALL_MAGIC)

static void wall_backup_access(bool on)
{
	RCC->APB1ENR |= RCC_APB1ENR_PWREN;
	(void)RCC->APB1ENR;
	if (on) {
		PWR->CR |= PWR_CR_DBP;
	} else {
		PWR->CR &= ~PWR_CR_DBP;
	}
}

// The RTC's own registers, write protected until the key is given twice
static void wall_rtc_unlock(void)
{
	RTC->WPR = 0xCA;
	RTC->WPR = 0x53;
}

static void wall_rtc_lock(void)
{
	RTC->WPR = 0xFF;
}

static uint32_t wall_bcd(uint32_t v)
{
	return (v / 10u) * 16u + v % 10u;
}

static uint32_t wall_unbcd(uint32_t v)
{
	return (v >> 4) * 10u + (v & 15u);
}

// Days from 1970-01-01 (Howard Hinnant's civil calendar) and back
static int32_t wall_days_from_civil(int32_t y, int32_t m, int32_t d)
{
	y -= m <= 2;
	int32_t era = (y >= 0 ? y : y - 399) / 400;
	uint32_t yoe = (uint32_t)(y - era * 400);
	uint32_t doy = (uint32_t)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
	uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int32_t)doe - 719468;
}

static void wall_civil_from_days(int32_t z, int32_t *y, int32_t *m, int32_t *d)
{
	z += 719468;
	int32_t era = (z >= 0 ? z : z - 146096) / 146097;
	uint32_t doe = (uint32_t)(z - era * 146097);
	uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int32_t yy = (int32_t)yoe + era * 400;
	uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	uint32_t mp = (5 * doy + 2) / 153;
	uint32_t dd = doy - (153 * mp + 2) / 5 + 1;
	uint32_t mm = mp + (mp < 10 ? 3 : -9);
	*y = yy + (mm <= 2);
	*m = (int32_t)mm;
	*d = (int32_t)dd;
}

// TR = time (BCD), DR = date (BCD)
static void wall_epoch_to_regs(uint32_t epoch, uint32_t *tr, uint32_t *dr)
{
	int32_t days = (int32_t)(epoch / 86400u);
	uint32_t secs = epoch % 86400u;
	int32_t y, m, d;
	wall_civil_from_days(days, &y, &m, &d);
	uint32_t h = secs / 3600u, mi = (secs / 60u) % 60u, se = secs % 60u;
	// 24-hour mode: the PM bit stays 0
	*tr = wall_bcd(se) | (wall_bcd(mi) << 8) | (wall_bcd(h) << 16);
	// weekday is not used by anything here: Sunday 0..6, from the day count (1970-01-01 was a Thursday)
	uint32_t wd = (uint32_t)((days + 4) % 7);
	*dr = wall_bcd((uint32_t)(y % 100)) | (wall_bcd((uint32_t)m) << 8) | (wd << 13) | (wall_bcd((uint32_t)d) << 16);
}

static uint32_t wall_regs_to_epoch(uint32_t tr, uint32_t dr)
{
	uint32_t se = wall_unbcd(tr & 0x7Fu);
	uint32_t mi = wall_unbcd((tr >> 8) & 0x7Fu);
	uint32_t h = wall_unbcd((tr >> 16) & 0x3Fu);
	uint32_t d = wall_unbcd((dr >> 16) & 0x3Fu);
	uint32_t m = wall_unbcd((dr >> 8) & 0x1Fu);
	uint32_t y = wall_unbcd(dr & 0xFFu) + 2000u;
	return (uint32_t)(wall_days_from_civil((int32_t)y, (int32_t)m, (int32_t)d) * 86400 + (int32_t)(h * 3600u + mi * 60u + se));
}

// The shadow registers: TR and DR read only once RSF is set, and the reads clear it
static bool wall_rtc_sync(void)
{
	for (uint32_t i = 0; i < 5000u && (RTC->ISR & RTC_ISR_RSF) == 0; i++) {
	}
	if ((RTC->ISR & RTC_ISR_RSF) == 0) {
		return false;
	}
	(void)RTC->TR;		// the reads that clear RSF
	(void)RTC->DR;
	return true;
}

static void wall_write_regs(uint32_t epoch)
{
	uint32_t tr, dr;
	wall_epoch_to_regs(epoch, &tr, &dr);
	RTC->ISR |= RTC_ISR_INIT;
	for (uint32_t i = 0; i < 10000u && (RTC->ISR & RTC_ISR_INITF) == 0; i++) {
	}
	RTC->PRER = (127u << 16) | 255u;		// 128 x 256 = 32768, 1 Hz
	RTC->TR = tr;
	RTC->DR = dr;
	RTC->ISR &= ~RTC_ISR_INIT;
	for (uint32_t i = 0; i < 1000u && (RTC->ISR & RTC_ISR_INITF) != 0; i++) {
	}
	wall_rtc_sync();
}

void hal_wall_time_init(uint32_t stored_epoch)
{
	wall_backup_access(true);
	if (RTC->BKP0R == WALL_MAGIC && RTC->BKP1R == WALL_MAGIC_INV && (RCC->BDCR & RCC_BDCR_RTCEN)) {
		wall_rtc_sync();	// the backup domain survived: the count is the time
		wall_backup_access(false);
		return;
	}
	// First start (or a flat backup cell): pick the clock, then start it
	RCC->BDCR |= RCC_BDCR_LSEON;
	uint32_t lse = 0;
	for (uint32_t i = 0; i < 20000u && (RCC->BDCR & RCC_BDCR_LSERDY) == 0; i++) {
		hal_delay_us(100);
		lse = RCC->BDCR & RCC_BDCR_LSERDY;
	}
	if (lse == 0) {
		RCC->CSR |= RCC_CSR_LSION;		// the F4 keeps the LSI here, not in BDCR
		for (uint32_t i = 0; i < 10000u && (RCC->CSR & RCC_CSR_LSIRDY) == 0; i++) {
			hal_delay_us(100);
		}
		lse = 2;	// LSI
	}
	wall_rtc_unlock();
	RTC->ISR |= RTC_ISR_INIT;
	for (uint32_t i = 0; i < 10000u && (RTC->ISR & RTC_ISR_INITF) == 0; i++) {
	}
	uint32_t bdcr = RCC->BDCR & ~(RCC_BDCR_RTCSEL | RCC_BDCR_RTCEN);
	bdcr |= (lse == 2 ? RCC_BDCR_RTCSEL_1 : RCC_BDCR_RTCSEL_0);	// LSI or LSE as the RTC's clock
	RCC->BDCR = bdcr | RCC_BDCR_RTCEN;
	wall_write_regs(stored_epoch != 0 ? stored_epoch : 0);
	wall_rtc_lock();
	RTC->BKP1R = WALL_MAGIC_INV;
	RTC->BKP0R = WALL_MAGIC;
	wall_backup_access(false);
}

uint32_t hal_wall_time(void)
{
	if (RTC->BKP0R != WALL_MAGIC || RTC->BKP1R != WALL_MAGIC_INV) {
		return 0;
	}
	wall_rtc_sync();
	uint32_t t = wall_regs_to_epoch(RTC->TR, RTC->DR);
	return t < 946684800u ? 0 : t;		// before 2000: the date registers never took a real time
}

bool hal_wall_time_set(uint32_t epoch)
{
	if (epoch == 0) {
		return false;
	}
	wall_backup_access(true);
	if (RTC->BKP0R != WALL_MAGIC) {
		hal_wall_time_init(epoch);	// never ran: set it rolling from here
		wall_backup_access(false);
		return true;
	}
	wall_rtc_unlock();
	wall_write_regs(epoch);
	wall_rtc_lock();
	wall_backup_access(false);
	return true;
}

bool hal_wall_clock_runs(void)
{
	return RTC->BKP0R == WALL_MAGIC && RTC->BKP1R == WALL_MAGIC_INV;
}
