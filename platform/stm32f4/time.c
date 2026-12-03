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
// The backup-domain RTC counts at 1 Hz from the 32.768 kHz crystal the clock set-up already starts (system_uvf.c
// .lse, "a missing crystal only costs the RTC"), so it keeps the time while the set is off as long as VBAT holds the
// backup domain — the backup cell the DM-1701 schematic shows. LSI stands in when the crystal is missing or dead
// (a few percent slow, but the time still runs). RTC_BKP0R says the domain has been set up and its count is live;
// a dead backup cell clears it, and the next start seeds the count from the last time saved in settings.
#define WALL_MAGIC	0x52545354u		// "RTST"
#define WALL_MAGIC_INV	~WALL_MAGIC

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

static void wall_write_counter(uint32_t epoch)
{
	for (uint32_t i = 0; i < 1000u && (RTC->ISR & RTC_ISR_INITF) == 0; i++) {
	}
	RTC->CNTR = epoch;
	for (uint32_t i = 0; i < 1000u && (RTC->ISR & RTC_ISR_INITF) != 0; i++) {
	}
}

void hal_wall_time_init(uint32_t stored_epoch)
{
	wall_backup_access(true);
	if (RTC->BKP0R == WALL_MAGIC && RTC->BKP1R == WALL_MAGIC_INV && (RCC->BDCR & RCC_BDCR_RTCEN)) {
		wall_backup_access(false);	// the backup domain survived: the count is the time
		return;
	}
	// First start (or a flat backup cell): pick the clock, set the 1 Hz prescaler (128 x 256 = 32768) and start it
	RCC->BDCR |= RCC_BDCR_LSEON;
	uint32_t lse = 0;
	for (uint32_t i = 0; i < 20000u && (RCC->BDCR & RCC_BDCR_LSERDY) == 0; i++) {
		hal_delay_us(100);
		lse = RCC->BDCR & RCC_BDCR_LSERDY;
	}
	if (lse == 0) {
		RCC->BDCR |= RCC_BDCR_LSION;
		for (uint32_t i = 0; i < 10000u && (RCC->BDCR & RCC_BDCR_LSIRDY) == 0; i++) {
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
	RTC->PRER = (127u << 16) | 255u;
	wall_write_counter(stored_epoch);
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
	// The APB shadow register catches up a few cycles late: two equal reads are the settled value
	uint32_t a = RTC->CNTR;
	uint32_t b = RTC->CNTR;
	return a == b ? b : RTC->CNTR;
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
	RTC->ISR |= RTC_ISR_INIT;
	wall_write_counter(epoch);
	RTC->ISR &= ~RTC_ISR_INIT;
	for (uint32_t i = 0; i < 1000u && (RTC->ISR & RTC_ISR_INITF) != 0; i++) {
	}
	wall_rtc_lock();
	wall_backup_access(false);
	return true;
}

bool hal_wall_clock_runs(void)
{
	return RTC->BKP0R == WALL_MAGIC && RTC->BKP1R == WALL_MAGIC_INV;
}
