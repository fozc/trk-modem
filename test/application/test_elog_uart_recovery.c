/*
 * test_elog_uart_recovery.c
 *
 *  Created on: Oct 19, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 *  Verify UART recovery records through the production elog writer.
 */
#include "unity.h"
#include "mock_bsp.h"
#include "mock_rtc.h"
TEST_SOURCE_FILE("xprintf.c")
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
/* Existing elog shell/64-bit host formatting exceptions only. */
#include "../../Application/elog.c"
#pragma GCC diagnostic pop

static uint32_t fake_tick;
static uint32_t writes;
static elog_entry_t last_entry;
static elog_entry_t stored_entry;
static bool storage_ready;
static bool drop_write;
static bool omit_readback;
static log_status_t write_result;
static log_status_t read_result;
static uint32_t reset_marker;

time32_t dt_conv_to_epoch(const datetime_t *date)
{
    TEST_ASSERT_NOT_NULL(date);
    return 1000U;
}

static uint32_t get_tick(int call_count)
{
    (void)call_count;
    return fake_tick;
}

bool log_is_initialized(const log_ctx_t *ctx)
{
    TEST_ASSERT_EQUAL_PTR(&elog_ctx, ctx);
    return storage_ready;
}

log_status_t log_get_next_seq(log_ctx_t *ctx, uint16_t *seq)
{
    TEST_ASSERT_EQUAL_PTR(&elog_ctx, ctx);
    if (!storage_ready)
    {
        return LOG_ERR_NOT_INITIALIZED;
    }
    *seq = (uint16_t)writes;
    return LOG_OK;
}

log_status_t log_write(log_ctx_t *ctx, const void *payload)
{
    TEST_ASSERT_EQUAL_PTR(&elog_ctx, ctx);
    last_entry = *(const elog_entry_t *)payload;
    writes++;
    if ((write_result == LOG_OK) && !drop_write)
    {
        stored_entry = last_entry;
    }
    return write_result;
}

log_status_t log_read_last(log_ctx_t *ctx, uint32_t count, log_visit_fn visit, void *user_ctx,
                            log_page_ctx_t *page)
{
    TEST_ASSERT_EQUAL_PTR(&elog_ctx, ctx);
    TEST_ASSERT_EQUAL_UINT32(1U, count);
    page->page_count = 0U;
    if ((read_result == LOG_OK) && !omit_readback)
    {
        visit(&stored_entry, sizeof(stored_entry), stored_entry.entry_id, user_ctx);
        page->page_count = 1U;
    }
    return read_result;
}

void setUp(void)
{
    fake_tick = 0U;
    writes = 0U;
    last_entry = (elog_entry_t){0};
    stored_entry = (elog_entry_t){0};
    storage_ready = true;
    drop_write = false;
    omit_readback = false;
    write_result = LOG_OK;
    read_result = LOG_OK;
    bsp_get_tick_Stub(get_tick);
    rtc_now_IgnoreAndReturn((rtc_t){0});
    rtc_hw_is_valid_IgnoreAndReturn(true);
}

void test_din_and_relay_transitions_write_readable_records(void)
{
    elog_log_din_change(4U, true);
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_DIN_CHANGE, stored_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_INFO, stored_entry.level);
    TEST_ASSERT_EQUAL_STRING("DIN_CHANGE", elog_code_to_string((elog_code_t)stored_entry.code));
    TEST_ASSERT_EQUAL_STRING("DIN4=1", elog_info_to_text(&stored_entry));

    elog_log_relay_change(2U, false);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_RELAY_CHANGE, stored_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_INFO, stored_entry.level);
    TEST_ASSERT_EQUAL_STRING("RELAY_CHANGE", elog_code_to_string((elog_code_t)stored_entry.code));
    TEST_ASSERT_EQUAL_STRING("relay 2 PWM command OFF", elog_info_to_text(&stored_entry));
}

void tearDown(void)
{
}

static uint32_t read_reset_marker(uint32_t dr, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(RTC_BKPR_PERIODIC_RESET_DR, dr);
    return reset_marker;
}

static void write_reset_marker(uint32_t dr, uint32_t value, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(RTC_BKPR_PERIODIC_RESET_DR, dr);
    TEST_ASSERT_EQUAL_UINT32(0U, value);
    reset_marker = value;
}

static void set_reset_marker(uint32_t marker)
{
    reset_marker = marker;
    rtc_bkpr_read_StubWithCallback(read_reset_marker);
    rtc_bkpr_write_StubWithCallback(write_reset_marker);
}

