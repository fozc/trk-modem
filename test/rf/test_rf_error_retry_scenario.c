/*
 * test_rf_error_retry_scenario.c
 *
 *  Created on: Oct 4, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Verify RF dispatch, bounded retries and startup/inventory flows.
 */
#include "unity.h"
#include "mock_elog.h"
TEST_SOURCE_FILE("json.c")
#include "console_log_enabled.h"
#include "shell_log_enabled.h"
#define CSLOG_MODULE LOG_MOD_RF
#include "mock_bsp.h"
#include "mock_bsp_rf_reset.h"
#include "scp.h"
#include "scp_endian.h"
#include "cobs.h"
#include "rf_scp.h"
#include "rf_scp_codec.h"
#include "rf.h"
#include "rf_dummy.h"
#include "rf_monitor_json.h"
#include "mock_rf_events.h"
#include "mock_rf_alarm.h"
#include "mock_rf_group.h"
#include "mock_rf_apply.h"
#include "mock_console_logger.h"
#include "mock_power_board_scp.h"
#include "mock_power_board_control.h"
#include "../fixtures/rf_scp_vectors.h"
#include <string.h>

TEST_SOURCE_FILE("rf_scp_codec.c")
TEST_SOURCE_FILE("rf_faults.c")
TEST_SOURCE_FILE("rf_discovery.c")
TEST_SOURCE_FILE("ring_buff.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("rf.c")
TEST_SOURCE_FILE("rf_dummy.c")
TEST_SOURCE_FILE("rf_monitor_json.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("rf_log.c")

static uint32_t fake_tick;
static bool bridge_enabled;
static bool rtc_valid;
static bsp_rtc_t fake_rtc;
static log_lvl_t console_level;
static char console_output[2048];
static size_t console_length;
static char shell_output[8192];
static size_t shell_length;
static scp_packet_t captured_notification(uint8_t cmd);
static void load_one_phase(void);
static void put_u32(uint8_t *bytes, uint32_t value);

static void capture_console(int character)
{
    if ((sizeof(console_output) - 1U) > console_length)
    {
        console_output[console_length] = (char)character;
        console_length++;
        console_output[console_length] = '\0';
    }
}

static bool console_level_enabled(log_mod_t module, log_lvl_t min_level,
                                  int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_INT(LOG_MOD_RF, module);
    return console_level >= min_level;
}

void rtc_print_now(void);
void rtc_print_now(void)
{
}

uint32_t HAL_GetTick(void);
uint32_t HAL_GetTick(void)
{
    return fake_tick;
}

#include "../../Application/rf/rf_comm.c"
#include "../../Application/rf/rf_inventory.c"
#include "../../Application/shell/rf_shell.c"
#include "../../contiki-kernel/sys/timer.c"

void shell_putchr(int character)
{
    if ((sizeof(shell_output) - 1U) > shell_length)
    {
        shell_output[shell_length] = (char)character;
        shell_length++;
        shell_output[shell_length] = '\0';
    }
}

const fw_info_t *boot_get_installed_fw_info(void)
{
    static const fw_info_t image = {0};
    return &image;
}

clock_time_t clock_time(void)
{
    return fake_tick;
}

bool rtc_hw_is_valid(void)
{
    return rtc_valid;
}

static bsp_rtc_t read_rtc(int call_count)
{
    (void)call_count;
    return fake_rtc;
}

bool rf_uart_bridge_is_enabled(void)
{
    return bridge_enabled;
}

static scp_t hub_receiver;
static scp_packet_t transmitted;
static uint32_t transmit_calls;
static uint32_t done_calls;
static scp_cmd_result_t done_result;
static scp_packet_t done_packet;
static bool has_done_packet;
static rf_feeder_t feeder;
static rf_inventory_journal_t journal;
static rf_inventory_journal_t persisted_journal;
static rf_feeder_t *staged_feeder;
static rf_feeder_t move_staging;
/* rf_store_sync sonucu: 0 iki kopya, 1 yedek eksik, -1 hata. */
static int journal_sync_result;
static rf_inventory_journal_t journal_at_stage;
static bool is_journal_staged;
static uint8_t terminal_level;

uint8_t shell_get_session_level(void)
{
    return terminal_level;
}

/* Gunluk sahtesi: adaydaki degisiklik ayni nesnede yapilir; basarisiz
 * kayitta aday acilisindaki degere doner (uretimde aday atilir). */
const rf_inventory_journal_t *rf_store_get_journal(void)
{
    return &journal;
}

rf_inventory_journal_t *rf_store_get_journal_mutable(void)
{
    return (staged_feeder != NULL) ? &journal : NULL;
}

rf_feeder_t *rf_store_get_mutable(feeder_id_t index)
{
    if ((0U == index) && (NULL != staged_feeder))
    {
        return staged_feeder;
    }
    return (rf_feeder_t *)rf_store_get(index);
}

bool rf_store_stage_begin(void)
{
    if (staged_feeder != NULL)
    {
        return false;
    }
    move_staging = feeder;
    staged_feeder = &move_staging;
    journal_at_stage = journal;
    is_journal_staged = true;
    return true;
}

void rf_store_stage_abort(void)
{
    if (is_journal_staged)
    {
        journal = journal_at_stage;
    }
    is_journal_staged = false;
    staged_feeder = NULL;
}

int rf_store_sync(void)
{
    if ((staged_feeder == NULL) || (journal_sync_result < 0))
    {
        rf_store_stage_abort();
        return -1;
    }
    persisted_journal = journal;
    feeder = *staged_feeder;
    staged_feeder = NULL;
    is_journal_staged = false;
    return journal_sync_result;
}
static rf_feeder_t second_feeder;
static rf_feeder_t extra_feeders[MAX_POWER_LINE_COUNT - 2U];
static uint32_t event_notify_calls;
static rf_scp_message_t event_notification;

static void capture_event_notification(const rf_scp_message_t *message,
                                        int call_count)
{
    (void)call_count;
    event_notification = *message;
    event_notify_calls++;
}

static void capture_frame(const uint8_t *frame, size_t length)
{
    for (size_t index = 0U; index < length; index++)
    {
        scp_process_byte(&hub_receiver, frame[index]);
    }
    const scp_packet_t *packet = scp_get_packet(&hub_receiver);
    TEST_ASSERT_NOT_NULL(packet);
    transmitted = *packet;
    transmit_calls++;
    scp_packet_done(&hub_receiver);
}

static void command_done(scp_cmd_result_t result, const scp_packet_t *packet)
{
    has_done_packet = (NULL != packet);
    if (NULL != packet)
    {
        done_packet = *packet;
    }
    done_calls++;
    done_result = result;
}

const rf_feeder_t *rf_store_get(feeder_id_t index)
{
    switch (index)
    {
        case 0U: return &feeder;
        case 1U: return &second_feeder;
        default:
            if (MAX_POWER_LINE_COUNT > index)
            {
                return &extra_feeders[(size_t)index - 2U];
            }
            return NULL;
    }
}

bool rf_eui64_is_zero(const uint8_t eui[RF_EUI64_LEN])
{
    for (size_t index = 0U; index < RF_EUI64_LEN; index++)
    {
        if (0U != eui[index])
        {
            return false;
        }
    }
    return true;
}

/* rf_config boundary: this scenario owns its feeder store above. */
void rf_eui64_to_hex(const uint8_t eui[RF_EUI64_LEN],
                      char out[RF_EUI64_HEX_LEN])
{
    (void)xsnprintf(out, RF_EUI64_HEX_LEN,
        "%02X%02X%02X%02X%02X%02X%02X%02X",
        (unsigned)eui[0], (unsigned)eui[1], (unsigned)eui[2], (unsigned)eui[3],
        (unsigned)eui[4], (unsigned)eui[5], (unsigned)eui[6], (unsigned)eui[7]);
}

static void deliver_response(uint8_t type, uint8_t error)
{
    scp_packet_t packet = {0};
    packet.dst = RF_SCP_ADDR_RTU;
    packet.src = RF_SCP_ADDR_HUB;
    packet.type = type;
    packet.cmd = cmd_ctx.last_req.cmd;
    packet.seq = cmd_ctx.last_req.seq;
    if (SCP_TYPE_ERROR == type)
    {
        packet.data_len = 1U;
        packet.data[0] = error;
    }
    else if (RF_SCP_CMD_GET_STATUS == packet.cmd)
    {
        packet.data_len = RF_SCP_STATUS_BODY_LEN;
    }
    else if (RF_SCP_CMD_PWR_TELEMETRY == packet.cmd)
    {
        packet.data_len = 96U;
    }
    else
    {
        /* Remaining ACKs used here have no body. */
    }
    scp_on_response(&packet);
}

static bool allow_inventory;
static bool group_active;
static bool events_drained;
static uint32_t drained_total;

static bool inventory_allowed(int call_count)
{
    (void)call_count;
    return allow_inventory;
}

static bool config_active(int call_count)
{
    (void)call_count;
    return group_active;
}

static bool drained_events(uint32_t *total, int call_count)
{
    (void)call_count;
    if (events_drained)
    {
        *total = drained_total;
    }
    return events_drained;
}

static bool protect_inventory(int call_count)
{
    (void)call_count;
    /* This suite tests the boot/time bridge. Actual HEAD/CONSUME
     * protection is exercised by test_rf_events. */
    rf_inventory_start();
    return true;
}

void setUp(void)
{
    elog_log_rf_maintenance_Ignore();
    console_level = LOG_LVL_OFF;
    console_length = 0U;
    console_output[0] = '\0';
    shell_length = 0U;
    shell_output[0] = '\0';
    xdev_out(capture_console);
    console_logger_level_enabled_StubWithCallback(console_level_enabled);
    journal = (rf_inventory_journal_t){0};
    persisted_journal = journal;
    terminal_level = SHELL_LVL_USER;
    staged_feeder = NULL;
    is_journal_staged = false;
    journal_sync_result = 0;
    rf_alarm_init_Ignore();
    rf_alarm_live_Ignore();
    rf_alarm_process_Ignore();
    rf_alarm_is_idle_IgnoreAndReturn(true);
    rf_events_drain_reason_IgnoreAndReturn("mh_records");
    rf_events_request_drain_Ignore();
    rf_events_finish_drain_Ignore();
    allow_inventory = true;
    group_active = false;
    events_drained = true;
    drained_total = 0U;
    rf_events_drain_complete_StubWithCallback(drained_events);
    rf_events_inventory_allowed_StubWithCallback(inventory_allowed);
    rf_group_is_active_StubWithCallback(config_active);
    rf_events_init_Ignore();
    rf_events_storage_degraded_IgnoreAndReturn(false);
    rf_events_store_waiting_IgnoreAndReturn(false);
    rf_events_boot_protect_StubWithCallback(protect_inventory);
    rf_group_init_Ignore();
    rf_apply_init_Ignore();
    rf_apply_process_Ignore();
    rf_apply_hub_restarted_Ignore();
    rf_apply_is_running_IgnoreAndReturn(false);
    power_board_scp_hub_restarted_Ignore();
    power_board_control_hub_restarted_Ignore();
    power_board_control_process_Ignore();
    power_board_handle_command_result_IgnoreAndReturn(true);
    power_board_handle_raw_IgnoreAndReturn(true);
    power_board_scp_process_Ignore();
    power_board_capture_summary_raw_Ignore();
    power_board_handle_summary_IgnoreAndReturn(true);
    power_board_handle_alarm_IgnoreAndReturn(true);
    rf_group_hub_restarted_Ignore();
    rf_group_process_Ignore();
    rf_group_handle_status_IgnoreAndReturn(true);
    rf_events_notify_StubWithCallback(capture_event_notification);
    rf_events_process_Ignore();
    fake_tick = 0U;
    reset_asserted = false;
    event_notify_calls = 0U;
    bridge_enabled = false;
    transmit_calls = 0U;
    done_calls = 0U;
    done_result = SCP_CMD_OK;
    has_done_packet = false;
    memset(&done_packet, 0, sizeof(done_packet));
    memset(&cmd_ctx, 0, sizeof(cmd_ctx));
    cmd_next_seq = 1U;
    rf_inventory_reset();
    rf_init();
    memset(&feeder, 0, sizeof(feeder));
    memset(&second_feeder, 0, sizeof(second_feeder));
    memset(extra_feeders, 0, sizeof(extra_feeders));
    feeder.in_use = true;
    feeder.config.fider_id = 1U;
    feeder.config.zone_id = 1U;
    second_feeder.config.zone_id = 1U;
    feeder.r_eui64[0] = 0x11U;
    time_sync_pending = false;
    time_sync_boot = false;
    time_sync_timer_started = false;
    liveness_timer_started = false;
    hub_major = RF_SCP_MAJOR_EXPECTED;
    hub_boot_received = true;
    rtc_valid = true;
    fake_rtc = (bsp_rtc_t)
    {
        .millisec = 123U, .second = 59U, .minute = 59U, .hour = 23U,
        .day = 5U, .month = 10U, .year = 26U
    };
    bsp_get_datetime_StubWithCallback(read_rtc);
    rf_discovery_reset();
    TEST_ASSERT_TRUE(rbuff_init(&rx_ring, rx_buff, sizeof(rx_buff)));
    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK,
        scp_init(&hub_receiver, RF_SCP_ADDR_HUB, NULL, HAL_GetTick, 100U));
    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK,
        scp_init(&scp_ctx, RF_SCP_ADDR_RTU, capture_frame, HAL_GetTick, 100U));
}

void tearDown(void)
{
    xdev_out(NULL);
}

void test_not_available_waits_then_uses_new_seq_with_shared_budget(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_PWR_TELEMETRY,
        NULL, 0U, 500U, 2U, command_done));
    const scp_packet_t first = transmitted;
    for (uint8_t retry = 0U; retry < 2U; retry++)
    {
        fake_tick += 100U;
        deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_NOT_AVAILABLE);
        TEST_ASSERT_TRUE(cmd_ctx.retry_pending);
        TEST_ASSERT_EQUAL_UINT32(1U + retry, transmit_calls);
        fake_tick += 500U;
        scp_process(fake_tick);
        TEST_ASSERT_EQUAL_UINT32(2U + retry, transmit_calls);
        TEST_ASSERT_EQUAL_UINT8(first.seq + 1U + retry, transmitted.seq);
        TEST_ASSERT_EQUAL_UINT8(first.cmd, transmitted.cmd);
        TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
        TEST_ASSERT_FALSE(scp_is_free());
        TEST_ASSERT_EQUAL_UINT8(1U - retry, cmd_ctx.retries_left);
        TEST_ASSERT_EQUAL_UINT32(fake_tick + 500U, cmd_ctx.deadline_ms);
    }
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_NOT_AVAILABLE);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT8(0U, cmd_ctx.retries_left);
    scp_process(5000U);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

static void command_done_with_followup(scp_cmd_result_t result,
                                        const scp_packet_t *packet)
{
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, result);
    TEST_ASSERT_NOT_NULL(packet);
    const scp_packet_t response = *packet;
    command_done(result, packet);
    if (1U == done_calls)
    {
        TEST_ASSERT_TRUE(scp_is_free());
        TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET,
            RF_SCP_CMD_GET_STATUS, NULL, 0U, 500U, 0U, command_done));
        TEST_ASSERT_EQUAL_MEMORY(&response, packet, sizeof(response));
    }
}

void test_validated_response_callback_can_send_followup_without_losing_packet(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 0U, command_done_with_followup));
    const uint8_t first_seq = transmitted.seq;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)(first_seq + 1U), transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(first_seq, done_packet.seq);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(2U, done_calls);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_battery_replacement_busy_finishes_without_automatic_new_command(void)
{
    const scp_packet_t request = {.type = SCP_TYPE_SET, .cmd = RF_SCP_CMD_PWR_COMMAND,
                                  .data_len = 2U, .data = {0x05U, 0xA5U}};
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
    scp_process(10000U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_battery_replacement_lost_ack_retries_same_sequence_and_ignores_late_ack(void)
{
    const scp_packet_t request = {.type = SCP_TYPE_SET, .cmd = RF_SCP_CMD_PWR_COMMAND,
                                  .data_len = 2U, .data = {0x05U, 0xA5U}};
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    const scp_packet_t first = transmitted;
    fake_tick = 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_MEMORY(&first, &transmitted, sizeof(first));
    scp_packet_t ack = {.dst = RF_SCP_ADDR_RTU, .src = RF_SCP_ADDR_HUB,
                        .type = SCP_TYPE_ACK, .cmd = RF_SCP_CMD_PWR_COMMAND,
                        .seq = first.seq, .data_len = 2U, .data = {0x05U, 7U}};
    scp_on_response(&ack);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
    scp_on_response(&ack);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

void test_power_cancel_busy_keeps_existing_retry_policy(void)
{
    const scp_packet_t request = {.type = SCP_TYPE_SET, .cmd = RF_SCP_CMD_PWR_COMMAND,
                                  .data_len = 2U, .data = {0U, 0U}};
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    const uint8_t first_seq = transmitted.seq;
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    fake_tick = 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_NOT_EQUAL(first_seq, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[0]);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
}

void test_timeout_already_retries_identical_packet_and_sequence(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 2U, command_done));
    const scp_packet_t first = transmitted;
    scp_process(499U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    scp_process(500U);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_MEMORY(&first, &transmitted, sizeof(first));
    TEST_ASSERT_EQUAL_UINT8(1U, cmd_ctx.retries_left);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
}

void test_inventory_keeps_device_until_retry_ack_then_sends_end(void)
{
    rf_inventory_start();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    const scp_packet_t first = transmitted;
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    fake_tick = 500U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(first.seq + 1U, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(0U, skipped_count);
    TEST_ASSERT_EQUAL_UINT8(0U, sent_count);
    TEST_ASSERT_EQUAL_UINT8(2U, cmd_ctx.retries_left);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(1U, sent_count);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    TEST_ASSERT_EQUAL_UINT8(0U, skipped_count);
    TEST_ASSERT_EQUAL_UINT8(1U, sent_count);
}

void test_legacy_consume_busy_returns_to_event_owner_without_blind_new_sequence_retry(void)
{
    const uint8_t target[2] = {37U, 0U};
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_LOG_CONSUME_TO,
        target, sizeof(target), 500U, 2U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
    fake_tick += 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_permanent_errors_finish_without_retry(void)
{
    const uint8_t errors[] =
    {
        RF_SCP_ERR_UNKNOWN_CMD, RF_SCP_ERR_INVALID_PARAM,
        RF_SCP_ERR_NOT_SUPPORTED, RF_SCP_ERR_RECORD_INVALID
    };
    for (size_t index = 0U; index < sizeof(errors); index++)
    {
        transmit_calls = 0U;
        done_calls = 0U;
        TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET,
            RF_SCP_CMD_GET_STATUS, NULL, 0U, 500U, 2U, command_done));
        deliver_response(SCP_TYPE_ERROR, errors[index]);
        TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
        TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
        TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
        TEST_ASSERT_TRUE(scp_is_free());
    }
}

void test_inventory_end_retries_busy_then_accepts_ack(void)
{
    feeder.in_use = false;
    rf_inventory_start();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    const scp_packet_t first = transmitted;
    for (uint8_t retry = 0U; retry < 2U; retry++)
    {
        deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
        fake_tick += 500U;
        scp_process(fake_tick);
        TEST_ASSERT_EQUAL_UINT32(2U + retry, transmit_calls);
        TEST_ASSERT_EQUAL_UINT8(first.seq + 1U + retry, transmitted.seq);
        TEST_ASSERT_TRUE(rf_inventory_is_active());
        TEST_ASSERT_FALSE(rf_inventory_is_loaded());
    }
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_EMPTY, rf_inventory_get_status());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
}

void test_empty_error_body_is_ignored_without_reading_error_code(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 2U, command_done));
    scp_packet_t packet = {0};
    packet.src = RF_SCP_ADDR_HUB;
    packet.dst = RF_SCP_ADDR_RTU;
    packet.cmd = transmitted.cmd;
    packet.seq = transmitted.seq;
    packet.type = SCP_TYPE_ERROR;
    packet.data[0] = RF_SCP_ERR_NOT_AVAILABLE;
    scp_on_response(&packet);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
}

