/*
 * test_iec104_control.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrol katmaninin ret sirasini, SBO ve dogrudan execute yollarini ve tek komut yanitlarini sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_frame.h"
#include "iec104_asdu_command.h"
#include "iec104_rx.h"
#include "iec104_session.h"
#include "iec104_control.h"

#include <string.h>

#define MAX_TX_FRAMES        8U
#define T1_MS                1000U
#define SELECT_TIMEOUT_MS    300U
#define STATION_ADDRESS      1U
#define FIRST_IOA            100U
#define SECOND_IOA           200U
#define THIRD_IOA            250U
#define RESET_IOA            300U
#define DATA_FIRST_IOA       1000U
#define DATA_ASDU_LEN        10U
#define INTERROGATION_LEN    10U
#define NO_DATA_ERROR        SIZE_MAX
#define COMMAND_ASDU_LEN     10U

/* SCO degerleri: bit0 deger, bit1 ayrilmis, bit2-6 QU, bit7 select. */
#define SCO_EXECUTE_ON       0x01U
#define SCO_EXECUTE_OFF      0x00U
#define SCO_SELECT_ON        0x81U
#define SCO_SELECT_OFF       0x80U

/* Yanit COT baytlari: P/N biti 0x40, T biti 0x80. */
#define COT_ACT_CON          0x07U
#define COT_ACT_TERM         0x0AU
#define COT_NEGATIVE_CON     0x47U
#define COT_UNKNOWN_TYPE     0x6CU
#define COT_UNKNOWN_CAUSE    0x6DU
#define COT_UNKNOWN_CA       0x6EU
#define COT_UNKNOWN_IOA      0x6FU

static const uint8_t startdt_act[] = {0x68U, 4U, 0x07U, 0U, 0U, 0U};
static const uint8_t stopdt_act[]  = {0x68U, 4U, 0x13U, 0U, 0U, 0U};
static const uint8_t event_asdu[]  = {0x01U, 1U, 0x03U, 0U, 1U, 0U, 0x10U, 0U, 0U, 0x01U};

typedef struct
{
    bool        is_writable;
    size_t      frame_count;
    size_t      frame_lens[MAX_TX_FRAMES];
    uint8_t     frames[MAX_TX_FRAMES][IEC104_APDU_MAX_LEN];
} transport_t;

typedef struct
{
    bool        is_accepted;
    uint32_t    call_count;
    uint32_t    supported_call_count;
    uint32_t    ioa;
    bool        value;
} command_port_t;

typedef struct
{
    bool                is_accepted;
    uint32_t            call_count;
    iec104_cp56time2a_t time;
} clock_port_t;

static transport_t          transport;
static command_port_t      command_port;
static clock_port_t        clock_port;
static bool                 is_command_allowed;
static bool                 should_ack_replies;
static uint32_t             now_ms;
static uint16_t             scada_send_sequence;
static uint32_t             send_times_ms[12];
static iec104_session_t     session;
static iec104_rx_t          rx;
static iec104_control_t     control;
static iec104_rx_result_t   received;

/* Sorgu verisi portu taklidi: index sirasiyla count kadar (is_endless ise her index icin) M_SP_NA_1 uretir,
 * error_index'te ERROR doner. */
typedef struct
{
    size_t                          count;
    size_t                          error_index;
    bool                            is_endless;
    bool                            should_block_tx_on_error;
    uint32_t                        call_count;
    uint32_t                        supported_call_count;
    uint8_t                         last_asked_qoi;
    iec104_interrogation_request_t  request;            /* Son veri istegi. */
    size_t                          asked_indexes[16];  /* Istenen asdu_index sirasi. */
    uint8_t                         asked_qois[16];     /* Ayni siradaki istegin QOI'si. */
    size_t                          asked_count;
} data_port_t;

static data_port_t data_port;

static bool send_frame(void *tx_context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_PTR(&transport, tx_context);

    if (!transport.is_writable) {
        return false;
    }

    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    memcpy(transport.frames[transport.frame_count], frame, frame_len);
    transport.frame_lens[transport.frame_count] = frame_len;
    transport.frame_count++;

    return true;
}

static uint32_t get_time_ms(int call_count)
{
    (void)call_count;

    return now_ms;
}

static bool execute_c_sc_na_1(uint32_t ioa, bool value, int call_count)
{
    (void)call_count;
    command_port.call_count++;
    command_port.ioa   = ioa;
    command_port.value = value;

    return command_port.is_accepted;
}

/* Uygulamanin nokta listesi: IOA=100, 200 ve 250 tek komut olarak tanimli. */
static bool is_c_sc_na_1_supported(uint32_t ioa, int call_count)
{
    (void)call_count;
    command_port.supported_call_count++;

    return is_command_allowed && ((ioa == FIRST_IOA) || (ioa == SECOND_IOA) || (ioa == THIRD_IOA));
}

static iec104_interrogation_data_status_t build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len, int call_count)
{
    const iec104_asdu_header_result_t *header = &request->response_header;
    const size_t                       index  = request->asdu_index;

    (void)call_count;
    data_port.call_count++;
    data_port.request = *request;
    if (data_port.asked_count < (sizeof(data_port.asked_indexes) / sizeof(data_port.asked_indexes[0])))
    {
        data_port.asked_indexes[data_port.asked_count] = index;
        data_port.asked_qois[data_port.asked_count]    = request->qoi;
        data_port.asked_count++;
    }

    if (index == data_port.error_index)
    {
        /* Hata sonrasi ilk olumsuz ACT_TERM denemesi TX'te reddedilsin. */
        transport.is_writable = !data_port.should_block_tx_on_error;

        return IEC104_INTERROGATION_DATA_ERROR;
    }

    if (!data_port.is_endless && (index >= data_port.count)) {
        return IEC104_INTERROGATION_DATA_END;
    }

    /* Testte IOA'nin dusuk iki bayti yeterlidir; index buyurse sarmasi beklenir. */
    const uint16_t ioa = (uint16_t)((DATA_FIRST_IOA + index) & 0xFFFFU);
    const uint8_t  data[DATA_ASDU_LEN] = {
        IEC104_ASDU_TYPE_M_SP_NA_1, 1U, header->cause, header->originator_address,
        (uint8_t)header->common_address, (uint8_t)(header->common_address >> 8U),
        (uint8_t)ioa, (uint8_t)(ioa >> 8U), 0U, 1U
    };

    TEST_ASSERT_GREATER_OR_EQUAL_UINT(sizeof(data), asdu_size);
    memcpy(asdu, data, sizeof(data));
    *asdu_len = sizeof(data);

    return IEC104_INTERROGATION_DATA_OK;
}

/* Urun gibi yalniz istasyon ve grup 1..4 (QOI 20..24) desteklenir. */
static bool is_interrogation_supported(uint8_t qoi, int call_count)
{
    (void)call_count;
    data_port.supported_call_count++;
    data_port.last_asked_qoi = qoi;

    return (qoi >= 20U) && (qoi <= 24U);
}

static bool set_clock(const iec104_cp56time2a_t *time, int call_count)
{
    (void)call_count;
    clock_port.call_count++;
    clock_port.time = *time;

    return clock_port.is_accepted;
}

void setUp(void)
{
    now_ms              = 0U;
    scada_send_sequence = 0U;
    is_command_allowed  = true;
    should_ack_replies  = true;
    memset(&transport, 0, sizeof(transport));
    memset(&command_port, 0, sizeof(command_port));
    memset(&clock_port, 0, sizeof(clock_port));
    memset(&data_port, 0, sizeof(data_port));
    memset(&rx, 0, sizeof(rx));
    memset(&received, 0, sizeof(received));
    transport.is_writable    = true;
    command_port.is_accepted = true;
    clock_port.is_accepted   = true;
    data_port.error_index    = NO_DATA_ERROR;
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_time_ms);
    iec104_execute_c_sc_na_1_Stub(execute_c_sc_na_1);
    iec104_is_c_sc_na_1_supported_Stub(is_c_sc_na_1_supported);
    iec104_set_clock_Stub(set_clock);
    iec104_build_interrogation_asdu_Stub(build_interrogation_asdu);
    iec104_is_interrogation_supported_Stub(is_interrogation_supported);
}

