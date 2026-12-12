/*
 * test_iec104_ack_delivery_scenario.c
 *
 *  Created on: Oct 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Gercek replay sureci, kalici olay gunlugu, urun TX yuvalari (iec104_process.c), istasyon (iec104_station.c) ve
 * yeni IEC 104 kutuphanesi birlikte calisir. Kalici kaydin yalniz son cercevesini kapsayan SCADA onayindan sonra
 * gonderildi sayildigini; onaysiz kopuste, yeniden baslatmada ve pencere dolulugunda kaydin korundugunu hattaki
 * cerceveler ve kalici gunluk durumu uzerinden dogrular. Sureler host testinin sanal saatine aittir.
 */

#include "unity.h"
#include "stm32u3xx_hal.h"
#include "iec104_station.h"
#include "iec104_replay.h"
#include "iec104_event_log.h"
#include "iec104_data_types.h"
#include "iec104_types.h"
#include "iec104_util.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"
#include "contiki.h"
#include "mock_fault_log.h"
#include "mock_w25qxx.h"
#include "mock_spi.h"
#include "mock_nvram.h"
#include "mock_shell.h"
#include "mock_bsp.h"
#include "mock_breaker.h"
#include "mock_utils.h"
#include "mock_rf.h"
#include "mock_gsm_engine.h"
#include "mock_gsm_socket.h"
#include "mock_iec104_application.h"
#include "mock_iec104_elog.h"
#include "mock_power_board_scp.h"
#include "mock_rtc.h"
#include "mock_time_service.h"
#include "mock_relay.h"
#include "mock_digital_input.h"
#include <string.h>

TEST_SOURCE_FILE("contiki_replay_scheduler.c")
TEST_SOURCE_FILE("spi_flash_log.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("iec104.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")
TEST_SOURCE_FILE("iec104_station.c")
TEST_SOURCE_FILE("iec104_config.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("iec104_replay.c")
TEST_SOURCE_FILE("iec104_event_log.c")

#include "../support/iec104_event_log_fixture.h"
#include "../../Application/iec104_process.c"

/* Cercevedeki alanlar: APCI 6 bayt, ASDU basligi 6 bayt, ilk nesne 12. baytta baslar. */
#define TYPE_OFFSET           6U
#define COUNT_OFFSET          7U
#define COT_OFFSET            8U
#define SIQ_OFFSET            3U        /* M_SP_TB_1 nesnesinde IOA'dan sonraki bayt. */
#define TIMESTAMP_OFFSET      4U        /* M_SP_TB_1 nesnesinde SIQ'dan sonraki bayt. */
#define SIQ_SPI_MASK          0x01U
#define SIQ_IV_MASK           0x80U
#define SP_NA_OBJECT_LEN      4U        /* IOA ve SIQ. */
#define ALARM_IOA             300001U
#define REPLAY_START_TICKS    (15U * CLOCK_SECOND)
#define STEP_TICKS            100U


static clock_time_t     now;
static breaker_t        breaker_state;
static iec104_config_t  config;
static uint32_t         gsm_submissions;
static uint8_t          gsm_payload[1024];
static uint16_t         gsm_length;
static uint16_t         sent_i_frame_count;     /* Hatta cikan I cerceveleri: sonraki N(S). */
static uint16_t         received_i_frame_count; /* Istasyona verilen I cerceveleri. */
static uint16_t         acked_count;            /* Son verilen N(R). */

clock_time_t clock_time(void)
{
    return now;
}

uint32_t HAL_GetTick(void);
uint32_t HAL_GetTick(void)
{
    return now;
}

static uint32_t get_tick(int call_count)
{
    (void)call_count;
    return now;
}

static const power_line_t *get_line(uint32_t index, int call_count)
{
    (void)call_count;
    return (MAX_POWER_LINE_COUNT > index) ? &breaker_state.line[index] : NULL;
}

static uint32_t submit_gsm(const void *data, uint16_t length, uint32_t socket,
                           bool close_after, bool crypto, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(GSM_TX_DIR_IEC104_SOCKET, socket);
    TEST_ASSERT_FALSE(close_after);
    TEST_ASSERT_FALSE(crypto);
    TEST_ASSERT_TRUE(sizeof(gsm_payload) >= length);
    (void)memcpy(gsm_payload, data, length);
    gsm_length = length;
    gsm_submissions++;

    /* Hatta cikan I cercevelerini sayar; SCADA onayi bu sayiya gore verilir. */
    size_t offset = 0U;
    while ((offset + 2U) <= gsm_length)
    {
        const size_t frame_len = (size_t)gsm_payload[offset + 1U] + 2U;
        if ((frame_len >= DATA_START_IDX) && ((gsm_payload[offset + 2U] & 1U) == 0U)) {
            sent_i_frame_count++;
        }
        offset += frame_len;
    }

    return 0U;
}

/* Urunde iec104_process 100 tick'te bir iec104_station_poll() cagirir; burada TX yuvalari bosaltilmaz. */
static void advance(clock_time_t ticks)
{
    now += ticks;
    etimer_request_poll();
    for (size_t step = 0U; 100U > step; step++)
    {
        if (0 == process_run())
        {
            iec104_station_poll();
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
    acked_count = nr;
    iec104_station_receive(frame, sizeof(frame));
    iec104_station_poll();
}

/* STARTDT_ACT verir; STARTDT_CON ve M_EI_NA_1 hatta cikar ve onaylanir. Yeni baglantida sayaclar sifirdan baslar. */
static void start_link(void)
{
    const uint8_t frame[6] = {0x68U, 4U, 7U, 0U, 0U, 0U};

    sent_i_frame_count     = 0U;
    received_i_frame_count = 0U;
    acked_count            = 0U;
    iec104_station_receive(frame, sizeof(frame));
    iec104_station_poll();
    iec104_tx_process();
    iec104_station_poll();
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT16(1U, sent_i_frame_count);
    acknowledge(sent_i_frame_count);
    gsm_submissions = 0U;
    gsm_length      = 0U;
}

static void init_station(void)
{
    iec104_station_init(&(iec104_station_io_t){.send = iec104_send}, &config);
    /* Urunun acilisindaki gibi: harita istasyon kurulduktan sonra verilir (iec104_process.c). */
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&(iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS));
}

static void close_link(void)
{
    iec104_process_socket_closed_cb();
    process_exit(&iec104_replay_process);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending);
}

static void add_records(bool alarm)
{
    const fault_log_t fault = {.fault_duration_ms = 12345U};
    TEST_ASSERT_TRUE(iec104_event_log_add(&fault, NULL));
    if (alarm)
    {
        const iec104_alarm_record_t entry = {.active = 1U,
            .feeder = 2U, .phase = 1U, .time = {.iv_bit = 1U}};
        TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&entry, NULL));
    }
    TEST_ASSERT_EQUAL_INT(0, iec104_event_log_sync());
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
}

