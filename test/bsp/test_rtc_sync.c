/*
 * test_rtc_sync.c
 *
 *  Created on: Oct 4, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Real RTC validation and epoch conversion, mocking BSP/HAL boundaries.
 */
#include "unity.h"
#include "rtc.h"
#include "datetime.h"
#include "mock_bsp.h"
#include "mock_stm32u3xx_hal_rtc.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

RTC_HandleTypeDef hrtc;
test_tamp_t test_tamp;
static bsp_rtc_t stored;
static uint32_t epoch_value;
static uint32_t write_count;
static uint32_t marker;
static RTC_TimeTypeDef hw_time;
static RTC_DateTypeDef hw_date;
static uint32_t read_count;
static uint32_t expected_reads;
static HAL_StatusTypeDef time_status;
static HAL_StatusTypeDef date_status;

static HAL_StatusTypeDef get_time(RTC_HandleTypeDef *handle,
    RTC_TimeTypeDef *value, uint32_t format, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&hrtc, handle);
    TEST_ASSERT_EQUAL_UINT32(RTC_FORMAT_BIN, format);
    TEST_ASSERT_TRUE(read_count < expected_reads);
    TEST_ASSERT_EQUAL_UINT32(0U, read_count % 2U);
    *value = hw_time;
    read_count++;
    return HAL_OK;
}

static HAL_StatusTypeDef get_date(RTC_HandleTypeDef *handle,
    RTC_DateTypeDef *value, uint32_t format, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&hrtc, handle);
    TEST_ASSERT_EQUAL_UINT32(RTC_FORMAT_BIN, format);
    TEST_ASSERT_TRUE(read_count < expected_reads);
    TEST_ASSERT_EQUAL_UINT32(1U, read_count % 2U);
    *value = hw_date;
    read_count++;
    return HAL_OK;
}

/* Calendar formatting is outside these synchronization scenarios. */
unsigned int xsprintf(char *buffer, const char *format, ...)
{
    (void)buffer;
    (void)format;
    return 0U;
}

static void set_datetime(const bsp_rtc_t *datetime, int call_count)
{
    (void)call_count;
    stored = *datetime;
    write_count++;
}

static void set_epoch(uint32_t epoch, int call_count)
{
    (void)call_count;
    epoch_value = epoch;
    write_count++;
}

static HAL_StatusTypeDef set_time(RTC_HandleTypeDef *handle,
                                  RTC_TimeTypeDef *value, uint32_t format,
                                  int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&hrtc, handle);
    TEST_ASSERT_EQUAL_UINT32(RTC_FORMAT_BIN, format);
    if (HAL_OK != time_status)
    {
        return time_status;
    }
    hw_time = *value;
    write_count++;
    return HAL_OK;
}

static HAL_StatusTypeDef set_date(RTC_HandleTypeDef *handle,
                                  RTC_DateTypeDef *value, uint32_t format,
                                  int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&hrtc, handle);
    TEST_ASSERT_EQUAL_UINT32(RTC_FORMAT_BIN, format);
    if (HAL_OK != date_status)
    {
        return date_status;
    }
    hw_date = *value;
    write_count++;
    return HAL_OK;
}

static void set_marker(RTC_HandleTypeDef *handle, uint32_t reg,
                       uint32_t value, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&hrtc, handle);
    TEST_ASSERT_EQUAL_UINT32(RTC_BKP_DR0, reg);
    marker = value;
    write_count++;
}

void setUp(void)
{
    memset(&stored, 0, sizeof(stored));
    stored.year = 26U;
    stored.month = 10U;
    stored.day = 4U;
    epoch_value = 1791062400U;
    marker = 0x1234U;
    memset(&hw_time, 0, sizeof(hw_time));
    memset(&hw_date, 0, sizeof(hw_date));
    write_count = 0U;
    read_count = 0U;
    expected_reads = 0U;
    time_status = HAL_OK;
    date_status = HAL_OK;
    bsp_set_datetime_StubWithCallback(set_datetime);
    bsp_set_epoch_time_StubWithCallback(set_epoch);
    HAL_RTC_SetTime_StubWithCallback(set_time);
    HAL_RTC_SetDate_StubWithCallback(set_date);
    HAL_RTCEx_BKUPWrite_StubWithCallback(set_marker);
    HAL_RTC_GetTime_StubWithCallback(get_time);
    HAL_RTC_GetDate_StubWithCallback(get_date);
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(expected_reads, read_count);
}

