/*
 * test_gsm_listener_read_error.c
 *
 *  Created on: Dec 12, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Listener surecinin #SRECV hata, zaman asimi ve kapanis yanitlarindaki
 * davranisini gercek gsm_listener_process.c ile dogrular. Yalniz AT motoru
 * siniri (gsm_engine) sahte modemle taklit edilir. Sureler host testinin
 * sanal saatine aittir; fiziksel modem zamanlamasini kanitlamaz.
 */

#include "unity.h"
#include "mock_gsm_engine.h"
#include "mock_gsm_socket.h"
#include "mock_bsp.h"
#include "mock_modem_config.h"
#include "mock_iec104_process.h"
#include "mock_web_server.h"
#include "mock_led_driver.h"
#include "gsm_timer.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#include "../../Application/gsm/gsm_listener_process.c"
#pragma GCC diagnostic pop

/* Cihaz logunda AT komutlari arasi yaklasik 100 ms; her komut iki surec cagrisi surer. */
#define CALL_STEP_MS           50U
#define CALLS_PER_SECOND       (1000U / CALL_STEP_MS)
#define MAX_RECORDED_QUERIES   64U
#define MAX_SCRIPT_LEN         4U
#define START_TICK_MS          100000U
#define FAR_TIMER_MS           (60U * 1000U)
#define SS_TIMER_REARM_MS      (15U * 1000U)

typedef enum
{
    AT_SS,
    AT_SRECV,
    AT_SSENDEXT,
    AT_PAYLOAD,
    AT_SI,
    AT_SH,
    AT_OTHER
} at_kind_t;

typedef struct
{
    uint8_t             query;
    at_kind_t           kind;
    gsm_listener_id_t   id;
    uint8_t             socket;
} query_map_t;

/* Sahte modem: her sorgu turune verilecek yaniti tutar. */
typedef struct
{
    uint8_t     ss_state;
    uint32_t    srecv_script[MAX_SCRIPT_LEN];
    size_t      srecv_script_len;
    size_t      srecv_index;
    uint32_t    buffin_len;
} fake_modem_t;

static const query_map_t query_map[] =
{
    {ATQUERY_GET_IEC104_LISTENER_SOCKET_STATUS,     AT_SS,       GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_GET_IEC104_LISTENER_SOCKET_DATA,       AT_SRECV,    GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_SET_IEC104_LISTENER_SOCKET_DATA_MODE,  AT_SSENDEXT, GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_SEND_DATA_TO_IEC104_LISTENER_SOCKET,   AT_PAYLOAD,  GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_GET_IEC104_LISTENER_SOCKET_INFO,       AT_SI,       GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_CLOSE_IEC104_LISTENER_SOCKET,          AT_SH,       GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET},
    {ATQUERY_GET_LISTENER_SOCKET_STATUS,            AT_SS,       GSM_LISTENER_WEB,    LISTENER_SOCKET},
    {ATQUERY_GET_LISTENER_SOCKET_DATA,              AT_SRECV,    GSM_LISTENER_WEB,    LISTENER_SOCKET},
    {ATQUERY_SET_LISTENER_SOCKET_DATA_MODE,         AT_SSENDEXT, GSM_LISTENER_WEB,    LISTENER_SOCKET},
    {ATQUERY_SEND_DATA_TO_LISTENER_SOCKET,          AT_PAYLOAD,  GSM_LISTENER_WEB,    LISTENER_SOCKET},
    {ATQUERY_GET_LISTENER_SOCKET_INFO,              AT_SI,       GSM_LISTENER_WEB,    LISTENER_SOCKET},
    {ATQUERY_CLOSE_LISTENER_SOCKET,                 AT_SH,       GSM_LISTENER_WEB,    LISTENER_SOCKET},
};

gsm_t gsm;

static fake_modem_t modem;
static uint32_t     now_ms;
static uint8_t      last_query;
static at_kind_t    recorded[MAX_RECORDED_QUERIES];
static size_t       recorded_count;
static uint32_t     kind_count[AT_OTHER + 1];
static uint32_t     srecv_ok_count;
static uint32_t     reset_count;
static uint8_t      raw_state[SOCKET_MAX];
static uint8_t      socket_state[SOCKET_MAX];
static uint8_t      rx_available[GSM_LISTENER_COUNT];
static uint8_t      no_carrier[GSM_LISTENER_COUNT];
static uint8_t      new_conn_req[GSM_LISTENER_COUNT];
static uint8_t      close_request[GSM_LISTENER_COUNT];
static uint32_t     tx_state;
static uint32_t     tx_direction;

