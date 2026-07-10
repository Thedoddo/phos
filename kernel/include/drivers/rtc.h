#pragma once
#include <kernel.h>

/*
 * rtc.h -- CMOS Real-Time Clock reader.
 * Returns seconds elapsed since 2000-01-01 00:00:00 UTC.
 */

/* Read the CMOS RTC and return seconds since 2000-01-01 00:00:00.
 * Waits for the "update in progress" flag to clear first. */
uint32_t rtc_timestamp(void);