void test_periodic_reset_backup_register_preserves_other_allocations(void)
{
    test_tamp.BKP1R = 1U;
    test_tamp.BKP2R = 2U;
    test_tamp.BKP3R = 3U;
    test_tamp.BKP4R = 4U;
    test_tamp.BKP5R = 5U;
    test_tamp.BKP6R = 6U;
    test_tamp.BKP7R = 7U;
    rtc_bkpr_write(RTC_BKPR_PERIODIC_RESET_DR, RTC_BKPR_PERIODIC_RESET_MAGIC);
    TEST_ASSERT_EQUAL_HEX32(RTC_BKPR_PERIODIC_RESET_MAGIC, test_tamp.BKP8R);
    TEST_ASSERT_EQUAL_HEX32(RTC_BKPR_PERIODIC_RESET_MAGIC, rtc_bkpr_read(RTC_BKPR_PERIODIC_RESET_DR));
    rtc_bkpr_write(RTC_BKPR_PERIODIC_RESET_DR, 0U);
    TEST_ASSERT_EQUAL_UINT32(0U, rtc_bkpr_read(RTC_BKPR_PERIODIC_RESET_DR));
    TEST_ASSERT_EQUAL_UINT32(1U, test_tamp.BKP1R);
    TEST_ASSERT_EQUAL_UINT32(2U, test_tamp.BKP2R);
    TEST_ASSERT_EQUAL_UINT32(3U, test_tamp.BKP3R);
    TEST_ASSERT_EQUAL_UINT32(4U, test_tamp.BKP4R);
    TEST_ASSERT_EQUAL_UINT32(5U, test_tamp.BKP5R);
    TEST_ASSERT_EQUAL_UINT32(6U, test_tamp.BKP6R);
    TEST_ASSERT_EQUAL_UINT32(7U, test_tamp.BKP7R);
}

void test_unallocated_backup_register_access_preserves_periodic_marker(void)
{
    test_tamp.BKP8R = RTC_BKPR_PERIODIC_RESET_MAGIC;
    rtc_bkpr_write(9U, 123U);
    rtc_bkpr_write(UINT32_MAX, 123U);
    TEST_ASSERT_EQUAL_UINT32(0U, rtc_bkpr_read(9U));
    TEST_ASSERT_EQUAL_UINT32(0U, rtc_bkpr_read(UINT32_MAX));
    TEST_ASSERT_EQUAL_HEX32(RTC_BKPR_PERIODIC_RESET_MAGIC, test_tamp.BKP8R);
}

static rtc_t valid_time(void)
{
    const rtc_t value = {
        .millisec = 999U, .second = 59U, .minute = 59U, .hour = 23U,
        .day = 31U, .month = 12U, .year = 26U
    };
    return value;
}

static void assert_rejected(const rtc_t *value)
{
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    const uint32_t old_marker = marker;
    TEST_ASSERT_FALSE(rtc_sync(value));
    TEST_ASSERT_EQUAL_UINT32(0U, write_count);
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(old_marker, marker);
}

void test_rtc_sync_valid_time_updates_all_views(void)
{
    const rtc_t value = valid_time();
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT32(5U, write_count);
    TEST_ASSERT_EQUAL_UINT16(value.millisec, stored.millisec);
    TEST_ASSERT_EQUAL_UINT8(value.month, stored.month);
    TEST_ASSERT_EQUAL_UINT32(1798761599U, epoch_value);
    TEST_ASSERT_EQUAL_UINT8(value.hour, hw_time.Hours);
    TEST_ASSERT_EQUAL_UINT8(value.second, hw_time.Seconds);
    TEST_ASSERT_EQUAL_UINT8(value.month, hw_date.Month);
    TEST_ASSERT_EQUAL_UINT8(value.day, hw_date.Date);
    TEST_ASSERT_EQUAL_UINT8(value.year, hw_date.Year);
    TEST_ASSERT_EQUAL_UINT32(0x32F2U, marker);
}