uint16_t iec104_station_get_t3_timeout(void)
{
    return 60U;
}

static const query_map_t *find_query(uint8_t query)
{
    for (size_t i = 0U; i < (sizeof(query_map) / sizeof(query_map[0])); i++)
    {
        if (query_map[i].query == query) {
            return &query_map[i];
        }
    }

    return NULL;
}

static void record_query(uint8_t query)
{
    const query_map_t *entry = find_query(query);
    const at_kind_t    kind  = (entry != NULL) ? entry->kind : AT_OTHER;

    last_query = query;
    kind_count[kind]++;
    if (recorded_count < MAX_RECORDED_QUERIES)
    {
        recorded[recorded_count] = kind;
        recorded_count++;
    }
}

/* Uretimdeki gsm_set_raw_socket_state yan etkileri (gsm_engine.c:294-332):
 * durum '3'e degisirse rx_available kurulur, '0' disinda soket zamanlayicisi yeniden kurulur. */
static void apply_ss_response(const query_map_t *entry)
{
    if ((modem.ss_state != raw_state[entry->socket]) && (modem.ss_state == '3')) {
        rx_available[entry->id] = 1U;
    }

    raw_state[entry->socket] = modem.ss_state;
    if (modem.ss_state != '0')
    {
        const uint32_t rearm_ms = (entry->id == GSM_LISTENER_WEB) ? (17U * 1000U) : SS_TIMER_REARM_MS;
        gsm_timer_set(&gsm.listener[entry->id].socket_timer, rearm_ms);
    }
}

static uint32_t next_srecv_result(void)
{
    const size_t   index  = (modem.srecv_index < modem.srecv_script_len) ? modem.srecv_index
                                                                         : (modem.srecv_script_len - 1U);
    const uint32_t result = modem.srecv_script[index];

    modem.srecv_index++;
    if (result == GSM_RESPONSE_OK)
    {
        /* Okunan veri modem tamponundan cikar; soket '2' (bagli, veri yok) olur. */
        srecv_ok_count++;
        modem.buffin_len = 0U;
        modem.ss_state   = '2';
    }

    return result;
}

static uint32_t fake_get_query_res(int cmock_num_calls)
{
    (void)cmock_num_calls;
    const query_map_t *entry  = find_query(last_query);
    uint32_t           result = GSM_RESPONSE_OK;

    if (entry == NULL) {
        return result;
    }

    switch (entry->kind)
    {
        case AT_SS:
            apply_ss_response(entry);
        break;

        case AT_SRECV:
            result = next_srecv_result();
        break;

        case AT_SI:
            /* Uretim: #SI buffIn > 0 ise rx_available kurulur (gsm_engine.c:2003 ve 2046). */
            if (modem.buffin_len > 0U) {
                rx_available[entry->id] = 1U;
            }
        break;

        default:
            /* SSENDEXT istemi, payload ve #SH icin OK yeterlidir. */
        break;
    }

    return result;
}

static uint32_t fake_send_query(uint8_t query, int cmock_num_calls)
{
    (void)cmock_num_calls;
    record_query(query);
    return 1U;
}

static uint32_t fake_socket_send(uint8_t query, int cmock_num_calls)
{
    (void)cmock_num_calls;
    record_query(query);
    return 1U;
}

static uint32_t fake_get_tick(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return now_ms;
}

static uint8_t fake_get_no_carrier(gsm_listener_id_t id, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return no_carrier[id];
}

static void fake_set_no_carrier(gsm_listener_id_t id, uint8_t value, int cmock_num_calls)
{
    (void)cmock_num_calls;
    no_carrier[id] = value;
}

static uint8_t fake_get_rx_available(gsm_listener_id_t id, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return rx_available[id];
}

static void fake_set_rx_available(gsm_listener_id_t id, uint8_t value, int cmock_num_calls)
{
    (void)cmock_num_calls;
    rx_available[id] = value;
}

static uint8_t fake_get_new_conn_req(gsm_listener_id_t id, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return new_conn_req[id];
}

static void fake_set_new_conn_req(gsm_listener_id_t id, uint8_t value, int cmock_num_calls)
{
    (void)cmock_num_calls;
    new_conn_req[id] = value;
}