/* Oturumu acar, aktarimi baslatir ve kontrolu verilen SBO ayariyla kurar. t3 kapali, w yuksek tutulur. */
static void start(uint16_t k, bool is_sbo_active)
{
    const iec104_session_config_t session_config = {
        .k = k, .w = 8U, .t1_ms = T1_MS, .t2_ms = 500U, .t3_ms = 0U,
        .send_times_ms = send_times_ms, .send_time_capacity = 12U, .tx_context = &transport
    };
    const iec104_control_config_t control_config = {
        .station_address   = STATION_ADDRESS,
        .is_sbo_active     = is_sbo_active,
        .select_timeout_ms = SELECT_TIMEOUT_MS,
        .reset_ioa         = RESET_IOA
    };

    TEST_ASSERT_TRUE(iec104_session_open(&session, &session_config));
    TEST_ASSERT_TRUE(iec104_control_init(&control, &control_config));
    (void)iec104_rx_process(&rx, &session, startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    transport.frame_count = 0U;
}

/* C_SC_NA_1: COT=6, OA=0, CA=1, verilen IOA ve SCO. Testler gerekirse baytlari degistirir. */
static void make_single_command(uint8_t *asdu, uint32_t ioa, uint8_t sco)
{
    const uint8_t command[COMMAND_ASDU_LEN] = {
        0x2DU, 1U, 0x06U, 0U, STATION_ADDRESS, 0U,
        (uint8_t)ioa, (uint8_t)(ioa >> 8U), (uint8_t)(ioa >> 16U), sco
    };

    memcpy(asdu, command, sizeof(command));
}

/* ASDU'yu SCADA'nin sonraki I cercevesine koyar ve yalniz alim akisindan gecirir. N(R), istenirse
 * RTU'nun gonderdigi butun I cercevelerini onaylar. */
static void receive_asdu_only(const uint8_t *asdu, size_t asdu_len)
{
    uint8_t  frame[IEC104_APDU_MAX_LEN];
    uint16_t ack = should_ack_replies ? session.send_sequence : 0U;

    frame[0] = IEC104_FRAME_START_BYTE;
    frame[1] = (uint8_t)(asdu_len + IEC104_CONTROL_LEN);
    frame[2] = (uint8_t)(scada_send_sequence << 1U);
    frame[3] = (uint8_t)(scada_send_sequence >> 7U);
    frame[4] = (uint8_t)(ack << 1U);
    frame[5] = (uint8_t)(ack >> 7U);
    memcpy(&frame[IEC104_APCI_LEN], asdu, asdu_len);
    scada_send_sequence++;

    received = iec104_rx_process(&rx, &session, frame, asdu_len + IEC104_APCI_LEN);
    TEST_ASSERT_EQUAL_UINT(asdu_len + IEC104_APCI_LEN, received.consumed);
}

static iec104_control_result_t receive_asdu(const uint8_t *asdu, size_t asdu_len)
{
    receive_asdu_only(asdu, asdu_len);

    return iec104_control_process(&control, &session, &received);
}

static iec104_control_result_t receive_single_command(uint32_t ioa, uint8_t sco)
{
    uint8_t asdu[COMMAND_ASDU_LEN];

    make_single_command(asdu, ioa, sco);
    transport.frame_count = 0U;

    return receive_asdu(asdu, sizeof(asdu));
}

/* Gonderilen I cercevesinin ASDU'su, istegin COT baytinin degistirilmis kopyasi olmalidir. */
static void assert_reply(size_t index, const uint8_t *request, size_t request_len, uint8_t cot)
{
    uint8_t expected[IEC104_ASDU_MAX_LEN];

    memcpy(expected, request, request_len);
    expected[IEC104_ASDU_COT_OFFSET] = cot;
    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT(request_len + IEC104_APCI_LEN, transport.frame_lens[index]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, &transport.frames[index][IEC104_APCI_LEN], request_len);
}

static void assert_command_reply(size_t index, uint32_t ioa, uint8_t sco, uint8_t cot)
{
    uint8_t request[COMMAND_ASDU_LEN];

    make_single_command(request, ioa, sco);
    assert_reply(index, request, sizeof(request), cot);
}

/**
 * @brief SBO kapaliyken execute dogrudan uygulanir ve ACT_TERM ile tamamlanir.
 * On kosul: SBO kapali, uygulama IOA=100, 200 ve 250 tanimliyor.
 * Yontem:   Secimsiz execute (deger 1) gonder.
 * Beklenen: Uygulama bir kez (IOA=100, deger 1) cagrilir; ACT_CON ve ACT_TERM gider; REPLIED.
 * Kaynak:   WEB_ARAYUZU_KULLANIM_KILAVUZU.md SBO satiri; eski C_SC_NA_1_ENABLED direct execute yolu.
 */
void test_execute_with_sbo_off_runs_command_and_completes(void)
{
    start(12U, false);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT32(FIRST_IOA, command_port.ioa);
    TEST_ASSERT_TRUE(command_port.value);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_CON);
    assert_command_reply(1U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_TERM);
}

/**
 * @brief SBO kapaliyken select uygulamayi cagirmadan reddedilir.
 * On kosul: SBO kapali.
 * Yontem:   IOA=200 icin select gonder.
 * Beklenen: Olumsuz ACT_CON, ACT_TERM yok, uygulama cagrilmaz.
 * Kaynak:   Eski C_SC_NA_1_ENABLED yolu ve iec104_stack reset komutu: SBO kapaliyken select reddedilir.
 */
void test_select_with_sbo_off_is_rejected_without_executing(void)
{
    start(12U, false);

    iec104_control_result_t result = receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_command_reply(0U, SECOND_IOA, SCO_SELECT_ON, COT_NEGATIVE_CON);
}

/**
 * @brief SBO acikken secimsiz execute reddedilir.
 * On kosul: SBO acik, secim yok.
 * Yontem:   IOA=100 icin execute gonder.
 * Beklenen: Olumsuz ACT_CON, uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c handle_relay_command() secim kosulu.
 */
void test_execute_without_select_is_rejected_when_sbo_on(void)
{
    start(12U, true);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief SBO acikken select ve eslesen execute bir kez uygulanir.
 * On kosul: SBO acik.
 * Yontem:   Select, ardindan ayni deger ve OA ile execute gonder.
 * Beklenen: Select yalniz olumlu ACT_CON alir; execute uygulamayi bir kez cagirir, ACT_CON ve ACT_TERM gider.
 * Kaynak:   Eski iec104.c handle_relay_command().
 */
void test_select_then_execute_runs_command_once_when_sbo_on(void)
{
    start(12U, true);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_SELECT_ON, COT_ACT_CON);

    result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_CON);
    assert_command_reply(1U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_TERM);
}

/**
 * @brief SBO calisma aninda acilinca secimsiz execute reddedilir.
 * On kosul: SBO kapali.
 * Yontem:   Execute gonder, iec104_control_set_sbo() ile SBO'yu ac, ayni execute'u tekrar gonder.
 * Beklenen: Ilk execute uygulanir; SBO acildiktan sonra execute olumsuz ACT_CON alir ve uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c iec104_set_sbo_state(); WEB kilavuzu SBO ayari.
 */
void test_set_sbo_on_at_runtime_requires_select(void)
{
    start(12U, false);
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON).is_command_executed);

    TEST_ASSERT_TRUE(iec104_control_set_sbo(&control, true, SELECT_TIMEOUT_MS));
    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief SBO ayari degisince bekleyen secim silinir; ayni degerlerle cagri secimi korur.
 * On kosul: SBO acik, IOA=100 secildi.
 * Yontem:   Ayni ayarla set_sbo cagir ve execute et; sonra yeniden sec, SBO'yu kapatip ac, execute gonder.
 * Beklenen: Degismeyen ayarda execute uygulanir; kapat-ac sonrasinda onceki secim gecersizdir.
 * Kaynak:   iec104_control_set_sbo() sozlesmesi.
 */
void test_set_sbo_change_clears_selections(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    TEST_ASSERT_TRUE(iec104_control_set_sbo(&control, true, SELECT_TIMEOUT_MS));
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON).is_command_executed);

    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    TEST_ASSERT_TRUE(iec104_control_set_sbo(&control, false, 0U));
    TEST_ASSERT_TRUE(iec104_control_set_sbo(&control, true, SELECT_TIMEOUT_MS));
    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief Gecersiz SBO ayari reddedilir; onceki ayar ve secimler korunur.
 * On kosul: SBO acik, IOA=100 secildi.
 * Yontem:   SBO acik ve sure 0 ile, NULL ile ve init edilmemis nesneyle set_sbo cagir; sonra execute gonder.
 * Beklenen: Hepsi false; execute onceki secimle uygulanir.
 * Kaynak:   iec104_control_set_sbo() sozlesmesi; init'teki SBO sure kurali.
 */
void test_set_sbo_rejects_invalid_setting_and_keeps_state(void)
{
    iec104_control_t uninitialized = {0};

    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    TEST_ASSERT_FALSE(iec104_control_set_sbo(&control, true, 0U));
    TEST_ASSERT_FALSE(iec104_control_set_sbo(NULL, false, 0U));
    TEST_ASSERT_FALSE(iec104_control_set_sbo(&uninitialized, false, 0U));
    TEST_ASSERT_TRUE(control.config.is_sbo_active);
    TEST_ASSERT_EQUAL_UINT32(SELECT_TIMEOUT_MS, control.config.select_timeout_ms);
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON).is_command_executed);
}

/**
 * @brief Degeri veya OA'si uyusmayan execute reddedilir ve suresi dolmamis secimi korur.
 * On kosul: SBO acik, IOA=100 deger 1 ile OA=0 tarafindan secildi.
 * Yontem:   Kapali degerli execute, OA=5 ile execute, ardindan eslesen execute gonder.
 * Beklenen: Ilk ikisi olumsuz ACT_CON alir ve uygulamayi cagirmaz; eslesen execute uygulanir.
 * Kaynak:   Eski iec104.c handle_relay_command(): secim yalniz eslesince tuketilir.
 */
