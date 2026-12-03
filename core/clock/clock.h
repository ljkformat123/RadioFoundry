// SPDX-License-Identifier: MIT
// RadioFoundry 中文线补丁：手动设置时间（V16 起，外发版）
// The wall clock: Unix seconds plus the calendar arithmetic the settings menu needs. The count itself lives in the
// platform (hal_time.h, the backup-domain RTC on the STM32F4), so it keeps running while the set is switched off.
#ifndef CLOCK_H
#define CLOCK_H

#include <stdbool.h>
#include <stdint.h>

// Unix seconds, 0 when the radio keeps no time (a platform without a backup domain, or a board whose RTC never ran)
uint32_t clock_now(void);
// 0: the clock never ran. Otherwise the RTC takes the time from here on
bool clock_set(uint32_t epoch);
// The counter survives a power off (VBAT holds the backup domain, so the time is still right at the next start)
bool clock_runs(void);
// At start, before the UI: the RTC keeps its own count when the backup domain survived; otherwise it starts from
// stored_epoch (the last time saved in settings, 0 none)
void clock_init(uint32_t stored_epoch);

// The components the settings menu edits (the epoch above is what everything else reads)
void clock_parts(uint32_t epoch, int *year, int *month, int *day, int *hour, int *minute);
uint32_t clock_parts_epoch(int year, int month, int day, int hour, int minute);	// day of month clamped to the month

#endif
