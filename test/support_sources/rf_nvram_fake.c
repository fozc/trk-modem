/*
 * rf_nvram_fake.c
 *
 *  Created on: Sep 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Shared NVRAM fake for RF Ceedling scenarios.
 */

#include "rf_nvram_fake.h"

#include <string.h>

#include "types.h"

static breaker_t fake_breaker;
static int sync_count;
static int sync_result;
static app_nvram_save_result_t save_result;
static rf_inventory_journal_t fake_journal;

rf_inventory_journal_t *app_nvram_get_rf_inventory_journal(void)
{
    return &fake_journal;
}

breaker_t *app_nvram_get_breaker_rw(void)
{
    return &fake_breaker;
}

int app_nvram_sync(bool crc_no_check)
{
    (void)crc_no_check;
    sync_count++;
    return sync_result;
}

app_nvram_save_result_t app_nvram_save(bool crc_no_check)
{
    (void)crc_no_check;
    sync_count++;
    return save_result;
}

int rf_nvram_fake_sync_count(void)
{
    return sync_count;
}

void rf_nvram_fake_reset(void)
{
    (void)memset(&fake_breaker, 0, sizeof(fake_breaker));
    (void)memset(&fake_journal, 0, sizeof(fake_journal));
    sync_count = 0;
    sync_result = 0;
    save_result = APP_NVRAM_SAVE_COMPLETE;
}

void rf_nvram_fake_set_sync_result(int result)
{
    sync_result = result;
    save_result = (0 == result) ? APP_NVRAM_SAVE_COMPLETE : APP_NVRAM_SAVE_FAILED;
}

void rf_nvram_fake_set_save_result(app_nvram_save_result_t result)
{
    save_result = result;
}

/*** end of file ***/