void test_mismatched_execute_keeps_selection(void)
{
    uint8_t asdu[COMMAND_ASDU_LEN];

    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_OFF);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_OFF, COT_NEGATIVE_CON);

    make_single_command(asdu, FIRST_IOA, SCO_EXECUTE_ON);
    asdu[3] = 5U;
    transport.frame_count = 0U;
    (void)receive_asdu(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8(COT_NEGATIVE_CON, transport.frames[0][IEC104_APCI_LEN + IEC104_ASDU_COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
}

/**
 * @brief Secim, select_timeout_ms dolunca gecersiz olur.
 * On kosul: SBO acik, sure 300 ms.
 * Yontem:   Select'ten tam 300 ms sonra execute; yeni select'ten 299 ms sonra execute gonder.
 * Beklenen: Ilk execute reddedilir, ikincisi uygulanir.
 * Kaynak:   Eski iec104.c: (now - selected_at) >= timeout secimi dusurur.
 */
void test_selection_expires_at_timeout(void)
{
    start(12U, true);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    (void)receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, SECOND_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);

    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);
    now_ms = (2U * SELECT_TIMEOUT_MS) - 1U;
    iec104_control_result_t result = receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(SECOND_IOA, command_port.ioa);
}

/**
 * @brief Kabul edilen execute secimi tuketir.
 * On kosul: SBO acik, IOA=100 secildi ve execute edildi.
 * Yontem:   Ayni execute'u tekrar gonder.
 * Beklenen: Ikinci execute olumsuz ACT_CON alir; uygulama toplam bir kez cagrilir.
 * Kaynak:   Eski iec104.c handle_relay_command().
 */
void test_execute_consumes_selection(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief Uygulama reddederse olumsuz ACT_CON gider, ACT_TERM gitmez ve secim tuketilmis kalir.
 * On kosul: SBO acik, uygulama komutu reddediyor.
 * Yontem:   Select ve execute; ardindan uygulama kabul ederken ayni execute'u tekrar gonder.
 * Beklenen: Ilk execute tek olumsuz ACT_CON alir; ikinci execute uygulamayi cagirmadan reddedilir.
 * Kaynak:   Eski iec104.c: secim uygulama cagrisindan once tuketilir.
 */
void test_rejected_execute_sends_negative_con_and_consumes_selection(void)
{
    start(12U, true);
    command_port.is_accepted = false;
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);

    command_port.is_accepted = true;
    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief Iki etkin secim varken ucuncu IOA'nin select'i reddedilir ve ilk iki secim korunur.
 * On kosul: SBO acik; IOA=100 ve IOA=200 secildi.
 * Yontem:   IOA=250 icin select, ardindan IOA=100 ve IOA=200 icin execute gonder.
 * Beklenen: Ucuncu select olumsuz ACT_CON alir; ilk iki execute ayri ayri uygulanir.
 * Kaynak:   Eski iec104.c iki bagimsiz role secimi; iec104_control.h secim tablosu notu.
 */
void test_third_select_is_rejected_and_keeps_existing_selections(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_OFF);

    (void)receive_single_command(THIRD_IOA, SCO_SELECT_ON);
    assert_command_reply(0U, THIRD_IOA, SCO_SELECT_ON, COT_NEGATIVE_CON);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(FIRST_IOA, command_port.ioa);

    result = receive_single_command(SECOND_IOA, SCO_EXECUTE_OFF);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(SECOND_IOA, command_port.ioa);
    TEST_ASSERT_FALSE(command_port.value);
    TEST_ASSERT_EQUAL_UINT32(2U, command_port.call_count);
}

/**
 * @brief Suresi dolmus secimin yeri baska IOA'ya verilir.
 * On kosul: SBO acik; IOA=100 ve IOA=200 secildi.
 * Yontem:   Sureyi doldur, IOA=250 icin select ve execute gonder; sonra IOA=100 icin execute gonder.
 * Beklenen: IOA=250 secilir ve uygulanir; suresi dolan IOA=100 execute'u reddedilir.
 * Kaynak:   iec104_control.h secim tablosu notu.
 */
void test_expired_selection_slot_is_reused(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    (void)receive_single_command(THIRD_IOA, SCO_SELECT_ON);
    assert_command_reply(0U, THIRD_IOA, SCO_SELECT_ON, COT_ACT_CON);

    iec104_control_result_t result = receive_single_command(THIRD_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(result.is_command_executed);

    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
}

/**
 * @brief Suresi dolmus secim, milisaniye sayaci bir tur attiginda yeniden gecerli olmaz.
 * On kosul: SBO acik; IOA=100 t=0'da secildi.
 * Yontem:   t=300'de execute (suresi dolmus), yanit onaylandiktan ve sayac tam tur atip t=100'e
 *           geldikten sonra ayni execute'u gonder.
 * Beklenen: Iki execute da olumsuz ACT_CON alir; uygulama cagrilmaz.
 * Kaynak:   Ajan bulgusu: suresi dolan kayit temizlenmezse 32 bit sayacin turunda (~49,7 gun) canlanir.
 */
void test_expired_selection_does_not_revive_after_counter_wrap(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);

    /* Oturumun t1 suresi sayac turundan etkilenmesin diye gonderilen yanit yalniz alim akisinda onaylanir. */
    const uint8_t s_frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)(session.send_sequence << 1U), 0U};
    (void)iec104_rx_process(&rx, &session, s_frame, sizeof(s_frame));
    now_ms = 100U;
    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Komut disi bir APDU da suresi dolan secimi temizler.
 * On kosul: SBO acik; IOA=100 t=0'da secildi.
 * Yontem:   t=300'de yalniz S onayi al, sayac tur atip t=100'e geldiginde execute gonder.
 * Beklenen: Secim S onayiyla temizlenmistir; execute olumsuz ACT_CON alir.
 * Kaynak:   iec104_control_process(): her alim sonucunda suresi dolan secimler temizlenir.
 */
void test_any_apdu_clears_expired_selection(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    const uint8_t s_frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)(session.send_sequence << 1U), 0U};
    received = iec104_rx_process(&rx, &session, s_frame, sizeof(s_frame));
    (void)iec104_control_process(&control, &session, &received);
    TEST_ASSERT_FALSE(control.selection[0].is_selected);

    now_ms = 100U;
    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Select'ten sonra izin kalkarsa execute IOA hatasi alir ve uygulanmaz.
 * On kosul: SBO acik; IOA=100 secildi.
 * Yontem:   Uygulamanin iznini kaldir, ardindan eslesen execute gonder.
 * Beklenen: COT=47 ve P/N=1; iec104_execute_c_sc_na_1() cagrilmaz.
 * Kaynak:   iec104_port.h: izin select ve execute icin her komutta sorulur.
 */
void test_execute_is_rejected_when_permission_is_removed_after_select(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    is_command_allowed = false;

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(result.is_command_executed);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_UNKNOWN_IOA);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Yeni select ayni IOA'nin onceki seciminin yerine gecer.
 * On kosul: SBO acik, IOA=100 deger 1 ile secildi.
 * Yontem:   Kapali degerle yeniden select, sonra kapali execute gonder.
 * Beklenen: Komut 0 degeriyle uygulanir.
 * Kaynak:   Eski iec104.c handle_relay_command(): select secimi yeniden yazar.
 */
void test_new_select_replaces_previous_selection(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_OFF);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_OFF);

    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_FALSE(command_port.value);
}

/**
 * @brief Kabul edilen STOPDT_ACT secimi STOPDT_CON gonderilmeden temizler.
 * On kosul: SBO acik, IOA=100 secildi; select yaniti onaylanmadigi icin STOPDT_CON bekleyecek.
 * Yontem:   STOPDT_ACT'i alim akisindan ve kontrolden gecir.
 * Beklenen: STOPDT_CON gitmez, oturum STOPPING; secim temizlenir.
 * Kaynak:   Eski iec104.c STOPDT_ACT yolu: relay_selection hemen sifirlanir.
 */
void test_stopdt_act_clears_selection_before_stopdt_con(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    TEST_ASSERT_TRUE(control.selection[0].is_selected);
    transport.frame_count = 0U;

    received = iec104_rx_process(&rx, &session, stopdt_act, sizeof(stopdt_act));
    iec104_control_result_t result = iec104_control_process(&control, &session, &received);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, result.status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPING, session.state);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_FALSE(control.selection[0].is_selected);
}

/**
 * @brief Yeni baglantida reset secimi temizler.
 * On kosul: SBO acik, IOA=200 secildi.
 * Yontem:   iec104_control_reset() cagir, sonra execute gonder.
 * Beklenen: Execute olumsuz ACT_CON alir, uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c oturum sifirlama yolu: relay_selection temizlenir.
 */