void test_not_available_and_timeout_share_existing_retry_budget(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_PWR_TELEMETRY,
        NULL, 0U, 500U, 2U, command_done));
    const scp_packet_t first = transmitted;
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_NOT_AVAILABLE);
    fake_tick = 500U;
    scp_process(fake_tick);
    fake_tick = 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(first.seq + 1U, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(first.cmd, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0U, cmd_ctx.retries_left);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_NOT_AVAILABLE);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
}

void test_production_ping_reply_sends_empty_ack_with_matching_command_seq(void)
{
    scp_packet_t ping = {0};
    ping.dst = RF_SCP_ADDR_RTU;
    ping.src = RF_SCP_ADDR_HUB;
    ping.type = SCP_TYPE_PING;
    ping.cmd = 0x00U;
    ping.seq = 0x2AU;
    reply_ping(&ping);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_ADDR_HUB, transmitted.dst);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_ADDR_RTU, transmitted.src);
    TEST_ASSERT_EQUAL_UINT8(SCP_TYPE_ACK, transmitted.type);
    TEST_ASSERT_EQUAL_UINT8(ping.cmd, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(ping.seq, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data_len);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_production_broadcast_ping_sends_nothing(void)
{
    scp_packet_t ping = {0};
    ping.dst = RF_SCP_ADDR_BROADCAST;
    ping.src = RF_SCP_ADDR_HUB;
    ping.type = SCP_TYPE_PING;
    reply_ping(&ping);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    TEST_ASSERT_TRUE(scp_is_free());
}

static scp_packet_t make_response(uint8_t type, uint8_t length)
{
    scp_packet_t packet = {0};

    packet.src = RF_SCP_ADDR_HUB;
    packet.dst = RF_SCP_ADDR_RTU;
    packet.cmd = cmd_ctx.last_req.cmd;
    packet.seq = cmd_ctx.last_req.seq;
    packet.type = type;
    packet.data_len = length;
    return packet;
}

static void receive_frame(const uint8_t *frame, size_t length)
{
    for (size_t index = 0U; index < length; index++)
    {
        rf_comm_rx_interrupt_handler(frame[index]);
    }
}

static void inject_packet(const scp_packet_t *packet)
{
    scp_t hub_sender;

    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK,
        scp_init(&hub_sender, RF_SCP_ADDR_HUB, receive_frame,
                 HAL_GetTick, 100U));
    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK, scp_send(&hub_sender, packet));
    rf_comm_check_rx();
}

static void start_status_command(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 2U, command_done));
}

void test_rx_path_accepts_only_matching_hub_ack_with_valid_payload(void)
{
    start_status_command();
    scp_packet_t packet = make_response(SCP_TYPE_ACK, 25U);

    packet.src = 3U;
    inject_packet(&packet);
    packet.src = RF_SCP_ADDR_HUB;
    packet.dst = RF_SCP_ADDR_BROADCAST;
    inject_packet(&packet);
    packet.dst = RF_SCP_ADDR_RTU;
    packet.seq++;
    inject_packet(&packet);
    packet.seq--;
    packet.cmd = RF_SCP_CMD_GET_FRAM_STATS;
    inject_packet(&packet);
    packet.cmd = RF_SCP_CMD_GET_STATUS;
    packet.data_len = 24U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT8(2U, cmd_ctx.retries_left);
    packet.data_len = 25U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_rx_notifications_do_not_ack_or_complete_an_outstanding_request(void)
{
    start_status_command();
    for (size_t index = 0U;
         index < sizeof(rf_scp_vectors) / sizeof(rf_scp_vectors[0]); index++)
    {
        const rf_scp_vector_t *vector = &rf_scp_vectors[index];

        if ((RF_SCP_ADDR_RTU == vector->logical[0]) &&
            (SCP_TYPE_SET == vector->logical[2]) &&
            (RF_SCP_CMD_BOOT_NOTIFY != vector->logical[3]))
        {
            receive_frame(vector->wire, vector->wire_len);
            rf_comm_check_rx();
            TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
            TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
            TEST_ASSERT_FALSE(scp_is_free());
        }
    }
    TEST_ASSERT_FALSE(time_sync_pending);
    TEST_ASSERT_GREATER_THAN_UINT8(0U, rf_discovery_get_count());
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

void test_short_or_wrong_source_discovery_does_not_change_existing_list(void)
{
    scp_packet_t packet = {0};

    packet.src = RF_SCP_ADDR_HUB;
    packet.dst = RF_SCP_ADDR_RTU;
    packet.type = SCP_TYPE_SET;
    packet.cmd = RF_SCP_CMD_DISCOVERY_REPORT;
    packet.data_len = 9U;
    packet.data[0] = 0x11U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    packet.data[0] = 0x22U;
    packet.data_len = 8U;
    inject_packet(&packet);
    packet.data_len = 9U;
    packet.src = 0xFFU;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

void test_normal_discovery_announces_new_identity_once_and_refreshes_rssi(void)
{
    scp_packet_t packet = captured_notification(RF_SCP_CMD_DISCOVERY_REPORT);
    console_level = LOG_LVL_NORMAL;
    inject_packet(&packet);
    TEST_ASSERT_NOT_NULL(strstr(console_output, "kesif: yeni cihaz EUI="));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "RSSI="));
    const size_t previous_length = console_length;
    packet.data[8] = 0x80U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_size_t(previous_length, console_length);
    rf_discovery_entry_t entry;
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &entry));
    TEST_ASSERT_EQUAL_INT8(-128, entry.rssi);
    packet.data_len = 8U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_size_t(previous_length, console_length);
}

void test_full_discovery_queue_does_not_announce_rejected_identity(void)
{
    uint8_t eui64[8] = {0};
    for (uint8_t index = 0U; index < RF_DISCOVERY_MAX; index++)
    {
        eui64[0] = index;
        TEST_ASSERT_TRUE(rf_discovery_report(eui64, -75));
    }
    scp_packet_t packet = captured_notification(RF_SCP_CMD_DISCOVERY_REPORT);
    (void)memset(packet.data, 0xFF, 8U);
    console_level = LOG_LVL_NORMAL;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_STRING("", console_output);
    TEST_ASSERT_EQUAL_UINT8(RF_DISCOVERY_MAX, rf_discovery_get_count());
}

void test_normal_trip_announces_only_accepted_binding(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_TRIP_NOTIFY);
    packet.data[2] = 1U;
    packet.data[3] = 5U;
    put_u32(&packet.data[6], 0U);
    console_level = LOG_LVL_NORMAL;
    inject_packet(&packet);
    TEST_ASSERT_NOT_NULL(strstr(console_output,
        "[RF] TRIP: zone=1 feeder=1 phase=1 fault_count="));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "current=0.000 A"));
    const size_t previous_length = console_length;
    packet.data[2] = 2U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_size_t(previous_length, console_length);
    packet.data[2] = 0U;
    packet.data_len = 11U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_size_t(previous_length, console_length);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(1U, data.trip.zone);
}

void test_normal_anomaly_announces_active_idle_and_global_reset(void)
{
    scp_packet_t packet = captured_notification(RF_SCP_CMD_ANOMALY_REPORT);
    packet.data[0] = 5U;
    packet.data[1] = 1U;
    packet.data[8] = 0U;
    console_level = LOG_LVL_NORMAL;
    inject_packet(&packet);
    TEST_ASSERT_NOT_NULL(strstr(console_output,
        "[RF] ANOMALY ACTIVE: feeder=1 phase=1 path=0 window="));
    packet.data[1] = 0U;
    packet.data[8] = 1U;
    inject_packet(&packet);
    TEST_ASSERT_NOT_NULL(strstr(console_output,
        "[RF] ANOMALY IDLE: feeder=1 phase=1 path=1 window="));
    packet.data[0] = 0xFFU;
    packet.data[1] = 2U;
    inject_packet(&packet);
    TEST_ASSERT_NOT_NULL(strstr(console_output,
        "[RF] ANOMALY RESET: global path=1 window="));
    const size_t previous_length = console_length;
    packet.data[1] = 3U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_size_t(previous_length, console_length);
    rf_anomaly_data_t data;
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 0U, &data));
    TEST_ASSERT_FALSE(data.is_active);
}

void test_notification_logging_off_preserves_processing(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_DISCOVERY_REPORT);
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    packet = captured_notification(RF_SCP_CMD_TRIP_NOTIFY);
    packet.data[2] = 1U;
    packet.data[3] = 5U;
    inject_packet(&packet);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.has_trip);
    packet = captured_notification(RF_SCP_CMD_ANOMALY_REPORT);
    packet.data[0] = 5U;
    packet.data[1] = 1U;
    inject_packet(&packet);
    rf_anomaly_data_t anomaly;
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, packet.data[8], &anomaly));
    TEST_ASSERT_TRUE(anomaly.is_active);
    TEST_ASSERT_EQUAL_STRING("", console_output);
}

void test_busy_retry_ignores_late_ack_until_new_sequence_is_sent(void)
{
    start_status_command();
    scp_packet_t late_ack = make_response(SCP_TYPE_ACK, 25U);

    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    inject_packet(&late_ack);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    scp_process(499U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    fake_tick = 500U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_NOT_EQUAL(late_ack.seq, transmitted.seq);
    inject_packet(&late_ack);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

void test_cfg_read_not_available_is_terminal_in_this_hub_firmware(void)
{
    const uint8_t eui[8] = {0x11U};

    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_CFG_READ_ALL,
        eui, sizeof(eui), 500U, 3U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_NOT_AVAILABLE);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    scp_process(5000U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_cfg2_gen_conflict_returns_error_without_blind_set_retry(void)
{
    uint8_t body[16] = {0};

    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_PWR_CFG2,
        body, sizeof(body), 1000U, 3U, command_done));
    scp_packet_t response = make_response(SCP_TYPE_ERROR, 2U);
    response.data[0] = RF_SCP_ERR_BUSY;
    response.data[1] = 42U;
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_TRUE(has_done_packet);
    TEST_ASSERT_EQUAL_UINT8(2U, done_packet.data_len);
    TEST_ASSERT_EQUAL_UINT8(42U, done_packet.data[1]);
}

void test_cfg2_ack_length_must_match_get_or_set_request(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_PWR_CFG2,
        NULL, 0U, 500U, 3U, command_done));
    scp_packet_t response = make_response(SCP_TYPE_ACK, 1U);
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    response.data_len = 23U;
    response.data[0] = 1U;
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    uint8_t body[16] = {0};
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_PWR_CFG2,
        body, sizeof(body), 1000U, 3U, command_done));
    response = make_response(SCP_TYPE_ACK, 23U);
    response.data[0] = 1U;
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    response.data_len = 1U;
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(2U, done_calls);
}

void test_invalid_request_or_transport_does_not_consume_sequence(void)
{
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_TIME_SYNC,
        NULL, 7U, 500U, 3U, command_done));
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 0U, 3U, command_done));
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 0x80000000U, 3U, command_done));
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 3U, command_done));
    TEST_ASSERT_FALSE(scp_send_request(NULL, command_done));
    scp_ctx.transmit = NULL;
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 3U, command_done));
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT8(1U, cmd_next_seq);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    scp_on_response(NULL);
    rf_comm_on_data_received(NULL);
}

void test_bridge_mode_blocks_requests_replies_and_retry_budget_changes(void)
{
    start_status_command();
    bridge_enabled = true;
    TEST_ASSERT_FALSE(scp_is_free());
    TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 3U, command_done));
    scp_process(5000U);
    deliver_response(SCP_TYPE_ACK, 0U);
    scp_packet_t ping = make_response(SCP_TYPE_PING, 0U);
    ping.cmd = 0U;
    rf_comm_on_data_received(&ping);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_EQUAL_UINT8(2U, cmd_ctx.retries_left);
    TEST_ASSERT_EQUAL_UINT32(500U, cmd_ctx.deadline_ms);
}

void test_timer_wrap_and_sequence_wrap_keep_timeout_retries_identical(void)
{
    fake_tick = UINT32_MAX - 250U;
    cmd_next_seq = 255U;
    start_status_command();
    TEST_ASSERT_EQUAL_UINT8(255U, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT32(249U, cmd_ctx.deadline_ms);
    scp_process(248U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    scp_process(249U);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(255U, transmitted.seq);
    deliver_response(SCP_TYPE_ACK, 0U);
    start_status_command();
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(1U, cmd_next_seq);
}

static void start_next_command(scp_cmd_result_t result,
                                const scp_packet_t *packet)
{
    command_done(result, packet);
    start_status_command();
}

void test_callback_can_start_next_request_after_completion(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS,
        NULL, 0U, 500U, 3U, start_next_command));
    uint8_t first_seq = transmitted.seq;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(first_seq + 1U, transmitted.seq);
    TEST_ASSERT_FALSE(scp_is_free());
}

void test_request_defaults_match_document_command_classes(void)
{
    static const uint16_t cases[][5] =
    {
        {0x00U, SCP_TYPE_PING, 0U, 500U, 3U},
        {0x01U, SCP_TYPE_GET, 0U, 500U, 3U},
        {0x02U, SCP_TYPE_GET, 0U, 500U, 3U},
        {0x24U, SCP_TYPE_SET, 1U, 1000U, 3U},
        {0x26U, SCP_TYPE_SET, 1U, 1000U, 3U},
        {0x28U, SCP_TYPE_GET, 1U, 500U, 3U},
        {0x2AU, SCP_TYPE_SET, 1U, 1000U, 1U},
        {0x40U, SCP_TYPE_GET, 0U, 500U, 3U},
        {0x42U, SCP_TYPE_GET, 2U, 500U, 3U},
        {0x44U, SCP_TYPE_GET, 4U, 500U, 2U},
        {0x46U, SCP_TYPE_SET, 2U, 500U, 3U},
        {0xE5U, SCP_TYPE_GET, 0U, 500U, 3U},
        {0xE5U, SCP_TYPE_SET, 16U, 1000U, 3U},
        {0xE6U, SCP_TYPE_SET, 2U, 1000U, 3U},
        {0xE7U, SCP_TYPE_GET, 0U, 500U, 3U},
        {0xE8U, SCP_TYPE_GET, 0U, 500U, 3U}
    };
    for (size_t index = 0U; index < sizeof(cases) / sizeof(cases[0]); index++)
    {
        scp_packet_t request = {0};

        (void)memset(&cmd_ctx, 0, sizeof(cmd_ctx));
        request.cmd = (uint8_t)cases[index][0];
        request.type = (uint8_t)cases[index][1];
        request.data_len = (uint8_t)cases[index][2];
        if (RF_SCP_CMD_EPOCH_REFRESH == request.cmd)
        {
            request.data[0] = 1U;
        }
        else if (RF_SCP_CMD_LOG_READ_RANGE == request.cmd)
        {
            request.data[2] = 4U;
        }
        else
        {
            /* Zero is valid for the remaining request bodies. */
        }
        TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
        TEST_ASSERT_EQUAL_UINT32(cases[index][3], cmd_ctx.timeout_ms);
        TEST_ASSERT_EQUAL_UINT8(cases[index][4], cmd_ctx.retries_left);
    }
}

void test_timeout_exhaustion_completes_once_without_a_response(void)
{
    scp_packet_t request = {0};

    request.cmd = RF_SCP_CMD_GET_STATUS;
    request.type = SCP_TYPE_GET;
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    const scp_packet_t first = transmitted;
    for (uint32_t attempt = 1U; attempt <= 4U; attempt++)
    {
        fake_tick = attempt * 500U;
        scp_process(fake_tick);
        TEST_ASSERT_EQUAL_MEMORY(&first, &transmitted, sizeof(first));
    }
    TEST_ASSERT_EQUAL_UINT32(4U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_TIMEOUT, done_result);
    TEST_ASSERT_FALSE(has_done_packet);
    TEST_ASSERT_TRUE(scp_is_free());
    scp_process(5000U);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(4U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

void test_busy_retries_are_bounded_and_finish_with_original_error(void)
{
    start_status_command();
    for (uint8_t attempt = 0U; attempt < 3U; attempt++)
    {
        deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
        if (2U > attempt)
        {
            fake_tick += 500U;
            scp_process(fake_tick);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(has_done_packet);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_ERR_BUSY, done_packet.data[0]);
    TEST_ASSERT_TRUE(scp_is_free());
    scp_process(5000U);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
}

void test_malformed_cfg2_error_extensions_leave_request_pending(void)
{
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_PWR_CFG2,
        NULL, 0U, 500U, 3U, command_done));
    scp_packet_t response = make_response(SCP_TYPE_ERROR, 3U);
    response.data[0] = RF_SCP_ERR_BUSY;
    inject_packet(&response);
    response.data_len = 2U;
    response.data[0] = RF_SCP_ERR_INVALID_PARAM;
    inject_packet(&response);
    response.data[0] = RF_SCP_ERR_NOT_AVAILABLE;
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_EQUAL_UINT8(3U, cmd_ctx.retries_left);
    TEST_ASSERT_FALSE(cmd_ctx.retry_pending);
}

void test_ping_works_while_request_is_busy_but_malformed_ping_is_ignored(void)
{
    start_status_command();
    scp_packet_t ping = make_response(SCP_TYPE_PING, 0U);
    ping.cmd = 0U;
    ping.seq = 42U;
    inject_packet(&ping);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(SCP_TYPE_ACK, transmitted.type);
    TEST_ASSERT_EQUAL_UINT8(42U, transmitted.seq);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
    ping.cmd = 1U;
    inject_packet(&ping);
    ping.cmd = 0U;
    ping.data_len = 1U;
    inject_packet(&ping);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
}

static void notify_boot(uint8_t major)
{
    scp_packet_t packet = {0};

    packet.src = RF_SCP_ADDR_HUB;
    packet.dst = RF_SCP_ADDR_RTU;
    packet.type = SCP_TYPE_SET;
    packet.cmd = RF_SCP_CMD_BOOT_NOTIFY;
    packet.data_len = 1U;
    packet.data[0] = major;
    inject_packet(&packet);
}

static void complete_inventory(void)
{
    for (size_t step = 0U; step < (MAX_POWER_LINE_COUNT * 3U) + 1U; step++)
    {
        if (!rf_inventory_is_active())
        {
            return;
        }
        if (cmd_ctx.busy)
        {
            deliver_response(SCP_TYPE_ACK, 0U);
        }
        rf_inventory_continue();
    }
    TEST_ASSERT_FALSE(rf_inventory_is_active());
}

void test_boot_sends_valid_local_time_then_inventory_and_end(void)
{
    console_level = LOG_LVL_NORMAL;
    static const uint8_t expected_time[7] =
    {
        0xF3U, 0xE6U, 0x3BU, 0x17U, 0x25U, 0x0AU, 0x1AU
    };
    hub_major = 0U;
    hub_boot_received = false;
    feeder.config.rf_channel = 7U;
    notify_boot(1U);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_time, transmitted.data, 7U);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(7U, transmitted.data[11]);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[2]);
    complete_inventory();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    TEST_ASSERT_NOT_NULL(strstr(console_output, "BOOT_NOTIFY"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "[RF TX] TIME_SYNC"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "[RF ACK] TIME_SYNC"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "envanter push basliyor"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "[RF TX] INVENTORY_SET"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "[RF-INV] satir=1"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "[RF TX] INVENTORY_END"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "envanter yuklendi:"));
    TEST_ASSERT_NULL(strstr(console_output, "RF TX["));
    TEST_ASSERT_NULL(strstr(console_output, "RF RX["));
}

