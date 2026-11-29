/*
 * rtc.c
 *
 *  Created on: Mar 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Hybrid software/hardware RTC service. See rtc.h for the design overview.
 */
#include "rtc.h"
#include "bsp.h"
#include "main.h"
#include "datetime.h"
#include "console_logger.h"
#include <stddef.h>

/* Hardware RTC handle defined in main.c. */
extern RTC_HandleTypeDef hrtc;

/* Marker written to a backup register once the hardware RTC has been set to a
 * real time. It survives a system reset (and VBAT) but is lost on a backup
 * domain reset, which is exactly the "is the calendar trustworthy?" semantic. */
#define RTC_HW_VALID_MAGIC  (0x32F2U)

/* En eski kabul edilebilir kaynak zamani (Unix epoch saniyesi). Bu tabanin
 * altindaki degerler (modem default tarihi, hatali master saati) rtc_sync
 * tarafindan reddedilir; boylece yeni board'ta cop bir saat kabul edilip
 * valid marker yazilmasi, yani cihazin "kurulmus" duruma gecmesi engellenir. */
#define RTC_EPOCH_MIN  (1767225600UL) /* 2026-01-01 00:00:00 UTC */

_Static_assert(sizeof(rtc_t) == sizeof(bsp_rtc_t),
    "rtc_t and bsp_rtc_t size mismatch");

_Static_assert(offsetof(rtc_t, millisec) == offsetof(bsp_rtc_t, millisec) &&
               offsetof(rtc_t, second)   == offsetof(bsp_rtc_t, second)   &&
               offsetof(rtc_t, minute)   == offsetof(bsp_rtc_t, minute)   &&
               offsetof(rtc_t, hour)     == offsetof(bsp_rtc_t, hour)     &&
               offsetof(rtc_t, day)      == offsetof(bsp_rtc_t, day)      &&
               offsetof(rtc_t, month)    == offsetof(bsp_rtc_t, month)    &&
               offsetof(rtc_t, year)     == offsetof(bsp_rtc_t, year),
    "rtc_t and bsp_rtc_t layout mismatch");



void rtc_set(uint8_t second, uint8_t minute, uint8_t hour, uint8_t day, uint8_t month, uint8_t year)
{
	bsp_set_rtc(second, minute, hour, day, month, year);
}

rtc_t rtc_now(void)
{
	bsp_rtc_t bsp_dt = bsp_get_datetime();
	return *(const rtc_t *)&bsp_dt; /* bsp_rtc_t and rtc_t must have identical layout */
}

uint8_t rtc_get_second(void)
{
	 return rtc_now().second;
}

uint8_t rtc_get_minute(void)
{
	 return rtc_now().minute;
}

uint8_t rtc_get_hour(void)
{
	 return rtc_now().hour;
}

uint8_t rtc_get_day(void)
{
	 return rtc_now().day;
}

uint8_t rtc_get_month(void)
{
	 return rtc_now().month;
}

uint8_t rtc_get_year(void)
{
	 return rtc_now().year;
}

const char * rtc_get_now_str(void)
{
	return bsp_get_rtc_str();
}

void rtc_print_now(void)
{
	bsp_print_datetime();
}

/* ------------------------------------------------------------------ */
/*  Internal helpers                                                  */
/* ------------------------------------------------------------------ */

/* Convert a software-RTC calendar time to Unix epoch seconds. */
static time32_t rtc_to_epoch(const rtc_t *dt)
{
	datetime_t edt = {0};

	edt.date.year   = (uint16_t)(2000U + (uint16_t)dt->year);
	edt.date.month  = dt->month;
	edt.date.day    = dt->day;
	edt.time.hour   = dt->hour;
	edt.time.minute = dt->minute;
	edt.time.second = dt->second;

	return dt_conv_to_epoch(&edt);
}

/* Update the epoch counter (Unix seconds since 1970) from a calendar time. */
static void rtc_update_epoch(const rtc_t *dt)
{
	bsp_set_epoch_time(rtc_to_epoch(dt));
}

/* Copy a calendar time into the software RTC (calendar + milliseconds). */
static void rtc_load_sw(const rtc_t *dt)
{
    const bsp_rtc_t datetime = {
        .millisec = dt->millisec,
        .second = dt->second,
        .minute = dt->minute,
        .hour = dt->hour,
        .day = dt->day,
        .month = dt->month,
        .year = dt->year
    };
    bsp_set_datetime(&datetime);
}