void test_reset_clears_selection(void)
{
    start(12U, true);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    iec104_control_reset(&control);
    (void)receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    assert_command_reply(0U, SECOND_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief Port izin vermezse tanimli iki IOA da IOA hatasi alir.
 * On kosul: SBO kapali; uygulama izni kaldirdi (ornegin DIN IOA cakismasi).
 * Yontem:   IOA=100 ve IOA=200 icin execute gonder.
 * Beklenen: Iki yanit da COT=47 ve P/N=1; uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c configured_ioa_overlaps() denetimi iki roleyi birden kapsar.
 */
void test_unsupported_ioa_rejects_both_commands(void)
{
    start(12U, false);
    is_command_allowed = false;

    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_UNKNOWN_IOA);

    (void)receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, SECOND_IOA, SCO_EXECUTE_ON, COT_UNKNOWN_IOA);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Uygulamanin tanimadigi IOA'ya gelen komut reddedilir.
 * On kosul: Uygulama IOA=100, 200 ve 250 tanimliyor.
 * Yontem:   IOA=300 ve IOA=0 ile execute gonder.
 * Beklenen: Iki yanit da COT=47; uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c handle_relay_command() IOA eslemesi.
 */
void test_unknown_ioa_is_rejected(void)
{
    start(12U, false);

    (void)receive_single_command(300U, SCO_EXECUTE_ON);
    assert_command_reply(0U, 300U, SCO_EXECUTE_ON, COT_UNKNOWN_IOA);

    (void)receive_single_command(0U, SCO_EXECUTE_ON);
    assert_command_reply(0U, 0U, SCO_EXECUTE_ON, COT_UNKNOWN_IOA);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Desteklenmeyen tip COT=44 ile geri gonderilir.
 * On kosul: Aktarim basladi.
 * Yontem:   M_SP_NA_1 ASDU'sunu COT=6 ile gonder.
 * Beklenen: Ayni ASDU COT=44 ve P/N=1 ile doner; REPLIED.
 * Kaynak:   Eski iec104.c bilinmeyen tip yaniti.
 */
void test_unsupported_type_is_rejected_with_unknown_type(void)
{
    const uint8_t request[] = {0x01U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0x10U, 0U, 0U, 0x01U};

    start(12U, false);

    iec104_control_result_t result = receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_TYPE);
}

/* C_TS_TA_1: IOA=0, TSC=0x1234 ve takvim alanlari gecersiz CP56Time2a (ay=13, gun=0). Yanit bunlari aynen tasir. */
static const uint8_t test_command[] = {
    0x6BU, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 0x34U, 0x12U, 0xFFU, 0xFFU, 0x7FU, 0x9FU, 0x00U, 13U, 0xFFU
};

/**
 * @brief C_TS_TA_1 olumlu ACT_CON ile govdesi aynen geri gonderilir.
 * On kosul: Aktarim basladi.
 * Yontem:   TSC ve gecersiz takvim alanli CP56Time2a tasiyan test komutu gonder.
 * Beklenen: Tek yanit; yalniz COT 7 olur, IOA, TSC ve yedi zaman bayti aynen doner. ACT_TERM yok, port cagrilmaz.
 * Kaynak:   Eski iec104.c C_TS_TA_1 yaniti; lib60870 cs104_slave.c C_TS_TA_1.
 */
void test_test_command_echoes_body_with_act_con(void)
{
    start(12U, false);

    iec104_control_result_t result = receive_asdu(test_command, sizeof(test_command));

    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_TS_TA_1, received.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, test_command, sizeof(test_command), COT_ACT_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.supported_call_count);
}

/**
 * @brief C_TS_TA_1 ret kurallari eski urunun ortak sirasini izler.
 * On kosul: Aktarim basladi.
 * Yontem:   Sirasiyla genel adres ile COT=8, yalniz COT=8, IOA=1, T biti ver.
 * Beklenen: 46, 45, 47 ve T biti korunarak olumsuz ACT_CON (0xC7). Genel adres, hatali COT'tan once raporlanir.
 * Kaynak:   Eski iec104.c ret sirasi (CA -> COT -> IOA); lib60870 genel adresi erken COT denetiminde 45 ile
 *           reddeder, bu fark belgededir.
 */
void test_test_command_reject_order(void)
{
    uint8_t request[sizeof(test_command)];

    start(12U, false);

    memcpy(request, test_command, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x08U;
    request[4] = 0xFFU;
    request[5] = 0xFFU;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CA);

    request[4] = STATION_ADDRESS;
    request[5] = 0U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, test_command, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);

    memcpy(request, test_command, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x86U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), 0xC7U);
}

/**
 * @brief Gonderilemeyen C_TS_TA_1 yaniti yuvada bekler ve TX acilinca gider.
 * On kosul: TX yazilamaz durumda.
 * Yontem:   Test komutu gonder, sonra TX'i ac ve oturumu poll et.
 * Beklenen: Ilk cagri REPLIED ve cerceve yok; poll sonrasi tek ACT_CON; ACT_TERM gitmez.
 * Kaynak:   Oturum yanit yuvasi sozlesmesi (bolum 5.1); eski urun tek yanit yuvasi.
 */
void test_test_command_reply_waits_in_slot(void)
{
    start(12U, false);
    transport.is_writable = false;

    iec104_control_result_t result = receive_asdu(test_command, sizeof(test_command));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.is_writable = true;
    iec104_session_poll(&session);

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, test_command, sizeof(test_command), COT_ACT_CON);
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
}

/* C_CS_NA_1: IOA=0, 15.03.2026 Pazar 10:20:30.500 (ms=30500, gun bayti 15 | 7 << 5). */
static const uint8_t clock_sync[] = {
    0x67U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 0x24U, 0x77U, 20U, 10U, 0xEFU, 3U, 26U
};

/**
 * @brief Gecerli zaman saat portuna verilir ve olumlu ACT_CON govdeyi aynen dondurur.
 * On kosul: Aktarim basladi, saat portu kabul eder.
 * Yontem:   Gecerli CP56Time2a tasiyan C_CS_NA_1 gonder.
 * Beklenen: Port bir kez cozulen alanlarla cagrilir; tek yanit COT=7 ve govde aynen; ACT_TERM yok.
 * Kaynak:   Eski iec104.c iec104_c_cs_na_1_command_handler(); lib60870 clockSyncHandler.
 */
void test_clock_sync_sets_clock_and_echoes_body(void)
{
    start(12U, false);

    iec104_control_result_t result = receive_asdu(clock_sync, sizeof(clock_sync));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT32(1U, clock_port.call_count);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, clock_port.time.status);
    TEST_ASSERT_EQUAL_UINT16(30500U, clock_port.time.milliseconds);
    TEST_ASSERT_EQUAL_UINT8(20U, clock_port.time.minute);
    TEST_ASSERT_EQUAL_UINT8(10U, clock_port.time.hour);
    TEST_ASSERT_EQUAL_UINT8(15U, clock_port.time.day);
    TEST_ASSERT_EQUAL_UINT8(7U, clock_port.time.day_of_week);
    TEST_ASSERT_EQUAL_UINT8(3U, clock_port.time.month);
    TEST_ASSERT_EQUAL_UINT8(26U, clock_port.time.year);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, clock_sync, sizeof(clock_sync), COT_ACT_CON);
}

/**
 * @brief Saat portu gecerli zamani reddederse olumsuz ACT_CON gider.
 * On kosul: Saat portu reddeder (ornegin urunun 2026 alt siniri).
 * Yontem:   Gecerli C_CS_NA_1 gonder.
 * Beklenen: Port bir kez cagrilir; tek yanit COT=0x47 ve govde aynen; ACT_TERM yok.
 * Kaynak:   Eski iec104.c: rtc_sync_with_source() false ise P/N=1.
 */
void test_clock_sync_rejected_by_port_returns_negative_con(void)
{
    start(12U, false);
    clock_port.is_accepted = false;

    (void)receive_asdu(clock_sync, sizeof(clock_sync));

    TEST_ASSERT_EQUAL_UINT32(1U, clock_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, clock_sync, sizeof(clock_sync), COT_NEGATIVE_CON);
}

/**
 * @brief IV=1 veya hatali takvim alaninda saat portu cagrilmaz.
 * On kosul: Aktarim basladi.
 * Yontem:   Once IV bitli, sonra 30 Subat tarihli zaman gonder.
 * Beklenen: Iki yanit da olumsuz ACT_CON ve govde aynen; port hic cagrilmaz; ACT_TERM yok.
 * Kaynak:   Eski cp56time2a_is_valid(): IV=1 ve takvim disi tarih reddedilir.
 */
void test_clock_sync_invalid_time_does_not_call_port(void)
{
    uint8_t request[sizeof(clock_sync)];

    start(12U, false);

    memcpy(request, clock_sync, sizeof(request));
    request[11] = (uint8_t)(20U | 0x80U);
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);

    memcpy(request, clock_sync, sizeof(request));
    request[13] = 30U;
    request[14] = 2U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, clock_port.call_count);
}

/**
 * @brief Genel adresli saat senkronu kabul edilir; yanitta istasyon adresi kullanilir.
 * On kosul: Istasyon CA=1.
 * Yontem:   CA=65535 ile C_CS_NA_1 gonder.
 * Beklenen: Port cagrilir; olumlu ACT_CON'da CA=1, govde aynen.
 * Kaynak:   Eski iec104.c: 65535, C_IC/C_CS/C_RP icin kabul edilir ve yanitta istasyon adresi yazilir.
 */
void test_clock_sync_accepts_broadcast_address(void)
{
    uint8_t request[sizeof(clock_sync)];

    start(12U, false);
    memcpy(request, clock_sync, sizeof(request));
    request[4] = 0xFFU;
    request[5] = 0xFFU;

    (void)receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT32(1U, clock_port.call_count);
    assert_reply(0U, clock_sync, sizeof(clock_sync), COT_ACT_CON);
}