void test_periodic_reset_marker_is_recorded_and_consumed_once(void)
{
    set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC);
    elog_log_reset_cause(0x08U, 0x12345678U, false);
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_SYSTEM_RESET_CAUSE, last_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_INFO, last_entry.level);
    TEST_ASSERT_EQUAL_UINT8(1U, last_entry.info[9]);
    TEST_ASSERT_EQUAL_STRING("SFT raw=0x12345678 normal periodic", elog_info_to_text(&last_entry));
    TEST_ASSERT_EQUAL_UINT32(0U, reset_marker);

    /* The next boot has no marker; an ordinary SFT must remain ordinary. */
    elog_log_reset_cause(0x08U, 0x12345678U, false);
    TEST_ASSERT_EQUAL_UINT8(0U, last_entry.info[9]);
    TEST_ASSERT_EQUAL_STRING("SFT raw=0x12345678 normal", elog_info_to_text(&last_entry));
}

void test_periodic_reset_marker_accepts_pin_with_software_reset(void)
{
    set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC);
    elog_log_reset_cause(0x0CU, 0U, false);
    TEST_ASSERT_EQUAL_STRING("PIN|SFT raw=0x00000000 normal periodic", elog_info_to_text(&last_entry));
}

void test_periodic_reset_marker_rejects_other_or_unknown_reset_causes(void)
{
    const uint32_t flags[] = {0U, 0x01U, 0x02U, 0x04U, 0x10U, 0x20U, 0x40U, 0x80U, 0x100U,
                              0x09U, 0x0AU, 0x18U, 0x28U, 0x48U, 0x88U, 0x108U, 0x80000008U};
    for (size_t i = 0U; i < sizeof(flags) / sizeof(flags[0]); i++)
    {
        set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC);
        elog_log_reset_cause(flags[i], 0U, (flags[i] & 0x72U) != 0U);
        TEST_ASSERT_EQUAL_UINT8(0U, last_entry.info[9]);
        TEST_ASSERT_NULL(strstr(elog_info_to_text(&last_entry), "periodic"));
        TEST_ASSERT_EQUAL_HEX32(flags[i], elog_rd_be32(last_entry.info));
        TEST_ASSERT_EQUAL_UINT32(0U, reset_marker);
    }
}

void test_invalid_periodic_marker_or_abnormal_reset_is_not_periodic(void)
{
    set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC ^ 1U);
    elog_log_reset_cause(0x08U, 0U, false);
    TEST_ASSERT_EQUAL_UINT8(0U, last_entry.info[9]);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_marker);
    set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC);
    elog_log_reset_cause(0x08U, 0U, true);
    TEST_ASSERT_EQUAL_UINT8(0U, last_entry.info[9]);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_WARN, last_entry.level);
}

void test_reset_marker_is_cleared_even_when_log_storage_is_unavailable(void)
{
    storage_ready = false;
    set_reset_marker(RTC_BKPR_PERIODIC_RESET_MAGIC);
    elog_log_reset_cause(0x08U, 0U, false);
    TEST_ASSERT_EQUAL_UINT32(0U, writes);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_marker);
}

void test_legacy_reset_record_has_no_periodic_suffix(void)
{
    const elog_entry_t legacy = {.code = ELOG_SYSTEM_RESET_CAUSE, .info = {0U, 0U, 0U, 8U}};
    TEST_ASSERT_EQUAL_STRING("SFT raw=0x00000000 normal", elog_info_to_text(&legacy));
}