static uint8_t fake_is_close_requested(gsm_listener_id_t id, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return close_request[id];
}

static void fake_clear_close_request(gsm_listener_id_t id, int cmock_num_calls)
{
    (void)cmock_num_calls;
    close_request[id] = 0U;
}

static uint8_t fake_get_raw_socket_state(uint8_t socket, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return raw_state[socket];
}

static uint8_t fake_get_socket_state(uint8_t socket, int cmock_num_calls)
{
    (void)cmock_num_calls;
    return socket_state[socket];
}

static void fake_set_socket_state(uint8_t socket, uint8_t state, int cmock_num_calls)
{
    (void)cmock_num_calls;
    socket_state[socket] = state;
}

static uint32_t fake_get_tx_state(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return tx_state;
}

static void fake_set_tx_state(uint8_t state, int cmock_num_calls)
{
    (void)cmock_num_calls;
    tx_state = state;
}

static uint32_t fake_get_tx_direction(int cmock_num_calls)
{
    (void)cmock_num_calls;
    return tx_direction;
}

static void fake_reset_process_old(int cmock_num_calls)
{
    (void)cmock_num_calls;
    reset_count++;
}

void setUp(void)
{
    memset(&gsm, 0, sizeof(gsm));
    memset(&modem, 0, sizeof(modem));
    memset(recorded, 0, sizeof(recorded));
    memset(kind_count, 0, sizeof(kind_count));
    memset(raw_state, 0, sizeof(raw_state));
    memset(socket_state, 0, sizeof(socket_state));
    memset(rx_available, 0, sizeof(rx_available));
    memset(no_carrier, 0, sizeof(no_carrier));
    memset(new_conn_req, 0, sizeof(new_conn_req));
    memset(close_request, 0, sizeof(close_request));
    now_ms         = START_TICK_MS;
    last_query     = 0U;
    recorded_count = 0U;
    srecv_ok_count = 0U;
    reset_count    = 0U;
    tx_state       = GSM_TX_READY;
    tx_direction   = GSM_TX_DIR_IDLE;

    gsm_get_tick_Stub(fake_get_tick);
    gsm_get_main_state_IgnoreAndReturn(GSM_NORMAL_MODE);
    gsm_listener_get_no_carrier_Stub(fake_get_no_carrier);
    gsm_listener_set_no_carrier_Stub(fake_set_no_carrier);
    gsm_listener_get_rx_available_Stub(fake_get_rx_available);
    gsm_listener_set_rx_available_Stub(fake_set_rx_available);
    gsm_listener_get_new_conn_req_Stub(fake_get_new_conn_req);
    gsm_listener_set_new_conn_req_Stub(fake_set_new_conn_req);
    gsm_listener_is_close_socket_requested_Stub(fake_is_close_requested);
    gsm_listener_request_close_socket_clear_Stub(fake_clear_close_request);
    gsm_get_raw_socket_state_Stub(fake_get_raw_socket_state);
    gsm_get_socket_state_Stub(fake_get_socket_state);
    gsm_set_socket_state_Stub(fake_set_socket_state);
    gsm_get_tx_state_Stub(fake_get_tx_state);
    gsm_set_tx_state_Stub(fake_set_tx_state);
    gsm_get_tx_direction_Stub(fake_get_tx_direction);
    gsm_engine_send_query_Stub(fake_send_query);
    gsm_engine_socket_send_Stub(fake_socket_send);
    gsm_engine_get_query_res_Stub(fake_get_query_res);
    gsm_reset_process_old_Stub(fake_reset_process_old);
    gsm_is_busy_IgnoreAndReturn(false);
    gsm_set_busy_Ignore();
    gsm_set_free_Ignore();
    gsm_set_delay_Ignore();
    gsm_set_tx_error_Ignore();
    gsm_socket_record_disconnect_Ignore();
    gsm_socket_record_attempt_Ignore();
    gsm_reset_iec104_session_info_Ignore();
    gsm_reset_web_session_info_Ignore();
    iec104_process_socket_closed_cb_Ignore();
    iec104_process_apply_pending_config_Ignore();
    webserver_on_connection_closed_Ignore();
    led_driver_set_iec104_mode_Ignore();
    led_driver_set_web_mode_Ignore();
}

void tearDown(void)
{
}