/**
 * @brief Saat senkronu ortak ret sirasini izler ve reddedilen istekte saat portu cagrilmaz.
 * On kosul: Aktarim basladi.
 * Yontem:   COT=3 (SPONT), IOA=1 ve 9 baytlik govdeyle gonder.
 * Beklenen: 45, 47 ve 44; saat portu hic cagrilmaz.
 * Kaynak:   Eski iec104.c: SPONT saat ayari degildir; IOA 0 olmalidir; tip boyu denetimi.
 */
void test_clock_sync_reject_order(void)
{
    uint8_t request[sizeof(clock_sync)];

    start(12U, false);

    memcpy(request, clock_sync, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x03U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, clock_sync, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);

    memcpy(request, clock_sync, sizeof(request));
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request) - 1U);
    assert_reply(0U, request, sizeof(request) - 1U, COT_UNKNOWN_TYPE);
    TEST_ASSERT_EQUAL_UINT32(0U, clock_port.call_count);
}

/* C_RP_NA_1: COT=6, CA=1, IOA=0, QRP=1 (genel reset). */
static const uint8_t reset_request[] = {0x69U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 1U};

/* Uygulama kurali: RESET_REQUEST saklanir; yuva bossa bir kez tuketilir, degilse oturum kapaliysa silinir. */
static bool     is_reset_pending;
static uint32_t reset_count;

static void check_pending_reset(void)
{
    if (!is_reset_pending) {
        return;
    }

    if (session.reply_len == 0U)
    {
        is_reset_pending = false;
        reset_count++;
    }
    else if (session.state == IEC104_SESSION_CLOSED)
    {
        is_reset_pending = false;
    }
    else
    {
        /* Onay henuz TX'e kabul edilmedi; istek bekler. */
    }
}

/**
 * @brief Genel reset olumlu ACT_CON ile kabul edilir ve RESET_REQUEST doner.
 * On kosul: Aktarim basladi, TX yazilabilir.
 * Yontem:   IOA=0, QRP=1 ile C_RP_NA_1 gonder.
 * Beklenen: RESET_REQUEST; tek yanit COT=7 ve govde aynen; ACT_TERM yok; yuva bos.
 * Kaynak:   Eski iec104.c iec104_c_rp_na_1_command_handler() QRP=1 yolu.
 */
void test_reset_general_request_is_confirmed(void)
{
    start(12U, false);

    iec104_control_result_t result = receive_asdu(reset_request, sizeof(reset_request));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_RESET_REQUEST, result.status);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, reset_request, sizeof(reset_request), COT_ACT_CON);
    TEST_ASSERT_EQUAL_UINT(0U, session.reply_len);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Reset IOA'si 0 veya yapilandirilmis IOA olmalidir; baska IOA olumsuz ACT_CON alir.
 * On kosul: reset_ioa yapilandirildi.
 * Yontem:   IOA=RESET_IOA, sonra IOA=1 ile gonder.
 * Beklenen: Ilki RESET_REQUEST; ikincisi REPLIED ve olumsuz ACT_CON (47 degil).
 * Kaynak:   Eski iec104.c: ioa_modem_reset kabul edilir, gecersiz IOA icin P/N=1.
 */
void test_reset_accepts_configured_ioa_and_rejects_other_ioa(void)
{
    uint8_t request[sizeof(reset_request)];

    start(12U, false);
    memcpy(request, reset_request, sizeof(request));
    request[6] = (uint8_t)RESET_IOA;
    request[7] = (uint8_t)(RESET_IOA >> 8U);
    TEST_ASSERT_EQUAL(IEC104_CONTROL_RESET_REQUEST, receive_asdu(request, sizeof(request)).status);

    memcpy(request, reset_request, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request)).status);
    assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
}

/**
 * @brief Genel reset disindaki QRP degerleri olumsuz ACT_CON alir.
 * On kosul: Aktarim basladi.
 * Yontem:   QRP 0, 2 ve 3 ile gonder.
 * Beklenen: Her biri REPLIED ve olumsuz ACT_CON; reset istenmez.
 * Kaynak:   Eski iec104.c: QRP=2 arsivi korumak icin desteklenmez, tanimsiz QRP reddedilir.
 */
void test_reset_rejects_unsupported_qrp(void)
{
    static const uint8_t qrp_values[] = {0U, 2U, 3U};
    uint8_t request[sizeof(reset_request)];

    start(12U, false);
    for (size_t i = 0U; i < sizeof(qrp_values); i++)
    {
        memcpy(request, reset_request, sizeof(request));
        request[9] = qrp_values[i];
        transport.frame_count = 0U;
        TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request)).status);
        assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
    }
}

/**
 * @brief Genel adresli reset kabul edilir; yanitta istasyon adresi kullanilir.
 * On kosul: Istasyon CA=1.
 * Yontem:   CA=65535 ile gonder.
 * Beklenen: RESET_REQUEST; olumlu ACT_CON'da CA=1.
 * Kaynak:   Eski iec104.c: 65535, C_IC/C_CS/C_RP icin kabul edilir.
 */
void test_reset_accepts_broadcast_address(void)
{
    uint8_t request[sizeof(reset_request)];

    start(12U, false);
    memcpy(request, reset_request, sizeof(request));
    request[4] = 0xFFU;
    request[5] = 0xFFU;

    TEST_ASSERT_EQUAL(IEC104_CONTROL_RESET_REQUEST, receive_asdu(request, sizeof(request)).status);
    assert_reply(0U, reset_request, sizeof(reset_request), COT_ACT_CON);
}

/**
 * @brief Reset ortak ret sirasini izler ve reddedilen istekte reset istenmez.
 * On kosul: Aktarim basladi.
 * Yontem:   COT=3, 3 baytlik govde ve T biti ile gonder.
 * Beklenen: 45, 44 ve T biti korunmus olumsuz ACT_CON; hicbiri RESET_REQUEST degil.
 * Kaynak:   Eski iec104.c ortak ret sirasi.
 */
void test_reset_reject_order(void)
{
    uint8_t request[sizeof(reset_request)];

    start(12U, false);

    memcpy(request, reset_request, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x03U;
    transport.frame_count = 0U;
    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request)).status);
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, reset_request, sizeof(request));
    transport.frame_count = 0U;
    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request) - 1U).status);
    assert_reply(0U, request, sizeof(request) - 1U, COT_UNKNOWN_TYPE);

    memcpy(request, reset_request, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x86U;
    transport.frame_count = 0U;
    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request)).status);
    assert_reply(0U, request, sizeof(request), 0xC7U);
}

/**
 * @brief Yuvada bekleyen reset onayi sonraki I cercevesinin N(R)'si ile giderse istek komuttan once tuketilir.
 * On kosul: k=1; onaylanmamis olay penceresi dolduruyor, reset onayi yuvada bekliyor.
 * Yontem:   Olayi onaylayan N(R) ile test komutu al; uygulama kurali rx_process donusunde, control_process
 *           cagrisindan once yuvayi denetler.
 * Beklenen: Reset istegi tam bir kez tuketilir; reset onayi test komutunun yanitindan once gider.
 * Kaynak:   Eski iec104.c poll_command_reply(): reboot olayi ACT_CON TX'e kabul edilince bildirilir.
 */
void test_reset_request_is_consumed_before_next_command(void)
{

    start(1U, false);
    is_reset_pending   = false;
    reset_count        = 0U;
    should_ack_replies = false;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));

    iec104_control_result_t result = receive_asdu(reset_request, sizeof(reset_request));
    TEST_ASSERT_EQUAL(IEC104_CONTROL_RESET_REQUEST, result.status);
    is_reset_pending = true;
    check_pending_reset();
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);

    should_ack_replies    = true;
    transport.frame_count = 0U;
    receive_asdu_only(test_command, sizeof(test_command));
    check_pending_reset();
    TEST_ASSERT_EQUAL_UINT32(1U, reset_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, reset_request, sizeof(reset_request), COT_ACT_CON);

    (void)iec104_control_process(&control, &session, &received);
    check_pending_reset();
    TEST_ASSERT_EQUAL_UINT32(1U, reset_count);
    TEST_ASSERT_TRUE(session.reply_len != 0U);
}

/**
 * @brief Reset onayi TX'e kabul edilmeden oturum kapanirsa istek silinir.
 * On kosul: k=1; reset onayi yuvada bekliyor.
 * Yontem:   Saati t1'e ilerlet ve poll cagir; uygulama kurali poll donusunde yuvayi denetler.
 * Beklenen: Oturum CLOSED; reset istegi silinir, reset yapilmaz.
 * Kaynak:   Eski iec104.c: reboot yalniz olumlu onay TX'e kabul edilince istenir.
 */