void test_uart_recovery_payload_outcome_changes_and_per_port_rate_limit(void)
{
    elog_log_uart_recovery(1U, false, 0x10203040U, 0x50607080U);
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_UART_TX_RECOVERY, last_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_ERROR, last_entry.level);
    TEST_ASSERT_EQUAL_UINT32(1000U, last_entry.timestamp);
    static const uint8_t expected[] =
    {
        1U, 0U, 0x10U, 0x20U, 0x30U, 0x40U,
        0x50U, 0x60U, 0x70U, 0x80U
    };
    TEST_ASSERT_EQUAL_MEMORY(expected, last_entry.info, sizeof(expected));
    elog_log_uart_recovery(1U, false, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    fake_tick = 10U;
    elog_log_uart_recovery(1U, true, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_WARN, last_entry.level);
    TEST_ASSERT_EQUAL_UINT8(1U, last_entry.info[1]);
    fake_tick = 60009U;
    elog_log_uart_recovery(1U, true, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
    fake_tick++;
    elog_log_uart_recovery(1U, true, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(3U, writes);
    fake_tick = UINT32_MAX - 20U;
    elog_log_uart_recovery(4U, false, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(4U, writes);
    fake_tick = 10U;
    elog_log_uart_recovery(4U, false, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(4U, writes);
    fake_tick = 59980U;
    elog_log_uart_recovery(4U, false, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(5U, writes);
}

void test_uart_recovery_rejects_unknown_ports_without_writing(void)
{
    elog_log_uart_recovery(0U, false, 0U, 0U);
    elog_log_uart_recovery(3U, false, 0U, 0U);
    TEST_ASSERT_EQUAL_UINT32(0U, writes);
}

void test_rf_trip_failure_edges_use_real_elog_writer_and_decoder(void)
{
    elog_log_rf_trip_failure(1U, 2U, true);
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_RF_TRIP_FAILURE, last_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_ERROR, last_entry.level);
    TEST_ASSERT_EQUAL_UINT32(1000U, last_entry.timestamp);
    const uint8_t expected[3] = {1U, 2U, 1U};
    TEST_ASSERT_EQUAL_MEMORY(expected, last_entry.info, sizeof(expected));
    TEST_ASSERT_EQUAL_STRING("RF feeder=1 phase=2 active", elog_info_to_text(&last_entry));
    elog_log_rf_trip_failure(1U, 2U, false);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_INFO, last_entry.level);
    TEST_ASSERT_EQUAL_STRING("RF feeder=1 phase=2 cleared", elog_info_to_text(&last_entry));
    elog_log_rf_trip_failure(0U, 2U, true);
    elog_log_rf_trip_failure(5U, 2U, true);
    elog_log_rf_trip_failure(1U, 0U, true);
    elog_log_rf_trip_failure(1U, 4U, true);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
}

void test_operator_ack_uses_real_elog_writer_and_decodes_identity_and_ongoing_state(void)
{
    uint8_t info[16] = {1U, 2U, 1U, 1U, 105U, 3U, 123U, 0U, 0x40U, 0xE2U, 1U, 0U};
    elog_add(ELOG_RF_ALARM_ACK, ELOG_LEVEL_INFO, info, sizeof(info));
    TEST_ASSERT_EQUAL_UINT32(1U, writes);
    TEST_ASSERT_EQUAL_UINT8(ELOG_RF_ALARM_ACK, last_entry.code);
    TEST_ASSERT_EQUAL_UINT32(1000U, last_entry.timestamp);
    TEST_ASSERT_EQUAL_MEMORY(info, last_entry.info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("RF F1 Ph2 ack web/admin event=105 boot=123 up=123456 ongoing",
                              elog_info_to_text(&last_entry));
    info[5] = 1U;
    elog_add(ELOG_RF_ALARM_ACK, ELOG_LEVEL_INFO, info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("RF F1 Ph2 ack web/admin event=105 boot=123 up=123456 closed",
                              elog_info_to_text(&last_entry));
}

void test_rf_commit_audit_contains_time_identity_crc_and_requires_readback(void)
{
    TEST_ASSERT_TRUE(elog_log_rf_commit(3U, 1U, 17U, 0xABCDU));
    TEST_ASSERT_EQUAL_UINT8(ELOG_RF_CFG_COMMIT, last_entry.code);
    TEST_ASSERT_EQUAL_UINT32(1000U, last_entry.timestamp);
    const uint8_t expected[] = {3U, 1U, 17U, 0xCDU, 0xABU, 1U};
    TEST_ASSERT_EQUAL_MEMORY(expected, last_entry.info, sizeof(expected));
    TEST_ASSERT_EQUAL_MEMORY(&last_entry, &stored_entry, sizeof(last_entry));
    TEST_ASSERT_EQUAL_STRING("RF COMMIT intent line=3 feeder=1 group=17 cfg_crc=ABCD clock=valid",
                              elog_info_to_text(&last_entry));
    rtc_hw_is_valid_IgnoreAndReturn(false);
    TEST_ASSERT_TRUE(elog_log_rf_commit(3U, 1U, 18U, 0x1234U));
    TEST_ASSERT_EQUAL_UINT32(0U, last_entry.timestamp);
    TEST_ASSERT_EQUAL_UINT8(0U, last_entry.info[5]);
}

void test_rf_commit_audit_rejects_invalid_identity_and_storage_failures(void)
{
    TEST_ASSERT_FALSE(elog_log_rf_commit(0U, 1U, 1U, 0U));
    TEST_ASSERT_FALSE(elog_log_rf_commit(8U, 1U, 1U, 0U));
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 0U, 1U, 0U));
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 5U, 1U, 0U));
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(0U, writes);
    storage_ready = false;
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 1U, 0U));
    TEST_ASSERT_EQUAL_UINT32(0U, writes);
    storage_ready = true;
    write_result = LOG_ERR_FLASH_PROGRAM;
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 1U, 0U));
    write_result = LOG_OK;
    read_result = LOG_ERR_FLASH_READ;
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 1U, 0U));
    read_result = LOG_OK;
    omit_readback = true;
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 1U, 0U));
}