static void set_srecv_script(const uint32_t *results, size_t result_count)
{
    TEST_ASSERT_TRUE((result_count > 0U) && (result_count <= MAX_SCRIPT_LEN));
    memcpy(modem.srecv_script, results, result_count * sizeof(results[0]));
    modem.srecv_script_len = result_count;
    modem.srecv_index      = 0U;
}

/* Bagli oturum; modem kalici olarak veri bekliyor ('3') diyor, okuma hep ERROR. */
static gsm_listener_ctx_t *prepare_stale_socket(gsm_listener_id_t id, uint8_t socket, uint8_t start_state)
{
    static const uint32_t always_error[] = {GSM_ERROR};
    gsm_listener_ctx_t   *ctx            = &gsm.listener[id];

    set_srecv_script(always_error, 1U);
    modem.ss_state       = '3';
    raw_state[socket]    = '3';
    socket_state[socket] = SOCKET_CONNECTED;
    ctx->state           = start_state;
    ctx->phase           = GSM_INIT_PHASE_SEND;
    gsm_timer_set(&ctx->socket_timer, SS_TIMER_REARM_MS);
    gsm_timer_set(&ctx->data_check_timer, GSM_LS_DATA_CHECK_TIMER_MS);

    return ctx;
}

static void run_iec104_calls(uint32_t call_count)
{
    for (uint32_t call = 0U; call < call_count; call++)
    {
        gsm_listener_iec104_process();
        now_ms += CALL_STEP_MS;
    }
}

static void run_web_calls(uint32_t call_count)
{
    for (uint32_t call = 0U; call < call_count; call++)
    {
        gsm_listener_web_process();
        now_ms += CALL_STEP_MS;
    }
}

static uint32_t total_query_count(void)
{
    uint32_t total = 0U;

    for (size_t kind = 0U; kind <= (size_t)AT_OTHER; kind++) {
        total += kind_count[kind];
    }

    return total;
}

static void assert_sequence(const at_kind_t *expected, size_t expected_count)
{
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32((uint32_t)expected_count, (uint32_t)recorded_count);
    for (size_t i = 0U; i < expected_count; i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(expected[i], recorded[i], "AT sorgu sirasi");
    }
}

/**
 * @brief Bayat '3' durumunda okuma hatasi bekleyen IEC104 gonderimini durdurmaz.
 * On kosul: IEC104 soketi bagli; #SS hep '3', #SRECV hep ERROR; IEC104 yonunde TX FIRED.
 * Yontem:   CHECK_SOCKET'ten baslayip listener surecini 20 cagri calistir.
 * Beklenen: Sorgu sirasi SS, SRECV, SSENDEXT, payload; TX READY; soket CONNECTED; reset yok.
 * Kaynak:   Cihaz logu 2026-12-12 (hw104 phase7): 77 SS/SRECV turu boyunca STOPDT_CON gitmedi;
 *           handle_read_socket_data() GSM_ERROR -> GSM_LS_IDLE.
 */
void test_gsm_listener_iec104_process_read_error_sends_pending_tx(void)
{
    static const at_kind_t expected[] = {AT_SS, AT_SRECV, AT_SSENDEXT, AT_PAYLOAD};
    gsm_listener_ctx_t    *ctx        = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                             GSM_LS_CHECK_SOCKET);
    tx_state     = GSM_TX_FIRED;
    tx_direction = GSM_TX_DIR_IEC104_SOCKET;

    run_iec104_calls(20U);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_SSENDEXT]);
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_PAYLOAD]);
    TEST_ASSERT_EQUAL_UINT32(GSM_TX_READY, tx_state);
    TEST_ASSERT_EQUAL_UINT8(SOCKET_CONNECTED, socket_state[IEC104_LISTENER_SOCKET]);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_IDLE, ctx->state);
}

/**
 * @brief Ayni durumda web listener'inda bekleyen HTTP yaniti gonderilir.
 * On kosul: Web soketi bagli; #SS hep '3', #SRECV hep ERROR; web yonunde TX FIRED.
 * Yontem:   CHECK_SOCKET'ten baslayip web listener surecini 20 cagri calistir.
 * Beklenen: Sorgu sirasi SS, SRECV, SSENDEXT, payload; TX READY; reset yok.
 * Kaynak:   Web ve IEC104 listener ayni handler'lari kullanir (gsm_listener_socket_process()).
 */