void test_reset_request_is_dropped_when_session_closes_before_confirmation(void)
{
    start(1U, false);
    is_reset_pending   = false;
    reset_count        = 0U;
    should_ack_replies = false;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));
    TEST_ASSERT_EQUAL(IEC104_CONTROL_RESET_REQUEST, receive_asdu(reset_request, sizeof(reset_request)).status);
    is_reset_pending = true;

    now_ms = T1_MS;
    iec104_session_poll(&session);
    check_pending_reset();

    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_FALSE(is_reset_pending);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Telden gelen Type ID 0, ASDU yok anlamina gelmez; COT=44 ile reddedilir.
 * On kosul: Aktarim basladi.
 * Yontem:   Type ID 0 olan ASDU'yu COT=6 ile gonder.
 * Beklenen: Ayni ASDU COT=44 ve P/N=1 ile doner; oturum acik kalir ve alim sirasi ilerler.
 * Kaynak:   Eski iec104.c: destek listesinde olmayan tip COT=44 alir. NONE tel araliginin disindadir.
 */
void test_type_id_zero_is_rejected_with_unknown_type(void)
{
    const uint8_t request[] = {0x00U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0x10U, 0U, 0U, 0x01U};

    start(12U, false);
    uint16_t receive_sequence = session.receive_sequence;

    iec104_control_result_t result = receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, received.asdu_type);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_TYPE);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)(receive_sequence + 1U), session.receive_sequence);
}

/**
 * @brief CA hatasi govde boyu hatasindan once raporlanir ve yanitta istekteki CA kalir.
 * On kosul: Istasyon CA=1.
 * Yontem:   CA=2 ve 3 baytlik govdeli C_SC_NA_1 gonder.
 * Beklenen: COT=46 ve P/N=1; CA alani 2 olarak doner. IOA portu hic sorulmaz.
 * Kaynak:   Eski iec104.c ret sirasi: CA denetimi govde boyundan once.
 */
void test_common_address_is_checked_before_body_length(void)
{
    const uint8_t request[] = {0x2DU, 1U, 0x06U, 0U, 2U, 0U, FIRST_IOA, 0U, 0U};

    start(12U, false);

    (void)receive_asdu(request, sizeof(request));

    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CA);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.supported_call_count);
}

/**
 * @brief Genel adres tek komutta kabul edilmez.
 * On kosul: Istasyon CA=1.
 * Yontem:   CA=65535 ile execute gonder.
 * Beklenen: COT=46; uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c: 65535 yalniz C_IC/C_CS/C_RP icin kabul edilir.
 */
void test_broadcast_address_is_rejected_for_single_command(void)
{
    uint8_t request[COMMAND_ASDU_LEN];

    start(12U, false);
    make_single_command(request, FIRST_IOA, SCO_EXECUTE_ON);
    request[4] = 0xFFU;
    request[5] = 0xFFU;

    (void)receive_asdu(request, sizeof(request));

    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CA);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Kisa govdeli tek komut COT=44 ile reddedilir.
 * On kosul: CA dogru.
 * Yontem:   3 baytlik govdeli C_SC_NA_1 gonder.
 * Beklenen: Govde aynen geri gonderilir, COT=44 ve P/N=1.
 * Kaynak:   36ca192 karari; eski iec104.c tip boyu denetimi.
 */
void test_short_body_is_rejected_with_unknown_type(void)
{
    const uint8_t request[] = {0x2DU, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, FIRST_IOA, 0U, 0U};

    start(12U, false);

    (void)receive_asdu(request, sizeof(request));

    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_TYPE);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief ACT disindaki COT (DEACT dahil) COT=45 ile reddedilir.
 * On kosul: CA ve govde dogru.
 * Yontem:   COT=8 ile execute gonder.
 * Beklenen: COT=45 ve P/N=1; uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c COT denetimi; DEACT ertelenmis ozellik.
 */
void test_deactivation_is_rejected_with_unknown_cause(void)
{
    uint8_t request[COMMAND_ASDU_LEN];

    start(12U, false);
    make_single_command(request, FIRST_IOA, SCO_EXECUTE_ON);
    request[IEC104_ASDU_COT_OFFSET] = 0x08U;

    (void)receive_asdu(request, sizeof(request));

    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.supported_call_count);
}

/**
 * @brief T veya P/N biti olan komut olumsuz ACT_CON alir; T biti yanitta korunur.
 * On kosul: CA, govde ve COT dogru.
 * Yontem:   COT baytini 0x86 (T+ACT), sonra 0x46 (P/N+ACT) yaparak execute gonder.
 * Beklenen: Yanit COT baytlari 0xC7 ve 0x47; IOA portu sorulmaz, uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c T/PN denetimi; iec104_send_negative_ack() istegi kopyalar.
 */
void test_test_and_negative_bits_are_rejected_with_negative_con(void)
{
    uint8_t request[COMMAND_ASDU_LEN];

    start(12U, false);
    make_single_command(request, FIRST_IOA, SCO_EXECUTE_ON);
    request[IEC104_ASDU_COT_OFFSET] = 0x86U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), 0xC7U);

    request[IEC104_ASDU_COT_OFFSET] = 0x46U;
    transport.frame_count = 0U;
    (void)receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.supported_call_count);
}

/**
 * @brief Darbe nitelikleri ve ayrilmis bit reddedilir; QU=3 kabul edilir.
 * On kosul: SBO kapali.
 * Yontem:   QU=1, ayrilmis bit 1 ve QU=3 ile execute gonder.
 * Beklenen: Ilk ikisi olumsuz ACT_CON alir; QU=3 uygulanir.
 * Kaynak:   Eski iec104.c: yalniz QOC_NO_PULSE_DEF ve QOC_PERSISTENT_OUTPUT.
 */
void test_unsupported_qualifier_and_reserved_bit_are_rejected(void)
{
    start(12U, false);

    (void)receive_single_command(FIRST_IOA, 0x05U);
    assert_command_reply(0U, FIRST_IOA, 0x05U, COT_NEGATIVE_CON);

    (void)receive_single_command(FIRST_IOA, 0x03U);
    assert_command_reply(0U, FIRST_IOA, 0x03U, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);

    iec104_control_result_t result = receive_single_command(FIRST_IOA, 0x0DU);

    TEST_ASSERT_TRUE(result.is_command_executed);
    assert_command_reply(1U, FIRST_IOA, 0x0DU, COT_ACT_TERM);
}

/* C_IC_NA_1 istegi: COT=6, verilen OA, CA ve QOI; IOA=0. */
static void make_interrogation(uint8_t *asdu, uint8_t qoi, uint8_t originator_address, uint16_t common_address)
{
    const uint8_t request[INTERROGATION_LEN] = {
        0x64U, 1U, 0x06U, originator_address, (uint8_t)common_address, (uint8_t)(common_address >> 8U),
        0U, 0U, 0U, qoi
    };

    memcpy(asdu, request, sizeof(request));
}

/* Gonderilen sorgu ACT_CON/ACT_TERM cercevesi: C_IC_NA_1, verilen COT bayti, OA, CA=1, IOA=0 ve QOI. */
static void assert_interrogation_frame(size_t index, uint8_t cot, uint8_t qoi, uint8_t originator_address)
{
    uint8_t expected[INTERROGATION_LEN];

    make_interrogation(expected, qoi, originator_address, STATION_ADDRESS);
    expected[IEC104_ASDU_COT_OFFSET] = cot;
    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected) + IEC104_APCI_LEN, transport.frame_lens[index]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, &transport.frames[index][IEC104_APCI_LEN], sizeof(expected));
}

/* Gonderilen veri ASDU'su: M_SP_NA_1, COT=QOI, OA, CA=1 ve IOA=DATA_FIRST_IOA+data_index. */
static void assert_data_frame(size_t index, uint16_t data_index, uint8_t qoi, uint8_t originator_address)
{
    const uint8_t *asdu = &transport.frames[index][IEC104_APCI_LEN];

    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT8(IEC104_ASDU_TYPE_M_SP_NA_1, asdu[0]);
    TEST_ASSERT_EQUAL_UINT8(qoi, asdu[IEC104_ASDU_COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(originator_address, asdu[3]);
    TEST_ASSERT_EQUAL_UINT8(STATION_ADDRESS, asdu[4]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)(DATA_FIRST_IOA + data_index), asdu[6]);
}

/* SCADA, RTU'nun gonderdigi butun I cercevelerini S cercevesiyle onaylar. */
static void receive_s_ack(void)
{
    const uint8_t s_frame[] = {
        IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, 0x01U, 0U,
        (uint8_t)(session.send_sequence << 1U), (uint8_t)(session.send_sequence >> 7U)
    };

    (void)iec104_rx_process(&rx, &session, s_frame, sizeof(s_frame));
}

/**
 * @brief Sorgu ACT_CON, veri ve ACT_TERM sirasiyla yurutulur; genel adreste istasyon CA'si kullanilir.
 * On kosul: Aktarim basladi, veri portu uc ASDU uretir.
 * Yontem:   CA=65535, OA=7, QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: INTERROGATION_STARTED; ACT_CON, uc veri (COT=20, OA=7, CA=1) ve ACT_TERM; sorgu biter.
 * Kaynak:   Eski iec104.c poll_interrogation() CONFIRM, DATA, TERMINATE asamalari.
 */
void test_interrogation_runs_confirm_data_terminate_in_order(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count = 3U;
    make_interrogation(request, 20U, 7U, 0xFFFFU);

    iec104_control_result_t result = receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_INTERROGATION_STARTED, result.status);
    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 20U, 7U);
    assert_data_frame(1U, 0U, 20U, 7U);
    assert_data_frame(2U, 1U, 20U, 7U);
    assert_data_frame(3U, 2U, 20U, 7U);
    assert_interrogation_frame(4U, COT_ACT_TERM, 20U, 7U);
    TEST_ASSERT_EQUAL_UINT8(20U, data_port.request.qoi);
    TEST_ASSERT_EQUAL_UINT8(20U, data_port.request.response_header.cause);
    TEST_ASSERT_EQUAL_UINT16(STATION_ADDRESS, data_port.request.response_header.common_address);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
}