void test_rtc_sync_null_preserves_all_state(void)
{
    assert_rejected(NULL);
}

void test_rtc_sync_invalid_months_preserve_all_state(void)
{
    rtc_t value = valid_time();
    const uint8_t months[] = {0U, 13U, 255U};
    for (size_t index = 0U; index < sizeof(months); index++)
    {
        value.month = months[index];
        assert_rejected(&value);
    }
}

void test_rtc_sync_invalid_days_preserve_all_state(void)
{
    rtc_t value = valid_time();
    value.day = 0U;
    assert_rejected(&value);
    value.day = 32U;
    assert_rejected(&value);
    value.month = 4U;
    value.day = 31U;
    assert_rejected(&value);
}

void test_rtc_sync_non_leap_february_29_is_rejected(void)
{
    rtc_t value = valid_time();
    value.month = 2U;
    value.day = 29U;
    assert_rejected(&value);
}

void test_rtc_sync_leap_february_29_is_accepted(void)
{
    rtc_t value = valid_time();
    value.year = 28U;
    value.month = 2U;
    value.day = 29U;
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT32(5U, write_count);
    TEST_ASSERT_EQUAL_UINT32(1835481599U, epoch_value);
}

void test_rtc_sync_invalid_clock_fields_preserve_all_state(void)
{
    rtc_t value = valid_time();
    value.hour = 24U;
    assert_rejected(&value);
    value = valid_time();
    value.minute = 60U;
    assert_rejected(&value);
    value = valid_time();
    value.second = 60U;
    assert_rejected(&value);
}

void test_rtc_sync_source_before_2026_is_rejected(void)
{
    rtc_t value = valid_time();
    value.year = 25U;
    assert_rejected(&value);
}