void test_gsm_listener_web_process_read_error_sends_pending_http_response(void)
{
    static const at_kind_t expected[] = {AT_SS, AT_SRECV, AT_SSENDEXT, AT_PAYLOAD};
    gsm_listener_ctx_t    *ctx        = prepare_stale_socket(GSM_LISTENER_WEB, LISTENER_SOCKET,
                                                             GSM_LS_CHECK_SOCKET);
    tx_state     = GSM_TX_FIRED;
    tx_direction = GSM_TX_DIR_LISTENER_SOCKET;

    run_web_calls(20U);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_PAYLOAD]);
    TEST_ASSERT_EQUAL_UINT32(GSM_TX_READY, tx_state);
    TEST_ASSERT_EQUAL_UINT8(SOCKET_CONNECTED, socket_state[LISTENER_SOCKET]);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_IDLE, ctx->state);
}

/**
 * @brief Okuma hatasindan sonra bekleyen soket kapatma istegi islenir.
 * On kosul: IEC104 soketi bayat '3'; okuma ERROR; kapatma istegi kurulu (ornegin kutuphane t1 kapanisi).
 * Yontem:   READ_SOCKET_DATA'dan baslayip 10 cagri calistir.
 * Beklenen: SRECV'den sonra #SH gider; istek temizlenir; listener CHECK_NET'e gecer; tekrar SRECV yok.
 * Kaynak:   handle_idle() kapatma istegini yalniz IDLE'da isler; iec104_station.c close_connection().
 */
void test_gsm_listener_iec104_process_read_error_handles_close_request(void)
{
    static const at_kind_t expected[] = {AT_SRECV, AT_SH};
    gsm_listener_ctx_t    *ctx        = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                             GSM_LS_READ_SOCKET_DATA);
    close_request[GSM_LISTENER_IEC104] = 1U;

    run_iec104_calls(10U);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_SH]);
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_SRECV]);
    TEST_ASSERT_EQUAL_UINT8(0U, close_request[GSM_LISTENER_IEC104]);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_CHECK_NET, ctx->state);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Gecikmis SRING ile kalan veri bildirimi gonderimi yalniz bir okuma denemesi geciktirir.
 * On kosul: #SS once '2' iken '3' doner (rx_available kurulur); gecikmis SRING de kurmus; TX FIRED.
 * Yontem:   CHECK_SOCKET'ten baslayip 20 cagri calistir.
 * Beklenen: SS, SRECV, SRECV, SSENDEXT, payload; en fazla iki okuma denemesi; TX READY.
 * Kaynak:   Cihaz logu: SRECV 18 bayt OK, ardindan "SRING: 3,18"; handle_idle() rx_available'i TX'ten
 *           once ele alir; gsm_engine.c:316-319 '3'e geciste rx_available kurar.
 */
void test_gsm_listener_iec104_process_delayed_sring_delays_tx_by_one_read(void)
{
    static const at_kind_t expected[] = {AT_SS, AT_SRECV, AT_SRECV, AT_SSENDEXT, AT_PAYLOAD};
    gsm_listener_ctx_t    *ctx        = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                             GSM_LS_CHECK_SOCKET);
    raw_state[IEC104_LISTENER_SOCKET]  = '2';
    rx_available[GSM_LISTENER_IEC104]  = 1U;
    tx_state                           = GSM_TX_FIRED;
    tx_direction                       = GSM_TX_DIR_IEC104_SOCKET;

    run_iec104_calls(20U);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(2U, kind_count[AT_SRECV]);
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_PAYLOAD]);
    TEST_ASSERT_EQUAL_UINT32(GSM_TX_READY, tx_state);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_IDLE, ctx->state);
}

/**
 * @brief Gecici okuma hatasindan sonra yeni SRING bildirimi veriyi okutur.
 * On kosul: Modemde gercek veri var; ilk #SRECV ERROR, sonraki OK.
 * Yontem:   READ_SOCKET_DATA'dan bir tur calistir; SRING ile rx_available kur; 6 cagri daha calistir.
 * Beklenen: Ikinci okuma OK doner; SS gerekmez; listener okuma sonrasi CHECK_SOCKET yoluna girer.
 * Kaynak:   gsm_process.c:164-172 SRING: 3,N -> rx_available; handle_idle() rx_available -> READ.
 */