/* ------------------------------------------------------------------ */
/*  Hardware RTC access                                               */
/* ------------------------------------------------------------------ */

bool rtc_hw_is_valid(void)
{
	return (HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR0) == (uint32_t)RTC_HW_VALID_MAGIC);
}

/* ------------------------------------------------------------------ */
/*  TAMP backup registers (allocation and retention notes in rtc.h).   */
/*  DR0 is reserved for RTC_HW_VALID_MAGIC. Fault-context safe: plain  */
/*  register access, no HAL locking.                                   */
/* ------------------------------------------------------------------ */

static volatile uint32_t *rtc_bkpr_reg(uint32_t dr)
{
	switch (dr)
	{
		case 1U:  return &TAMP_NS->BKP1R;
		case 2U:  return &TAMP_NS->BKP2R;
		case 3U:  return &TAMP_NS->BKP3R;
		case 4U:  return &TAMP_NS->BKP4R;
		case 5U:  return &TAMP_NS->BKP5R;
		case 6U:  return &TAMP_NS->BKP6R;  /* trial-alive marker (boot_ipc.h) */
		case RTC_BKPR_PERIODIC_RESET_DR: return &TAMP_NS->BKP8R;
		default:  return NULL;
	}
}

void rtc_bkpr_write(uint32_t dr, uint32_t value)
{
	volatile uint32_t *reg = rtc_bkpr_reg(dr);

	if (reg != NULL)
	{
		*reg = value;
	}
}

uint32_t rtc_bkpr_read(uint32_t dr)
{
	const volatile uint32_t *reg = rtc_bkpr_reg(dr);

	return (reg != NULL) ? *reg : 0U;
}

void rtc_hw_read(rtc_t *out)
{
	RTC_TimeTypeDef t = {0};
	RTC_DateTypeDef d = {0};

	if (out == NULL)
	{
		return;
	}

	/* GetTime locks the shadow registers; GetDate MUST follow to unlock them. */
	(void)HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN);
	(void)HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN);

    /* Validate before unsigned subtraction or changing the destination.
     * GetDate above must still run to unlock the calendar shadows. */
    if (t.SubSeconds > t.SecondFraction)
    {
        return;
    }

	out->hour   = t.Hours;
	out->minute = t.Minutes;
	out->second = t.Seconds;

	/* Sub-second to milliseconds: ms = (PREDIV_S - SSR) * 1000 / (PREDIV_S + 1). */
	if (t.SecondFraction != 0U)
	{
		uint32_t ms = ((t.SecondFraction - t.SubSeconds) * 1000U) / (t.SecondFraction + 1U);
		out->millisec = (uint16_t)ms;
	}
	else
	{
		out->millisec = 0U;
	}

	out->day   = d.Date;
	out->month = d.Month;
	out->year  = d.Year;
}

bool rtc_hw_write(const rtc_t *dt)
{
	RTC_TimeTypeDef t = {0};
	RTC_DateTypeDef d = {0};

	if (dt == NULL)
	{
		return false;
	}

	t.Hours          = dt->hour;
	t.Minutes        = dt->minute;
	t.Seconds        = dt->second;
	t.TimeFormat     = RTC_HOURFORMAT12_AM;
	t.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
	t.StoreOperation = RTC_STOREOPERATION_RESET;
    if (HAL_OK != HAL_RTC_SetTime(&hrtc, &t, RTC_FORMAT_BIN))
    {
        HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, 0U);
        return false;
    }

	/* Weekday is not tracked by the software RTC; store a valid placeholder. */
	d.WeekDay = RTC_WEEKDAY_MONDAY;
	d.Month   = dt->month;
	d.Date    = dt->day;
	d.Year    = dt->year;
    if (HAL_OK != HAL_RTC_SetDate(&hrtc, &d, RTC_FORMAT_BIN))
    {
        HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, 0U);
        return false;
    }

	HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR0, (uint32_t)RTC_HW_VALID_MAGIC);
    return true;
}

/* ------------------------------------------------------------------ */
/*  Unified sync                                                      */
/* ------------------------------------------------------------------ */

/* Dis kaynaktan (GSM CCLK, IEC-104 CP56Time2a) gelen degerlerde
 * month=13 / day=32 gibi gecersiz alan days_lookup dizisini tasirir
 * (UB) ve RTC'ye cop yazar. Tek noktadan sinir dogrulamasi (O8.8). */