void test_invalid_rtc_loads_inventory_then_syncs_when_clock_becomes_valid(void)
{
    rtc_valid = false;
    notify_boot(1U);
    rf_comm_periodic_jobs();
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_TRUE(time_sync_pending);
    TEST_ASSERT_TRUE(rf_inventory_is_active());
    complete_inventory();
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    rtc_valid = true;
    fake_rtc.day = 31U;
    fake_rtc.month = 2U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    fake_rtc.day = 5U;
    fake_rtc.month = 10U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

void test_time_sync_timeout_releases_startup_and_hourly_ack_does_not_reload_inventory(void)
{
    notify_boot(1U);
    rf_comm_periodic_jobs();
    for (uint32_t attempt = 1U; attempt <= 4U; attempt++)
    {
        fake_tick = attempt * RF_CMD_TIMEOUT_MS;
        scp_process(fake_tick);
    }
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    TEST_ASSERT_FALSE(time_sync_pending);
    complete_inventory();
    fake_tick += 3600000U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    const uint32_t before_ack = transmit_calls;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(before_ack, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
}

void test_failed_boot_protection_after_time_error_keeps_inventory_gated(void)
{
    notify_boot(1U);
    rf_comm_periodic_jobs();
    allow_inventory = false;
    rf_events_boot_protect_StubWithCallback(NULL);
    rf_events_boot_protect_ExpectAndReturn(false);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
}

void test_hourly_time_refresh_does_not_upload_inventory_again(void)
{
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    fake_tick = 3599999U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick = 3600000U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    uint32_t before_ack = transmit_calls;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(before_ack, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
}

void test_incompatible_major_blocks_inventory_and_write_requests(void)
{
    for (uint8_t major = 0U; major < 3U; major += 2U)
    {
        notify_boot(major);
        rf_comm_periodic_jobs();
        rf_inventory_start();
        TEST_ASSERT_EQUAL_UINT8(major, rf_comm_get_hub_major());
        TEST_ASSERT_FALSE(time_sync_pending);
        TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
        TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
        TEST_ASSERT_FALSE(rf_inventory_is_active());
        const uint8_t group = 1U;
        TEST_ASSERT_FALSE(scp_send_command(SCP_TYPE_SET,
            RF_SCP_CMD_CFG_COMMIT, &group, 1U, 1000U, 3U, command_done));
    }
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
}

void test_boot_cancels_request_and_ignores_old_response(void)
{
    start_status_command();
    scp_packet_t late_response = make_response(SCP_TYPE_ACK, 25U);
    notify_boot(1U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_RESTARTED, done_result);
    TEST_ASSERT_FALSE(has_done_packet);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    inject_packet(&late_response);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
}

void test_boot_restarts_inventory_from_first_entry(void)
{
    feeder.s_eui64[0] = 0x22U;
    rf_inventory_start();
    scp_packet_t old_ack = make_response(SCP_TYPE_ACK, 0U);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(2U, transmitted.data[2]);
    notify_boot(1U);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_IDLE, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT8(0U, sent_count);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[2]);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    inject_packet(&old_ack);
    TEST_ASSERT_EQUAL_UINT8(0U, sent_count);
    complete_inventory();
    TEST_ASSERT_EQUAL_UINT8(2U, sent_count);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

void test_repeated_boot_during_time_sync_does_not_use_old_ack(void)
{
    notify_boot(1U);
    rf_comm_periodic_jobs();
    scp_packet_t old_ack = make_response(SCP_TYPE_ACK, 0U);
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    TEST_ASSERT_NOT_EQUAL(old_ack.seq, transmitted.seq);
    inject_packet(&old_ack);
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_inventory_is_active());
}

void test_empty_inventory_end_ack_stays_empty_and_boot_can_repeat(void)
{
    feeder.in_use = false;
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_EMPTY, rf_inventory_get_status());
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
}

void test_partial_inventory_is_distinct_from_complete_and_all_failed(void)
{
    feeder.s_eui64[0] = 0x22U;
    rf_inventory_start();
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    rf_inventory_continue();
    complete_inventory();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_PARTIAL, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT8(1U, sent_count);
    TEST_ASSERT_EQUAL_UINT8(1U, skipped_count);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    rf_inventory_reset();
    feeder.config.fider_id = 0U;
    rf_inventory_start();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    complete_inventory();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT8(0U, sent_count);
    TEST_ASSERT_EQUAL_UINT8(2U, skipped_count);
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
}

void test_upload_gap_limit_does_not_send_late_end_or_claim_loaded(void)
{
    rf_inventory_start();
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick = 10001U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
}

void test_inventory_waits_for_existing_command_without_skipping_device(void)
{
    start_status_command();
    rf_inventory_start();
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_is_active());
    TEST_ASSERT_EQUAL_UINT8(0U, skipped_count);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[2]);
}

static bool start_update(const rf_inventory_entry_t *entry,
                          scp_cmd_done_fn_t done)
{
    if (!rf_inventory_update(entry, done))
    {
        return false;
    }
    rf_inventory_continue();
    rf_inventory_continue();
    return true;
}

void test_update_assignment_deletion_and_failed_ack_preserve_discovery(void)
{
    feeder.config.zone_id = 1U;
    rf_inventory_entry_t entry =
    {
        .zone = 1U, .feeder = 1U, .phase = 2U,
        .eui64 = {0xAAU}, .channel = 7U
    };
    TEST_ASSERT_FALSE(start_update(&entry, command_done));
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_discovery_report(entry.eui64, -75));
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(2U, transmitted.data[2]);
    TEST_ASSERT_EQUAL_UINT8(7U, transmitted.data[11]);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
    entry.feeder = 0U;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[1]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_discovery_entry_t discovered;
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &discovered));
    TEST_ASSERT_EQUAL_MEMORY(entry.eui64, discovered.eui64, 8U);
    TEST_ASSERT_FALSE(discovered.has_rssi);
    entry.feeder = 1U;
    entry.zone = 2U;
    TEST_ASSERT_FALSE(start_update(&entry, command_done));
}

void test_delete_ack_preserves_existing_discovery_rssi_without_duplicates(void)
{
    load_one_phase();
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_TRUE(rf_discovery_report(entry.eui64, -63));
    entry.feeder = 0U;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_discovery_entry_t discovered;
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &discovered));
    TEST_ASSERT_EQUAL_MEMORY(entry.eui64, discovered.eui64, 8U);
    TEST_ASSERT_TRUE(discovered.has_rssi);
    TEST_ASSERT_EQUAL_INT8(-63, discovered.rssi);
}

void test_delete_ack_with_full_discovery_preserves_existing_devices(void)
{
    load_one_phase();
    for (uint8_t index = 0U; RF_DISCOVERY_MAX > index; index++)
    {
        const uint8_t identity[8] = {0xAAU, index};
        TEST_ASSERT_TRUE(rf_discovery_report(identity, -60));
    }
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    entry.feeder = 0U;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_EQUAL_UINT8(RF_DISCOVERY_MAX, rf_discovery_get_count());
    for (uint8_t index = 0U; RF_DISCOVERY_MAX > index; index++)
    {
        const uint8_t identity[8] = {0xAAU, index};
        rf_discovery_entry_t discovered;
        TEST_ASSERT_TRUE(rf_discovery_get(index, &discovered));
        TEST_ASSERT_EQUAL_MEMORY(identity, discovered.eui64, 8U);
        TEST_ASSERT_TRUE(discovered.has_rssi);
        TEST_ASSERT_EQUAL_INT8(-60, discovered.rssi);
    }
}

void test_invalid_inventory_ack_does_not_publish_discovery_identity(void)
{
    scp_packet_t request = {.type = SCP_TYPE_SET,
        .src = RF_SCP_ADDR_RTU, .dst = RF_SCP_ADDR_HUB,
        .cmd = RF_SCP_CMD_INVENTORY_UPDATE, .data_len = 12U};
    request.data[3] = 0x11U;
    rf_inventory_record_ack(&request); /* Invalid phase zero. */
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
    request.data[2] = 1U;
    request.data[3] = 0U; /* An empty EUI is not assignable. */
    rf_inventory_record_ack(&request);
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
}

void test_epoch_requires_inventory_and_feeder_range(void)
{
    char *valid[] = {"epoch", "1"};
    char *invalid[] = {"epoch", "5"};

    TEST_ASSERT_FALSE(rf_inventory_refresh_epoch(1U, command_done));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_epoch(2, valid));
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_epoch(2, invalid));
    TEST_ASSERT_EQUAL_INT(0, rf_shell_epoch(2, valid));
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[0]);
    TEST_ASSERT_EQUAL_UINT32(1000U, cmd_ctx.timeout_ms);
    TEST_ASSERT_EQUAL_UINT8(1U, cmd_ctx.retries_left);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_refresh_epoch(0U, command_done));
    TEST_ASSERT_FALSE(rf_inventory_refresh_epoch(5U, command_done));
}

void test_time_shell_requests_refresh_without_reloading_inventory(void)
{
    char *args[] = {"time"};

    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_EQUAL_INT(0, rf_shell_time(1, args));
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    uint32_t before_ack = transmit_calls;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(before_ack, transmit_calls);
    TEST_ASSERT_FALSE(rf_inventory_is_active());
}

void test_full_discovery_queue_refreshes_known_rssi(void)
{
    uint8_t eui[8] = {0};
    rf_discovery_entry_t entry;

    for (uint8_t index = 0U; index < RF_DISCOVERY_MAX; index++)
    {
        eui[0] = (uint8_t)(index + 1U);
        TEST_ASSERT_TRUE(rf_discovery_report(eui, -75));
    }
    eui[0] = 1U;
    TEST_ASSERT_TRUE(rf_discovery_report(eui, -128));
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &entry));
    TEST_ASSERT_EQUAL_INT8(-128, entry.rssi);
    TEST_ASSERT_TRUE(entry.has_rssi);
    eui[0] = 99U;
    TEST_ASSERT_FALSE(rf_discovery_report(eui, -20));
    TEST_ASSERT_EQUAL_UINT8(RF_DISCOVERY_MAX, rf_discovery_get_count());
    eui[0] = 1U;
    TEST_ASSERT_TRUE(rf_discovery_remove(eui));
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &entry));
    TEST_ASSERT_EQUAL_UINT8(2U, entry.eui64[0]);
    TEST_ASSERT_EQUAL_INT8(-75, entry.rssi);
    eui[0] = 99U;
    TEST_ASSERT_TRUE(rf_discovery_add(eui));
    TEST_ASSERT_TRUE(rf_discovery_get(RF_DISCOVERY_MAX - 1U, &entry));
    TEST_ASSERT_FALSE(entry.has_rssi);
    TEST_ASSERT_FALSE(rf_discovery_report(NULL, -75));
    TEST_ASSERT_FALSE(rf_discovery_remove(NULL));
    TEST_ASSERT_FALSE(rf_discovery_get(0U, NULL));
    rf_discovery_entry_t previous = entry;
    TEST_ASSERT_FALSE(rf_discovery_get(RF_DISCOVERY_MAX, &entry));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &entry, sizeof(entry));
    TEST_ASSERT_FALSE(rf_discovery_get(SIZE_MAX, &entry));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &entry, sizeof(entry));
}

void test_mixed_zone_and_invalid_assignment_produce_partial_inventory(void)
{
    second_feeder.in_use = true;
    second_feeder.config.zone_id = 2U;
    second_feeder.config.fider_id = 2U;
    second_feeder.r_eui64[0] = 0x22U;
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(1U, sent_count);
    TEST_ASSERT_EQUAL_UINT8(1U, skipped_count);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_PARTIAL, rf_inventory_get_status());
}

void test_permanent_time_error_continues_inventory_and_new_boot_restarts_time_sync(void)
{
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
    TEST_ASSERT_FALSE(time_sync_pending);
    TEST_ASSERT_TRUE(rf_inventory_is_active());
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
}

void test_hourly_timer_wrap_still_refreshes_time_without_inventory_reload(void)
{
    fake_tick = UINT32_MAX - 1800000U;
    uint32_t first_tick = fake_tick;

    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    fake_tick = first_tick + 3599999U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick = first_tick + 3600000U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    uint32_t before_ack = transmit_calls;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(before_ack, transmit_calls);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

void test_boot_during_update_preserves_discovery_and_reports_restart(void)
{
    feeder.config.zone_id = 1U;
    rf_inventory_entry_t entry =
    {
        .zone = 1U, .feeder = 1U, .phase = 2U, .eui64 = {0xAAU}
    };
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_discovery_report(entry.eui64, -75));
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    notify_boot(1U);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_RESTARTED, done_result);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
}

void test_upload_accepts_end_at_the_exact_ten_second_boundary(void)
{
    rf_inventory_start();
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick = 10000U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

void test_clock_becoming_valid_mid_upload_preserves_inventory_cursor(void)
{
    rtc_valid = false;
    feeder.s_eui64[0] = 0x22U;
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[2]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rtc_valid = true;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(2U, transmitted.data[2]);
    complete_inventory();
    TEST_ASSERT_EQUAL_UINT8(2U, sent_count);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

static scp_packet_t captured_notification(uint8_t cmd)
{
    for (size_t index = 0U;
         index < sizeof(rf_scp_vectors) / sizeof(rf_scp_vectors[0]); index++)
    {
        const uint8_t *logical = rf_scp_vectors[index].logical;

        if ((RF_SCP_ADDR_RTU == logical[0]) &&
            (SCP_TYPE_SET == logical[2]) && (cmd == logical[3]))
        {
            scp_packet_t packet = {0};

            packet.dst = logical[0];
            packet.src = logical[1];
            packet.type = logical[2];
            packet.cmd = logical[3];
            packet.seq = logical[4];
            packet.data_len = logical[5];
            (void)memcpy(packet.data, &logical[7], packet.data_len);
            return packet;
        }
    }
    TEST_FAIL_MESSAGE("Required captured notification is missing");
    scp_packet_t empty = {0};
    return empty;
}

static void load_one_phase(void)
{
    rf_inventory_start();
    complete_inventory();
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value & 0xFFU);
    bytes[1] = (uint8_t)((value >> 8U) & 0xFFU);
    bytes[2] = (uint8_t)((value >> 16U) & 0xFFU);
    bytes[3] = (uint8_t)((value >> 24U) & 0xFFU);
}

void test_live_rx_requires_ack_binding_and_retains_exact_r1_values(void)
{
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    rf_phase_data_t data;

    inject_packet(&packet);
    TEST_ASSERT_FALSE(rf_get_source_data(5U, fake_tick, &data));
    rf_inventory_start();
    inject_packet(&packet);
    TEST_ASSERT_FALSE(rf_get_source_data(5U, fake_tick, &data));
    complete_inventory();
    uint32_t before_receive = transmit_calls;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT32(before_receive, transmit_calls);
    TEST_ASSERT_TRUE(rf_get_phase_data(0U, PHASE_L1, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(0x11U, data.eui64[0]);
    TEST_ASSERT_TRUE(data.is_online);
    TEST_ASSERT_TRUE(data.has_live);
    TEST_ASSERT_EQUAL_UINT32(766990U, data.live.seq);
    TEST_ASSERT_EQUAL_UINT32(1336U, data.live.uptime_sec);
    TEST_ASSERT_EQUAL_INT8(-53, data.live.rssi);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 31.641413f, data.live.trip_voltage);
    TEST_ASSERT_EQUAL_UINT8(78U, data.live.log_pending);
    TEST_ASSERT_TRUE(data.current_valid);
}

void test_live_freshness_uses_arrival_time_not_sequence_gaps(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    put_u32(&packet.data[1], 123456789U);
    fake_tick = UINT32_MAX - 1000U;
    inject_packet(&packet);
    rf_phase_data_t data;
    uint32_t last_tick = fake_tick;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, last_tick + 29999U, &data));
    TEST_ASSERT_TRUE(data.is_online);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, last_tick + 30000U, &data));
    TEST_ASSERT_FALSE(data.is_online);
    fake_tick += 10000U;
    put_u32(&packet.data[1], 333333333U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.is_online);
    TEST_ASSERT_EQUAL_UINT32(333333333U, data.live.seq);
}

void test_fider_four_maps_to_its_assigned_store_slot_without_two_bit_mask(void)
{
    feeder.in_use = false;
    second_feeder.in_use = true;
    second_feeder.config.fider_id = 4U;
    second_feeder.r_eui64[0] = 0x44U;
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 17U;
    inject_packet(&packet);
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_phase_data(1U, PHASE_L1, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(0x44U, data.eui64[0]);
    TEST_ASSERT_FALSE(rf_get_phase_data(0U, PHASE_L1, fake_tick, &data));
    packet.data[0] = 21U; /* Reserved fider 5 must not alias fider 1. */
    inject_packet(&packet);
    TEST_ASSERT_FALSE(rf_get_source_data(21U, fake_tick, &data));
}

void test_desired_store_change_does_not_relabel_old_hub_measurements(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = 0U; /* No AY backlog in this move test. */
    inject_packet(&packet);
    feeder.r_eui64[0] = 0x22U;
    rf_phase_data_t data;

    TEST_ASSERT_FALSE(rf_get_phase_data(0U, PHASE_L1, fake_tick, &data));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(0x11U, data.eui64[0]);
    rf_inventory_entry_t entry =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_get_source_data(5U, fake_tick, &data));
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_phase_data(0U, PHASE_L1, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(0x22U, data.eui64[0]);
}

void test_trip_instant_current_is_separate_from_live_current(void)
{
    load_one_phase();
    scp_packet_t live = captured_notification(RF_SCP_CMD_LIVE_DATA);
    live.data[0] = 5U;
    put_u32(&live.data[11], 0x41280000U); /* Independent IEEE-754: 10.5 A. */
    inject_packet(&live);
    scp_packet_t trip = captured_notification(RF_SCP_CMD_TRIP_NOTIFY);
    trip.data[2] = 1U;
    trip.data[3] = 5U;
    put_u32(&trip.data[6], 0U);
    fake_tick = 30000U;
    inject_packet(&trip);
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.has_trip);
    TEST_ASSERT_FALSE(data.is_online);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.5f, data.live.current_amps);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, data.trip.current_amps);
    TEST_ASSERT_EQUAL_UINT32(30000U, data.last_trip_ms);
    trip.data[2] = 2U;
    inject_packet(&trip);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(1U, data.trip.zone);
}