/**
 * @brief TX veya k penceresi doluyken sorgu ayni adimda bekler ve index atlamaz.
 * On kosul: k=2, veri portu uc ASDU uretir.
 * Yontem:   TX kapaliyken sorgu al; TX'i ac ve poll cagir; her pencere dolusunda S onayi verip poll cagir.
 * Beklenen: ACT_CON TX acilinca gider; veri 0, 1, 2 sirasiyla ve atlamadan gider; ACT_TERM en son gider.
 * Kaynak:   Eski iec104.c: reddedilen adim sonraki poll'da ayni yerden denenir.
 */
void test_interrogation_waits_on_tx_and_window_without_skipping(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(2U, false);
    data_port.count       = 3U;
    transport.is_writable = false;
    make_interrogation(request, 21U, 0U, STATION_ADDRESS);
    TEST_ASSERT_EQUAL(IEC104_CONTROL_INTERROGATION_STARTED, receive_asdu(request, sizeof(request)).status);
    TEST_ASSERT_EQUAL(IEC104_INTERROGATION_CONFIRM, control.interrogation.stage);

    transport.is_writable = true;
    iec104_control_poll(&control, &session);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 21U, 0U);
    assert_data_frame(1U, 0U, 21U, 0U);

    receive_s_ack();
    iec104_control_poll(&control, &session);
    receive_s_ack();
    iec104_control_poll(&control, &session);

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_data_frame(2U, 1U, 21U, 0U);
    assert_data_frame(3U, 2U, 21U, 0U);
    assert_interrogation_frame(4U, COT_ACT_TERM, 21U, 0U);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));

    /* Pencere doluyken reddedilen asdu_index=1 ayni QOI ile tekrar istenir; sira atlanmaz. Her istegin
     * (qoi, asdu_index) cifti ayri denetlenir. */
    TEST_ASSERT_GREATER_OR_EQUAL_UINT(3U, data_port.asked_count);
    for (size_t call = 0U; call < 3U; call++) {
        TEST_ASSERT_EQUAL_UINT8(21U, data_port.asked_qois[call]);
    }

    TEST_ASSERT_EQUAL_UINT(0U, data_port.asked_indexes[0]);
    TEST_ASSERT_EQUAL_UINT(1U, data_port.asked_indexes[1]);
    TEST_ASSERT_EQUAL_UINT(1U, data_port.asked_indexes[2]);
}

/**
 * @brief Ilk sorgunun ACT_CON'u beklerken gelen ikinci sorgu olumsuz ACT_CON alir ve baglanti kapanmaz.
 * On kosul: TX kapali; ilk sorgu (QOI=20, OA=7) CONFIRM asamasinda.
 * Yontem:   QOI=21, OA=9 ile ikinci sorgu al; TX'i ac, once oturum, sonra kontrol poll'unu cagir.
 * Beklenen: Ikinci sorgu REPLIED; once onun olumsuz ACT_CON'u, sonra ilk sorgunun olumlu ACT_CON'u gider;
 *           ilk sorgunun QOI ve OA'si degismez, oturum acik kalir.
 * Kaynak:   Eski iec104.c iec104_interrogation_handler(): IDLE disinda olumsuz ACT_CON.
 */
void test_second_interrogation_is_rejected_while_first_waits(void)
{
    uint8_t first[INTERROGATION_LEN];
    uint8_t second[INTERROGATION_LEN];

    start(12U, false);
    transport.is_writable = false;
    make_interrogation(first, 20U, 7U, STATION_ADDRESS);
    make_interrogation(second, 21U, 9U, STATION_ADDRESS);
    (void)receive_asdu(first, sizeof(first));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(second, sizeof(second)).status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT8(20U, control.interrogation.qoi);
    TEST_ASSERT_EQUAL_UINT8(7U, control.interrogation.originator_address);

    transport.is_writable = true;
    iec104_session_poll(&session);
    iec104_control_poll(&control, &session);

    assert_reply(0U, second, sizeof(second), COT_NEGATIVE_CON);
    assert_interrogation_frame(1U, COT_ACT_CON, 20U, 7U);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
}

/**
 * @brief Veri portu hata verirse olumsuz ACT_TERM, TX kabul edene kadar P/N=1 ile denenir.
 * On kosul: Veri portu index=1'de ERROR doner ve ilk ACT_TERM denemesinde TX'i kapatir.
 * Yontem:   Sorgu al; TX'i ac ve poll cagir.
 * Beklenen: ACT_CON ve veri 0 gider; ilk ACT_TERM reddedilir; ikinci denemede P/N=1 (COT 0x4A) gider;
 *           olumlu ACT_TERM hic gitmez ve port tekrar cagrilmaz.
 * Kaynak:   Eski iec104.c iec104_send_general_interrogation_term(qoi, is_negative).
 */
void test_interrogation_data_error_sends_negative_term_until_accepted(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count                    = 3U;
    data_port.error_index              = 1U;
    data_port.should_block_tx_on_error = true;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    (void)receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL(IEC104_INTERROGATION_TERMINATE, control.interrogation.stage);
    uint32_t port_calls = data_port.call_count;

    transport.is_writable = true;
    iec104_control_poll(&control, &session);

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_interrogation_frame(2U, 0x4AU, 20U, 0U);
    TEST_ASSERT_EQUAL_UINT32(port_calls, data_port.call_count);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
}

/**
 * @brief Son index'teki veri gonderilince sayac sifira donmez; sorgu olumsuz ACT_TERM ile biter.
 * On kosul: k=2; sorgu DATA asamasinda, index=SIZE_MAX; veri portu her index icin veri uretir.
 * Yontem:   poll cagir.
 * Beklenen: SIZE_MAX numarali veri gider, ardindan P/N=1 ACT_TERM (COT 0x4A) gider; port index 0 ile
 *           yeniden cagrilmaz ve sorgu biter.
 * Kaynak:   iec104_port.h index sozlesmesi; sayac sarmasi ayni veriyi yeniden gonderirdi.
 */
void test_interrogation_index_limit_ends_with_negative_term(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(2U, false);
    data_port.is_endless  = true;
    data_port.error_index = SIZE_MAX - 1U;   /* NO_DATA_ERROR SIZE_MAX'a esittir; son index veri uretmelidir. */
    transport.is_writable = false;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    (void)receive_asdu(request, sizeof(request));
    transport.is_writable = true;
    iec104_control_poll(&control, &session);
    receive_s_ack();
    TEST_ASSERT_EQUAL(IEC104_INTERROGATION_DATA, control.interrogation.stage);

    control.interrogation.index = SIZE_MAX;
    transport.frame_count       = 0U;
    data_port.call_count        = 0U;
    iec104_control_poll(&control, &session);

    TEST_ASSERT_EQUAL_UINT32(1U, data_port.call_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(IEC104_ASDU_TYPE_M_SP_NA_1, transport.frames[0][IEC104_APCI_LEN]);
    assert_interrogation_frame(1U, 0x4AU, 20U, 0U);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
}

/**
 * @brief Standart aralik disindaki veya uygulamanin desteklemedigi QOI olumsuz ACT_CON alir.
 * On kosul: Uygulama portu yalniz QOI 20..24'u destekler.
 * Yontem:   QOI=19 (standart sorgu araligi disi), QOI=25 (grup 5, desteklenmiyor) ve QOI=37 ile gonder.
 * Beklenen: Hepsi REPLIED ve olumsuz ACT_CON; destek portu yalniz QOI=25 icin sorulur; veri portu cagrilmaz.
 * Kaynak:   IEC 60870-5-101 QOI: 20 istasyon, 21..36 grup 1..16; grup destegi uygulamaya aittir.
 */
void test_interrogation_with_unsupported_qoi_is_rejected(void)
{
    static const uint8_t qoi_values[] = {19U, 25U, 37U};
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    for (size_t i = 0U; i < sizeof(qoi_values); i++)
    {
        make_interrogation(request, qoi_values[i], 0U, STATION_ADDRESS);
        transport.frame_count = 0U;
        TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, receive_asdu(request, sizeof(request)).status);
        assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
    }

    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
    TEST_ASSERT_EQUAL_UINT32(1U, data_port.supported_call_count);
    TEST_ASSERT_EQUAL_UINT8(25U, data_port.last_asked_qoi);
    TEST_ASSERT_EQUAL_UINT32(0U, data_port.call_count);
}

