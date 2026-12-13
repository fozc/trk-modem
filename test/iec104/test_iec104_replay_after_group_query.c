/*
 * test_iec104_replay_after_group_query.c
 *
 *  Created on: Dec 06, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Grup 3/4 sorgusu yuzunden DIN kaydinda birakan replay'in, sorgu bitince
 * yeni olay veya STARTDT beklemeden kalan kayitlari gonderdigini dogrular.
 * Sureler host testinin sanal saatine aittir.
 */

#include "unity.h"
#include "stm32u3xx_hal.h"
#include "iec104.h"
#include "iec104_replay.h"
#include "iec104_event_log.h"
#include "iec104_application.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"
#include "contiki.h"
#include "contiki_process.h"
#include "sys/pt-sem.h"
#include "mock_fault_log.h"
#include "mock_w25qxx.h"
#include "mock_spi.h"
#include "mock_app_nvram.h"
#include "mock_shell.h"
#include "mock_bsp.h"
#include "mock_breaker.h"
#include "mock_utils.h"
#include "mock_rf.h"
#include "mock_gsm_engine.h"
#include "mock_gsm_socket.h"
#include "mock_gsm_listener_process.h"
#include "mock_reboot.h"
#include "mock_iec104_elog.h"
#include "mock_power_board_scp.h"
#include "mock_rtc.h"
#include "mock_time_service.h"
#include "mock_relay.h"
#include "mock_digital_input.h"
#include <string.h>