static uint32_t read_first_ioa(void)
{
    return (uint32_t)gsm_payload[DATA_START_IDX] | ((uint32_t)gsm_payload[DATA_START_IDX + 1U] << 8U) |
           ((uint32_t)gsm_payload[DATA_START_IDX + 2U] << 16U);
}

void setUp(void)
{
    static iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;
    nvram_get_ioa_io_IgnoreAndReturn(&local_io);
    power_board_get_snapshot_IgnoreAndReturn(false);
    digital_input_get_all_IgnoreAndReturn(0U);
    config_apply_pending = false;
    reset_fixture();
    now = 0U;
    (void)memset(&breaker_state, 0, sizeof(breaker_state));
    config = (iec104_config_t){.k_max = 12U, .w_max = 8U,
        .t1_max = 45U, .t2_max = 10U, .t3_max = 60U, .common_address = 1U};
    breaker_state.line[0].iec104.temporary_fault =
        iec104_make_ioa_3byte(100000U);
    breaker_state.line[2].iec104.trip_failed[1] =
        iec104_make_ioa_3byte(ALARM_IOA);
    nvram_get_breaker_rw_IgnoreAndReturn(&breaker_state);
    nvram_get_iec104_config_rw_IgnoreAndReturn(&config);
    breaker_get_power_line_by_idx_StubWithCallback(get_line);
    breaker_get_active_powerline_count_IgnoreAndReturn(0U);
    bsp_get_tick_StubWithCallback(get_tick);
    gsm_get_tx_state_IgnoreAndReturn(GSM_TX_READY);
    gsm_send_to_socket_StubWithCallback(submit_gsm);
    gsm_socket_get_stats_IgnoreAndReturn(NULL);
    iec104_application_event_handler_Ignore();
    iec104_elog_disconnected_Ignore();
    process_init();
    process_start(&etimer_process, NULL);
    tx_reset();
    init_station();
    start_link();
}

