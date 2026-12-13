/*
 * iec104_event_log_fixture.h
 *
 *  Created on: Oct 6, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * NOR and terminal hardware model for the real event log entry points.
 * Include after the event log and CMock headers in each test target.
 * Olay halkasi ve replay araligi gunlugu ayni NOR modelindedir; replay
 * gunlugune yazimlar program_calls/erase_calls yerine sync_calls'a sayilir.
 */
#ifndef TEST_IEC104_EVENT_LOG_FIXTURE_H
#define TEST_IEC104_EVENT_LOG_FIXTURE_H

#include "flash_storage.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"

static uint8_t flash[IEC104_EVTLOG_SECTOR_COUNT * LOG_SECTOR_SIZE];
static uint8_t replay_flash[IEC104_REPLAY_LOG_SIZE];

/* Uretimdeki RAM aralik durumu (iec104_event_log.c, UNIT_TEST erisimi). */
iec104_evtlog_state_t *iec104_event_log_test_replay_state(void);
#define replay_state (*iec104_event_log_test_replay_state())
static char output[4096U];
static size_t output_len;
static bool program_fails;
static bool read_fails;       /* SPI zaman asimi: olay halkasindan okuma 0xFF doner, durum hata
                               * olur. Replay gunlugu etkilenmez (eski NVRAM'deki gibi). */
static bool is_last_read_failed;
static uint32_t replay_read_count;    /* Replay gunlugunden yapilan okuma sayisi. */
static uint32_t replay_read_fail_at;  /* 0 degilse bu sira numarali replay okumasi hata doner. */
static bool erase_fails;
static bool sync_fails;       /* Replay gunlugune programlama hata doner. */
static uint32_t program_calls;
static uint32_t erase_calls;
static uint32_t sync_calls;
static uint32_t failed_program_call;
static uint32_t failed_erase_call;  /* 0 degilse yalniz bu sira numarali silme basarisiz olur. */
static uint32_t last_good_erase_call;  /* 0 degilse bundan sonraki butun silmeler basarisiz olur
                                         (kalici hata veya enerji kesintisi). */
static uint32_t silent_program_call;
static size_t torn_program_bytes;

static bool is_replay_address(uint32_t address)
{
    return (address >= IEC104_REPLAY_LOG_ADDR) &&
           ((address - IEC104_REPLAY_LOG_ADDR) < IEC104_REPLAY_LOG_SIZE);
}

static uint8_t *region_bytes(uint32_t address, uint32_t length)
{
    uint8_t *base   = flash;
    size_t   size   = sizeof(flash);
    uint32_t origin = IEC104_EVTLOG_ADDR;

    if (is_replay_address(address))
    {
        base   = replay_flash;
        size   = sizeof(replay_flash);
        origin = IEC104_REPLAY_LOG_ADDR;
    }
    TEST_ASSERT_TRUE(origin <= address);
    const size_t offset = (size_t)(address - origin);
    TEST_ASSERT_TRUE(size >= offset);
    TEST_ASSERT_TRUE(size - offset >= length);
    return &base[offset];
}

static size_t flash_offset(uint32_t address, uint32_t length)
{
    return (size_t)(region_bytes(address, length) - flash);
}

static void read_flash(uint32_t address, void *buffer, uint32_t length,
                        int call_count)
{
    (void)call_count;
    is_last_read_failed = read_fails && !is_replay_address(address);
    if (is_replay_address(address))
    {
        replay_read_count++;
        is_last_read_failed = (replay_read_fail_at != 0U) && (replay_read_count == replay_read_fail_at);
    }
    if (is_last_read_failed)
    {
        (void)memset(buffer, 0xFF, length);
        return;
    }
    (void)memcpy(buffer, region_bytes(address, length), length);
}

static spi_transfer_status_t read_spi_status(int call_count)
{
    (void)call_count;
    return is_last_read_failed ? SPI_TRANSFER_TIMEOUT : SPI_TRANSFER_OK;
}