void test_trip_failed_clears_only_with_advancing_uptime_in_same_boot(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    TEST_ASSERT_TRUE(rf_ack_trip_failure(5U));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    TEST_ASSERT_FALSE(data.trip_failure_latched);
    packet.data[28] = 0U;
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    put_u32(&packet.data[5], 110U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 120U);
    inject_packet(&packet);
    packet.data[28] = 0U;
    put_u32(&packet.data[5], 130U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_FALSE(data.trip_failed);
    TEST_ASSERT_FALSE(data.trip_failure_latched);
}

void test_repeated_uptime_remains_invalid_after_long_notification_gap(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    fake_tick += 65000U;
    inject_packet(&packet);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.uptime_stalled);
    TEST_ASSERT_FALSE(data.current_valid);
    TEST_ASSERT_FALSE(data.trip_voltage_valid);
    TEST_ASSERT_FALSE(data.harvest_voltage_valid);
}

void test_offline_operator_ack_preserves_last_live_active_alarm(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    fake_tick += 60000U;
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_FALSE(data.is_online);
    TEST_ASSERT_TRUE(rf_ack_trip_failure(5U));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    TEST_ASSERT_FALSE(data.trip_failure_latched);
}

void test_operator_ack_clears_restart_latch_only_after_zero_live_flag(void)
{
    load_one_phase();
    TEST_ASSERT_FALSE(rf_ack_trip_failure(5U));
    TEST_ASSERT_FALSE(rf_ack_trip_failure(0U));
    TEST_ASSERT_FALSE(rf_ack_trip_failure(6U));
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_ack_trip_failure(5U));

    /* A reboot retains the failure until the operator acknowledges it. */
    packet.data[28] = 0U;
    put_u32(&packet.data[5], 1U);
    inject_packet(&packet);
    rf_phase_data_t before;
    rf_phase_data_t after;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &before));
    TEST_ASSERT_TRUE(before.trip_failed);
    TEST_ASSERT_TRUE(before.trip_failure_latched);
    TEST_ASSERT_TRUE(rf_ack_trip_failure(5U));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &after));
    TEST_ASSERT_FALSE(after.trip_failed);
    TEST_ASSERT_FALSE(after.trip_failure_latched);
    TEST_ASSERT_EQUAL_UINT32(before.live.uptime_sec, after.live.uptime_sec);
    TEST_ASSERT_EQUAL_UINT32(before.last_live_ms, after.last_live_ms);
    TEST_ASSERT_EQUAL_MEMORY(before.eui64, after.eui64, sizeof(after.eui64));
    TEST_ASSERT_FALSE(rf_ack_trip_failure(5U));
}

void test_live_time_discontinuity_preserves_failure_across_inferred_restart(void)
{
    static const struct
    {
        uint32_t elapsed_ms;
        uint32_t uptime_delta;
        bool restarted;
    } cases[] =
    {
        {65000U, 35U, false}, {65000U, 34U, true},
        {5000U, 35U, false}, {5000U, 36U, true},
        {65001U, 35U, true}
    };

    load_one_phase();
    for (size_t index = 0U; index < sizeof(cases) / sizeof(cases[0]); index++)
    {
        rf_init();
        fake_tick = UINT32_MAX - 1000U;
        scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
        packet.data[0] = 5U;
        packet.data[28] = 1U;
        put_u32(&packet.data[5], 100U);
        inject_packet(&packet);
        fake_tick += cases[index].elapsed_ms;
        packet.data[28] = 0U;
        put_u32(&packet.data[5], 100U + cases[index].uptime_delta);
        inject_packet(&packet);
        rf_phase_data_t data;
        TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
        TEST_ASSERT_EQUAL(cases[index].restarted, data.trip_failed);
        TEST_ASSERT_EQUAL(cases[index].restarted, data.trip_failure_latched);
        TEST_ASSERT_TRUE(data.is_online);
    }
}

void test_ay_restart_keeps_trip_failure_until_operator_acknowledgement(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    packet.data[28] = 0U;
    put_u32(&packet.data[5], 0U);
    inject_packet(&packet);
    put_u32(&packet.data[5], 10U);
    inject_packet(&packet);
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    TEST_ASSERT_TRUE(data.trip_failure_latched);
    char *args[] = {"rf", "alarm-ack", "1", "1"};
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(4, args));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failed);
    TEST_ASSERT_TRUE(data.trip_failure_latched);
}

void test_hub_restart_invalidates_freshness_but_preserves_ay_failure(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[28] = 1U;
    put_u32(&packet.data[5], 100U);
    inject_packet(&packet);
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_FALSE(data.is_online);
    TEST_ASSERT_TRUE(data.trip_failed);
    packet.data[28] = 0U;
    put_u32(&packet.data[5], 0U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.is_online);
    TEST_ASSERT_TRUE(data.trip_failure_latched);
}

void test_anomaly_reset_is_independent_of_protection_and_boot_order(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_ANOMALY_REPORT);
    packet.data[0] = 5U;
    packet.data[1] = 1U;
    packet.data[8] = 0U;
    inject_packet(&packet);
    packet.data[8] = 1U;
    inject_packet(&packet);
    rf_anomaly_data_t data;

    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 0U, &data));
    TEST_ASSERT_TRUE(data.is_active);
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 1U, &data));
    TEST_ASSERT_TRUE(data.is_active);
    packet.data[0] = 0xFFU;
    packet.data[1] = 2U;
    inject_packet(&packet);
    notify_boot(1U);
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 0U, &data));
    TEST_ASSERT_FALSE(data.is_active);
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 1U, &data));
    TEST_ASSERT_FALSE(data.is_active);
    packet.data[0] = 5U;
    packet.data[1] = 1U;
    inject_packet(&packet);
    notify_boot(1U);
    packet.data[0] = 0xFFU;
    packet.data[1] = 2U;
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_anomaly(5U, 1U, &data));
    TEST_ASSERT_FALSE(data.is_active);
}

void test_nonfinite_measurement_is_flagged_without_losing_signed_metadata(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    put_u32(&packet.data[11], 0x7FC00000U);
    packet.data[23] = 0U;
    packet.data[24] = 0x80U;
    packet.data[25] = 0x80U;
    inject_packet(&packet);
    rf_phase_data_t data;

    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.is_online);
    TEST_ASSERT_FALSE(data.current_valid);
    TEST_ASSERT_TRUE(isnan(data.live.current_amps));
    TEST_ASSERT_EQUAL_INT16(INT16_MIN, data.live.temperature);
    TEST_ASSERT_EQUAL_INT8(-128, data.live.rssi);
    char *args[] = {"live", "1", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_live(3, args));
}

void test_invalid_data_getters_and_packets_preserve_previous_live_state(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    inject_packet(&packet);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    rf_phase_data_t previous = data;

    packet.data_len = 32U;
    inject_packet(&packet);
    packet.data_len = 33U;
    packet.data[27] = 2U;
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &data, sizeof(data));
    TEST_ASSERT_FALSE(rf_get_phase_data(SIZE_MAX, PHASE_L1, 0U, &data));
    TEST_ASSERT_FALSE(rf_get_phase_data(0U, PHASE_ALL, 0U, &data));
    TEST_ASSERT_FALSE(rf_get_phase_data(0U, PHASE_L2, 0U, &data));
    TEST_ASSERT_FALSE(rf_get_source_data(0U, 0U, &data));
    TEST_ASSERT_FALSE(rf_get_source_data(5U, 0U, NULL));
    TEST_ASSERT_FALSE(rf_handle_live(NULL, 0U, NULL));
    TEST_ASSERT_FALSE(rf_handle_trip(NULL, 0U));
    TEST_ASSERT_FALSE(rf_handle_anomaly(NULL));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &data, sizeof(data));
}

void test_monitor_json_exposes_r1_types_without_obsolete_fields(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[23] = 0x2CU;
    packet.data[24] = 1U; /* 300 C: no old int8 clipping. */
    inject_packet(&packet);
    char json[2048];
    size_t length = 0U;

    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), 0,
                                          fake_tick, &length));
    TEST_ASSERT_EQUAL_size_t(strlen(json), length);
    TEST_ASSERT_NOT_NULL(strstr(json, "\"Eui64\":\"1100000000000000\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"Temp\":300"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"RSSI\":-53"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"Irms\":"));
    TEST_ASSERT_NULL(strstr(json, "DEVICEID"));
    TEST_ASSERT_NULL(strstr(json, "LQI"));
    TEST_ASSERT_NULL(strstr(json, "FazHataAkimi"));
    put_u32(&packet.data[11], 0x7FC00000U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), 0,
                                          fake_tick, &length));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"Irms\":null"));
    TEST_ASSERT_NULL(strstr(json, "NaN"));
}

void test_degraded_event_store_is_explicit_in_monitor_and_terminal(void)
{
    rf_events_storage_degraded_StopIgnore();
    rf_events_storage_degraded_IgnoreAndReturn(true);
    char json[8192];
    size_t length = 0U;
    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), 0, fake_tick, &length));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"EventStoreDegraded\":true"));
    TEST_ASSERT_EQUAL_INT(0, rf_shell_status(0, NULL));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "event retrieval unavailable; contact Bolatex"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"EventStoreWaiting\":false"));
    TEST_ASSERT_NULL(strstr(shell_output, "Local event storage failed"));
}

void test_local_store_wait_is_separate_from_mh_degraded_state(void)
{
    rf_events_store_waiting_StopIgnore();
    rf_events_store_waiting_IgnoreAndReturn(true);
    char json[8192];
    size_t length = 0U;
    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), 0, fake_tick, &length));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"EventStoreWaiting\":true"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"EventStoreDegraded\":false"));
    TEST_ASSERT_EQUAL_INT(0, rf_shell_status(0, NULL));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Local event storage failed"));
    TEST_ASSERT_NULL(strstr(shell_output, "event retrieval unavailable"));
}

void test_config_error_two_explains_mh_security_and_fram_service_checks(void)
{
    console_level = LOG_LVL_NORMAL;
    const uint8_t group_id = 7U;
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_CFG_COMMIT,
        &group_id, 1U, 1000U, 0U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_NOT_NULL(strstr(console_output, "Check MH event 143"));
    TEST_ASSERT_NOT_NULL(strstr(console_output, "GET_FRAM_STATS degraded"));
}

void test_monitor_json_small_buffers_fail_without_writing_past_capacity(void)
{
    uint8_t guarded[20];
    size_t length = 123U;

    (void)memset(guarded, 0xA5, sizeof(guarded));
    TEST_ASSERT_FALSE(rf_json_monitor_build((char *)&guarded[1], 8U, -1,
                                           0U, &length));
    TEST_ASSERT_EQUAL_size_t(0U, length);
    TEST_ASSERT_EQUAL_UINT8(0U, guarded[1]);
    TEST_ASSERT_EQUAL_UINT8(0xA5U, guarded[0]);
    TEST_ASSERT_EQUAL_UINT8(0xA5U, guarded[9]);
    TEST_ASSERT_FALSE(rf_json_monitor_build(NULL, 8U, 0, 0U, &length));
    TEST_ASSERT_FALSE(rf_json_monitor_build((char *)guarded, 0U, 0,
                                           0U, &length));
    TEST_ASSERT_FALSE(rf_json_monitor_build((char *)guarded, sizeof(guarded),
                                           -2, 0U, &length));
}

void test_synthetic_r1_samples_never_override_live_data_or_config(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    inject_packet(&packet);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    rf_phase_data_t previous = data;
    rf_feeder_t previous_config = feeder;
    rf_dummy_init();
    rf_dummy_tick();
    rf_scp_live_t sample;

    TEST_ASSERT_TRUE(rf_dummy_get_live(5U, &sample));
    TEST_ASSERT_EQUAL_INT8(-75, sample.rssi);
    TEST_ASSERT_FALSE(rf_dummy_get_live(0U, &sample));
    TEST_ASSERT_FALSE(rf_dummy_get_live(5U, NULL));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &data, sizeof(data));
    TEST_ASSERT_EQUAL_MEMORY(&previous_config, &feeder, sizeof(feeder));
}

void test_full_r1_monitor_response_fits_the_existing_http_buffer(void)
{
    for (size_t line = 0U; line < 4U; line++)
    {
        rf_feeder_t *config;

        switch (line)
        {
            case 0U: config = &feeder; break;
            case 1U: config = &second_feeder; break;
            default: config = &extra_feeders[line - 2U]; break;
        }
        config->in_use = true;
        config->config.fider_id = (uint8_t)(line + 1U);
        config->config.zone_id = 1U;
        config->r_eui64[0] = (uint8_t)(line * 3U + 1U);
        config->s_eui64[0] = (uint8_t)(line * 3U + 2U);
        config->t_eui64[0] = (uint8_t)(line * 3U + 3U);
    }
    load_one_phase();
    for (uint8_t line = 1U; line <= 4U; line++)
    {
        for (uint8_t phase = 1U; phase <= 3U; phase++)
        {
            rf_scp_live_t live = {0};
            live.source = (uint8_t)(((uint32_t)line << 2U) | phase);
            live.seq = UINT32_MAX;
            live.uptime_sec = UINT32_MAX;
            live.current_amps = 3.402823466e38f;
            live.trip_voltage = 3.402823466e38f;
            live.harvest_voltage = 3.402823466e38f;
            live.temperature = INT16_MIN;
            live.rssi = INT8_MIN;
            live.log_pending = 99U;
            live.fault_count = 255U;
            live.flags = 255U;
            live.log_wrap_low = 255U;
            TEST_ASSERT_TRUE(rf_handle_live(&live, 0U, NULL));
            rf_scp_trip_t trip = {0};
            trip.source = live.source;
            trip.event = 1U;
            trip.zone = 1U;
            trip.current_amps = live.current_amps;
            trip.fault_count = 255U;
            TEST_ASSERT_TRUE(rf_handle_trip(&trip, UINT32_MAX));
            rf_scp_anomaly_t anomaly =
            {
                .source = live.source, .state = 0U,
                .window = UINT16_MAX, .total = UINT32_MAX, .path = 0U
            };
            TEST_ASSERT_TRUE(rf_handle_anomaly(&anomaly));
            anomaly.path = 1U;
            TEST_ASSERT_TRUE(rf_handle_anomaly(&anomaly));
        }
    }
    char json[8192];
    size_t length;

    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), -1,
                                          UINT32_MAX, &length));
    TEST_ASSERT_LESS_THAN_size_t(8192U, length);
    TEST_ASSERT_NOT_NULL(strstr(json, "\"LineId\":7"));
    TEST_ASSERT_NULL(strstr(json, "NaN"));
    TEST_ASSERT_NULL(strstr(json, "INF"));
}

void test_relocation_update_is_blocked_but_removal_still_works(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    entry.phase = 2U;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_FALSE(rf_inventory_update(&entry, command_done));
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_FALSE(rf_inventory_get_binding(6U, &entry));
    entry.feeder = 0U;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, &entry));
}

void test_rejected_move_preserves_the_original_latched_failure(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = 0U; /* No AY backlog in this move test. */
    put_u32(&packet.data[5], 100U);
    packet.data[28] = 1U;
    inject_packet(&packet);
    put_u32(&packet.data[5], 0U);
    packet.data[28] = 0U;
    inject_packet(&packet);
    rf_inventory_entry_t entry =
    {
        .zone = 1U, .feeder = 1U, .phase = 2U, .eui64 = {0x11U}
    };
    TEST_ASSERT_FALSE(rf_inventory_update(&entry, command_done));
    packet.data[0] = 6U;
    put_u32(&packet.data[5], 10U);
    inject_packet(&packet);
    rf_phase_data_t data;

    TEST_ASSERT_FALSE(rf_get_source_data(6U, fake_tick, &data));
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_TRUE(data.trip_failure_latched);
    TEST_ASSERT_TRUE(data.trip_failed);
}

void test_failed_update_does_not_replace_the_effective_ack_identity(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_inventory_entry_t entry =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_EQUAL_UINT8(0x11U, entry.eui64[0]);
    rf_inventory_entry_t previous = entry;
    TEST_ASSERT_FALSE(rf_inventory_get_binding(0U, &entry));
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, NULL));
    rf_inventory_record_ack(NULL);
    TEST_ASSERT_EQUAL_MEMORY(&previous, &entry, sizeof(entry));
}

static const rf_scp_vector_t *event_vector(uint8_t cmd, uint8_t type)
{
    const size_t count = sizeof(rf_scp_vectors) /
                         sizeof(rf_scp_vectors[0]);

    for (size_t index = 0U; index < count; index++)
    {
        const rf_scp_vector_t *vector = &rf_scp_vectors[index];

        if ((0 == strcmp("AY_05b_olay_kaydi_cekme.csv", vector->source)) &&
            (type == vector->logical[2]) &&
            (cmd == vector->logical[3]))
        {
            return vector;
        }
    }
    TEST_FAIL_MESSAGE("Required event capture is missing");
    return NULL;
}

static void receive_event_capture(uint8_t cmd, uint8_t type)
{
    const rf_scp_vector_t *vector = event_vector(cmd, type);

    receive_frame(vector->wire, vector->wire_len);
    rf_comm_check_rx();
}

static void send_event_capture(uint8_t cmd, uint8_t type)
{
    const rf_scp_vector_t *vector = event_vector(cmd, type);
    const uint8_t *data = vector->logical;
    scp_packet_t request = {0};

    request.type = type;
    request.cmd = cmd;
    request.data_len = data[5];
    (void)memcpy(request.data, &data[7], request.data_len);
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    TEST_ASSERT_EQUAL_HEX8(data[0], transmitted.dst);
    TEST_ASSERT_EQUAL_HEX8(data[1], transmitted.src);
    TEST_ASSERT_EQUAL_HEX8(data[4], transmitted.seq);
    TEST_ASSERT_EQUAL_UINT8(request.data_len, transmitted.data_len);
    if (0U < request.data_len)
    {
        TEST_ASSERT_EQUAL_HEX8_ARRAY(request.data, transmitted.data,
                                     request.data_len);
    }
}

