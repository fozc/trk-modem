/*
 * iec104_platform_fake.c
 *
 *  Created on: Oct 01, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host platform boundaries for real IEC104 protocol tests.
 */

#include "iec104_platform_fake.h"

#include <string.h>

#include "types.h"
#include "app_nvram.h"
#include "console_logger_config.h"
#include "breaker.h"
#include "fault_log.h"
#include "rtc.h"
#include "bsp.h"

/* ---------------------------------------------------------------- */
/* nvram                                                             */
/* ---------------------------------------------------------------- */

static breaker_t mock_breaker;
static iec104_config_t mock_iec104_config;
static uint32_t mock_tick;

uint32_t bsp_get_tick(void)
{
    return mock_tick;
}

void mock_platform_set_tick(uint32_t tick)
{
    mock_tick = tick;
}

breaker_t *app_nvram_get_breaker_rw(void)
{
    return &mock_breaker;
}

iec104_config_t *app_nvram_get_iec104_config_rw(void)
{
    return &mock_iec104_config;
}

int app_nvram_sync(bool crc_no_check)
{
    (void)crc_no_check;
    return 0;
}

bool app_nvram_is_busy(void)
{
    return false;
}

/* ---------------------------------------------------------------- */
/* breaker                                                           */
/* ---------------------------------------------------------------- */

const power_line_t *breaker_get_power_line_by_idx(uint32_t idx)
{
    if (idx >= (uint32_t)MAX_POWER_LINE_COUNT)
    {
        return NULL;
    }

    return &mock_breaker.line[idx];
}

uint8_t breaker_get_active_powerline_count(void)
{
    uint8_t count = 0U;

    for (uint8_t idx = 0U; idx < MAX_POWER_LINE_COUNT; idx++)
    {
        if (0U != mock_breaker.line[idx].iec104.in_use)
        {
            count++;
        }
    }

    return count;
}

void mock_breaker_set_line_in_use(uint8_t feeder_id, bool in_use)
{
    if (feeder_id < MAX_POWER_LINE_COUNT)
    {
        mock_breaker.line[feeder_id].iec104.in_use = (uint8_t)(in_use ? 1U : 0U);
    }
}

/* ---------------------------------------------------------------- */
/* fault_log                                                         */
/* ---------------------------------------------------------------- */

#define MOCK_FAULT_LOG_CAPACITY   15U
#define MOCK_FAULT_LOG_TYPE_COUNT  2U

static uint8_t     mock_fault_count[MAX_POWER_LINE_COUNT][PHASE_MAX][MOCK_FAULT_LOG_TYPE_COUNT];
static fault_log_t mock_fault_entry[MAX_POWER_LINE_COUNT][PHASE_MAX][MOCK_FAULT_LOG_TYPE_COUNT][MOCK_FAULT_LOG_CAPACITY];

void mock_fault_log_fill(uint8_t feeder_id, uint8_t phase_id,
                         fault_log_type_t type, uint8_t count)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX))
    {
        return;
    }

    if (count > MOCK_FAULT_LOG_CAPACITY)
    {
        count = MOCK_FAULT_LOG_CAPACITY;
    }

    mock_fault_count[feeder_id][phase_id][type] = count;

    for (uint8_t n = 0U; n < count; n++)
    {
        fault_log_t *entry = &mock_fault_entry[feeder_id][phase_id][type][n];

        (void)memset(entry, 0, sizeof(*entry));
        entry->fault_current                = (float)n;
        entry->fault_duration_ms            = (uint16_t)(n + 1U);
        entry->info.feeder                  = feeder_id & 0x07U;
        entry->info.phase                   = phase_id & 0x03U;
        entry->info.nominal_current_status  = (uint8_t)(n & 0x01U);
        entry->info.power_status            = (uint8_t)((n + 1U) & 0x01U);
        entry->info.type                    = (uint8_t)type & 1U;
    }
}

uint8_t fault_log_get_temp_count(uint8_t feeder_id, uint8_t phase_id)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX))
    {
        return 0U;
    }

    return mock_fault_count[feeder_id][phase_id][FAULT_LOG_TYPE_TEMPORARY];
}

uint8_t fault_log_get_perm_count(uint8_t feeder_id, uint8_t phase_id)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX))
    {
        return 0U;
    }

    return mock_fault_count[feeder_id][phase_id][FAULT_LOG_TYPE_PERMANENT];
}

bool fault_log_read_nth(uint8_t feeder_id, uint8_t phase_id, fault_log_type_t type,
                        uint8_t n, fault_log_t *log)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX) || (NULL == log))
    {
        return false;
    }

    if (n >= mock_fault_count[feeder_id][phase_id][type])
    {
        return false;
    }

    *log = mock_fault_entry[feeder_id][phase_id][type][n];

    return true;
}

/* ---------------------------------------------------------------- */
/* rtc / bsp                                                         */
/* ---------------------------------------------------------------- */

static uint32_t rtc_sync_count;
static bool rtc_sync_failure;
static rtc_t rtc_last_sync;

uint32_t mock_rtc_sync_count(void)
{
    return rtc_sync_count;
}

rtc_t mock_rtc_last_sync(void)
{
    return rtc_last_sync;
}

bool rtc_sync(const rtc_t *dt)
{
    if ((NULL == dt) || rtc_sync_failure)
    {
        return false;
    }
    rtc_last_sync = *dt;
    rtc_sync_count++;
    return true;
}

bool rtc_sync_with_source(const rtc_t *time, rtc_source_t source)
{
    (void)source;
    return rtc_sync(time);
}


void mock_rtc_sync_failure(bool failed)
{
    rtc_sync_failure = failed;
}

void rtc_print_now(void)
{
}

/* Fixed wall clock so CP56Time2a stamps are reproducible. */
bsp_rtc_t bsp_get_datetime(void)
{
    bsp_rtc_t now;

    (void)memset(&now, 0, sizeof(now));
    now.year   = 26U;
    now.month  = 3U;
    now.day    = 11U;
    now.hour   = 12U;
    now.minute = 23U;
    now.second = 47U;

    return now;
}

/* ---------------------------------------------------------------- */
/* logging - silenced                                                */
/* ---------------------------------------------------------------- */

bool console_logger_is_enabled_flag = false;

/* Seviye kapi stub'u: testler log ciktisi dogrulamadigindan her seyi
 * reddeder - CSLOG ailesinin modullu makrolari bunu cagirir. */
bool console_logger_level_enabled(log_mod_t module, log_lvl_t min_level)
{
    (void)module;
    (void)min_level;
    return false;
}

unsigned int xprintf(const char *fmt, ...)
{
    (void)fmt;
    return 0U;
}

unsigned int xcprintf(const char *color, const char *fmt, ...)
{
    (void)color;
    (void)fmt;
    return 0U;
}

/* ---------------------------------------------------------------- */

void mock_platform_reset(void)
{
    mock_tick = 0U;
    rtc_sync_count = 0U;
    rtc_sync_failure = false;
    (void)memset(&rtc_last_sync, 0, sizeof(rtc_last_sync));
    (void)memset(&mock_breaker, 0, sizeof(mock_breaker));
    (void)memset(&mock_iec104_config, 0, sizeof(mock_iec104_config));
    (void)memset(mock_fault_count, 0, sizeof(mock_fault_count));
    (void)memset(mock_fault_entry, 0, sizeof(mock_fault_entry));
}

/*** end of file ***/