TEST_SOURCE_FILE("flash_storage.c")
TEST_SOURCE_FILE("contiki_replay_scheduler.c")
TEST_SOURCE_FILE("spi_flash_log.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("iec104.c")
TEST_SOURCE_FILE("iec104_config.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("iec104_replay.c")
TEST_SOURCE_FILE("iec104_event_log.c")
TEST_SOURCE_FILE("iec104_application.c")

#include "../support/iec104_event_log_fixture.h"
#include "../../Application/iec104_process.c"

#define ALARM_IOA             300001U
#define STEP_TICKS            100U
#define REPLAY_START_TICKS    (15U * CLOCK_SECOND)
#define GIVE_UP_STEP_LIMIT    400U
#define SETTLE_STEP_COUNT     50U

static clock_time_t    now;
static breaker_t       breaker_state;
static iec104_config_t config;
static uint8_t         gsm_payload[1024];
static uint16_t        gsm_length;
static uint32_t        alarm_event_count;
static uint32_t        din_event_count;
static uint32_t        query_term_count;

clock_time_t clock_time(void)
{
    return now;
}

uint32_t HAL_GetTick(void);
uint32_t HAL_GetTick(void)
{
    return now;
}

static const power_line_t *get_line(uint32_t index, int call_count)
{
    (void)call_count;
    return (MAX_POWER_LINE_COUNT > index) ? &breaker_state.line[index] : NULL;
}

/* Gonderilen I-karelerini sayar: alarm, DIN olayi ve sorgu ACT_TERM. */
static void parse_frames(void)
{
    size_t offset = 0U;
    while ((offset + 2U) <= gsm_length)
    {
        const uint8_t *frame     = &gsm_payload[offset];
        const size_t   frame_len = (size_t)frame[1] + 2U;
        if ((frame_len >= DATA_START_IDX) && (0U == (frame[2] & 1U)))
        {
            const uint8_t type = frame[6];
            const uint8_t cot  = frame[8] & 0x3FU;
            if ((M_SP_TB_1 == type) && (COT_SPONTANEOUS == cot))
            {
                const m_sp_tb_1_t *point = (const m_sp_tb_1_t *)&frame[DATA_START_IDX];
                if (ALARM_IOA == iec104_ioa_3byte_to_uint32(point->ioa)) {
                    alarm_event_count++;
                } else {
                    din_event_count++;
                }
            }
            if ((C_IC_NA_1 == type) && (COT_ACTIVATION_TERM == cot)) {
                query_term_count++;
            }
        }
        offset += frame_len;
    }
}

static uint32_t submit_gsm(const void *data, uint16_t length, uint32_t socket,
                           bool close_after, bool crypto, int call_count)
{
    (void)call_count;
    (void)socket;
    (void)close_after;
    (void)crypto;
    TEST_ASSERT_TRUE(sizeof(gsm_payload) >= length);
    (void)memcpy(gsm_payload, data, length);
    gsm_length = length;
    parse_frames();
    return 0U;
}

static void drain_tx(void)
{
    for (size_t i = 0U; (i < 16U) && (0U != tx.pending); i++) {
        iec104_tx_process();
    }
}

static void advance(clock_time_t ticks)
{
    now += ticks;
    etimer_request_poll();
    for (size_t step = 0U; 100U > step; step++)
    {
        if (0 == process_run())
        {
            drain_tx();
            return;
        }
    }
    TEST_FAIL_MESSAGE("Scheduler did not settle");
}

static void acknowledge(uint16_t nr)
{
    const uint8_t frame[6] =
    {
        0x68U, 4U, 1U, 0U, (uint8_t)((nr << 1U) & 0xFEU),
        (uint8_t)(nr >> 7U)
    };
    iec104_data_received(frame, sizeof(frame));
    libiec104_poll();
}

static void query_group(uint8_t qoi)
{
    const uint16_t ns = iec104_get_receive_sn();
    const uint16_t nr = iec104_get_send_sn();
    const uint8_t frame[] = {0x68U, 14U,
        (uint8_t)(ns << 1U), (uint8_t)(ns >> 7U),
        (uint8_t)(nr << 1U), (uint8_t)(nr >> 7U),
        100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, qoi};
    iec104_data_received(frame, sizeof(frame));
    libiec104_poll();
}

static void start_link(void)
{
    const uint8_t frame[6] = {0x68U, 4U, 7U, 0U, 0U, 0U};
    iec104_data_received(frame, sizeof(frame));
    libiec104_poll();
    iec104_tx_process();
    acknowledge(iec104_get_send_sn());
    gsm_length = 0U;
}

void setUp(void)
{
    static iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;
    app_nvram_get_ioa_io_IgnoreAndReturn(&local_io);
    power_board_get_snapshot_IgnoreAndReturn(false);
    config_apply_pending = false;
    reset_fixture();
    now               = 0U;
    alarm_event_count = 0U;
    din_event_count   = 0U;
    query_term_count  = 0U;
    (void)memset(&breaker_state, 0, sizeof(breaker_state));
    config = (iec104_config_t){.k_max = 12U, .w_max = 8U,
        .t1_max = 45U, .t2_max = 10U, .t3_max = 60U, .common_address = 1U};
    breaker_state.line[2].iec104.trip_failed[1] = iec104_make_ioa_3byte(ALARM_IOA);
    app_nvram_get_breaker_rw_IgnoreAndReturn(&breaker_state);
    app_nvram_get_iec104_config_rw_IgnoreAndReturn(&config);
    breaker_get_power_line_by_idx_StubWithCallback(get_line);
    breaker_get_active_powerline_count_IgnoreAndReturn(0U);
    gsm_get_tx_state_IgnoreAndReturn(GSM_TX_READY);
    gsm_send_to_socket_StubWithCallback(submit_gsm);
    gsm_socket_get_stats_IgnoreAndReturn(NULL);
    gsm_listener_socket_event_handler_Ignore();
    iec104_elog_disconnected_Ignore();
    process_init();
    process_start(&etimer_process, NULL);
    iec104_application_init();
    tx_reset();
    iec104_init(&(iec104_io_t){.send = iec104_send,
                               .on_event = iec104_application_event_handler}, &config);
    start_link();
}

void tearDown(void)
{
    iec104_application_event_handler(IEC104_EVT_SOCKET_CLOSED);
    iec104_reset();
}

/* Replay DIN kaydindayken gelen sorgu replay'i biraktirir; sorgu bitince
 * bekleyen DIN kaydi baska tetik olmadan gonderilmelidir. */
static void check_din_record_is_sent_after_query(uint8_t qoi)
{
    const iec104_din_record_t   din   = {.channel = 2U, .active = 1U,
        .time = cp56time2a_make(1020U, 0U, 10U, 6U, 1U, 12U, 26U)};
    const iec104_alarm_record_t alarm = {.active = 1U, .feeder = 2U, .phase = 1U,
        .time = cp56time2a_make(1000U, 0U, 10U, 6U, 1U, 12U, 26U)};
    TEST_ASSERT_TRUE(iec104_event_log_add_din(&din, NULL));
    TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&alarm, NULL));
    TEST_ASSERT_EQUAL_INT(0, iec104_event_log_sync());

    /* STARTDT emniyet suresi dolar; en yeni kayit (alarm) gider. */
    advance(REPLAY_START_TICKS);
    TEST_ASSERT_TRUE(process_is_running(&iec104_replay_process));
    TEST_ASSERT_EQUAL_UINT32(1U, alarm_event_count);
    acknowledge(iec104_get_send_sn());
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());

    query_group(qoi);

    /* Replay DIN kaydini gonderemez; biraktiginda sorgu yanitlanir. */
    for (uint32_t step = 0U; (step < GIVE_UP_STEP_LIMIT) && (query_term_count == 0U); step++)
    {
        TEST_ASSERT_EQUAL_UINT32(0U, din_event_count);
        advance(STEP_TICKS);
    }

    /* Sorgu tamamlanir; yeni olay veya STARTDT yoktur. */
    for (uint32_t step = 0U; step < SETTLE_STEP_COUNT; step++)
    {
        advance(STEP_TICKS);
        acknowledge(iec104_get_send_sn());
    }

    TEST_ASSERT_EQUAL_UINT32(1U, query_term_count);
    TEST_ASSERT_EQUAL_UINT32(1U, din_event_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* STARTDT emniyet suresi icinde biten sorgu replay'i erken baslatmaz. */
void test_early_group3_query_does_not_start_replay_before_startdt_delay(void)
{
    const iec104_alarm_record_t alarm = {.active = 1U, .feeder = 2U, .phase = 1U,
        .time = cp56time2a_make(1000U, 0U, 10U, 6U, 1U, 12U, 26U)};
    TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&alarm, NULL));
    TEST_ASSERT_EQUAL_INT(0, iec104_event_log_sync());

    advance(CLOCK_SECOND);
    query_group((uint8_t)QOI_GROUP_3);
    for (uint32_t step = 0U; step < SETTLE_STEP_COUNT; step++)
    {
        advance(STEP_TICKS);
        acknowledge(iec104_get_send_sn());
    }

    TEST_ASSERT_EQUAL_UINT32(1U, query_term_count);
    TEST_ASSERT_EQUAL_UINT32(0U, alarm_event_count);

    /* Emniyet suresi dolunca replay kendiliginden baslar. */
    advance(REPLAY_START_TICKS);
    acknowledge(iec104_get_send_sn());

    TEST_ASSERT_EQUAL_UINT32(1U, alarm_event_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_pending_din_record_is_sent_after_group3_query(void)
{
    check_din_record_is_sent_after_query((uint8_t)QOI_GROUP_3);
}

void test_pending_din_record_is_sent_after_group4_query(void)
{
    check_din_record_is_sent_after_query((uint8_t)QOI_GROUP_4);
}

/*** end of file ***/