void test_captured_event_commands_round_trip_through_uart_and_scp(void)
{
    rf_scp_message_t message;
    rf_scp_event_t event;

    cmd_next_seq = 0U;
    receive_event_capture(RF_SCP_CMD_LOG_AVAILABLE, SCP_TYPE_SET);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    send_event_capture(RF_SCP_CMD_LOG_READ_HEAD, SCP_TYPE_GET);
    receive_event_capture(RF_SCP_CMD_LOG_READ_HEAD, SCP_TYPE_ACK);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
    TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
                          rf_scp_decode_message(&done_packet, &message));
    TEST_ASSERT_EQUAL_UINT16(37U, message.body.log_head.head);
    TEST_ASSERT_EQUAL_UINT16(42U, message.body.log_head.wrap);
    TEST_ASSERT_EQUAL_UINT32(4237U, message.body.log_head.total);
    TEST_ASSERT_EQUAL_UINT16(36U, message.body.log_head.tail);

    send_event_capture(RF_SCP_CMD_LOG_READ_RANGE, SCP_TYPE_GET);
    receive_event_capture(RF_SCP_CMD_LOG_READ_RANGE, SCP_TYPE_ACK);
    TEST_ASSERT_EQUAL_UINT32(2U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
    TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
                          rf_scp_decode_message(&done_packet, &message));
    TEST_ASSERT_EQUAL_UINT8(1U, message.body.log_batch.count);
    TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
        rf_scp_decode_event(message.body.log_batch.records, 60U, &event));
    TEST_ASSERT_EQUAL_UINT32(280U, event.duration_ms);

    /* Exercise the command transport; durable storage is a later gate. */
    send_event_capture(RF_SCP_CMD_LOG_CONSUME_TO, SCP_TYPE_SET);
    receive_event_capture(RF_SCP_CMD_LOG_CONSUME_TO, SCP_TYPE_ACK);
    TEST_ASSERT_EQUAL_UINT32(3U, done_calls);
    TEST_ASSERT_EQUAL_UINT32(3U, transmit_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
    TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
                          rf_scp_decode_message(&done_packet, &message));
    TEST_ASSERT_EQUAL_UINT16(37U, message.body.log_consume.tail);
    TEST_ASSERT_EQUAL_UINT16(0U, message.body.log_consume.left);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_event_notification_has_no_ack_and_cannot_complete_pending_read(void)
{
    cmd_next_seq = 0U;
    send_event_capture(RF_SCP_CMD_LOG_READ_HEAD, SCP_TYPE_GET);
    receive_event_capture(RF_SCP_CMD_LOG_AVAILABLE, SCP_TYPE_SET);
    TEST_ASSERT_EQUAL_UINT32(1U, event_notify_calls);
    TEST_ASSERT_EQUAL_UINT16(1U, event_notification.body.log_available.pending);
    TEST_ASSERT_EQUAL_UINT16(37U, event_notification.body.log_available.head);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    TEST_ASSERT_FALSE(scp_is_free());
    receive_event_capture(RF_SCP_CMD_LOG_READ_HEAD, SCP_TYPE_ACK);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_OK, done_result);
}

void test_config_status_shell_sends_get_and_accepts_captured_applied_body(void)
{
    char *args[] = {"rf", "cfg-status", "1"};
    scp_packet_t response = {0};
    const size_t count = sizeof(rf_scp_vectors) /
                         sizeof(rf_scp_vectors[0]);
    bool found = false;

    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    TEST_ASSERT_EQUAL_HEX8(RF_SCP_CMD_CFG_STATUS_GET, transmitted.cmd);
    TEST_ASSERT_EQUAL_HEX8(SCP_TYPE_GET, transmitted.type);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data_len);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[0]);
    TEST_ASSERT_EQUAL_UINT32(500U, cmd_ctx.timeout_ms);
    for (size_t index = 0U; index < count; index++)
    {
        const uint8_t *frame = rf_scp_vectors[index].logical;

        if ((RF_SCP_CMD_CFG_STATUS_NOTIFY == frame[3]) &&
            (3U == frame[8]) && (1U == frame[7]))
        {
            response.dst = frame[0];
            response.src = frame[1];
            response.type = SCP_TYPE_ACK;
            response.cmd = RF_SCP_CMD_CFG_STATUS_GET;
            response.seq = transmitted.seq;
            response.data_len = frame[5];
            (void)memcpy(response.data, &frame[7], response.data_len);
            found = true;
            break;
        }
    }
    TEST_ASSERT_TRUE(found);
    inject_packet(&response);
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_config_status_shell_rejects_bad_ids_and_preserves_busy_request(void)
{
    char *args[] = {"cfg-status", "1"};
    static char invalid[][5] = {"", "-1", "+1", "256", "1000", "1x"};

    for (size_t index = 0U; index < sizeof(invalid) / sizeof(invalid[0]);
         index++)
    {
        args[1] = invalid[index];
        TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_status(2, args));
    }
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_status(1, args));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_status(2, NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    args[1] = "1";
    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_status(2, args));
    args[1] = "2";
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_status(2, args));
    TEST_ASSERT_EQUAL_UINT8(1U, requested_group);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_config_status_shell_accepts_protocol_id_endpoints(void)
{
    char *args[] = {"cfg-status", "0"};

    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_status(2, args));
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[0]);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_TRUE(scp_is_free());
    args[1] = "255";
    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_status(2, args));
    TEST_ASSERT_EQUAL_UINT8(255U, transmitted.data[0]);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_epoch_ack_paces_feeders_for_ninety_seconds_across_tick_wrap(void)
{
    rf_inventory_start();
    complete_inventory();
    fake_tick = UINT32_MAX - 999U;
    TEST_ASSERT_TRUE(rf_inventory_refresh_epoch(1U, command_done));
    TEST_ASSERT_FALSE(rf_inventory_refresh_epoch(2U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(2U));
    TEST_ASSERT_FALSE(rf_inventory_refresh_epoch(2U, command_done));
    fake_tick = 88999U;
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    fake_tick = 89000U;
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(0U));
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(5U));
}

void test_failed_epoch_does_not_report_successful_refresh_wait(void)
{
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_refresh_epoch(1U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
}

void test_group_apply_shell_validates_arguments_and_passes_store_line_index(void)
{
    char *valid[] = {"cfg-apply", "3", "7"};
    char *invalid[] = {"cfg-apply", "0", "7"};

    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_apply(3, invalid));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_apply(2, valid));
    rf_group_start_ExpectAndReturn(2U, 7U, true);
    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_apply(3, valid));
    rf_group_start_ExpectAndReturn(2U, 7U, false);
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_apply(3, valid));
}

void test_shell_cannot_replace_a_running_web_apply_batch(void)
{
    char *valid[] = {"cfg-apply", "3", "7"};

    rf_apply_is_running_StopIgnore();
    rf_apply_is_running_ExpectAndReturn(true);
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_config_apply(3, valid));
}

static bool check_group_notification(const rf_scp_message_t *message,
                                      int call_count)
{
    TEST_ASSERT_EQUAL_INT(0, call_count);
    TEST_ASSERT_EQUAL_HEX8(RF_SCP_CMD_CFG_STATUS_NOTIFY, message->cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, message->body.config.group_id);
    TEST_ASSERT_EQUAL_UINT8(3U, message->body.config.state);
    TEST_ASSERT_EQUAL_UINT8(7U, message->body.config.member_bitmap);
    TEST_ASSERT_EQUAL_HEX16(0x096DU, message->body.config.config_crc);
    return true;
}

void test_group_notify_reaches_service_through_captured_wire_without_ack(void)
{
    const size_t count = sizeof(rf_scp_vectors) /
                         sizeof(rf_scp_vectors[0]);
    bool found = false;

    rf_group_handle_status_StopIgnore();
    rf_group_handle_status_StubWithCallback(check_group_notification);
    for (size_t index = 0U; index < count; index++)
    {
        const rf_scp_vector_t *vector = &rf_scp_vectors[index];

        if ((0 == strcmp("AY_06_yapilandirma_yazma.csv", vector->source)) &&
            (RF_SCP_CMD_CFG_STATUS_NOTIFY == vector->logical[3]) &&
            (3U == vector->logical[8]))
        {
            receive_frame(vector->wire, vector->wire_len);
            rf_comm_check_rx();
            found = true;
            break;
        }
    }
    TEST_ASSERT_TRUE(found);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

static rf_scp_message_t power_notification;
static uint32_t power_notify_calls;

static bool check_power_notification(const rf_scp_message_t *message,
                                     uint32_t now_ms, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(fake_tick, now_ms);
    TEST_ASSERT_EQUAL_HEX8(power_notification.cmd, message->cmd);
    TEST_ASSERT_EQUAL_UINT8(SCP_TYPE_SET, message->type);
    if (RF_SCP_CMD_PWR_SUMMARY == message->cmd)
    {
        TEST_ASSERT_EQUAL_UINT8(power_notification.body.power.seq,
                               message->body.power.seq);
        TEST_ASSERT_EQUAL_INT16(power_notification.body.power.battery_ma,
                               message->body.power.battery_ma);
        TEST_ASSERT_EQUAL_HEX32(power_notification.body.power.active_alarms,
                               message->body.power.active_alarms);
    }
    else
    {
        TEST_ASSERT_EQUAL_UINT8(power_notification.body.alarm.code,
                               message->body.alarm.code);
        TEST_ASSERT_EQUAL_UINT8(power_notification.body.alarm.value1,
                               message->body.alarm.value1);
        TEST_ASSERT_EQUAL_HEX32(power_notification.body.alarm.active,
                               message->body.alarm.active);
    }
    power_notify_calls++;
    return true;
}

void test_power_captures_reach_services_through_wire_without_ack(void)
{
    const size_t count = sizeof(rf_scp_vectors) /
                         sizeof(rf_scp_vectors[0]);
    uint32_t summaries = 0U;
    uint32_t alarms = 0U;

    power_notify_calls = 0U;
    power_board_handle_summary_StopIgnore();
    power_board_handle_alarm_StopIgnore();
    power_board_handle_summary_StubWithCallback(check_power_notification);
    power_board_handle_alarm_StubWithCallback(check_power_notification);
    for (size_t index = 0U; index < count; index++)
    {
        const rf_scp_vector_t *vector = &rf_scp_vectors[index];
        const uint8_t *logical = vector->logical;
        if ((SCP_TYPE_SET == logical[2]) &&
            ((RF_SCP_CMD_PWR_SUMMARY == logical[3]) ||
             (RF_SCP_CMD_PWR_ALARM == logical[3])))
        {
            scp_packet_t packet = {0};

            packet.dst = logical[0];
            packet.src = logical[1];
            packet.type = logical[2];
            packet.cmd = logical[3];
            packet.seq = logical[4];
            packet.data_len = logical[5];
            (void)memcpy(packet.data, &logical[7], packet.data_len);
            TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
                rf_scp_decode_message(&packet, &power_notification));
            receive_frame(vector->wire, vector->wire_len);
            rf_comm_check_rx();
            if (RF_SCP_CMD_PWR_SUMMARY == packet.cmd)
            {
                summaries++;
            }
            else
            {
                alarms++;
            }
        }
    }
    TEST_ASSERT_TRUE(0U < summaries);
    TEST_ASSERT_TRUE(0U < alarms);
    TEST_ASSERT_EQUAL_UINT32(summaries + alarms, power_notify_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

static uint32_t control_notify_calls;

static bool check_control_notification(const rf_scp_message_t *message,
                                       int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT8(SCP_TYPE_SET, message->type);
    if (RF_SCP_CMD_PWR_RESULT == message->cmd)
    {
        TEST_ASSERT_EQUAL_UINT8(5U, message->body.command_result.command);
        TEST_ASSERT_EQUAL_UINT8(1U, message->body.command_result.seq);
    }
    else
    {
        TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_PWR_TELEMETRY, message->cmd);
        for (size_t index = 0U; index < 96U; index++)
        {
            TEST_ASSERT_EQUAL_UINT8(index, message->body.telemetry.bytes[index]);
        }
    }
    control_notify_calls++;
    return true;
}

void test_power_command_captures_reach_control_service_without_ack(void)
{
    control_notify_calls = 0U;
    power_board_handle_command_result_StopIgnore();
    power_board_handle_command_result_StubWithCallback(
        check_control_notification);
    for (size_t index = 0U;
         index < sizeof(rf_scp_vectors) / sizeof(rf_scp_vectors[0]); index++)
    {
        const rf_scp_vector_t *vector = &rf_scp_vectors[index];
        if ((RF_SCP_CMD_PWR_RESULT == vector->logical[3]) &&
            (SCP_TYPE_SET == vector->logical[2]))
        {
            receive_frame(vector->wire, vector->wire_len);
            rf_comm_check_rx();
        }
    }
    TEST_ASSERT_EQUAL_UINT32(2U, control_notify_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

void test_r24_unsolicited_raw_notification_is_ignored_even_with_valid_length(void)
{
    scp_packet_t packet = {.src = RF_SCP_ADDR_HUB, .dst = RF_SCP_ADDR_RTU,
        .type = SCP_TYPE_SET, .cmd = RF_SCP_CMD_PWR_TELEMETRY,
        .data_len = 96U};

    control_notify_calls = 0U;
    power_board_handle_raw_StopIgnore();
    power_board_handle_raw_StubWithCallback(check_control_notification);
    for (size_t index = 0U; index < 96U; index++)
    {
        packet.data[index] = (uint8_t)index;
    }
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT32(0U, control_notify_calls);
    packet.data_len = 95U;
    inject_packet(&packet);
    TEST_ASSERT_EQUAL_UINT32(0U, control_notify_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

void test_live_wire_captures_rtu_receive_time_and_does_not_retime_on_read(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    const cp56time2a_t received = cp56time2a_from_rtc(&fake_rtc);

    inject_packet(&packet);
    rf_phase_data_t data;
    fake_rtc.day = 6U;
    fake_rtc.hour = 1U;
    fake_tick = 1000U;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_MEMORY(&received, &data.received_time, sizeof(received));
}

void test_invalid_clock_live_wire_keeps_iv_and_bad_packet_preserves_timestamp(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    rtc_valid = false;

    inject_packet(&packet);
    rf_phase_data_t data;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(1U, data.received_time.iv_bit);
    const cp56time2a_t received = data.received_time;
    rtc_valid = true;
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_UINT8(1U, data.received_time.iv_bit);
    packet.data_len--;
    inject_packet(&packet);
    TEST_ASSERT_TRUE(rf_get_source_data(5U, fake_tick, &data));
    TEST_ASSERT_EQUAL_MEMORY(&received, &data.received_time, sizeof(received));
}


void test_drain_wait_keeps_ram_times_across_reads_and_reason_changes(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    fake_tick = 1000U;
    const rf_inventory_entry_t replacement =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    TEST_ASSERT_TRUE(rf_inventory_update(&replacement, command_done));
    rf_inventory_wait_t wait;
    rf_inventory_get_wait(NULL);
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_STRING("checking", wait.reason);
    TEST_ASSERT_EQUAL_UINT32(0U, wait.total_ms);
    rf_inventory_continue();
    events_drained = false;
    fake_tick = 2000U;
    rf_inventory_continue();
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_STRING("mh_records", wait.reason);
    TEST_ASSERT_EQUAL_UINT32(1000U, wait.total_ms);
    TEST_ASSERT_EQUAL_UINT32(1000U, wait.reason_ms);
    fake_tick = 4000U;
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_UINT32(3000U, wait.total_ms);
    TEST_ASSERT_EQUAL_UINT32(3000U, wait.reason_ms);
    rf_events_drain_reason_IgnoreAndReturn("storage");
    rf_inventory_continue();
    fake_tick = 5000U;
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_STRING("storage", wait.reason);
    TEST_ASSERT_EQUAL_UINT32(4000U, wait.total_ms);
    TEST_ASSERT_EQUAL_UINT32(1000U, wait.reason_ms);
    rf_inventory_continue();
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_UINT32(1000U, wait.reason_ms);
    rf_alarm_is_idle_IgnoreAndReturn(false);
    rf_inventory_continue();
    fake_tick = 5500U;
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_STRING("alarm", wait.reason);
    TEST_ASSERT_EQUAL_UINT32(4500U, wait.total_ms);
    TEST_ASSERT_EQUAL_UINT32(500U, wait.reason_ms);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    rf_inventory_reset();
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_STRING("none", wait.reason);
    TEST_ASSERT_EQUAL_UINT32(0U, wait.total_ms);
}

void test_drain_wait_uses_unsigned_tick_difference_across_wrap(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    fake_tick = UINT32_MAX - 1000U;
    const rf_inventory_entry_t replacement =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    TEST_ASSERT_TRUE(rf_inventory_update(&replacement, command_done));
    fake_tick = 999U;
    rf_inventory_wait_t wait;
    rf_inventory_get_wait(&wait);
    TEST_ASSERT_EQUAL_UINT32(2000U, wait.total_ms);
    TEST_ASSERT_EQUAL_UINT32(2000U, wait.reason_ms);
}

void test_update_waits_for_live_logs_and_mh_drain_before_changing_binding(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = 5U;
    inject_packet(&packet);
    const rf_inventory_entry_t replacement =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_update(&replacement, command_done));
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    packet.data[29] = 0U;
    put_u32(&packet.data[5], 1500U);
    inject_packet(&packet);
    rf_events_request_drain_StopIgnore();
    rf_events_request_drain_Expect();
    rf_inventory_continue();
    events_drained = false;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_inventory_entry_t accepted;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x11U, accepted.eui64[0]);
    events_drained = true;
    drained_total = 4321U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    uint32_t boundary = 0U;
    TEST_ASSERT_TRUE(rf_inventory_get_boundary(&boundary));
    TEST_ASSERT_EQUAL_UINT32(4321U, boundary);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x11U, accepted.eui64[0]);
    TEST_ASSERT_FALSE(rf_inventory_get_boundary(&boundary));
}

void test_silent_device_skips_live_log_wait_but_still_requires_mh_drain(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = 5U;
    inject_packet(&packet);
    fake_tick = 30000U;
    const rf_inventory_entry_t replacement =
    {
        .zone = 1U, .feeder = 1U, .phase = 1U, .eui64 = {0x22U}
    };
    TEST_ASSERT_TRUE(rf_inventory_update(&replacement, command_done));
    rf_events_request_drain_StopIgnore();
    rf_events_request_drain_Expect();
    events_drained = false;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_manual_inventory_cannot_bypass_boot_protection_or_active_config(void)
{
    allow_inventory = false;
    TEST_ASSERT_FALSE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    allow_inventory = true;
    group_active = true;
    TEST_ASSERT_FALSE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_IDLE, rf_inventory_get_status());
}

void test_explicit_hub_replacement_arms_only_one_epoch_retry(void)
{
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
    rf_inventory_config_finished(1U, 5U);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[0]);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    fake_tick += 90000U;
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
}

void test_regular_epoch_or_other_failure_never_arms_a_replacement_retry(void)
{
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_refresh_epoch(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 5U);
    uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 6U);
    rf_inventory_config_finished(1U, 5U);
    before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_failed_replacement_epoch_and_mh_boot_clear_retry_authorization(void)
{
    rf_inventory_start();
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    rf_inventory_config_finished(1U, 5U);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_reset();
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
}

void test_accepted_inventory_match_detects_assignment_changes_and_extra_members(void)
{
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    feeder.config.ia_threshold += 1.0f;
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    feeder.r_eui64[0] ^= 0x80U;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    feeder.r_eui64[0] ^= 0x80U;
    feeder.config.zone_id++;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    feeder.config.zone_id--;
    feeder.config.rf_channel++;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    feeder.config.rf_channel--;
    feeder.config.fider_id = 4U;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    feeder.config.fider_id = 1U;
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    feeder.in_use = false;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
}

void test_failed_inventory_end_reloads_only_after_old_queue_drain(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    for (size_t step = 0U; step < MAX_POWER_LINE_COUNT * 3U; step++)
    {
        if (RF_SCP_CMD_INVENTORY_END == transmitted.cmd)
        {
            break;
        }
        deliver_response(SCP_TYPE_ACK, 0U);
        rf_inventory_continue();
    }
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    events_drained = false;
    const uint32_t previous = transmit_calls;

    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(previous, transmit_calls);
    events_drained = true;
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
}

static void set_storage_degraded(bool is_degraded)
{
    rf_events_storage_degraded_StopIgnore();
    rf_events_storage_degraded_IgnoreAndReturn(is_degraded);
}

void test_degraded_event_store_at_mh_boot_loads_inventory_without_drain(void)
{
    load_one_phase();
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    /* SCP R2.4 1.1: BOOT sonrasi degraded=1 iken envanter dogrudan yuklenir. */
    set_storage_degraded(true);
    events_drained = false;
    notify_boot(1U);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_IDLE, rf_inventory_get_status());
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    complete_inventory();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    uint32_t boundary = 1U;
    TEST_ASSERT_FALSE(rf_inventory_get_boundary(&boundary));
}