void test_gsm_listener_iec104_process_read_error_then_sring_reads_data(void)
{
    static const uint32_t error_then_ok[] = {GSM_ERROR, GSM_RESPONSE_OK};
    gsm_listener_ctx_t   *ctx             = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                                 GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(error_then_ok, 2U);

    run_iec104_calls(2U);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_IDLE, ctx->state);
    TEST_ASSERT_EQUAL_UINT32(0U, srecv_ok_count);

    rx_available[GSM_LISTENER_IEC104] = 1U;
    run_iec104_calls(6U);

    TEST_ASSERT_EQUAL_UINT32(2U, kind_count[AT_SRECV]);
    TEST_ASSERT_EQUAL_UINT32(1U, srecv_ok_count);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Bildirim gelmese de periyodik #SI kontrolu bekleyen veriyi okutur.
 * On kosul: Modemde gercek veri var (#SI buffIn > 0); ilk #SRECV ERROR, sonraki OK; SRING yok;
 *           veri kontrol zamanlayicisi 10 s, soket zamanlayicisi 60 s.
 * Yontem:   READ_SOCKET_DATA'dan baslayip 11 s calistir.
 * Beklenen: Sorgu sirasi SRECV, SI, SRECV; ikinci okuma OK doner; okuma 11 s icinde tamamlanir.
 * Kaynak:   handle_idle() data_check_timer -> CHECK_SOCKET_INFO; gsm_engine.c:2046 buffIn > 0 -> rx_available.
 */
void test_gsm_listener_iec104_process_read_error_then_socket_info_reads_data(void)
{
    static const uint32_t error_then_ok[] = {GSM_ERROR, GSM_RESPONSE_OK};
    gsm_listener_ctx_t   *ctx             = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                                 GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(error_then_ok, 2U);
    modem.buffin_len = 18U;
    gsm_timer_set(&ctx->socket_timer, FAR_TIMER_MS);

    static const at_kind_t expected[] = {AT_SRECV, AT_SI, AT_SRECV};

    run_iec104_calls(11U * CALLS_PER_SECOND);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(1U, kind_count[AT_SI]);
    TEST_ASSERT_EQUAL_UINT32(1U, srecv_ok_count);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Bildirim gelmese de periyodik #SS kontrolu bekleyen veriyi okutur.
 * On kosul: Modemde gercek veri var; ilk #SRECV ERROR, sonraki OK; SRING yok;
 *           soket zamanlayicisi 15 s, veri kontrol zamanlayicisi 60 s.
 * Yontem:   READ_SOCKET_DATA'dan baslayip 16 s calistir.
 * Beklenen: Sorgu sirasi SRECV, SS, SRECV; ikinci okuma OK doner; okuma 16 s icinde tamamlanir.
 * Kaynak:   gsm_listener_socket_process() socket_timer -> CHECK_SOCKET; handle_check_socket() '3' -> READ.
 */
void test_gsm_listener_iec104_process_read_error_then_socket_status_reads_data(void)
{
    static const uint32_t error_then_ok[] = {GSM_ERROR, GSM_RESPONSE_OK};
    gsm_listener_ctx_t   *ctx             = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                                 GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(error_then_ok, 2U);
    gsm_timer_set(&ctx->data_check_timer, FAR_TIMER_MS);

    static const at_kind_t expected[] = {AT_SRECV, AT_SS, AT_SRECV};

    run_iec104_calls(16U * CALLS_PER_SECOND);

    assert_sequence(expected, sizeof(expected) / sizeof(expected[0]));
    TEST_ASSERT_EQUAL_UINT32(2U, kind_count[AT_SRECV]);
    TEST_ASSERT_EQUAL_UINT32(1U, srecv_ok_count);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Gonderim ve bildirim yokken kalici okuma hatasi surekli SS/SRECV dongusu olusturmaz.
 * On kosul: IEC104 soketi bayat '3'; okuma hep ERROR; TX yok; SRING yok.
 * Yontem:   READ_SOCKET_DATA'dan baslayip 20 s calistir.
 * Beklenen: Toplam AT sorgusu 8'i asmaz (eski davranista yaklasik 200); gonderim ve reset yok.
 * Kaynak:   Cihaz logu: 15 s icinde 77 SS/SRECV cifti (200 ms arayla).
 */
void test_gsm_listener_iec104_process_persistent_read_error_does_not_poll_continuously(void)
{
    gsm_listener_ctx_t *ctx = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                   GSM_LS_READ_SOCKET_DATA);

    run_iec104_calls(20U * CALLS_PER_SECOND);

    TEST_ASSERT_LESS_OR_EQUAL_UINT32(8U, total_query_count());
    TEST_ASSERT_EQUAL_UINT32(0U, kind_count[AT_SSENDEXT]);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
    TEST_ASSERT_EQUAL_UINT8(SOCKET_CONNECTED, socket_state[IEC104_LISTENER_SOCKET]);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_IDLE, ctx->state);
}

/**
 * @brief Basarili okuma soket durumunu yeniden sorgular ve soket zamanlayicisini yeniler.
 * On kosul: READ_SOCKET_DATA yanit bekliyor; #SRECV OK.
 * Yontem:   Tek surec cagrisi.
 * Beklenen: Durum CHECK_SOCKET; had_data_activity 1; socket_timer simdiki zamandan 15 s.
 * Kaynak:   handle_read_socket_data() GSM_RESPONSE_OK dali (degismeyen davranis).
 */
void test_gsm_listener_iec104_process_read_ok_checks_socket_again(void)
{
    static const uint32_t ok_only[] = {GSM_RESPONSE_OK};
    gsm_listener_ctx_t   *ctx       = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                           GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(ok_only, 1U);
    ctx->phase = GSM_INIT_PHASE_WAIT_RESPONSE;
    last_query = ATQUERY_GET_IEC104_LISTENER_SOCKET_DATA;

    gsm_listener_iec104_process();

    TEST_ASSERT_EQUAL_UINT8(GSM_LS_CHECK_SOCKET, ctx->state);
    TEST_ASSERT_EQUAL_UINT8(1U, ctx->had_data_activity);
    TEST_ASSERT_EQUAL_UINT32(now_ms, ctx->socket_timer.start);
    TEST_ASSERT_EQUAL_UINT32(GSM_LS_SOCKET_TIMER_MS, ctx->socket_timer.interval);
}

/**
 * @brief Okuma sirasinda NO CARRIER soketi kapali isaretler ve durum sorgusuna gider.
 * On kosul: READ_SOCKET_DATA yanit bekliyor; #SRECV GSM_SOCKET_NO_CARRIER.
 * Yontem:   Tek surec cagrisi.
 * Beklenen: Soket CLOSED; durum CHECK_SOCKET; reset yok.
 * Kaynak:   handle_read_socket_data() GSM_SOCKET_NO_CARRIER dali (degismeyen davranis).
 */
void test_gsm_listener_iec104_process_read_no_carrier_closes_socket(void)
{
    static const uint32_t no_carrier_only[] = {GSM_SOCKET_NO_CARRIER};
    gsm_listener_ctx_t   *ctx               = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                                   GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(no_carrier_only, 1U);
    ctx->phase = GSM_INIT_PHASE_WAIT_RESPONSE;
    last_query = ATQUERY_GET_IEC104_LISTENER_SOCKET_DATA;

    gsm_listener_iec104_process();

    TEST_ASSERT_EQUAL_UINT8(SOCKET_CLOSED, socket_state[IEC104_LISTENER_SOCKET]);
    TEST_ASSERT_EQUAL_UINT8(GSM_LS_CHECK_SOCKET, ctx->state);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_count);
}