static int program_flash(uint32_t address, const void *buffer,
                          uint32_t length, int call_count)
{
    (void)call_count;
    if (is_replay_address(address))
    {
        uint8_t *target = region_bytes(address, length);
        const uint8_t *bytes = buffer;
        sync_calls++;
        if (sync_fails)
        {
            return W25QXX_RES_ERROR;
        }
        for (size_t index = 0U; index < length; index++)
        {
            target[index] &= bytes[index];
        }
        return W25QXX_RES_OK;
    }
    const size_t offset = flash_offset(address, length);
    program_calls++;
    if (program_fails || (failed_program_call == program_calls))
    {
        const uint8_t *bytes = buffer;
        const size_t written = (torn_program_bytes < length) ?
                                torn_program_bytes : length;
        for (size_t index = 0U; index < written; index++)
        {
            flash[offset + index] &= bytes[index];
        }
        return W25QXX_RES_ERROR;
    }
    if (silent_program_call == program_calls)
    {
        return W25QXX_RES_OK;
    }
    const uint8_t *bytes = buffer;
    TEST_ASSERT_TRUE(256U >= (address % 256U) + length);
    for (size_t index = 0U; index < length; index++)
    {
        flash[offset + index] &= bytes[index];
    }
    return W25QXX_RES_OK;
}

static int erase_flash(uint32_t address, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(0U, address % LOG_SECTOR_SIZE);
    if (is_replay_address(address))
    {
        if (sync_fails)
        {
            return W25QXX_RES_ERROR;
        }
        (void)memset(region_bytes(address, LOG_SECTOR_SIZE), 0xFF, LOG_SECTOR_SIZE);
        return W25QXX_RES_OK;
    }
    erase_calls++;
    if (erase_fails || (failed_erase_call == erase_calls) ||
        ((0U != last_good_erase_call) && (erase_calls > last_good_erase_call)))
    {
        return W25QXX_RES_ERROR;
    }
    (void)memset(&flash[flash_offset(address, LOG_SECTOR_SIZE)],
                 0xFF, LOG_SECTOR_SIZE);
    return W25QXX_RES_OK;
}

static void capture_char(int ch, int call_count)
{
    (void)call_count;
    TEST_ASSERT_TRUE(sizeof(output) > output_len + 1U);
    output[output_len] = (char)ch;
    output_len++;
    output[output_len] = '\0';
}

static log_config_t replay_log_config(void)
{
    const log_config_t config = {
        .base_addr    = IEC104_REPLAY_LOG_ADDR,
        .sector_count = IEC104_REPLAY_LOG_SIZE / IEC104_EVTLOG_SECTOR_SIZE,
        .payload_size = sizeof(iec104_evtlog_state_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    return config;
}

/* Flash'taki replay gunlugunun en yeni kaydi (yeniden acilista okunacak deger). */
static inline iec104_evtlog_state_t persisted_state(void)
{
    const log_config_t config = replay_log_config();
    log_ctx_t ctx;
    iec104_evtlog_state_t state = {0};
    bool is_found = false;

    TEST_ASSERT_EQUAL(LOG_OK, log_init(&ctx, &config));
    TEST_ASSERT_EQUAL(LOG_OK, log_read_newest(&ctx, &state, sizeof(state), &is_found));
    return state;
}

/* Sonraki acilis icin replay gunlugune dogrudan kayit yazar. */
static inline void store_replay_state(iec104_evtlog_state_t state)
{
    const log_config_t config = replay_log_config();
    log_ctx_t ctx;

    TEST_ASSERT_EQUAL(LOG_OK, log_init(&ctx, &config));
    TEST_ASSERT_EQUAL(LOG_OK, log_write_verified(&ctx, &state));
}

static inline void reboot_fixture(void)
{
    TEST_ASSERT_TRUE(iec104_event_log_init());
}

static void reset_fixture(void)
{
    (void)memset(flash, 0xFF, sizeof(flash));
    (void)memset(replay_flash, 0xFF, sizeof(replay_flash));
    program_fails = false;
    read_fails = false;
    is_last_read_failed = false;
    replay_read_count = 0U;
    replay_read_fail_at = 0U;
    erase_fails = false;
    sync_fails = false;
    program_calls = 0U;
    erase_calls = 0U;
    sync_calls = 0U;
    failed_program_call = 0U;
    failed_erase_call = 0U;
    last_good_erase_call = 0U;
    silent_program_call = 0U;
    torn_program_bytes = 0U;
    output_len = 0U;
    output[0] = '\0';
    w25qxx_read_buff_StubWithCallback(read_flash);
    spi_get_transfer_status_StubWithCallback(read_spi_status);
    w25qxx_page_write_StubWithCallback(program_flash);
    w25qxx_erase_sector_StubWithCallback(erase_flash);
    shell_register_command_IgnoreAndReturn(0);
    shell_putchr_StubWithCallback(capture_char);
    bsp_kick_wdt_Ignore();
    TEST_ASSERT_TRUE(iec104_event_log_init());
}


#endif

/*** end of file ***/
