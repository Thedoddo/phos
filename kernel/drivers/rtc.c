/* rtc.c -- CMOS Real-Time Clock driver for phOS */

#include <drivers/rtc.h>
#include <kernel.h>

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static uint8_t bcd2bin(uint8_t v) {
    return (uint8_t)((v >> 4) * 10u + (v & 0x0Fu));
}

/* Days per month for non-leap year (Jan=0) */
static const uint16_t s_month_days[12] = {
    0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
};

uint32_t rtc_timestamp(void) {
    /* Wait for RTC update-in-progress to clear */
    while (cmos_read(0x0A) & 0x80u) {}

    uint8_t status_b = cmos_read(0x0B);
    int binary = (status_b & 0x04u) != 0;   /* 1 = already binary, 0 = BCD */
    /* Bit 1 = 24-hour mode; most BIOSes set this but we handle both */

    uint8_t sec = cmos_read(0x00);
    uint8_t min = cmos_read(0x02);
    uint8_t hr  = cmos_read(0x04);
    uint8_t day = cmos_read(0x07);
    uint8_t mon = cmos_read(0x08);
    uint8_t yr  = cmos_read(0x09);

    if (!binary) {
        sec = bcd2bin(sec);
        min = bcd2bin(min);
        hr  = bcd2bin(hr);
        day = bcd2bin(day);
        mon = bcd2bin(mon);
        yr  = bcd2bin(yr);
    }

    /* yr is 0-99, representing 2000-2099 */
    uint32_t year = 2000u + (uint32_t)yr;

    /* Days since 2000-01-01 */
    uint32_t years_since = year - 2000u;
    uint32_t leap_days   = (years_since + 3u) / 4u; /* leap years 2000,2004,... */
    uint32_t day_of_year = (uint32_t)s_month_days[(mon > 0 && mon <= 12) ? mon - 1u : 0u];
    /* Add leap day if past Feb in a leap year */
    if (mon > 2u && (year % 4u == 0u)) day_of_year++;
    day_of_year += (uint32_t)day - 1u;

    uint32_t total_days = years_since * 365u + leap_days + day_of_year;

    return total_days * 86400u
         + (uint32_t)hr  * 3600u
         + (uint32_t)min * 60u
         + (uint32_t)sec;
}