void tearDown(void)
{
    process_exit(&iec104_replay_process);
    process_exit(&iec104_replay_fallback_timer);
    iec104_station_reset();
}

void test_operator_ack_replays_after_restart_and_waits_for_real_apci_ack(void)
{
    breaker_state.line[2].iec104.trip_failed[1] = iec104_make_ioa_3byte(1071U);
    const iec104_alarm_ack_record_t entry = {.feeder = 2U, .phase = 1U,
        .source = IEC104_ALARM_ACK_SOURCE_WEB, .user = IEC104_ALARM_ACK_USER_ADMIN,
        .event = 105U, .boot = 5U, .uptime = 1234U,
        .time = {.iv_bit = 1U}};
    TEST_ASSERT_TRUE(iec104_event_log_add_alarm_ack(&entry, NULL));
    close_link();
    reboot_fixture();
    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(300007U, read_first_ioa());
    TEST_ASSERT_EQUAL_HEX8(SIQ_SPI_MASK | SIQ_IV_MASK, gsm_payload[DATA_START_IDX + SIQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

static void check_last_din_event(bool active, const cp56time2a_t *time)
{
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, gsm_payload[COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(IEC104_DIN_IOA_FIRST + 2U, read_first_ioa());
    TEST_ASSERT_EQUAL_UINT8(active ? 1U : 0U, gsm_payload[DATA_START_IDX + SIQ_OFFSET] & SIQ_SPI_MASK);
    TEST_ASSERT_EQUAL_MEMORY(time, &gsm_payload[DATA_START_IDX + TIMESTAMP_OFFSET], sizeof(*time));
}

void test_offline_din_events_survive_restart_and_replay_with_current_state_after_ack(void)
{
    close_link();
    const cp56time2a_t on_at = cp56time2a_make(1000U, 0U, 10U, 23U, 1U, 11U, 26U);
    const cp56time2a_t off_at = cp56time2a_make(2000U, 0U, 10U, 23U, 1U, 11U, 26U);
    iec104_report_din_change(2U, true, on_at);
    iec104_report_din_change(2U, false, off_at);
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending);
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());

    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    check_last_din_event(false, &off_at);
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());

    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    check_last_din_event(false, &off_at);
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    check_last_din_event(true, &on_at);
    TEST_ASSERT_EQUAL_UINT32(2U, gsm_submissions);
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT32(3U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT8(M_SP_NA_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, gsm_payload[COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)IEC104_DIN_COUNT, gsm_payload[COUNT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(0U, gsm_payload[DATA_START_IDX + (2U * SP_NA_OBJECT_LEN) + SIQ_OFFSET]);
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/**
 * @brief Role ve DIN IOA haritasi verilmeden olusan DIN kaydi tuketilmez; replay deneme sinirinda dursa bile
 *        gecerli harita ve yeniden baglantidan sonra kayit teslim edilir.
 * On kosul: Istasyon haritasiz kuruldu (acilista kayitli harita reddedildi). Kalici gunlukte bir DIN kaydi var.
 * Yontem:   Baglan ve replay'i baslat; deneme sinirini asacak kadar sure ilerlet. Baglantiyi kapat, gecerli
 *           haritayi ver, yeniden baglan ve replay'i baslat. Kaydin cercevesini onayla.
 * Beklenen: Haritasizken hatta cerceve cikmaz, kayit gonderilmemis kalir; replay tam 150. denemede durur. Gecerli
 *           haritadan sonra kayit hatta cikar; SCADA onayi gelmeden gonderildi sayilmaz, onayla tamamlanir.
 * Kaynak:   Kullanici karari 2026-12-12: DIN kaydi RECORD_WAIT ile korunur; yeni retry mekanizmasi eklenmez.
 *           iec104_replay.c REPLAY_MAX_CONSEC_FAIL.
 */
void test_din_record_waits_for_valid_io_map_and_is_delivered_after_reconnect(void)
{
    const cp56time2a_t on_at = cp56time2a_make(1000U, 0U, 10U, 23U, 1U, 11U, 26U);

    close_link();
    iec104_station_init(&(iec104_station_io_t){.send = iec104_send}, &config);
    iec104_report_din_change(2U, true, on_at);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());

    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    /* Ilk deneme replay baslarken yapilir; kalan denemeler birer kayit periyodu arayla gelir. Sinir
     * REPLAY_MAX_CONSEC_FAIL (150): 149. denemeden sonra surec hala calisir, 150. denemede durur. */
    for (uint32_t period = 0U; period < (150U - 2U); period++) {
        advance(STEP_TICKS);
    }

    TEST_ASSERT_TRUE(process_is_running(&iec104_replay_process));
    advance(STEP_TICKS);

    TEST_ASSERT_EQUAL_UINT32(0U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    TEST_ASSERT_FALSE(process_is_running(&iec104_replay_process));

    close_link();
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&(iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS));
    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    check_last_din_event(true, &on_at);
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());

    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_real_tx_queue_loss_keeps_records_durable_until_reconnected_ack(void)
{
    add_records(true);
    advance(500U);
    TEST_ASSERT_TRUE(0U < tx.pending);
    TEST_ASSERT_EQUAL_UINT32(0U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT32(2U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT8(M_ME_TF_1, gsm_payload[TYPE_OFFSET]);
    /* Ariza kaydi iki ASDU'dur (M_ME_TF_1 ve M_SP_TB_1); yalniz ilkini kapsayan onay kaydi tuketmez. */
    const uint16_t end = sent_i_frame_count;
    acknowledge((uint16_t)(end - 1U));
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(end);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_pending_reset_rejection_preserves_record_and_outstanding_ack(void)
{
    add_records(false);
    iec104_tx_process();
    const uint16_t record_end = sent_i_frame_count;
    const uint16_t ns = received_i_frame_count;
    const uint16_t nr = acked_count;
    const uint32_t writes_before = program_calls;
    const uint32_t erases_before = erase_calls;
    const uint32_t syncs_before = sync_calls;
    const uint8_t request[] =
    {
        0x68U, 14U, (uint8_t)(ns << 1U), (uint8_t)(ns >> 7U),
        (uint8_t)(nr << 1U), (uint8_t)(nr >> 7U),
        105U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 2U
    };
    received_i_frame_count++;
    iec104_station_receive(request, sizeof(request));
    iec104_station_poll();
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(105U, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(0x47U, gsm_payload[COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(2U, gsm_payload[15]);
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    TEST_ASSERT_EQUAL_UINT32(writes_before, program_calls);
    TEST_ASSERT_EQUAL_UINT32(erases_before, erase_calls);
    TEST_ASSERT_EQUAL_UINT32(syncs_before, sync_calls);
    acknowledge(record_end);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_gsm_acceptance_without_master_ack_does_not_consume_record(void)
{
    add_records(true);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    TEST_ASSERT_TRUE(0U < gsm_length);
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending);
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
}

void test_partial_fault_ack_and_socket_loss_preserve_whole_record(void)
{
    add_records(false);
    iec104_tx_process();
    acknowledge((uint16_t)(sent_i_frame_count - 1U));
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

void test_new_record_during_pending_ack_cannot_be_consumed_by_old_ack(void)
{
    add_records(false);
    iec104_tx_process();
    const uint16_t old_end = sent_i_frame_count;
    const iec104_alarm_record_t alarm = {.feeder = 2U, .phase = 1U,
                                         .active = 1U};
    TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&alarm, NULL));
    TEST_ASSERT_EQUAL_INT(0, iec104_event_log_sync());
    acknowledge(old_end);
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_ME_TF_1, gsm_payload[TYPE_OFFSET]);
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_failed_ack_state_sync_replays_record_after_reboot(void)
{
    add_records(false);
    iec104_tx_process();
    sync_fails = true;
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    sync_fails = false;
    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    iec104_tx_process();
    acknowledge(sent_i_frame_count);
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Ileri N(R) baglantiyi kapatir. Onay beklenen kayit soket kapanana kadar istasyonda kalir; soket reseti onu
 * geri cagri yapmadan birakir ve kayit kalici gunlukte gonderilmemis kalir. */
void test_invalid_future_ack_preserves_persistent_record(void)
{
    add_records(false);
    iec104_tx_process();
    acknowledge((uint16_t)(sent_i_frame_count + 1U));
    TEST_ASSERT_FALSE(iec104_station_is_link_active());
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INVALID_ACK, iec104_station_get_close_reason());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

/* Kutuphane t1'i milisaniye saatiyle (bsp_get_tick) olcer; onaysiz cerceve t1 sonunda baglantiyi kapatir. */
void test_existing_t1_timeout_preserves_unacknowledged_record(void)
{
    add_records(false);
    iec104_tx_process();
    now += ((clock_time_t)config.t1_max + 1U) * CLOCK_SECOND;
    iec104_station_poll();
    TEST_ASSERT_FALSE(iec104_station_is_link_active());
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_ACK_TIMEOUT, iec104_station_get_close_reason());
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

void test_runtime_config_waits_for_close_without_losing_unacknowledged_records(void)
{
    add_records(true);
    advance(500U);
    TEST_ASSERT_TRUE(0U < tx.pending);
    const uint16_t pending = tx.pending;
    const uint16_t unsent = iec104_event_log_get_unsent_count();
    config.t3_max = 120U;
    nvram_get_iec104_config_IgnoreAndReturn(&config);
    gsm_get_socket_state_ExpectAndReturn(IEC104_LISTENER_SOCKET,
        SOCKET_CONNECTED);
    iec104_application_event_handler_StopIgnore();
    iec104_process_config_changed();
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
    TEST_ASSERT_EQUAL_UINT16(60U, iec104_station_get_t3_timeout());
    TEST_ASSERT_EQUAL_UINT16(pending, tx.pending);
    TEST_ASSERT_EQUAL_UINT16(unsent, iec104_event_log_get_unsent_count());
    iec104_process_apply_pending_config();
    TEST_ASSERT_EQUAL_UINT16(60U, iec104_station_get_t3_timeout());
    TEST_ASSERT_TRUE(config_apply_pending);
    iec104_application_event_handler_Ignore();
    iec104_process_socket_closed_cb();
    TEST_ASSERT_EQUAL_UINT16(120U, iec104_station_get_t3_timeout());
    TEST_ASSERT_FALSE(config_apply_pending);
    TEST_ASSERT_EQUAL_UINT16(0U, tx.pending);
    TEST_ASSERT_EQUAL_UINT16(unsent, iec104_event_log_get_unsent_count());
    start_link();
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
}

/**
 * @brief Baglanti acikken degisen ayarda SBO hemen gecerli olur; diger ayarlar baglanti kapanana kadar bekler.
 * On kosul: SCADA bagli, SBO kapali, t3 60 s. Yeni ayarda SBO acik ve t3 120 s.
 * Yontem:   iec104_process_config_changed() cagir; role 1'e select'siz execute ver. Sonra baglantiyi kapat.
 * Beklenen: Baglanti acik kalir, t3 60 s kalir ve ayar hala bekler. Execute olumsuz ACT_CON (0x47) alir, role
 *           surulmez (relay_set beklentisi yok). Baglanti kapaninca t3 120 s olur.
 * Kaynak:   Kullanici karari 2026-12-12: SBO calisma aninda uygulanir, diger ayarlarin zamani degismez.
 */
void test_runtime_config_applies_sbo_immediately_and_defers_other_settings(void)
{
    config.t3_max        = 120U;
    config.is_sbo_active = 1U;
    nvram_get_iec104_config_IgnoreAndReturn(&config);
    gsm_get_socket_state_ExpectAndReturn(IEC104_LISTENER_SOCKET, SOCKET_CONNECTED);
    iec104_process_config_changed();
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
    TEST_ASSERT_EQUAL_UINT16(60U, iec104_station_get_t3_timeout());
    TEST_ASSERT_TRUE(config_apply_pending);

    const uint16_t ns = received_i_frame_count;
    const uint16_t nr = acked_count;
    const uint8_t  execute[] =
    {
        0x68U, 14U, (uint8_t)(ns << 1U), (uint8_t)(ns >> 7U), (uint8_t)(nr << 1U), (uint8_t)(nr >> 7U),
        45U, 1U, 6U, 0U, 1U, 0U, 0x12U, 0x27U, 0x00U, 0x01U
    };

    received_i_frame_count++;
    iec104_station_receive(execute, sizeof(execute));
    iec104_station_poll();
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(45U, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(0x47U, gsm_payload[COT_OFFSET]);
    TEST_ASSERT_TRUE(iec104_station_is_link_active());

    iec104_process_socket_closed_cb();
    TEST_ASSERT_EQUAL_UINT16(120U, iec104_station_get_t3_timeout());
    TEST_ASSERT_FALSE(config_apply_pending);
}

void test_runtime_config_without_connected_master_prepares_new_listener(void)
{
    iec104_station_reset();
    config.t3_max = 65525U;
    nvram_get_iec104_config_IgnoreAndReturn(&config);
    gsm_get_socket_state_ExpectAndReturn(IEC104_LISTENER_SOCKET,
        SOCKET_LISTENING);
    iec104_application_event_handler_StopIgnore();
    iec104_application_event_handler_Expect(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE);
    iec104_process_config_changed();
    iec104_process_apply_pending_config();
    TEST_ASSERT_EQUAL_UINT16(65525U, iec104_station_get_t3_timeout());
    TEST_ASSERT_FALSE(config_apply_pending);
}

/* k=1: ariza kaydinin ikinci ASDU'su pencere acilana kadar bekler; kayit yarim "gonderildi" sayilmaz. */
void test_window_one_persists_record_until_second_frame_ack(void)
{
    close_link();
    config.k_max = 1U;
    init_station();
    start_link();
    add_records(false);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_ME_TF_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT16(2U, sent_i_frame_count);    /* M_EI_NA_1 ve M_ME_TF_1. */
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    /* Ikinci ASDU hatta; onay gelmeden sonraki poll kaydi tuketmemelidir. */
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Istasyonun gonderemeyecegi kayit (fider araligi disinda) atlanir; arkasindaki gecerli kayit gider ve yalniz
 * kendi onayiyla tuketilir. */
void test_invalid_record_is_skipped_and_older_record_is_sent(void)
{
    const iec104_alarm_record_t alarm = {.active = 1U, .feeder = 2U, .phase = 1U};
    TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&alarm, NULL));
    fault_log_t fault = {.fault_duration_ms = 12345U};
    fault.info.feeder = MAX_POWER_LINE_COUNT;
    TEST_ASSERT_TRUE(iec104_event_log_add(&fault, NULL));
    TEST_ASSERT_EQUAL_INT(0, iec104_event_log_sync());
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());

    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    advance(STEP_TICKS);
    iec104_tx_process();

    TEST_ASSERT_EQUAL_UINT32(1U, gsm_submissions);
    TEST_ASSERT_EQUAL_UINT16(2U, sent_i_frame_count);    /* M_EI_NA_1 ve alarm. */
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(ALARM_IOA, read_first_ioa());
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

void test_protocol_timeout_reason_reaches_disconnect_log_before_reset(void)
{
    iec104_elog_disconnected_StopIgnore();
    for (size_t tick = 0U; tick < config.t3_max + 2U; tick++)
    {
        now += CLOCK_SECOND;
        iec104_station_tick();
        iec104_station_poll();
    }
    for (size_t tick = 0U; tick < config.t1_max; tick++)
    {
        now += CLOCK_SECOND;
        iec104_station_tick();
        iec104_station_poll();
    }
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_TESTFR_TIMEOUT, iec104_station_get_close_reason());
    iec104_elog_disconnected_Expect(IEC104_ELOG_DISC_TESTFR_TIMEOUT);
    iec104_process_socket_closed_cb();
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_NONE, iec104_station_get_close_reason());
    /* Sonraki tasiyici kopusu eski protokol nedenini devralmamalidir. */
    iec104_elog_disconnected_Expect(IEC104_ELOG_DISC_UNKNOWN);
    iec104_process_socket_closed_cb();
}

void test_protocol_reason_takes_priority_over_generic_gsm_close(void)
{
    iec104_elog_disconnected_StopIgnore();
    const gsm_socket_stats_t stats = {.last_disconnect_reason = SOCK_DISC_MANUAL};
    acknowledge(2U);
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INVALID_ACK, iec104_station_get_close_reason());
    iec104_elog_disconnected_Expect(IEC104_ELOG_DISC_INVALID_ACK);
    iec104_process_socket_closed_cb();
    gsm_socket_get_stats_StopIgnore();
    gsm_socket_get_stats_ExpectAndReturn(IEC104_LISTENER_SOCKET, &stats);
    iec104_elog_disconnected_Expect(IEC104_ELOG_DISC_LOCAL_CLOSE);
    iec104_process_socket_closed_cb();
}


/* Ariza ve alarm kayitlarini IEC104'e yalniz replay sureci gonderir. Uretici kaydi ekler ve iec104_replay_notify()
 * cagirir. */
static void add_live_fault(void)
{
    const fault_log_t fault = {.fault_duration_ms = 4321U};

    TEST_ASSERT_TRUE(iec104_event_log_add(&fault, NULL));
    iec104_replay_notify();
}

/* Baglanti acikken gelen olay 15 s'lik baslangic beklemesine takilmaz: zaman ilerlemeden gonderilir. */
void test_live_record_is_sent_after_notify_without_the_start_delay(void)
{
    TEST_ASSERT_FALSE(process_is_running(&iec104_replay_process));
    add_live_fault();
    TEST_ASSERT_EQUAL_UINT32(0U, gsm_submissions);  /* Uretici cagrisinin icinden gonderim yapilmaz. */

    advance(0U);
    iec104_tx_process();
    TEST_ASSERT_TRUE(0U < gsm_submissions);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, gsm_payload[COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Baglanti kapaliyken bildirim bir sey baslatmaz; kayit sonraki STARTDT'den sonra gonderilir. */
void test_notify_while_link_is_down_starts_nothing_and_record_follows_startdt(void)
{
    close_link();
    process_exit(&iec104_replay_fallback_timer);
    add_live_fault();
    advance(0U);
    TEST_ASSERT_FALSE(process_is_running(&iec104_replay_process));
    TEST_ASSERT_FALSE(process_is_running(&iec104_replay_fallback_timer));
    TEST_ASSERT_EQUAL_UINT32(0U, gsm_submissions);
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());

    start_link();
    iec104_replay_link_established();
    advance(REPLAY_START_TICKS);
    iec104_tx_process();
    TEST_ASSERT_TRUE(0U < gsm_submissions);
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Replay bitip sureci kapandiktan sonra gelen yeni olay sureci beklemeden yeniden baslatir. */
void test_live_record_after_finished_replay_restarts_it_without_delay(void)
{
    add_records(false);
    for (size_t step = 0U; (20U > step) && process_is_running(&iec104_replay_process); step++)
    {
        iec104_tx_process();
        acknowledge(sent_i_frame_count);
        advance(STEP_TICKS);
    }
    TEST_ASSERT_FALSE(process_is_running(&iec104_replay_process));
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
    iec104_tx_process();
    acknowledge(sent_i_frame_count);
    const uint16_t sent_before = sent_i_frame_count;

    add_live_fault();
    advance(0U);
    iec104_tx_process();
    TEST_ASSERT_TRUE(sent_i_frame_count > sent_before);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Replay bir kaydin onayini beklerken gelen yeni olay o onaydan sonra, eskisinden once gonderilir; hicbiri kaybolmaz. */
void test_live_record_during_pending_ack_is_sent_next_and_nothing_is_lost(void)
{
    add_records(false);
    iec104_tx_process();
    const uint16_t first_end = sent_i_frame_count;
    const iec104_alarm_record_t alarm = {.feeder = 2U, .phase = 1U, .active = 1U};

    TEST_ASSERT_TRUE(iec104_event_log_add_alarm(&alarm, NULL));
    iec104_replay_notify();
    advance(0U);
    TEST_ASSERT_EQUAL_UINT16(first_end, sent_i_frame_count);    /* Bekleyen onay varken yeni kayit gonderilmez. */
    acknowledge(first_end);
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
    advance(STEP_TICKS);
    iec104_tx_process();
    TEST_ASSERT_EQUAL_UINT8(M_SP_TB_1, gsm_payload[TYPE_OFFSET]);
    acknowledge(sent_i_frame_count);
    advance(STEP_TICKS);
    iec104_tx_process();
    acknowledge(sent_i_frame_count);
    TEST_ASSERT_EQUAL_UINT16(0U, iec104_event_log_get_unsent_count());
}

/* Canli kayit gonderildikten sonra onay gelmeden baglanti koparsa kayit bekleyenler arasinda kalir. */
void test_live_record_without_ack_survives_link_loss_and_restart(void)
{
    add_live_fault();
    advance(0U);
    iec104_tx_process();
    TEST_ASSERT_TRUE(0U < gsm_submissions);
    close_link();
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

/*** end of file ***/