/**
 * @brief STOPDT sirasinda sorgu duraklar, veri portu cagrilmaz; STARTDT sonrasinda kaldigi yerden surer.
 * On kosul: k=2; ACT_CON ve veri 0 gitti, pencere dolu.
 * Yontem:   STOPDT_ACT al, S onayi ver, poll cagir; STARTDT_ACT al, poll ve onaylarla sorguyu bitir.
 * Beklenen: Durmusken port cagrilmaz ve index 1'de kalir; sonra veri 1, 2 ve ACT_TERM gider.
 * Kaynak:   Eski iec104.c: STOPDT_ACT yalniz role secimlerini temizler, sorguya dokunmaz.
 */
void test_interrogation_pauses_during_stopdt_and_resumes(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(2U, false);
    data_port.count = 3U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    (void)receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    received = iec104_rx_process(&rx, &session, stopdt_act, sizeof(stopdt_act));
    (void)iec104_control_process(&control, &session, &received);
    receive_s_ack();
    TEST_ASSERT_EQUAL(IEC104_SESSION_STOPPED, session.state);
    uint32_t port_calls = data_port.call_count;
    iec104_control_poll(&control, &session);
    TEST_ASSERT_EQUAL_UINT32(port_calls, data_port.call_count);
    TEST_ASSERT_EQUAL(IEC104_INTERROGATION_DATA, control.interrogation.stage);
    TEST_ASSERT_EQUAL_UINT16(1U, control.interrogation.index);

    (void)iec104_rx_process(&rx, &session, startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    transport.frame_count = 0U;
    iec104_control_poll(&control, &session);
    receive_s_ack();
    iec104_control_poll(&control, &session);

    assert_data_frame(0U, 1U, 20U, 0U);
    assert_data_frame(1U, 2U, 20U, 0U);
    assert_interrogation_frame(2U, COT_ACT_TERM, 20U, 0U);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
}

/**
 * @brief SBO ayari sorguyu iptal etmez; yeni baglanti sifirlamasi ve kapali oturum sorguyu temizler.
 * On kosul: TX kapali; sorgu CONFIRM asamasinda.
 * Yontem:   set_sbo cagir; sonra iec104_control_reset cagir; ayrica kapali oturumla poll cagir.
 * Beklenen: set_sbo sonrasi sorgu surer; reset ve kapali oturum sorguyu temizler, veri portu cagrilmaz.
 * Kaynak:   iec104_control_reset() ve iec104_control_poll() sozlesmesi.
 */
void test_interrogation_survives_sbo_change_and_is_cleared_on_reset_or_close(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    transport.is_writable = false;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    (void)receive_asdu(request, sizeof(request));

    TEST_ASSERT_TRUE(iec104_control_set_sbo(&control, true, SELECT_TIMEOUT_MS));
    TEST_ASSERT_TRUE(iec104_control_is_interrogation_active(&control));
    iec104_control_reset(&control);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));

    (void)receive_asdu(request, sizeof(request));
    TEST_ASSERT_TRUE(iec104_control_is_interrogation_active(&control));
    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    transport.is_writable = true;
    iec104_control_poll(&control, &session);
    TEST_ASSERT_FALSE(iec104_control_is_interrogation_active(&control));
    TEST_ASSERT_EQUAL_UINT32(0U, data_port.call_count);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief IOA'si sifir olmayan sorgu COT=47 ile reddedilir.
 * On kosul: CA dogru.
 * Yontem:   IOA=5 ile C_IC_NA_1 gonder.
 * Beklenen: COT=47 ve P/N=1; sorgu baslamaz.
 * Kaynak:   Eski iec104.c: C_IC_NA_1 IOA sifir olmalidir.
 */
void test_interrogation_with_nonzero_ioa_is_rejected(void)
{
    const uint8_t request[] = {0x64U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 5U, 0U, 0U, 20U};

    start(12U, false);

    iec104_control_result_t result = receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);
}

/**
 * @brief Oturum REPLY_OVERLOAD ile kapanirsa tek komut portu cagrilmaz.
 * On kosul: SBO kapali, k=1; olay penceresi dolu, SCADA RTU cercevelerini onaylamiyor.
 * Yontem:   Ilk execute (yaniti yuvada bekler), ardindan ikinci execute gonder.
 * Beklenen: Ikinci komutta oturum REPLY_OVERLOAD ile kapanir, sonuc IGNORED, uygulama yalniz ilk komutta cagrildi.
 * Kaynak:   iec104_rx.h REPLY_OVERLOAD sozlesmesi; eski iec104.c dolu yuva yolu.
 */
void test_reply_overload_does_not_execute_command(void)
{
    start(1U, false);
    should_ack_replies = false;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));

    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);

    result = receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, result.status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_OVERLOAD, session.close_reason);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
}

/**
 * @brief Oturum alim ile kontrol arasinda kapandiysa komut islenmez.
 * On kosul: SBO kapali; gecerli execute alindi.
 * Yontem:   Alimdan sonra oturumu kapat (TCP koptu), sonra kontrolu cagir.
 * Beklenen: IGNORED, is_command_executed=false; komut portu cagrilmaz, yanit gonderilmez.
 * Kaynak:   iec104_control.h sonuc sozlesmesi: REPLY_FAILED yalniz denenen yanit icindir.
 */
void test_closed_session_between_receive_and_control_ignores_command(void)
{
    uint8_t asdu[COMMAND_ASDU_LEN];

    start(12U, false);
    make_single_command(asdu, FIRST_IOA, SCO_EXECUTE_ON);
    receive_asdu_only(asdu, sizeof(asdu));
    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    transport.frame_count = 0U;

    iec104_control_result_t result = iec104_control_process(&control, &session, &received);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, result.status);
    TEST_ASSERT_FALSE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief t1 tur icinde dolarsa komut yaniti tamamlanir, oturum sonraki turda kapanir.
 * On kosul: SBO kapali; onaylanmamis olayin t1 suresi komut alindiktan sonra doluyor.
 * Yontem:   Komutu alim akisindan gecir, saati t1'e ilerlet, kontrolu cagir, sonra poll cagir.
 * Beklenen: REPLIED, uygulama bir kez cagrildi, ACT_CON ve ACT_TERM gitti; poll'da CLOSED / ACK_TIMEOUT.
 * Kaynak:   Tur kurali: t1 karari yalniz tur girislerinde (alim ve poll) verilir.
 */
void test_t1_expiring_within_turn_lets_reply_complete(void)
{
    uint8_t asdu[COMMAND_ASDU_LEN];

    start(12U, false);
    should_ack_replies = false;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));
    make_single_command(asdu, FIRST_IOA, SCO_EXECUTE_ON);
    receive_asdu_only(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_SC_NA_1, received.asdu_type);

    now_ms                  = T1_MS;
    transport.frame_count   = 0U;
    iec104_control_result_t result = iec104_control_process(&control, &session, &received);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_REPLIED, result.status);
    TEST_ASSERT_TRUE(result.is_command_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
}

/**
 * @brief Gecersiz ayarlar reddedilir ve basarisiz init komut islemez.
 * On kosul: Yok.
 * Yontem:   CA 0 ve 65535, SBO acik sure 0 ve IOA sinirini asan reset_ioa dene;
 *           ardindan basarisiz init sonrasi komut gonder.
 * Beklenen: Hepsi false; SBO kapaliyken sure 0 kabul edilir; basarisiz init sonrasi sonuc IGNORED, yanit yok.
 * Kaynak:   json_config.c validate_common_address(); WEB kilavuzu SBO sure siniri.
 */
void test_init_rejects_invalid_config(void)
{
    iec104_control_config_t config = {
        .station_address = STATION_ADDRESS, .is_sbo_active = false, .select_timeout_ms = 0U
    };

    TEST_ASSERT_TRUE(iec104_control_init(&control, &config));

    config.station_address = 0U;
    TEST_ASSERT_FALSE(iec104_control_init(&control, &config));
    config.station_address = 0xFFFFU;
    TEST_ASSERT_FALSE(iec104_control_init(&control, &config));
    config.station_address = STATION_ADDRESS;

    config.is_sbo_active = true;
    TEST_ASSERT_FALSE(iec104_control_init(&control, &config));
    config.is_sbo_active = false;

    config.reset_ioa = IEC104_IOA_MAX + 1U;
    TEST_ASSERT_FALSE(iec104_control_init(&control, &config));
    config.reset_ioa = IEC104_IOA_MAX;
    TEST_ASSERT_TRUE(iec104_control_init(&control, &config));
    config.reset_ioa = 0U;

    TEST_ASSERT_FALSE(iec104_control_init(&control, NULL));
    TEST_ASSERT_FALSE(iec104_control_init(NULL, &config));

    start(12U, false);
    TEST_ASSERT_FALSE(iec104_control_init(&control, NULL));
    iec104_control_result_t result = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief NULL argumanlar islenmez.
 * On kosul: Kontrol init edildi.
 * Yontem:   Her argumani sirayla NULL ver.
 * Beklenen: IGNORED; reset NULL ile guvenle doner.
 * Kaynak:   iec104_control_process() arguman denetimi.
 */
void test_null_arguments_are_ignored(void)
{
    start(12U, false);

    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, iec104_control_process(NULL, &session, &received).status);
    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, iec104_control_process(&control, NULL, &received).status);
    TEST_ASSERT_EQUAL(IEC104_CONTROL_IGNORED, iec104_control_process(&control, &session, NULL).status);
    iec104_control_reset(NULL);
}

/*** end of file ***/