void test_degraded_event_store_refuses_operations_that_need_drain(void)
{
    load_one_phase();
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    entry.feeder = 0U;
    feeder.r_eui64[0] = 0x22U;
    set_storage_degraded(true);
    const rf_inventory_status_t status = rf_inventory_get_status();
    const uint32_t before = transmit_calls;
    const uint32_t previous_done = done_calls;

    /* SCP R2.4 4.7: olculmus sinir alinamayacagi icin islem baslamaz. */
    TEST_ASSERT_FALSE(rf_inventory_start());
    TEST_ASSERT_FALSE(rf_inventory_update(&entry, command_done));
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(status, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(previous_done, done_calls);
}

void test_full_inventory_aborts_when_event_store_degrades_during_drain(void)
{
    load_one_phase();
    feeder.r_eui64[0] = 0x22U;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    const rf_inventory_status_t status = rf_inventory_get_status();
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_start());
    events_drained = false;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    set_storage_degraded(true);

    rf_inventory_continue();
    /* Kart degisimi icin silme/envanter komutu gonderilmemelidir. */
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_INT(status, rf_inventory_get_status());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    rf_inventory_entry_t accepted;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x11U, accepted.eui64[0]);
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    uint32_t boundary = 1U;
    TEST_ASSERT_FALSE(rf_inventory_get_boundary(&boundary));
    /* Depo duzelince yukleme yeniden baslatilabilmelidir. */
    set_storage_degraded(false);
    events_drained = true;
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[1]);
}

void test_update_aborts_when_event_store_degrades_during_drain(void)
{
    load_one_phase();
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    const rf_inventory_entry_t original = entry;
    entry.feeder = 0U;
    const rf_inventory_status_t status = rf_inventory_get_status();
    const uint32_t before = transmit_calls;
    const uint32_t previous_done = done_calls;
    events_drained = false;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_DRAINING, rf_inventory_get_status());
    set_storage_degraded(true);

    rf_inventory_continue();
    /* SCP R2.4 4.7: olculmus sinir olmadan 0x06 gonderilmemelidir. */
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(previous_done + 1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_FALSE(has_done_packet);
    TEST_ASSERT_EQUAL_INT(status, rf_inventory_get_status());
    rf_inventory_entry_t current;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &current));
    TEST_ASSERT_EQUAL_MEMORY(&original, &current, sizeof(current));
    uint32_t boundary = 1U;
    TEST_ASSERT_FALSE(rf_inventory_get_boundary(&boundary));
    /* Depo duzelince ayni islem yeniden denenebilmelidir. */
    set_storage_degraded(false);
    events_drained = true;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
}

void test_move_aborts_when_event_store_degrades_during_drain(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    const rf_feeder_t previous = feeder;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
    events_drained = false;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_DRAINING, move_status.state);
    set_storage_degraded(true);

    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_MEMORY(&previous, &feeder, sizeof(feeder));
    TEST_ASSERT_EQUAL_HEX16(0U, journal.reserved);
    TEST_ASSERT_EQUAL_HEX16(0U, persisted_journal.reserved);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_STORAGE_ERROR, move_status.state);
    TEST_ASSERT_FALSE(rf_inventory_service_pending());
    TEST_ASSERT_FALSE(rf_inventory_is_active());
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    uint32_t boundary = 1U;
    TEST_ASSERT_FALSE(rf_inventory_get_boundary(&boundary));
    char *args[] = {"rf", "move", "status"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "storage-error"));
    /* Kalici isaret yokken bakim uyarisi yaniltici olur. */
    TEST_ASSERT_NULL(strstr(shell_output, "Maintenance required"));
    set_storage_degraded(false);
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
}

void test_full_inventory_change_preserves_old_binding_until_drain_and_ack(void)
{
    load_one_phase();
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    rf_inventory_entry_t accepted;

    packet.data[0] = 5U;
    packet.data[29] = 1U;
    inject_packet(&packet);
    feeder.r_eui64[0] = 0x22U;
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    const uint32_t before = transmit_calls;

    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x11U, accepted.eui64[0]);
    packet.data[29] = 0U;
    put_u32(&packet.data[5], 1500U);
    inject_packet(&packet);
    rf_inventory_continue();
    events_drained = false;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    events_drained = true;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[1]);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x11U, accepted.eui64[0]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0x22U, transmitted.data[3]);
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &accepted));
    TEST_ASSERT_EQUAL_UINT8(0x22U, accepted.eui64[0]);
}

void test_r2_status_without_boot_starts_time_and_inventory_protection(void)
{
    hub_major = 0U;
    hub_boot_received = false;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    scp_packet_t response = make_response(SCP_TYPE_ACK, 25U);
    (void)memcpy(&response.data[4], "022555bf", 9U);
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_comm_get_hub_major());
    TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    TEST_ASSERT_TRUE(rf_inventory_is_active());
}

void test_unknown_status_without_boot_cannot_guess_major(void)
{
    hub_major = 0U;
    hub_boot_received = false;
    rf_comm_periodic_jobs();
    scp_packet_t response = make_response(SCP_TYPE_ACK, 25U);
    (void)memcpy(&response.data[4], "unknown", 8U);
    inject_packet(&response);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(0U, rf_comm_get_hub_major());
    TEST_ASSERT_FALSE(time_sync_pending);
    TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
}

void test_rtu_restart_without_boot_time_error_does_not_wait_an_hour_for_inventory(void)
{
    hub_major = 0U;
    hub_boot_received = false;
    rf_comm_periodic_jobs();
    scp_packet_t response = make_response(SCP_TYPE_ACK, 25U);
    (void)memcpy(&response.data[4], "ac3e9c03", 9U);
    inject_packet(&response);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_FALSE(hub_boot_received);
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    TEST_ASSERT_TRUE(rf_inventory_is_active());
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    complete_inventory();
    fake_tick = 3599999U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick = 3600000U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    const uint32_t before_ack = transmit_calls;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT32(before_ack, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
}

void test_rf_log_shell_routes_all_levels_only_to_rf_module(void)
{
    char log[] = "log";
    char levels[][8] = {"off", "on", "verbose"};
    const log_lvl_t expected[] = {LOG_LVL_OFF, LOG_LVL_NORMAL, LOG_LVL_VERBOSE};
    for (size_t index = 0U; 3U > index; index++)
    {
        char *args[] = {log, levels[index]};
        console_logger_set_level_ExpectAndReturn(LOG_MOD_RF, expected[index], true);
        TEST_ASSERT_EQUAL_INT(0, rf_shell_log(2, args));
        console_logger_get_level_ExpectAndReturn(LOG_MOD_RF, expected[index]);
        TEST_ASSERT_EQUAL_INT(expected[index], rf_log_get_level());
    }
}

void test_rf_log_invalid_or_missing_level_never_changes_persistent_settings(void)
{
    char log[] = "log";
    char invalid[] = "invalid";
    char *args[] = {log, invalid};
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_log(2, args));
    console_logger_get_level_ExpectAndReturn(LOG_MOD_RF, LOG_LVL_NORMAL);
    console_logger_get_level_ExpectAndReturn(LOG_MOD_RF, LOG_LVL_NORMAL);
    TEST_ASSERT_EQUAL_INT(0, rf_shell_log(1, args));
}

void test_removed_device_is_explicitly_deleted_before_inventory_end(void)
{
    load_one_phase();
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
    (void)memset(feeder.r_eui64, 0, 8U);
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[1]);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_discovery_entry_t discovered;
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    TEST_ASSERT_TRUE(rf_discovery_get(0U, &discovered));
    TEST_ASSERT_EQUAL_UINT8(0x11U, discovered.eui64[0]);
    TEST_ASSERT_FALSE(discovered.has_rssi);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    rf_inventory_entry_t entry;
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, &entry));
    rf_phase_data_t data;
    TEST_ASSERT_FALSE(rf_get_source_data(5U, fake_tick, &data));
}

void test_failed_device_delete_preserves_binding_and_stops_upload(void)
{
    load_one_phase();
    (void)memset(feeder.r_eui64, 0, 8U);
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_EQUAL_UINT8(0x11U, entry.eui64[0]);
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    TEST_ASSERT_EQUAL_UINT8(0U, rf_discovery_get_count());
}

void test_phase_swap_cannot_start_a_normal_inventory_upload(void)
{
    feeder.s_eui64[0] = 0x22U;
    load_one_phase();
    feeder.r_eui64[0] = 0x22U;
    feeder.s_eui64[0] = 0x11U;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_FALSE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_EQUAL_UINT8(0x11U, entry.eui64[0]);
    TEST_ASSERT_TRUE(rf_inventory_get_binding(6U, &entry));
    TEST_ASSERT_EQUAL_UINT8(0x22U, entry.eui64[0]);
}

void test_cross_feeder_move_keeps_the_original_binding_and_sends_nothing(void)
{
    load_one_phase();
    feeder.config.fider_id = 2U;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_FALSE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_EQUAL_UINT8(0x11U, entry.eui64[0]);
    TEST_ASSERT_FALSE(rf_inventory_get_binding(9U, &entry));
}

void test_unchanged_assignment_does_not_send_a_delete_on_reload(void)
{
    load_one_phase();
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
}

void test_saved_delete_survives_rtu_state_reset_and_clears_only_at_end(void)
{
    load_one_phase();
    rf_feeder_t candidate = feeder;
    (void)memset(candidate.r_eui64, 0, 8U);
    staged_feeder = &candidate;
    TEST_ASSERT_TRUE(rf_inventory_prepare_save());
    feeder = candidate;
    staged_feeder = NULL;
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    TEST_ASSERT_EQUAL_UINT8(1U, journal.count);
    TEST_ASSERT_EQUAL_UINT8(0x11U, journal.entries[0].eui64[0]);
    rf_inventory_reset(); /* RAM-only state is lost; the journal is retained. */
    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
    rf_inventory_reset(); /* Lost progress after MH already deleted it. */
    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0x11U, transmitted.data[3]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, journal.pending);
    TEST_ASSERT_EQUAL_UINT8(0U, journal.count);
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    TEST_ASSERT_EQUAL_UINT8(1U, rf_discovery_get_count());
}

void test_journal_clear_failure_keeps_pending_work_and_blocks_final_match(void)
{
    load_one_phase();
    rf_feeder_t candidate = feeder;
    (void)memset(candidate.r_eui64, 0, 8U);
    staged_feeder = &candidate;
    TEST_ASSERT_TRUE(rf_inventory_prepare_save());
    feeder = candidate;
    staged_feeder = NULL;
    rf_inventory_reset();
    TEST_ASSERT_TRUE(rf_inventory_start());
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    journal_sync_result = -1;
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    journal_sync_result = 0;
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    complete_inventory();
    TEST_ASSERT_FALSE(rf_inventory_has_pending());
}

void test_pending_inventory_allows_same_target_but_rejects_replacement(void)
{
    load_one_phase();
    journal.pending = 1U;
    rf_feeder_t candidate = feeder;
    candidate.r_eui64[0] = 0x22U;
    staged_feeder = &candidate;
    TEST_ASSERT_FALSE(rf_inventory_prepare_save());
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    candidate = feeder;
    TEST_ASSERT_TRUE(rf_inventory_prepare_save());
    staged_feeder = NULL;   /* Aday yoksa gunluk yazilamaz. */
    TEST_ASSERT_FALSE(rf_inventory_prepare_save());
}

void test_invalid_saved_delete_count_never_sends_an_inventory_command(void)
{
    journal.pending = 1U;
    journal.count = RF_INVENTORY_JOURNAL_CAPACITY + 1U;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    TEST_ASSERT_TRUE(rf_inventory_has_pending());
}

void test_failed_new_assignment_keeps_saved_delete_until_successful_reload(void)
{
    feeder.s_eui64[0] = 0x33U;
    load_one_phase();
    feeder.r_eui64[0] = 0x22U;
    /* Web kayit sirasi: aday acilir, gunluk hazirlanir, blok kaydedilir. */
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    TEST_ASSERT_TRUE(rf_inventory_prepare_save());
    TEST_ASSERT_EQUAL_INT(0, rf_store_sync());
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0x33U, transmitted.data[3]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_PARTIAL, rf_inventory_get_status());
    TEST_ASSERT_EQUAL_UINT8(1U, journal.pending);
    TEST_ASSERT_FALSE(rf_inventory_matches_config());
    TEST_ASSERT_TRUE(rf_inventory_start());
    rf_inventory_continue();
    rf_inventory_continue();
    complete_inventory();
    TEST_ASSERT_FALSE(rf_inventory_has_pending());
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
}

void test_full_saved_delete_list_is_replayed_without_overflow(void)
{
    journal.pending = 1U;
    journal.count = RF_INVENTORY_JOURNAL_CAPACITY;
    for (uint8_t index = 0U; RF_INVENTORY_JOURNAL_CAPACITY > index; index++)
    {
        journal.entries[index].eui64[0] = (uint8_t)(0x40U + index);
        journal.entries[index].phase = (uint8_t)(index % 3U + 1U);
    }
    TEST_ASSERT_TRUE(rf_inventory_start());
    for (uint8_t index = 0U; RF_INVENTORY_JOURNAL_CAPACITY > index; index++)
    {
        TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
        TEST_ASSERT_EQUAL_UINT8((uint8_t)(0x40U + index), transmitted.data[3]);
        deliver_response(SCP_TYPE_ACK, 0U);
        rf_inventory_continue();
    }
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
    complete_inventory();
    TEST_ASSERT_FALSE(rf_inventory_has_pending());
}

static void receive_shell_live(uint8_t source)
{
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = source;
    put_u32(&packet.data[1], UINT32_MAX);
    put_u32(&packet.data[5], 1234U);
    packet.data[9] = 3U;
    packet.data[10] = 4U;
    put_u32(&packet.data[11], 0x3FC00000U);
    put_u32(&packet.data[15], 0x42000000U);
    put_u32(&packet.data[19], 0x41400000U);
    packet.data[23] = 0xF4U;
    packet.data[24] = 0xFFU;
    packet.data[25] = 0xB3U;
    packet.data[26] = 0xA5U;
    packet.data[27] = 1U;
    packet.data[28] = 1U;
    packet.data[29] = 99U;
    packet.data[30] = 254U;
    scp_pack_u16(&packet.data[31], 0x1234U);
    inject_packet(&packet);
}

void test_live_shell_formats_every_live_field_without_sending_request(void)
{
    static const char *const expected[] =
    {
        "RF LIVE | Fider 1 | Faz L1", "1100000000000000",
        "RF baglantisi      : ONLINE", "Source             : 0x05",
        "Sequence           : 4294967295", "Uptime             : 1234 s",
        "Boot counter       : 4660", "State              : 3",
        "Fault count        : 4", "Irms               : 1.500 A [GECERLI]",
        "VTrip              : 32.000 V [GECERLI]",
        "VHarvest           : 12.000 V [GECERLI]",
        "MCU temperature    : -12 C", "RSSI               : -77 dBm",
        "Status flags       : 0xA5", "FSM error          : 1",
        "Trip failed (LIVE) : 1", "Log pending        : 99",
        "Log wrap low       : 254", "Son LIVE yasi      : 0 ms"
    };
    load_one_phase();
    receive_shell_live(5U);
    const uint32_t previous_calls = transmit_calls;
    char *args[] = {"rf", "live", "1", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(4, args));
    for (size_t index = 0U; index < (sizeof(expected) / sizeof(expected[0]));
         index++)
    {
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(shell_output, expected[index]),
                                      expected[index]);
    }
    TEST_ASSERT_EQUAL_UINT32(previous_calls, transmit_calls);
    TEST_ASSERT_NULL(strstr(console_output, "RF LIVE |"));
}