void test_rf_commit_audit_does_not_accept_an_identical_older_entry_after_silent_write_loss(void)
{
    TEST_ASSERT_TRUE(elog_log_rf_commit(1U, 1U, 1U, 0x1234U));
    drop_write = true;
    TEST_ASSERT_FALSE(elog_log_rf_commit(1U, 1U, 1U, 0x1234U));
    TEST_ASSERT_EQUAL_UINT16(0U, stored_entry.entry_id);
    TEST_ASSERT_EQUAL_UINT16(1U, last_entry.entry_id);
}

void test_rf_maintenance_uses_real_writer_and_distinguishes_hub_and_ay(void)
{
    elog_log_rf_maintenance(ELOG_RF_MAINTENANCE_AY, 1U, 3U, 6U, 0xABCDU);
    TEST_ASSERT_EQUAL_UINT8(ELOG_RF_MAINTENANCE, last_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_ERROR, last_entry.level);
    const uint8_t expected[] = {2U, 1U, 3U, 6U, 0xCDU, 0xABU};
    TEST_ASSERT_EQUAL_MEMORY(expected, last_entry.info, sizeof(expected));
    TEST_ASSERT_EQUAL_STRING("RF maintenance AY feeder=1 phase=3 code=6 hash=ABCD; contact Bolatex",
                              elog_info_to_text(&last_entry));
    elog_log_rf_maintenance(ELOG_RF_MAINTENANCE_MH, 0U, 0U, 4U, 0U);
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&last_entry), "maintenance MH"));
    elog_log_rf_maintenance((elog_rf_maintenance_kind_t)3U, 0U, 0U, 4U, 0U);
    TEST_ASSERT_EQUAL_UINT32(2U, writes);
}

void test_battery_command_audit_preserves_timestamp_raw_report_and_honest_outcome(void)
{
    const uint8_t accepted[] = {0xE6U, 5U, 42U, UINT8_MAX, 0U, 0U};
    elog_add(ELOG_PWR_BATTERY_COMMAND, ELOG_LEVEL_INFO, accepted, sizeof(accepted));
    TEST_ASSERT_EQUAL_UINT32(1000U, stored_entry.timestamp);
    TEST_ASSERT_EQUAL_MEMORY(accepted, stored_entry.info, sizeof(accepted));
    TEST_ASSERT_EQUAL_STRING("PWR_BATTERY_COMMAND", elog_code_to_string(ELOG_PWR_BATTERY_COMMAND));
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&stored_entry), "accepted; result pending"));
    TEST_ASSERT_NULL(strstr(elog_info_to_text(&stored_entry), "applied"));
    uint8_t report[] = {0xE7U, 5U, 43U, UINT8_MAX, 2U, 4U};
    elog_add(ELOG_PWR_BATTERY_COMMAND, ELOG_LEVEL_WARN, report, sizeof(report));
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&stored_entry), "not confirmed"));
    report[5] = 8U;
    elog_add(ELOG_PWR_BATTERY_COMMAND, ELOG_LEVEL_INFO, report, sizeof(report));
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&stored_entry), "applied"));
    report[5] = 0U;
    report[3] = 0U;
    elog_add(ELOG_PWR_BATTERY_COMMAND, ELOG_LEVEL_INFO, report, sizeof(report));
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&stored_entry), "applied"));
    report[3] = 2U;
    elog_add(ELOG_PWR_BATTERY_COMMAND, ELOG_LEVEL_WARN, report, sizeof(report));
    TEST_ASSERT_NOT_NULL(strstr(elog_info_to_text(&stored_entry), "not confirmed"));
    TEST_ASSERT_EQUAL_UINT32(5U, writes);
}

