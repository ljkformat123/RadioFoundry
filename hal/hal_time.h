// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Time: a millisecond clock that works before and after the RTOS starts
#ifndef HAL_TIME_H
#define HAL_TIME_H

#include <stdbool.h>
#include <stdint.h>

uint32_t hal_millis(void);
// Microseconds, wraps every 71 minutes: for timing inside a millisecond
uint32_t hal_micros(void);
// Sleeps the calling task once the RTOS runs; busy-waits before that
void hal_delay_ms(uint32_t ms);
// Always a busy wait
void hal_delay_us(uint32_t us);
// The wall clock (core/clock/clock.h): seconds since 1970, kept by a counter that a power off doesn't clear. 0 when
// the platform keeps none, or the counter never ran
uint32_t hal_wall_time(void);
bool hal_wall_time_set(uint32_t epoch);
bool hal_wall_clock_runs(void);
void hal_wall_time_init(uint32_t stored_epoch);

#endif