void test_live_shell_feeder_prints_three_phase_blocks_and_missing_data(void)
{
    feeder.s_eui64[0] = 0x22U;
    feeder.t_eui64[0] = 0x33U;
    load_one_phase();
    receive_shell_live(5U);
    receive_shell_live(7U);
    char *args[] = {"rf", "live", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    const char *first = strstr(shell_output, "Fider 1 | Faz L1");
    const char *second = strstr(shell_output, "Fider 1 | Faz L2");
    const char *third = strstr(shell_output, "Fider 1 | Faz L3");
    TEST_ASSERT_NOT_NULL(first);
    TEST_ASSERT_NOT_NULL(second);
    TEST_ASSERT_NOT_NULL(third);
    TEST_ASSERT_TRUE(first < second);
    TEST_ASSERT_TRUE(second < third);
    const char *missing = strstr(second, "ACK verilmis envanter/canli veri yok");
    TEST_ASSERT_NOT_NULL(missing);
    TEST_ASSERT_TRUE(missing < third);
    TEST_ASSERT_NOT_NULL(strstr(third, "Source             : 0x07"));
}

void test_live_shell_stale_and_invalid_values_remain_explicit(void)
{
    load_one_phase();
    receive_shell_live(5U);
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    put_u32(&packet.data[5], 1235U);
    put_u32(&packet.data[11], 0x7FC00000U);
    put_u32(&packet.data[15], 0x7F800000U);
    inject_packet(&packet);
    fake_tick += 30000U;
    char *args[] = {"rf", "live", "1", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(4, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "OFFLINE / TAZE LIVE YOK"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Son LIVE yasi      : 30000 ms"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output,
        "Irms               : GECERSIZ (NaN/Inf)"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output,
        "VTrip              : GECERSIZ (NaN/Inf)"));
}

void test_live_shell_feeder_shows_complete_payload_for_each_available_phase(void)
{
    feeder.s_eui64[0] = 0x22U;
    feeder.t_eui64[0] = 0x33U;
    load_one_phase();
    receive_shell_live(5U);
    receive_shell_live(6U);
    receive_shell_live(7U);
    fake_tick = 123U;
    const uint32_t previous_calls = transmit_calls;
    char *args[] = {"rf", "live", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    const char *position = shell_output;
    for (uint8_t phase = 1U; phase <= 3U; phase++)
    {
        char heading[32];
        (void)xsnprintf(heading, sizeof(heading), "Fider 1 | Faz L%u",
                        (unsigned)phase);
        position = strstr(position, heading);
        TEST_ASSERT_NOT_NULL(position);
        position = strstr(position, "Son LIVE yasi      : 123 ms");
        TEST_ASSERT_NOT_NULL(position);
        position = strstr(position, "Log wrap low       : 254");
        TEST_ASSERT_NOT_NULL(position);
    }
    TEST_ASSERT_EQUAL_UINT32(previous_calls, transmit_calls);
}

void test_live_shell_event_only_alarm_does_not_invent_live_payload(void)
{
    load_one_phase();
    TEST_ASSERT_TRUE(rf_open_trip_failure_alarm(1U, 1U, 1U));
    char *args[] = {"rf", "live", "1", "1"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(4, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Acma alarmi        : 1"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "LIVE_DATA          : Henuz alinmadi"));
    TEST_ASSERT_NULL(strstr(shell_output, "Sequence"));
    TEST_ASSERT_NULL(strstr(shell_output, "Irms"));
}

void test_live_shell_rejects_invalid_input_without_reading_or_sending(void)
{
    static char *args[][5] =
    {
        {"rf", "live"}, {"rf", "live", "0"},
        {"rf", "live", "5"}, {"rf", "live", "11"},
        {"rf", "live", "1", "0"}, {"rf", "live", "1", "4"},
        {"rf", "live", "1", "11"}, {"rf", "live", "1", "1", "extra"}
    };
    static const int32_t counts[] = {2, 3, 3, 3, 4, 4, 4, 5};
    for (size_t index = 0U; index < (sizeof(counts) / sizeof(counts[0])); index++)
    {
        shell_length = 0U;
        shell_output[0] = '\0';
        TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(counts[index], args[index]));
        TEST_ASSERT_NOT_NULL(strstr(shell_output, "Kullanim: rf live"));
        TEST_ASSERT_NULL(strstr(shell_output, "RF LIVE |"));
    }
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_live(2, NULL));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_live(3, NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

void test_live_shell_unassigned_feeder_still_prints_all_three_phases(void)
{
    char *args[] = {"rf", "live", "4"};
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(3, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Fider 4 | Faz L1"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Fider 4 | Faz L2"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Fider 4 | Faz L3"));
    TEST_ASSERT_NULL(strstr(shell_output, "Sequence"));
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
}

void test_r23_auth_rejection_queues_one_epoch_and_waits_90_seconds(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    const uint32_t before = transmit_calls;
    rf_inventory_note_auth_failure(1U);
    rf_inventory_note_auth_failure(1U);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_note_auth_failure(1U);
    fake_tick += 89999U;
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
    fake_tick++;
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 2U, transmit_calls);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 2U, transmit_calls);
}

void test_r23_auth_rejection_does_not_repeat_maintenance_error(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    rf_inventory_note_auth_failure(1U);
    rf_inventory_continue();
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_new_zero_zone_assignment_is_rejected_without_starting_drain(void)
{
    load_one_phase();
    const rf_inventory_entry_t candidate = {.zone = 0U, .feeder = 1U,
        .phase = 2U, .eui64 = {0x22U}};
    const uint32_t before = transmit_calls;
    TEST_ASSERT_FALSE(rf_inventory_update(&candidate, command_done));
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_READY, rf_inventory_get_status());
}

void test_inventory_save_rejects_zone_change_and_preserves_journal(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_feeder_t candidate = feeder;
    candidate.config.zone_id = 2U;
    staged_feeder = &candidate;
    const rf_inventory_journal_t before = journal;
    TEST_ASSERT_FALSE(rf_inventory_prepare_save());
    TEST_ASSERT_EQUAL_MEMORY(&before, &journal, sizeof(journal));
    TEST_ASSERT_EQUAL_UINT8(1U, feeder.config.zone_id);
}

void test_r23_auth_maintenance_busy_uses_existing_error_retry_then_recovers(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    rf_inventory_note_auth_failure(1U);
    rf_inventory_continue();
    const uint8_t first_seq = transmitted.seq;
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    fake_tick += 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    TEST_ASSERT_NOT_EQUAL(first_seq, transmitted.seq);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    fake_tick += 90000U;
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
}

void test_new_feeder_cannot_change_known_hub_zone_after_restart(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_inventory_reset();
    second_feeder.in_use = true;
    second_feeder.config.fider_id = 2U;
    second_feeder.config.zone_id = 2U;
    second_feeder.r_eui64[0] = 0x33U;
    TEST_ASSERT_FALSE(rf_inventory_prepare_save());
    TEST_ASSERT_EQUAL_UINT8(0U, journal.pending);
}

void test_initial_inventory_empty_slots_do_not_invalidate_new_fault_evidence(void)
{
    rf_faults_init();
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_scp_event_t opening = {.event = 1U, .zone = 1U, .feeder = 1U,
        .phase = 1U, .boot_counter = 1U, .uptime_sec = 10U,
        .clock_quality = 1U};
    const cp56time2a_t time = cp56time2a_make(10000U, 0U, 12U,
                                            7U, 3U, 10U, 26U);
    (void)memcpy(opening.timestamp, &time, sizeof(time));
    TEST_ASSERT_EQUAL_INT(RF_FAULT_PERMANENT, rf_faults_classify(&opening));
    rf_fault_stats_t count;
    TEST_ASSERT_TRUE(rf_faults_get_stats(1U, 1U, &count));
    TEST_ASSERT_EQUAL_UINT32(1U, count.permanent);
    TEST_ASSERT_EQUAL_UINT32(0U, count.uncertain);
    TEST_ASSERT_EQUAL_UINT32(1U, count.pending);
}

void test_r24_deletion_ignores_zone_and_preserves_other_bindings(void)
{
    load_one_phase();
    rf_inventory_entry_t deletion = {.zone = 0U, .feeder = 0U,
        .phase = 1U, .eui64 = {0x11U}};
    TEST_ASSERT_TRUE(start_update(&deletion, command_done));
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(0U, transmitted.data[1]);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_entry_t binding;
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, &binding));
}

void test_r23_status_zero_accepts_current_nonzero_group_without_changing_requested_id(void)
{
    char *args[] = {"cfg-status", "0"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_status(2, args));
    const scp_packet_t response = {.dst = RF_SCP_ADDR_RTU, .src = RF_SCP_ADDR_HUB,
        .type = SCP_TYPE_ACK, .cmd = RF_SCP_CMD_CFG_STATUS_GET, .seq = transmitted.seq,
        .data_len = 8U, .data = {17U, 4U, 7U, 3U, 0U, 0U, 0U}};
    inject_packet(&response);
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "MH group=17 state=FAILED"));
    TEST_ASSERT_NULL(strstr(shell_output, "unexpected group ID"));
    TEST_ASSERT_EQUAL_UINT8(0U, requested_group);
    TEST_ASSERT_TRUE(scp_is_free());
}

void test_r23_status_nonzero_still_rejects_different_group(void)
{
    char *args[] = {"cfg-status", "17"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_config_status(2, args));
    const scp_packet_t response = {.dst = RF_SCP_ADDR_RTU, .src = RF_SCP_ADDR_HUB,
        .type = SCP_TYPE_ACK, .cmd = RF_SCP_CMD_CFG_STATUS_GET, .seq = transmitted.seq,
        .data_len = 8U, .data = {18U, 4U, 7U, 3U, 0U, 0U, 0U}};
    inject_packet(&response);
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "unexpected group ID"));
    TEST_ASSERT_NULL(strstr(shell_output, "MH group=18"));
}

void test_r23_busy_does_not_consume_the_extra_epoch_refresh(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    const uint32_t before = transmit_calls;
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    fake_tick += 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_TRUE(scp_is_free());
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 2U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 2U, transmit_calls);
}

void test_r23_extra_epoch_permanent_error_does_not_repeat_forever(void)
{
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_r23_status_without_boot_starts_time_and_inventory_protection(void)
{
    hub_major = 0U;
    hub_boot_received = false;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    scp_packet_t response = make_response(SCP_TYPE_ACK, 25U);
    (void)memcpy(&response.data[4], "ac3e9c03", 9U);
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_comm_get_hub_major());
    TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
    TEST_ASSERT_TRUE(rf_inventory_is_active());
}

void test_rf_reset_uses_100_ms_pulse_and_existing_boot_recovery_without_blocking(void)
{
    load_one_phase();
    const uint32_t before = transmit_calls;
    bsp_rf_reset_Expect(true);
    TEST_ASSERT_TRUE(rf_comm_reset_hub());
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
    TEST_ASSERT_FALSE(rf_comm_can_load_inventory());
    TEST_ASSERT_FALSE(scp_is_free());
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
    notify_boot(1U); /* Ignore bytes received while the reset is asserted. */
    TEST_ASSERT_FALSE(hub_boot_received);
    fake_tick = 99U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_FALSE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    fake_tick = 100U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    notify_boot(1U);
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
    TEST_ASSERT_TRUE(rf_comm_can_load_inventory());
}

void test_rf_reset_pulse_preserves_duration_across_tick_wrap(void)
{
    fake_tick = UINT32_MAX - 49U;
    bsp_rf_reset_Expect(true);
    TEST_ASSERT_TRUE(rf_comm_reset_hub());
    fake_tick = 49U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_FALSE(scp_is_free());
    fake_tick = 50U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
    TEST_ASSERT_TRUE(scp_is_free());
}

static bool apply_running(int call_count)
{
    (void)call_count;
    return true;
}

void test_rf_reset_does_not_interrupt_bridge_or_active_operations(void)
{
    bridge_enabled = true;
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
    bridge_enabled = false;
    group_active = true;
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
    group_active = false;
    rf_apply_is_running_StubWithCallback(apply_running);
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
    rf_apply_is_running_IgnoreAndReturn(false);
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_GET, RF_SCP_CMD_GET_STATUS, NULL, 0U, 500U, 0U, command_done));
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_FALSE(rf_comm_reset_hub());
}

/**
 * @brief Kullanici oturumu MH resetini ve yonetim alt komutlarini baslatamaz.
 */
void test_rf_admin_subcommands_are_rejected_for_user_session(void)
{
    char *reset[] = {"rf", "reset"};
    char *epoch[] = {"rf", "epoch", "1"};
    char *abort_cmd[] = {"rf", "cfg-abort"};
    char *disc[] = {"rf", "disc"};
    terminal_level = SHELL_LVL_USER;
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(2, reset));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(3, epoch));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(2, abort_cmd));
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(2, disc));
    TEST_ASSERT_FALSE(reset_asserted);
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Permission denied."));
}

void test_rf_reset_shell_rejects_extra_arguments_before_touching_gpio(void)
{
    terminal_level = SHELL_LVL_SUPER_USER;
    char *invalid[] = {"rf", "reset", "extra"};
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(3, invalid));
    TEST_ASSERT_FALSE(reset_asserted);
    char *valid[] = {"rf", "reset"};
    bsp_rf_reset_Expect(true);
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(2, valid));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "MH reset started"));
    fake_tick += 100U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
}

void test_rf_reset_allows_boot_before_the_existing_liveness_fallback(void)
{
    bsp_rf_reset_Expect(true);
    TEST_ASSERT_TRUE(rf_comm_reset_hub());
    fake_tick = 100U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    fake_tick = 10099U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(0U, transmit_calls);
    fake_tick = 10100U;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_HEX8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
}


static rf_epoch_status_t epoch_status(void)
{
    rf_epoch_status_t out;
    TEST_ASSERT_TRUE(rf_inventory_get_epoch_status(1U, &out));
    return out;
}

static void start_epoch_observation(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
}

static void epoch_live(uint8_t pending, uint16_t boot)
{
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = pending;
    scp_pack_u16(&packet.data[31], boot);
    put_u32(&packet.data[5], fake_tick / 1000U + 100U);
    inject_packet(&packet);
}

void test_epoch_missing_120_requires_180_seconds_live_then_fresh_head(void)
{
    start_epoch_observation();
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().expected_phases);
    fake_tick += 179999U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    fake_tick++;
    rf_inventory_epoch_head_started();
    epoch_live(0U, 2U);
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().missing_phases);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
    TEST_ASSERT_EQUAL_HEX8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(epoch_status().retry_used);
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().missing_phases);
    rf_inventory_config_finished(1U, 5U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before + 1U, transmit_calls);
}

void test_epoch_report_uses_90_seconds_and_is_not_a_120_phase_mask(void)
{
    start_epoch_observation();
    fake_tick += 20000U;
    const rf_scp_event_t event = {.event = 201U, .feeder = 1U, .permanent_faults = 6U};
    rf_inventory_epoch_event(&event, false, fake_tick);
    fake_tick += 89999U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    fake_tick++;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(6U, epoch_status().report_phases);
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().missing_phases);
}

void test_epoch_late_and_duplicate_120_are_diagnostic_and_source_checked(void)
{
    start_epoch_observation();
    rf_scp_event_t event = {.event = 120U, .feeder = 1U, .phase = 1U};
    rf_inventory_epoch_event(&event, false, fake_tick);
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().received_phases);
    fake_tick += 100000U;
    rf_inventory_epoch_event(&event, true, fake_tick);
    rf_inventory_epoch_event(&event, true, fake_tick);
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().received_phases);
    fake_tick += 80000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    TEST_ASSERT_TRUE(epoch_status().active);
    rf_inventory_config_finished(1U, 0U);
    TEST_ASSERT_FALSE(epoch_status().active);
}

void test_epoch_pending_data_invalidates_an_in_flight_empty_head(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    epoch_live(1U, 2U);
    epoch_live(0U, 2U);
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().missing_phases);
}

void test_epoch_inferred_ay_restart_cannot_trigger_an_absence_retry(void)
{
    start_epoch_observation();
    epoch_live(0U, 2U);
    fake_tick += 180000U;
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 5U;
    packet.data[29] = 0U;
    scp_pack_u16(&packet.data[31], 2U);
    put_u32(&packet.data[5], 105U);
    inject_packet(&packet);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
    TEST_ASSERT_FALSE(epoch_status().active);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
}

void test_epoch_duplicate_report_does_not_restart_the_90_second_wait(void)
{
    start_epoch_observation();
    const rf_scp_event_t event = {.event = 201U, .feeder = 1U};
    fake_tick += 1000U;
    rf_inventory_epoch_event(&event, false, fake_tick);
    fake_tick += 90000U;
    rf_inventory_epoch_event(&event, false, fake_tick);
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(1U, epoch_status().missing_phases);
}

void test_epoch_ay_restart_and_pending_99_stop_absence_retry(void)
{
    start_epoch_observation();
    epoch_live(0U, 2U);
    fake_tick += 180000U;
    epoch_live(0U, 3U);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
    TEST_ASSERT_FALSE(epoch_status().active);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().missing_phases);
    TEST_ASSERT_TRUE(rf_inventory_hub_replaced(1U, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    epoch_live(99U, 3U);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
    TEST_ASSERT_FALSE(epoch_status().active);
}

void test_epoch_store_reset_cancels_a_pending_absence_retry(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    const rf_scp_event_t event = {.event = 138U};
    rf_inventory_epoch_event(&event, false, fake_tick);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
}

void test_epoch_applied_cancels_a_pending_absence_retry(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    rf_inventory_config_finished(1U, 0U);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_epoch_absence_wait_handles_tick_wrap_and_json_shows_diagnostics(void)
{
    fake_tick = UINT32_MAX - 1000U;
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    char json[5000];
    size_t length;
    TEST_ASSERT_TRUE(rf_json_monitor_build(json, sizeof(json), 0, fake_tick, &length));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"Missing120\":1"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"RetryUsed\":false"));
    rf_inventory_reset();
    TEST_ASSERT_FALSE(epoch_status().active);
    TEST_ASSERT_FALSE(rf_inventory_get_epoch_status(0U, NULL));
    TEST_ASSERT_FALSE(rf_inventory_get_epoch_status(5U, NULL));
}

void test_staged_phase_move_is_detected_before_persistence(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    rf_feeder_t candidate = feeder;
    (void)memset(candidate.r_eui64, 0, 8U);
    candidate.s_eui64[0] = 0x11U;
    staged_feeder = &candidate;
    TEST_ASSERT_TRUE(rf_inventory_has_relocation());
    candidate.s_eui64[0] = 0x22U;
    TEST_ASSERT_FALSE(rf_inventory_has_relocation());
    TEST_ASSERT_TRUE(rf_inventory_prepare_save());
}


void test_epoch_absence_retry_timeout_cannot_be_rearmed_by_later_heads(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    rf_inventory_continue();
    fake_tick += 1000U;
    scp_process(fake_tick);
    fake_tick += 1000U;
    scp_process(fake_tick);
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_TRUE(epoch_status().uncertain);
    TEST_ASSERT_FALSE(epoch_status().active);
    const uint32_t before = transmit_calls;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_epoch_absence_retry_busy_preserves_the_shared_extra_budget(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    epoch_live(0U, 2U);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    rf_inventory_continue();
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    fake_tick += 1000U;
    scp_process(fake_tick);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_TRUE(scp_is_free());
    TEST_ASSERT_FALSE(epoch_status().retry_used);
    TEST_ASSERT_TRUE(epoch_status().active);
    rf_inventory_continue();
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(epoch_status().retry_used);
}

void test_epoch_unknown_source_live_cannot_prove_an_empty_ay_queue(void)
{
    start_epoch_observation();
    fake_tick += 180000U;
    scp_packet_t packet = captured_notification(RF_SCP_CMD_LIVE_DATA);
    packet.data[0] = 6U;
    packet.data[29] = 0U;
    inject_packet(&packet);
    rf_inventory_epoch_head_started();
    rf_inventory_epoch_ring_empty();
    TEST_ASSERT_EQUAL_UINT8(0U, epoch_status().checked_phases);
}


void test_epoch_replacement_ack_invalidates_the_previous_identity_observations(void)
{
    start_epoch_observation();
    const rf_inventory_entry_t replacement = {.zone = 1U, .feeder = 1U,
        .phase = 1U, .eui64 = {0x22U}};
    TEST_ASSERT_TRUE(start_update(&replacement, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
    TEST_ASSERT_FALSE(epoch_status().active);
    rf_inventory_config_finished(1U, 5U);
    fake_tick += 180000U;
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}


void test_epoch_uncertain_result_cannot_be_rearmed_by_more_144_records(void)
{
    start_epoch_observation();
    const rf_scp_event_t event = {.event = 138U};
    rf_inventory_epoch_event(&event, false, fake_tick);
    fake_tick += 180000U;
    const uint32_t before = transmit_calls;
    rf_inventory_note_auth_failure(1U);
    rf_inventory_note_auth_failure(1U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(epoch_status().uncertain);
}

static void start_service_move(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(3U, transmitted.data[2]);
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    TEST_ASSERT_TRUE(rf_eui64_is_zero(feeder.r_eui64));
    TEST_ASSERT_FALSE(rf_eui64_is_zero(feeder.t_eui64));
    TEST_ASSERT_EQUAL_HEX16(journal.reserved, persisted_journal.reserved);
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
}

static void prove_service_assignment(void)
{
    const rf_scp_event_t report = {.event = 201U, .feeder = 1U, .permanent_faults = 4U};
    rf_inventory_epoch_event(&report, false, fake_tick);
    const rf_scp_event_t assignment = {.event = 120U, .zone = 1U, .feeder = 1U, .phase = 3U};
    rf_inventory_epoch_event(&assignment, true, fake_tick);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_RESET, move_status.state);
    bsp_rf_reset_Expect(true);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_LIVE, move_status.state);
    fake_tick += 100U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_matches_config());
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
}

void test_service_move_requires_verified_new_live_and_ninety_seconds_before_marker_clear(void)
{
    start_service_move();
    prove_service_assignment();
    scp_packet_t live = captured_notification(RF_SCP_CMD_LIVE_DATA);
    live.data[0] = 7U;
    fake_tick = 89999U;
    inject_packet(&live);
    rf_inventory_continue();
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    fake_tick = 90000U;
    put_u32(&live.data[5], 101U);
    inject_packet(&live);
    rf_inventory_continue();
    TEST_ASSERT_FALSE(rf_inventory_service_pending());
    TEST_ASSERT_EQUAL_INT(RF_MOVE_COMPLETE, move_status.state);
    TEST_ASSERT_EQUAL_HEX16(0U, persisted_journal.reserved);
    TEST_ASSERT_TRUE(rf_inventory_epoch_ready(1U));
}

void test_service_marker_survives_rtu_state_loss_and_normal_inventory_completion(void)
{
    start_service_move();
    const uint16_t marker = persisted_journal.reserved;
    move_status = (rf_move_status_t){0}; /* RTU RAM loss, durable NVRAM retained. */
    journal = persisted_journal;
    rf_inventory_reset();
    rf_move_status_t status;
    rf_inventory_move_status(&status);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_INTERRUPTED, status.state);
    TEST_ASSERT_EQUAL_UINT8(0U, status.line);
    TEST_ASSERT_EQUAL_UINT8(0U, status.from_phase);
    TEST_ASSERT_EQUAL_UINT8(2U, status.to_phase);
    journal.pending = 1U;
    TEST_ASSERT_TRUE(rf_inventory_start());
    complete_inventory();
    TEST_ASSERT_FALSE(journal.pending);
    TEST_ASSERT_EQUAL_HEX16(marker, journal.reserved);
    TEST_ASSERT_EQUAL_HEX16(marker, persisted_journal.reserved);
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(1U));
    TEST_ASSERT_FALSE(rf_inventory_epoch_ready(2U));
    TEST_ASSERT_FALSE(rf_inventory_prepare_save());
    TEST_ASSERT_FALSE(rf_inventory_move_finish());
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    char *args[] = {"rf", "move", "status"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "interrupted"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Maintenance required"));
}