void test_power_panic_writer_preserves_reason_and_severity(void)
{
    elog_log_power_panic(ELOG_POWER_PANIC_STARTUP_LOW);
    TEST_ASSERT_EQUAL_UINT8(ELOG_PWR_PANIC, stored_entry.code);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_ERROR, stored_entry.level);
    TEST_ASSERT_EQUAL_UINT32(1000U, stored_entry.timestamp);
    TEST_ASSERT_EQUAL_UINT8(ELOG_POWER_PANIC_STARTUP_LOW, stored_entry.info[0]);
    TEST_ASSERT_EQUAL_STRING("startup_low; input LOW at startup", elog_info_to_text(&stored_entry));
    elog_log_power_panic(ELOG_POWER_PANIC_FALLING_EDGE);
    TEST_ASSERT_EQUAL_UINT8(ELOG_LEVEL_ERROR, stored_entry.level);
    TEST_ASSERT_EQUAL_STRING("falling_edge; new LOW edge observed", elog_info_to_text(&stored_entry));
}

void test_legacy_power_records_do_not_invent_an_observation_reason(void)
{
    elog_add(ELOG_PWR_PANIC, ELOG_LEVEL_ERROR, NULL, 0U);
    TEST_ASSERT_EQUAL_STRING("reason=unknown (0)", elog_info_to_text(&stored_entry));
    uint8_t info[16] = {0xE1U};
    info[3] = 198U;
    info[5] = 73U;
    info[8] = 1U;
    info[9] = 0x90U;
    info[10] = 8U;
    elog_add(ELOG_PWR_SCP_ALARM, ELOG_LEVEL_ERROR, info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("SCP E1 unknown seq=198 active=00089001 prev=00000000 session=73",
                             elog_info_to_text(&stored_entry));
}

void test_power_summary_snapshot_and_change_decode_without_geometry_changes(void)
{
    uint8_t info[16] = {0xE1U, ELOG_POWER_SUMMARY_SNAPSHOT};
    info[3] = 198U;
    info[5] = 73U;
    info[8] = 1U;
    info[9] = 0x90U;
    info[10] = 8U;
    elog_add(ELOG_PWR_SCP_ALARM, ELOG_LEVEL_ERROR, info, sizeof(info));
    TEST_ASSERT_EQUAL_MEMORY(info, stored_entry.info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("SCP E1 snapshot seq=198 active=00089001 prev=unknown session=73",
                             elog_info_to_text(&stored_entry));
    info[1] = ELOG_POWER_SUMMARY_CHANGE;
    info[8] = 0U;
    info[9] = 0U;
    info[10] = 0U;
    info[12] = 1U;
    info[13] = 0x90U;
    info[14] = 8U;
    elog_add(ELOG_PWR_SCP_ALARM, ELOG_LEVEL_INFO, info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("SCP E1 change seq=198 active=00000000 prev=00089001 session=73",
                             elog_info_to_text(&stored_entry));
}

void test_power_e3_event_fields_keep_their_original_meaning(void)
{
    uint8_t info[16] = {0xE3U, 4U, 1U, 42U};
    info[7] = 73U;
    info[8] = 16U;
    elog_add(ELOG_PWR_SCP_ALARM, ELOG_LEVEL_WARN, info, sizeof(info));
    TEST_ASSERT_EQUAL_STRING("SCP E3 code=4 state=1 seq=42 active=00000010 prev=00000000 session=73",
                             elog_info_to_text(&stored_entry));
}

/* ------------------------------------------- NVRAM blok teshis kaydi */

typedef struct
{
    nvram_result_t  result;
    nvram_health_t  previous_health;
    nvram_health_t  health;
} nvram_case_t;

static void assert_nvram_record(uint16_t block_id, const nvram_case_t *item, elog_level_t level)
{
    TEST_ASSERT_EQUAL_UINT8(ELOG_SYSTEM_NVRAM_BLOCK, stored_entry.code);
    TEST_ASSERT_EQUAL_UINT8(level, stored_entry.level);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)(block_id >> 8U), stored_entry.info[0]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)block_id, stored_entry.info[1]);
    TEST_ASSERT_EQUAL_UINT8(item->result, stored_entry.info[2]);
    TEST_ASSERT_EQUAL_UINT8(item->health, stored_entry.info[3]);
}

/* Bos Flash, saglam kopyalar, basarili onarim, tekrarlanan tek kopya ve
 * kilitli bloga yeni deneme kayit uretmez. */