void test_rtc_sync_epoch_floor_is_accepted(void)
{
    const rtc_t value = {.day = 1U, .month = 1U, .year = 26U};
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT32(1767225600U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(5U, write_count);
}

void test_rtc_sync_year_99_is_accepted(void)
{
    rtc_t value = valid_time();
    value.year = 99U;
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT8(99U, hw_date.Year);
    TEST_ASSERT_EQUAL_UINT32(5U, write_count);
}

void test_rtc_sync_year_100_is_rejected_before_any_write(void)
{
    rtc_t value = valid_time();
    value.year = 100U;
    assert_rejected(&value);
}

void test_rtc_sync_millisecond_1000_is_rejected_before_any_write(void)
{
    rtc_t value = valid_time();
    value.millisec = 1000U;
    assert_rejected(&value);
}
static void expect_hw_read(void)
{
    expected_reads += 2U;
}

static void prepare_hw_time(void)
{
    hw_time.Hours = 23U;
    hw_time.Minutes = 59U;
    hw_time.Seconds = 59U;
    hw_time.SecondFraction = 255U;
    hw_time.SubSeconds = 0U;
    hw_date.Year = 26U;
    hw_date.Month = 12U;
    hw_date.Date = 31U;
}

static void assert_hw_rejected(void)
{
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    const uint32_t old_marker = marker;
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT32(0U, write_count);
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(old_marker, marker);
}

void test_rtc_resync_valid_hw_time_loads_calendar_ms_and_epoch_only(void)
{
    prepare_hw_time();
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT32(2U, write_count);
    TEST_ASSERT_EQUAL_UINT8(31U, stored.day);
    TEST_ASSERT_EQUAL_UINT8(12U, stored.month);
    TEST_ASSERT_EQUAL_UINT8(26U, stored.year);
    TEST_ASSERT_EQUAL_UINT16(996U, stored.millisec);
    TEST_ASSERT_EQUAL_UINT32(1798761599U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(0x1234U, marker);
}

void test_rtc_resync_invalid_months_preserve_state(void)
{
    prepare_hw_time();
    hw_date.Month = 0U;
    assert_hw_rejected();
    hw_date.Month = 13U;
    assert_hw_rejected();
}

void test_rtc_resync_invalid_days_preserve_state(void)
{
    prepare_hw_time();
    hw_date.Date = 0U;
    assert_hw_rejected();
    hw_date.Date = 32U;
    assert_hw_rejected();
    hw_date.Month = 4U;
    hw_date.Date = 31U;
    assert_hw_rejected();
    hw_date.Month = 2U;
    hw_date.Date = 29U;
    assert_hw_rejected();
}

void test_rtc_resync_invalid_clock_fields_preserve_state(void)
{
    prepare_hw_time();
    hw_time.Hours = 24U;
    assert_hw_rejected();
    prepare_hw_time();
    hw_time.Minutes = 60U;
    assert_hw_rejected();
    prepare_hw_time();
    hw_time.Seconds = 60U;
    assert_hw_rejected();
}

void test_rtc_resync_invalid_year_preserves_state(void)
{
    prepare_hw_time();
    hw_date.Year = 100U;
    assert_hw_rejected();
}

void test_rtc_resync_inconsistent_subseconds_preserve_state(void)
{
    prepare_hw_time();
    hw_time.SubSeconds = 256U;
    assert_hw_rejected();
    hw_time.SecondFraction = 0U;
    hw_time.SubSeconds = 1U;
    assert_hw_rejected();
}

void test_rtc_resync_subsecond_reload_and_zero_divider_are_valid(void)
{
    prepare_hw_time();
    hw_time.SubSeconds = 255U;
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT16(0U, stored.millisec);
    hw_time.SecondFraction = 0U;
    hw_time.SubSeconds = 0U;
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT16(0U, stored.millisec);
    TEST_ASSERT_EQUAL_UINT32(4U, write_count);
}

void test_rtc_boot_without_marker_keeps_existing_time(void)
{
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    HAL_RTCEx_BKUPRead_ExpectAndReturn(&hrtc, RTC_BKP_DR0, 0U);
    rtc_boot_sync();
    TEST_ASSERT_EQUAL_UINT32(0U, write_count);
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
}

void test_rtc_boot_with_marker_rejects_invalid_hw_calendar(void)
{
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    prepare_hw_time();
    hw_date.Month = 13U;
    HAL_RTCEx_BKUPRead_ExpectAndReturn(&hrtc, RTC_BKP_DR0, 0x32F2U);
    expect_hw_read();
    rtc_boot_sync();
    TEST_ASSERT_EQUAL_UINT32(0U, write_count);
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
}

void test_rtc_boot_keeps_pre_2026_hw_time_acceptance(void)
{
    prepare_hw_time();
    hw_date.Year = 25U;
    HAL_RTCEx_BKUPRead_ExpectAndReturn(&hrtc, RTC_BKP_DR0, 0x32F2U);
    expect_hw_read();
    rtc_boot_sync();
    TEST_ASSERT_EQUAL_UINT8(25U, stored.year);
    TEST_ASSERT_EQUAL_UINT32(1767225599U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(2U, write_count);
}

void test_rtc_resync_accepts_leap_day_in_year_2000(void)
{
    prepare_hw_time();
    hw_date.Year = 0U;
    hw_date.Month = 2U;
    hw_date.Date = 29U;
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT8(29U, stored.day);
    TEST_ASSERT_EQUAL_UINT8(0U, stored.year);
    TEST_ASSERT_EQUAL_UINT32(951868799U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(2U, write_count);
}

void test_rtc_resync_accepts_valid_time_after_rejected_read(void)
{
    prepare_hw_time();
    hw_date.Month = 13U;
    assert_hw_rejected();
    prepare_hw_time();
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT32(2U, write_count);
    TEST_ASSERT_EQUAL_UINT32(1798761599U, epoch_value);
}
void test_time_write_failure_preserves_software_epoch_and_invalidates_marker(void)
{
    const rtc_t value = valid_time();
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    time_status = HAL_ERROR;
    TEST_ASSERT_FALSE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(0U, marker);
    time_status = HAL_OK;
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT32(1798761599U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(0x32F2U, marker);
}

void test_date_write_failure_does_not_publish_partially_changed_calendar(void)
{
    const rtc_t value = valid_time();
    const bsp_rtc_t before = stored;
    const uint32_t old_epoch = epoch_value;
    date_status = HAL_ERROR;
    TEST_ASSERT_FALSE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof(stored));
    TEST_ASSERT_EQUAL_UINT32(old_epoch, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(0U, marker);
    date_status = HAL_OK;
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT8(value.month, stored.month);
    TEST_ASSERT_EQUAL_UINT32(0x32F2U, marker);
}

void test_sync_metadata_changes_only_after_a_successful_external_update(void)
{
    rtc_t value = valid_time();
    TEST_ASSERT_TRUE(rtc_sync_with_source(&value, RTC_SOURCE_NTP));
    rtc_sync_info_t update = rtc_get_last_sync();
    TEST_ASSERT_EQUAL(RTC_SOURCE_NTP, update.source);
    TEST_ASSERT_EQUAL_UINT32(epoch_value, update.timestamp);
    value.month = 13U;
    TEST_ASSERT_FALSE(rtc_sync_with_source(&value, RTC_SOURCE_IEC104));
    TEST_ASSERT_EQUAL(RTC_SOURCE_NTP, rtc_get_last_sync().source);
    TEST_ASSERT_EQUAL_UINT32(update.timestamp, rtc_get_last_sync().timestamp);
    value = valid_time();
    time_status = HAL_ERROR;
    TEST_ASSERT_FALSE(rtc_sync_with_source(&value, RTC_SOURCE_WEB));
    TEST_ASSERT_EQUAL(RTC_SOURCE_NTP, rtc_get_last_sync().source);
    time_status = HAL_OK;
    TEST_ASSERT_TRUE(rtc_sync_with_source(&value, RTC_SOURCE_SHELL));
    TEST_ASSERT_EQUAL(RTC_SOURCE_SHELL, rtc_get_last_sync().source);
}

void test_rtc_sync_distinct_clock_fields_reach_hw_and_epoch(void)
{
    /* Saat, dakika ve saniye birbirinden farkli secilir; alan karismasi
     * gorunur olur. Beklenen epoch: POSIX Unix zamani,
     * 2026-10-04 12:34:56 UTC = 1791117296. */
    const rtc_t value = {
        .millisec = 0U, .second = 56U, .minute = 34U, .hour = 12U,
        .day = 4U, .month = 10U, .year = 26U
    };
    TEST_ASSERT_TRUE(rtc_sync(&value));
    TEST_ASSERT_EQUAL_UINT8(12U, hw_time.Hours);
    TEST_ASSERT_EQUAL_UINT8(34U, hw_time.Minutes);
    TEST_ASSERT_EQUAL_UINT8(56U, hw_time.Seconds);
    TEST_ASSERT_EQUAL_UINT8(12U, stored.hour);
    TEST_ASSERT_EQUAL_UINT8(34U, stored.minute);
    TEST_ASSERT_EQUAL_UINT8(56U, stored.second);
    TEST_ASSERT_EQUAL_UINT32(1791117296U, epoch_value);
    TEST_ASSERT_EQUAL_UINT32(1791117296U, rtc_get_last_sync().timestamp);
}

void test_rtc_resync_distinct_clock_fields_give_unix_epoch(void)
{
    /* Beklenen epoch: POSIX Unix zamani, 2026-11-15 07:08:09 UTC. */
    prepare_hw_time();
    hw_time.Hours = 7U;
    hw_time.Minutes = 8U;
    hw_time.Seconds = 9U;
    hw_date.Month = 11U;
    hw_date.Date = 15U;
    expect_hw_read();
    rtc_resync_sw_from_hw();
    TEST_ASSERT_EQUAL_UINT8(7U, stored.hour);
    TEST_ASSERT_EQUAL_UINT8(8U, stored.minute);
    TEST_ASSERT_EQUAL_UINT8(9U, stored.second);
    TEST_ASSERT_EQUAL_UINT32(1794726489U, epoch_value);
}

void test_unknown_time_source_preserves_clock_and_last_update(void)
{
    const rtc_t value = valid_time();
    TEST_ASSERT_TRUE(rtc_sync_with_source(&value, RTC_SOURCE_GSM));
    const uint32_t written = write_count;
    TEST_ASSERT_FALSE(rtc_sync_with_source(&value, (rtc_source_t)99U));
    TEST_ASSERT_FALSE(rtc_sync_with_source(&value, RTC_SOURCE_NONE));
    TEST_ASSERT_EQUAL_UINT32(written, write_count);
    TEST_ASSERT_EQUAL(RTC_SOURCE_GSM, rtc_get_last_sync().source);
}

/*** end of file ***/