static bool rtc_is_valid(const rtc_t *dt)
{
	static const uint8_t days_in_month[] = {
		0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
	};
	uint8_t max_day;

	if ((dt->year > 99U) || (dt->millisec > 999U) ||
	    (dt->month < 1U) || (dt->month > 12U) ||
	    (dt->day   < 1U) ||
	    (dt->hour  > 23U) || (dt->minute > 59U) || (dt->second > 59U))
	{
		return false;
	}

	max_day = days_in_month[dt->month];

    /* In the supported 2000..2099 range, every multiple of four is leap;
     * year 00 denotes 2000, which is also divisible by 400. */
    if ((2U == dt->month) && (0U == (dt->year % 4U)))
	{
		max_day = 29U;
	}

	return (dt->day <= max_day);
}

/* Kaynak zamani kabul penceresinde mi? RTC_EPOCH_MIN altindaki bir deger
 * rtc_is_valid gibi aralik kontrollerinden gecse de makul degildir: modem
 * default tarihi veya hatali master saati bu yolla elenir. Boot sirasindaki
 * hw->sw kopyalama (rtc_resync_sw_from_hw) bilincli olarak buradan gecmez. */
static bool rtc_is_recent(const rtc_t *dt)
{
	return (rtc_to_epoch(dt) >= RTC_EPOCH_MIN);
}

/* External updates and this metadata belong to cooperative process context.
 * SysTick advances the clock but never writes the last-source transaction. */
static rtc_sync_info_t last_sync;

rtc_sync_info_t rtc_get_last_sync(void)
{
    return last_sync;
}

bool rtc_sync(const rtc_t *dt)
{
    return rtc_sync_with_source(dt, RTC_SOURCE_UNKNOWN);
}

bool rtc_sync_with_source(const rtc_t *dt, rtc_source_t source)
{
    if ((source <= RTC_SOURCE_NONE) || (source > RTC_SOURCE_WEB))
    {
        return false;
    }
	if ((dt == NULL) || !rtc_is_valid(dt))
	{
		CSLOG_WARN("RTC sync reddedildi: gecersiz tarih "
		            "%02u.%02u.%02u %02u:%02u:%02u\r\n",
		            dt ? (unsigned)dt->day : 0U,
		            dt ? (unsigned)dt->month : 0U,
		            dt ? (unsigned)dt->year : 0U,
		            dt ? (unsigned)dt->hour : 0U,
		            dt ? (unsigned)dt->minute : 0U,
			dt ? (unsigned)dt->second : 0U);
		return false;
	}

	if (!rtc_is_recent(dt))
	{
		CSLOG_WARN("RTC sync reddedildi: cok eski zaman (taban 2026-01-01)"
			" %02u.%02u.%02u %02u:%02u:%02u\r\n",
			(unsigned)dt->day, (unsigned)dt->month, (unsigned)dt->year,
			(unsigned)dt->hour, (unsigned)dt->minute,
			(unsigned)dt->second);
		return false;
	}

    if (!rtc_hw_write(dt))
    {
        CSLOG_WARN("RTC sync rejected: hardware calendar write failed\r\n");
        return false;
    }
	rtc_load_sw(dt);     /* millisecond software RTC (logging)   */
	rtc_update_epoch(dt);/* epoch counter (wall-clock seconds)   */
    last_sync = (rtc_sync_info_t){.source = source, .timestamp = rtc_to_epoch(dt)};
    return true;
}

void rtc_resync_sw_from_hw(void)
{
	rtc_t hw = {0};

	rtc_hw_read(&hw);
    if (!rtc_is_valid(&hw))
    {
        CSLOG_WARN("RTC resync rejected: invalid hardware calendar "
                   "or subseconds\r\n");
        return;
    }
	rtc_load_sw(&hw);
	rtc_update_epoch(&hw);
}

void rtc_boot_sync(void)
{
	if (rtc_hw_is_valid())
	{
		rtc_resync_sw_from_hw();
	}
	/* Else: keep the software RTC power-on default and leave the hardware RTC
	 * untouched until a real time source provides a time via rtc_sync(). */
}

/* ------------------------------------------------------------------ */
/*  Epoch helpers                                                     */
/* ------------------------------------------------------------------ */

uint32_t rtc_get_epoch(void)
{
	return bsp_get_epoch_time();
}

uint32_t rtc_get_unix_epoch(void)
{
	/* The epoch counter is already 1970-based, so this is identical. */
	return bsp_get_epoch_time();
}

/*** end of file ***/