void test_nvram_block_normal_repaired_repeated_and_locked_states_are_silent(void)
{
    const nvram_case_t silent[] =
    {
        {NVRAM_DEFAULTS_LOADED, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_OK, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_REDUNDANT},
        {NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_REDUNDANT},
        {NVRAM_OK, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_REDUNDANT},
        {NVRAM_OK, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_WRITE, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_WRITE, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_ERR_LOCKED, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_ERR_LOCKED, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_LOCKED, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_REDUNDANT},
    };

    for (size_t i = 0U; i < (sizeof(silent) / sizeof(silent[0])); i++) {
        elog_log_nvram_block(1U, silent[i].result, silent[i].previous_health, silent[i].health);
    }

    TEST_ASSERT_EQUAL_UINT32(0U, writes);
}

/* Ilk kayit (NOT_PERSISTED), acilis ve iki kopyali durumdan tek kopyaya
 * her ilk gecis tek WARN kaydidir. */
void test_nvram_block_first_single_copy_transition_writes_one_warning(void)
{
    const nvram_case_t warnings[] =
    {
        {NVRAM_OK, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_OK, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_WRITE, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_SINGLE_COPY},
    };

    for (size_t i = 0U; i < (sizeof(warnings) / sizeof(warnings[0])); i++)
    {
        elog_log_nvram_block(18U, warnings[i].result, warnings[i].previous_health, warnings[i].health);
        TEST_ASSERT_EQUAL_UINT32(i + 1U, writes);
        assert_nvram_record(18U, &warnings[i], ELOG_LEVEL_WARN);
    }
}

/* Yukleme hatalari ve her UNCERTAIN, saglik degismese de tek ERROR'dir;
 * ERROR, ayni islemdeki tek kopya uyarisinin onune gecer. */
void test_nvram_block_load_failures_and_every_uncertain_write_one_error(void)
{
    const nvram_case_t errors[] =
    {
        {NVRAM_ERR_CORRUPT, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_ERR_READ, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_VERSION, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_ERR_PARAM, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_UNKNOWN},
        {NVRAM_ERR_UNCERTAIN, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_NOT_PERSISTED},
        {NVRAM_ERR_UNCERTAIN, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_SINGLE_COPY},
        {NVRAM_ERR_UNCERTAIN, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_SINGLE_COPY},
    };

    for (size_t i = 0U; i < (sizeof(errors) / sizeof(errors[0])); i++)
    {
        elog_log_nvram_block(2U, errors[i].result, errors[i].previous_health, errors[i].health);
        TEST_ASSERT_EQUAL_UINT32(i + 1U, writes);
        assert_nvram_record(2U, &errors[i], ELOG_LEVEL_ERROR);
    }
}

void test_nvram_block_record_decodes_and_legacy_recovery_text_is_kept(void)
{
    elog_log_nvram_block(17U, NVRAM_ERR_UNCERTAIN, NVRAM_HEALTH_SINGLE_COPY, NVRAM_HEALTH_SINGLE_COPY);

    TEST_ASSERT_EQUAL_STRING("NVRAM_BLOCK", elog_code_to_string((elog_code_t)stored_entry.code));
    TEST_ASSERT_EQUAL_STRING("block=17 result=UNCERTAIN health=SINGLE_COPY", elog_info_to_text(&stored_entry));

    /* Eski NVRAM'in Flash'ta kalan kaydi ayni metinle cozulur. */
    elog_entry_t legacy = {.level = ELOG_LEVEL_ERROR, .code = ELOG_SYSTEM_NVRAM_RECOVERED};

    legacy.info[0] = ELOG_NVRAM_RESTORED_FROM_BACKUP;
    legacy.info[1] = 0x12U;
    legacy.info[2] = 0x34U;
    legacy.info[3] = 0x56U;
    legacy.info[4] = 0x78U;
    TEST_ASSERT_EQUAL_STRING("NVRAM_RECOVERED", elog_code_to_string(ELOG_SYSTEM_NVRAM_RECOVERED));
    TEST_ASSERT_EQUAL_STRING("backup stored=0x12345678 calc=0x00000000", elog_info_to_text(&legacy));
}

void test_nvram_block_unavailable_log_storage_writes_nothing(void)
{
    storage_ready = false;

    elog_log_nvram_block(1U, NVRAM_ERR_CORRUPT, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_NOT_PERSISTED);

    TEST_ASSERT_EQUAL_UINT32(0U, writes);
}

/*** end of file ***/