void test_service_move_waits_for_old_live_pending_and_drain_before_storage_or_rf(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    scp_packet_t live = captured_notification(RF_SCP_CMD_LIVE_DATA);
    live.data[0] = 5U;
    live.data[29] = 1U;
    inject_packet(&live);
    const rf_feeder_t previous = feeder;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_HEX16(0U, journal.reserved);
    TEST_ASSERT_EQUAL_MEMORY(&previous, &feeder, sizeof(feeder));
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    live.data[29] = 0U;
    fake_tick += 1000U;
    put_u32(&live.data[5], 101U);
    inject_packet(&live);
    events_drained = false;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_HEX16(0U, persisted_journal.reserved);
    events_drained = true;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_UPDATE, transmitted.cmd);
    TEST_ASSERT_NOT_EQUAL(0U, persisted_journal.reserved);
}

void test_service_target_storage_failure_preserves_old_mapping_and_does_not_send_update(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    const rf_feeder_t previous = feeder;
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
    journal_sync_result = -1;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_EQUAL_MEMORY(&previous, &feeder, sizeof(feeder));
    TEST_ASSERT_EQUAL_HEX16(0U, journal.reserved);
    TEST_ASSERT_FALSE(rf_inventory_service_pending());
    TEST_ASSERT_EQUAL_INT(RF_MOVE_STORAGE_ERROR, move_status.state);
}

void test_service_primary_only_target_save_blocks_rf_and_retains_durable_marker(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    const uint32_t before = transmit_calls;
    TEST_ASSERT_TRUE(rf_inventory_move_begin(0U, 0U, 2U, true));
    journal_sync_result = 1;
    rf_inventory_continue();
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    TEST_ASSERT_NOT_EQUAL(0U, persisted_journal.reserved);
    TEST_ASSERT_TRUE(rf_eui64_is_zero(feeder.r_eui64));
    TEST_ASSERT_FALSE(rf_eui64_is_zero(feeder.t_eui64));
    TEST_ASSERT_EQUAL_INT(RF_MOVE_STORAGE_ERROR, move_status.state);
    char *args[] = {"rf", "move", "status"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "storage-error"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Maintenance required"));
}

void test_service_cannot_finish_without_new_source_live_and_failed_clear_can_be_retried_with_proof(void)
{
    start_service_move();
    prove_service_assignment();
    fake_tick = 90000U;
    rf_inventory_continue();
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    scp_packet_t live = captured_notification(RF_SCP_CMD_LIVE_DATA);
    live.data[0] = 5U; /* Old source is no longer bound. */
    inject_packet(&live);
    TEST_ASSERT_FALSE(rf_inventory_move_finish());
    live.data[0] = 7U;
    inject_packet(&live);
    journal_sync_result = -1;
    TEST_ASSERT_FALSE(rf_inventory_move_finish());
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    TEST_ASSERT_NOT_EQUAL(0U, persisted_journal.reserved);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_SAVE_FAILED, move_status.state);
    journal_sync_result = 0;
    TEST_ASSERT_TRUE(rf_inventory_move_finish());
    TEST_ASSERT_EQUAL_HEX16(0U, persisted_journal.reserved);
}

void test_service_move_requires_both_201_and_verified_target_120_before_reset(void)
{
    start_service_move();
    const rf_scp_event_t report = {.event = 201U, .feeder = 1U, .permanent_faults = 4U};
    rf_inventory_epoch_event(&report, false, fake_tick);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    rf_scp_event_t assignment = {.event = 120U, .zone = 1U, .feeder = 1U, .phase = 3U};
    rf_inventory_epoch_event(&assignment, false, fake_tick);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    assignment.phase = 1U;
    rf_inventory_epoch_event(&assignment, true, fake_tick);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    assignment.phase = 3U;
    rf_inventory_epoch_event(&assignment, true, fake_tick);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_RESET, move_status.state);
}

void test_service_move_rejects_unconfirmed_used_or_unknown_slot_and_requires_admin(void)
{
    feeder.config.zone_id = 1U;
    load_one_phase();
    const uint32_t before = transmit_calls;
    TEST_ASSERT_FALSE(rf_inventory_move_begin(0U, 0U, 2U, false));
    TEST_ASSERT_FALSE(rf_inventory_move_begin(0U, 0U, 0U, true));
    TEST_ASSERT_FALSE(rf_inventory_move_begin(7U, 0U, 2U, true));
    TEST_ASSERT_FALSE(rf_inventory_move_begin(0U, 1U, 2U, true));
    rf_events_storage_degraded_IgnoreAndReturn(true);
    TEST_ASSERT_FALSE(rf_inventory_move_begin(0U, 0U, 2U, true));
    rf_events_storage_degraded_IgnoreAndReturn(false);
    (void)memcpy(feeder.t_eui64, feeder.r_eui64, 8U);
    TEST_ASSERT_FALSE(rf_inventory_move_begin(0U, 0U, 2U, true));
    (void)memset(feeder.t_eui64, 0, 8U);
    char *args[] = {"rf", "move", "1", "1", "3", "confirm-unused"};
    TEST_ASSERT_EQUAL_INT(-1, rf_shell_command(6, args));
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_FALSE(rf_inventory_service_pending());
    terminal_level = SHELL_LVL_SUPER_USER;
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(6, args));
    TEST_ASSERT_EQUAL_INT(RF_MOVE_DRAINING, move_status.state);
}

void test_r24_initial_inventory_rejects_zero_zone_without_transmitting_assignment(void)
{
    feeder.config.zone_id = 0U;
    TEST_ASSERT_TRUE(rf_inventory_start());
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    TEST_ASSERT_FALSE(rf_inventory_is_loaded());
    TEST_ASSERT_EQUAL_INT(RF_INVENTORY_ERROR, rf_inventory_get_status());
    rf_inventory_entry_t binding;
    TEST_ASSERT_FALSE(rf_inventory_get_binding(5U, &binding));
}

void test_r24_inventory_zone_boundaries_and_rejected_entries_preserve_valid_member(void)
{
    static const uint8_t zones[] = {0U, 1U, 7U, 8U, UINT8_MAX};
    for (size_t index = 0U; index < sizeof(zones); index++)
    {
        rf_inventory_reset();
        feeder.config.zone_id = zones[index];
        const uint32_t before = transmit_calls;
        TEST_ASSERT_TRUE(rf_inventory_start());
        if ((zones[index] == 1U) || (zones[index] == 7U))
        {
            TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_SET, transmitted.cmd);
            TEST_ASSERT_EQUAL_UINT8(zones[index], transmitted.data[0]);
        }
        else
        {
            TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_INVENTORY_END, transmitted.cmd);
        }
        complete_inventory();
        TEST_ASSERT_EQUAL_UINT32(before + (((zones[index] == 1U) || (zones[index] == 7U)) ? 2U : 1U),
                                 transmit_calls);
        TEST_ASSERT_EQUAL_INT(((zones[index] == 1U) || (zones[index] == 7U)) ?
                             RF_INVENTORY_READY : RF_INVENTORY_ERROR, rf_inventory_get_status());
    }
}

void test_r24_config_abort_busy_returns_immediately_without_another_abort(void)
{
    const uint8_t group_id = 1U;
    TEST_ASSERT_TRUE(scp_send_command(SCP_TYPE_SET, RF_SCP_CMD_CFG_ABORT,
        &group_id, 1U, 500U, 3U, command_done));
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_BUSY);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_ERR, done_result);
    TEST_ASSERT_TRUE(scp_is_free());
    fake_tick = 10000U;
    scp_process(fake_tick);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
}

void test_r24_status_without_boot_recovers_time_and_inventory_after_rtu_restart(void)
{
    hub_major = 0U;
    hub_boot_received = false;
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_GET_STATUS, transmitted.cmd);
    scp_packet_t response = make_response(SCP_TYPE_ACK, 25U);
    (void)memcpy(&response.data[4], "c733b3b4", 9U);
    inject_packet(&response);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_comm_get_hub_major());
    rf_comm_periodic_jobs();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_TIME_SYNC, transmitted.cmd);
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    TEST_ASSERT_TRUE(rf_inventory_is_loaded());
}

void test_r24_move_replay_rejection_waits_150_seconds_then_operator_reset(void)
{
    start_service_move();
    const rf_scp_event_t report = {.event = 201U, .zone = 1U, .feeder = 1U};
    const rf_scp_event_t rejected = {.event = 145U, .zone = 1U, .feeder = 1U,
        .phase = 3U, .fault_count = 1U};
    rf_inventory_epoch_event(&report, false, fake_tick);
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    const uint32_t before = transmit_calls;
    fake_tick += 149999U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    fake_tick++;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_RESET, move_status.state);
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    bsp_rf_reset_Expect(true);
    TEST_ASSERT_TRUE(rf_comm_reset_hub());
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_ASSIGNMENT, move_status.state);
    fake_tick += 100U;
    bsp_rf_reset_Expect(false);
    rf_comm_periodic_jobs();
    notify_boot(1U);
    rf_comm_periodic_jobs();
    deliver_response(SCP_TYPE_ACK, 0U);
    complete_inventory();
    rf_inventory_continue();
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_ASSIGNMENT, move_status.state);
    rf_scp_event_t assignment = {.event = 120U, .zone = 1U, .feeder = 1U, .phase = 3U};
    rf_inventory_epoch_event(&assignment, false, fake_tick);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_ASSIGNMENT, move_status.state);
    rf_inventory_epoch_event(&assignment, true, fake_tick);
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_LIVE, move_status.state);
    rf_inventory_continue();
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
    scp_packet_t live = captured_notification(RF_SCP_CMD_LIVE_DATA);
    live.data[0] = 7U;
    inject_packet(&live);
    rf_inventory_continue();
    TEST_ASSERT_FALSE(rf_inventory_service_pending());
    TEST_ASSERT_EQUAL_INT(RF_MOVE_COMPLETE, move_status.state);
}

void test_r24_move_without_201_uses_240_second_timeout_across_tick_wrap(void)
{
    fake_tick = UINT32_MAX - 1000U;
    start_service_move();
    const rf_scp_event_t rejected = {.event = 145U, .zone = 1U, .feeder = 1U,
        .phase = 3U, .fault_count = 1U};
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    fake_tick += 239999U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    fake_tick++;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_RESET, move_status.state);
}

void test_r24_move_ignores_foreign_replay_rejections_and_preserves_service_marker(void)
{
    start_service_move();
    rf_scp_event_t rejected = {.event = 145U, .zone = 2U, .feeder = 1U,
        .phase = 3U, .fault_count = 1U};
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    rejected.zone = 1U;
    rejected.src_eui_hash = 1U;
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    rejected.src_eui_hash = 0U;
    rejected.phase = 2U;
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    fake_tick += 240000U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_EVENTS, move_status.state);
    TEST_ASSERT_TRUE(rf_inventory_service_pending());
}

void test_r24_replay_rejection_before_current_epoch_is_retained_for_the_hub_session(void)
{
    load_one_phase();
    const rf_scp_event_t rejected = {.event = 145U, .zone = 1U, .feeder = 1U,
        .phase = 3U, .fault_count = 1U};
    rf_inventory_epoch_event(&rejected, false, fake_tick);
    start_service_move();
    fake_tick += 240000U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_INT(RF_MOVE_WAIT_RESET, move_status.state);
    char *args[] = {"rf", "move", "status"};
    TEST_ASSERT_EQUAL_INT(0, rf_shell_command(3, args));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "operator-reset-required"));
}

void test_r24_card_replacement_refreshes_only_after_configuration_applied(void)
{
    load_one_phase();
    const rf_inventory_entry_t replacement = {.zone = 1U, .feeder = 1U,
        .phase = 1U, .eui64 = {0x22U}};
    TEST_ASSERT_TRUE(start_update(&replacement, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_inventory_config_finished(1U, 6U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_inventory_config_finished(1U, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    TEST_ASSERT_EQUAL_UINT8(1U, transmitted.data[0]);
    deliver_response(SCP_TYPE_ACK, 0U);
    fake_tick += 90000U;
    rf_inventory_config_finished(1U, 0U);
    const uint32_t after = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(after, transmit_calls);
}

void test_r24_deleted_then_replaced_card_keeps_failed_refresh_visible_without_retry_loop(void)
{
    load_one_phase();
    rf_inventory_entry_t entry = {.zone = 1U, .feeder = 0U, .phase = 1U, .eui64 = {0x11U}};
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    entry.feeder = 1U;
    entry.eui64[0] = 0x22U;
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_config_finished(1U, 0U);
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT8(RF_SCP_CMD_EPOCH_REFRESH, transmitted.cmd);
    deliver_response(SCP_TYPE_ERROR, RF_SCP_ERR_INVALID_PARAM);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    fake_tick += 240000U;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
    rf_epoch_status_t observation;
    TEST_ASSERT_TRUE(rf_inventory_get_epoch_status(1U, &observation));
    TEST_ASSERT_TRUE(observation.replacement_pending);
}

void test_r24_initial_or_unchanged_identity_does_not_queue_card_replacement_refresh(void)
{
    load_one_phase();
    rf_inventory_entry_t entry;
    TEST_ASSERT_TRUE(rf_inventory_get_binding(5U, &entry));
    TEST_ASSERT_TRUE(start_update(&entry, command_done));
    deliver_response(SCP_TYPE_ACK, 0U);
    rf_inventory_config_finished(1U, 0U);
    const uint32_t before = transmit_calls;
    rf_inventory_continue();
    TEST_ASSERT_EQUAL_UINT32(before, transmit_calls);
}

void test_scp_process_does_not_retry_before_deadline_across_tick_wrap(void)
{
    fake_tick = UINT32_MAX - 250U;
    start_status_command();
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    /* Istek 500 ms zaman asimiyla gonderildi; sarma oncesi 150 ms ve
     * 250 ms gecmisken yineleme yapilmaz (SCP R2.4 par. 6.2). */
    scp_process(UINT32_MAX - 100U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    scp_process(UINT32_MAX);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    scp_process(249U);
    TEST_ASSERT_EQUAL_UINT32(2U, transmit_calls);
}

void test_scp_send_request_cfg_write_waits_one_second_and_retries_three_times(void)
{
    scp_packet_t request = {0};
    const size_t count = sizeof(rf_scp_vectors) / sizeof(rf_scp_vectors[0]);

    /* Gecerli 104 baytlik govde AY_06 yakalama ornegindeki WRITE'tan alinir. */
    for (size_t index = 0U; index < count; index++)
    {
        const uint8_t *frame = rf_scp_vectors[index].logical;

        if ((0 == strcmp("AY_06_yapilandirma_yazma.csv",
                         rf_scp_vectors[index].source)) &&
            (RF_SCP_CMD_CFG_WRITE == frame[3]) &&
            (SCP_TYPE_SET == frame[2]) && (0U == request.data_len))
        {
            request.cmd = RF_SCP_CMD_CFG_WRITE;
            request.type = SCP_TYPE_SET;
            request.data_len = frame[5];
            (void)memcpy(request.data, &frame[7], request.data_len);
        }
    }
    TEST_ASSERT_EQUAL_UINT8(104U, request.data_len);
    TEST_ASSERT_TRUE(scp_send_request(&request, command_done));
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    const uint8_t first_seq = transmitted.seq;

    /* SCP R2.4 par. 6.2: 0x22 CFG_WRITE icin 1 s zaman asimi, 3 yineleme,
     * yinelemede ayni SEQ. */
    scp_process(999U);
    TEST_ASSERT_EQUAL_UINT32(1U, transmit_calls);
    for (uint32_t retry = 1U; retry <= 3U; retry++)
    {
        scp_process(retry * 1000U);
        TEST_ASSERT_EQUAL_UINT32(1U + retry, transmit_calls);
        TEST_ASSERT_EQUAL_HEX8(RF_SCP_CMD_CFG_WRITE, transmitted.cmd);
        TEST_ASSERT_EQUAL_UINT8(first_seq, transmitted.seq);
    }
    TEST_ASSERT_EQUAL_UINT32(0U, done_calls);
    scp_process(4000U);
    TEST_ASSERT_EQUAL_UINT32(4U, transmit_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, done_calls);
    TEST_ASSERT_EQUAL_INT(SCP_CMD_TIMEOUT, done_result);
}

static uint32_t uart_send_calls;

/* UART sinirinin sahte uygulamasi: yalniz gonderim sayisini tutar. */
void uart_send_buffer(uart_port_t port, const char *buffer, int len)
{
    (void)port;
    (void)buffer;
    (void)len;
    uart_send_calls++;
}

void test_rf_comm_transmit_is_muted_while_uart_bridge_is_enabled(void)
{
    scp_packet_t request = {.dst = RF_SCP_ADDR_HUB, .src = RF_SCP_ADDR_RTU,
                            .type = SCP_TYPE_GET, .cmd = RF_SCP_CMD_GET_STATUS,
                            .seq = 1U};

    /* rf_comm_init ile ayni baglanti: SCP cikisi rf_comm_transmit'e gider. */
    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK,
        scp_init(&scp_ctx, RF_SCP_ADDR_RTU, rf_comm_transmit, HAL_GetTick,
                 100U));
    uart_send_calls = 0U;
    /* rf_uart_bridge.h: kopru acikken USART3 saydam kopruye aittir; RF
     * protokol katmani bu porta kendi frame'ini yazmaz. */
    bridge_enabled = true;
    (void)scp_send(&scp_ctx, &request);
    TEST_ASSERT_EQUAL_UINT32(0U, uart_send_calls);
    bridge_enabled = false;
    TEST_ASSERT_EQUAL_INT(SCP_STATUS_OK, scp_send(&scp_ctx, &request));
    TEST_ASSERT_EQUAL_UINT32(1U, uart_send_calls);
}

/*** end of file ***/
