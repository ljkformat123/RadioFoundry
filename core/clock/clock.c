// SPDX-License-Identifier: MIT
// RadioFoundry 中文线补丁：手动设置时间（V16 起，外发版）
// Wall clock front end: the count is the platform's (hal_time.h — the STM32F4 backup-domain RTC, 1 Hz, so it runs
// on VBAT while the set is off), the calendar arithmetic here, eight bytes of code.
#include "config.h"
#include "platform.h"
#include "hal_time.h"
#include "clock/clock.h"

#define SECS_PER_DAY	86400u

// Days from 1970-01-01 (Howard Hinnant's civil calendar, the usual branchless form)
static int32_t days_from_civil(int y, int m, int d)
{
	y -= m <= 2;
	int32_t era = (y >= 0 ? y : y - 399) / 400;
	uint32_t yoe = (uint32_t)(y - era * 400);
	uint32_t doy = (uint32_t)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
	uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + (int32_t)doe - 719468;
}

static void civil_from_days(int32_t z, int *y, int *m, int *d)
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
	*y = (int)(yy + (mm <= 2));
	*m = (int)mm;
	*d = (int)dd;
}

static uint8_t days_in_month(int y, int m)
{
	static const uint8_t dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) {
		return 29;
	}
	return dim[(m >= 1 && m <= 12) ? m - 1 : 0];
}

uint32_t clock_now(void)
{
	return hal_wall_time();
}

bool clock_set(uint32_t epoch)
{
	if (epoch == 0) {
		return false;
	}
	// The seconds inside the current minute are kept: a few settings-menu writes in a row don't lose them
	uint32_t old = hal_wall_time();
	epoch = (epoch / 60u) * 60u + (old != 0 ? old % 60u : 0);
	return hal_wall_time_set(epoch);
}

bool clock_runs(void)
{
	return hal_wall_clock_runs();
}

void clock_init(uint32_t stored_epoch)
{
	hal_wall_time_init(stored_epoch);
}

void clock_parts(uint32_t epoch, int *year, int *month, int *day, int *hour, int *minute)
{
	int32_t days = (int32_t)(epoch / SECS_PER_DAY);
	uint32_t secs = epoch % SECS_PER_DAY;
	int y, m, d;
	civil_from_days(days, &y, &m, &d);
	*year = y;
	*month = m;
	*day = d;
	*hour = (int)(secs / 3600u);
	*minute = (int)((secs / 60u) % 60u);
}

uint32_t clock_parts_epoch(int year, int month, int day, int hour, int minute)
{
	if (year < 1970 || year > 2200) {
		year = 2000;
	}
	if (month < 1 || month > 12) {
		month = 1;
	}
	int dim = days_in_month(year, month);
	if (day < 1 || day > dim) {
		day = day < 1 ? 1 : dim;
	}
	if (hour < 0 || hour > 23) {
		hour = 0;
	}
	if (minute < 0 || minute > 59) {
		minute = 0;
	}
	return (uint32_t)(days_from_civil(year, month, day) * (int32_t)SECS_PER_DAY + hour * 3600 + minute * 60);
}