/**
 * @brief Okuma zaman asimi modem kurtarma yolunu baslatir.
 * On kosul: READ_SOCKET_DATA yanit bekliyor; #SRECV GSM_TIMEOUT.
 * Yontem:   Tek surec cagrisi.
 * Beklenen: gsm_reset_process_old() bir kez cagrilir; soket durumu degismez.
 * Kaynak:   handle_read_socket_data() GSM_TIMEOUT dali (degismeyen davranis).
 */
void test_gsm_listener_iec104_process_read_timeout_resets_modem(void)
{
    static const uint32_t timeout_only[] = {GSM_TIMEOUT};
    gsm_listener_ctx_t   *ctx            = prepare_stale_socket(GSM_LISTENER_IEC104, IEC104_LISTENER_SOCKET,
                                                                GSM_LS_READ_SOCKET_DATA);
    set_srecv_script(timeout_only, 1U);
    ctx->phase = GSM_INIT_PHASE_WAIT_RESPONSE;
    last_query = ATQUERY_GET_IEC104_LISTENER_SOCKET_DATA;

    gsm_listener_iec104_process();

    TEST_ASSERT_EQUAL_UINT32(1U, reset_count);
    TEST_ASSERT_EQUAL_UINT8(SOCKET_CONNECTED, socket_state[IEC104_LISTENER_SOCKET]);
}

/*** end of file ***/
