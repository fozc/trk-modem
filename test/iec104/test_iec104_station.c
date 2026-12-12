/*
 * test_iec104_station.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Eski libiec104 API'sini yeni kutuphane uzerinde gercekleyen istasyon modulunun host testleri. Gercek kutuphane ve
 * istasyon modulu derlenir; yalniz urun servisleri (RF, guc karti, role, dijital giris) ve platform saati taklit
 * edilir.
 */

#include "unity.h"
#include "iec104_station.h"
#include "iec104_config.h"
#include "iec104_frame.h"
#include "iec104_platform_fake.h"
#include "iec104_util.h"
#include "mock_digital_input.h"
#include "mock_power_board_scp.h"
#include "mock_relay.h"
#include "mock_rf.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")
TEST_SOURCE_FILE("iec104_platform_fake.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("cp56time2a.c")

#define MAX_TX_FRAMES       16U
#define MAX_FRAME_LEN       255U
#define MAX_EVENTS          8U
#define STATION_ADDRESS     1U
#define T1_SECONDS          15U
#define RELAY_1_IOA         10002U
#define RELAY_2_IOA         10003U
#define BATTERY_IOA         20001U

/* Uretimdeki batarya uyari maskesi: guc karti alarm bitleri 0, 2, 3, 4, 5, 7, 8, 18 ve 20. */
#define BATTERY_ALARM_MASK  ((UINT32_C(1) << 0U) | (UINT32_C(1) << 2U) | (UINT32_C(1) << 3U) |  \
                             (UINT32_C(1) << 4U) | (UINT32_C(1) << 5U) | (UINT32_C(1) << 7U) |  \
                             (UINT32_C(1) << 8U) | (UINT32_C(1) << 18U) | (UINT32_C(1) << 20U))
#define BATTERY_ALARM       (UINT32_C(1) << 0U)

/* Urunun io.send'i: slot tamponuna yazilan cerceveleri kaydeder. 0 basari, -1 ret. */
typedef struct
{
    uint8_t     frames[MAX_TX_FRAMES][MAX_FRAME_LEN];
    size_t      frame_lens[MAX_TX_FRAMES];
    size_t      frame_count;
    bool        is_writable;
    bool        should_reject_end_of_init;  /* Yalniz M_EI_NA_1 I cercevelerini reddet. */
    uint8_t     rejected_type_id;           /* Bu tipteki I cercevelerini reddet; 0 ise kapali. */
} transport_t;

typedef struct
{
    iec104_station_event_t  events[MAX_EVENTS];
    size_t          event_count;
    size_t          frames_at_link_event;   /* LINK_ACTIVATED aninda gonderilmis cerceve sayisi. */
    uint32_t        call_count;             /* relay_set() cagri sayisi. */
    relay_channel_t channel;
    bool            value;
    bool            is_relay_failing;       /* true ise relay_set() false doner. */
    uint8_t         din_states;             /* digital_input_get_all() donusu. */
    bool            has_power;              /* power_board_get_snapshot() donusu. */
    power_board_snapshot_t power;           /* power_board_get_snapshot() ciktisi. */
    uint32_t        battery_read_count;     /* power_board_get_snapshot() cagri sayisi. */
    bool            has_rf[MAX_POWER_LINE_COUNT][PHASE_MAX];    /* rf_get_phase_data() donusu. */
    rf_phase_data_t rf[MAX_POWER_LINE_COUNT][PHASE_MAX];        /* rf_get_phase_data() ciktisi. */
} product_t;

static transport_t  transport;
static product_t    product;

static const uint8_t startdt_act[] = {0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};
static const uint8_t startdt_con[] = {0x68U, 0x04U, 0x0BU, 0x00U, 0x00U, 0x00U};
static const uint8_t stopdt_act[]  = {0x68U, 0x04U, 0x13U, 0x00U, 0x00U, 0x00U};

/* M_EI_NA_1: N(S)=0, N(R)=0, tip 70, COT 4, OA 1, CA 1, IOA 0, COI 0. */
static const uint8_t end_of_init[] = {
    0x68U, 0x0EU, 0x00U, 0x00U, 0x00U, 0x00U, 70U, 0x01U, 0x04U, 0x01U, STATION_ADDRESS, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U
};

static int send_frame(const uint8_t *data, uint16_t length)
{
    bool is_end_of_init = (length > 6U) && ((data[2] & 0x01U) == 0U) && (data[6] == 70U);

    bool is_rejected_type = (length > 6U) && ((data[2] & 0x01U) == 0U) && (transport.rejected_type_id != 0U) &&
                            (data[6] == transport.rejected_type_id);

    if (!transport.is_writable || (transport.should_reject_end_of_init && is_end_of_init) || is_rejected_type) {
        return -1;
    }

    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    (void)memcpy(transport.frames[transport.frame_count], data, length);
    transport.frame_lens[transport.frame_count] = length;
    transport.frame_count++;

    return 0;
}

static void on_event(iec104_station_event_t event)
{
    TEST_ASSERT_LESS_THAN_UINT(MAX_EVENTS, product.event_count);
    product.events[product.event_count] = event;
    if (event == IEC104_STATION_EVT_LINK_ACTIVATED) {
        product.frames_at_link_event = transport.frame_count;
    }
    product.event_count++;
}

/* Role servisi sahtesi: son komutu kaydeder. */
static bool fake_relay_set(relay_channel_t channel, bool on, int call_count)
{
    (void)call_count;
    product.call_count++;
    product.channel = channel;
    product.value   = on;

    return !product.is_relay_failing;
}

static uint8_t fake_digital_input_get_all(int call_count)
{
    (void)call_count;

    return product.din_states;
}

/* Guc karti servisi sahtesi: istasyonun platform saatini verdigini de denetler. */
static bool fake_power_board_get_snapshot(uint32_t now_ms, power_board_snapshot_t *out, int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(bsp_get_tick(), now_ms);
    product.battery_read_count++;
    *out = product.power;

    return product.has_power;
}

/* RF servisi sahtesi: hat ve faz basina ayri veri dondurur; cikti yalniz veri varsa yazilir (rf.c sozlesmesi). */
static bool fake_rf_get_phase_data(size_t line_index, phase_id_t phase, uint32_t now_ms, rf_phase_data_t *out,
                                   int call_count)
{
    (void)call_count;
    TEST_ASSERT_EQUAL_UINT32(bsp_get_tick(), now_ms);
    TEST_ASSERT_LESS_THAN_UINT(MAX_POWER_LINE_COUNT, line_index);
    TEST_ASSERT_LESS_THAN_UINT(PHASE_MAX, (uint32_t)phase);

    if (!product.has_rf[line_index][phase]) {
        return false;
    }

    *out = product.rf[line_index][phase];

    return true;
}

/* Batarya ozetini gecerli alarm alaniyla kurar. */
static void set_battery_alarms(uint32_t active_alarms)
{
    product.has_power = true;
    product.power     = (power_board_snapshot_t){
        .has_summary   = true,
        .valid_fields  = POWER_VALID_ALARMS,
        .active_alarms = active_alarms
    };
}

static size_t count_events(iec104_station_event_t event)
{
    size_t count = 0U;

    for (size_t i = 0U; i < product.event_count; i++)
    {
        if (product.events[i] == event) {
            count++;
        }
    }

    return count;
}

/* Gecerli zamanlayicilarla eski yapilandirma; CA=1, SBO kapali, reset IOA'si 0. */
static iec104_config_t make_config(void)
{
    return (iec104_config_t){
        .t1_max              = T1_SECONDS,
        .t2_max              = 10U,
        .t3_max              = IEC104_T3_DEFAULT_SECONDS,
        .k_max               = 12U,
        .w_max               = 8U,
        .sbo_execute_timeout = 30U,
        .is_sbo_active       = 0U,
        .originator_address  = 1U,
        .common_address      = STATION_ADDRESS
    };
}

/* Urunun acilisinin ilk yarisi: istasyon kurulur, role ve DIN IOA haritasi henuz verilmemistir. */
static void init_station_without_io_map(const iec104_config_t *config)
{
    const iec104_station_io_t io = {
        .send     = send_frame,
        .on_event = on_event
    };

    iec104_station_init(&io, config);
}

/* Urunun acilisi: istasyon kurulur ve NVRAM'deki varsayilan role ve DIN IOA haritasi verilir. */
static void init_station(const iec104_config_t *config)
{
    const iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;

    init_station_without_io_map(config);
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&local_io));
}

/* Batarya IOA'si tanimli istasyon; guc karti ozeti gecerli ve verilen alarmlari tasiyor. */
static void init_station_with_battery(uint32_t active_alarms)
{
    iec104_config_t config = make_config();

    config.ioa_aku_uyarisi = iec104_make_ioa_3byte(BATTERY_IOA);
    set_battery_alarms(active_alarms);
    init_station(&config);
}

static void receive(const uint8_t *data, size_t length)
{
    iec104_station_receive(data, (uint16_t)length);
}

/* I cercevesi: verilen N(S), N(R)=0, CA=1, COT=6 ve verilen tip, IOA ve son bayt. */
static void make_i_frame(uint8_t *frame, uint16_t send_sequence, uint8_t type_id, uint32_t ioa, uint8_t value)
{
    const uint8_t bytes[] = {
        0x68U, 0x0EU, (uint8_t)(send_sequence << 1U), (uint8_t)(send_sequence >> 7U), 0x00U, 0x00U,
        type_id, 0x01U, 0x06U, 0x00U, STATION_ADDRESS, 0x00U,
        (uint8_t)ioa, (uint8_t)(ioa >> 8U), (uint8_t)(ioa >> 16U), value
    };

    (void)memcpy(frame, bytes, sizeof(bytes));
}

/* Gonderilen I cercevesinde N(S), N(R), tip ve COT bayti beklenen degerde mi. */
static void assert_i_frame(size_t index, uint16_t send_sequence, uint16_t receive_sequence, uint8_t type_id,
                           uint8_t cot)
{
    const uint8_t *frame = transport.frames[index];

    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(send_sequence << 1U), frame[2]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(receive_sequence << 1U), frame[4]);
    TEST_ASSERT_EQUAL_HEX8(type_id, frame[6]);
    TEST_ASSERT_EQUAL_HEX8(cot, frame[8]);
}

/* SCADA'nin S cercevesi: verilen N(R) ile RTU'nun I cercevelerini onaylar. */
static void acknowledge(uint16_t receive_sequence)
{
    const uint8_t s_frame[] = {
        0x68U, 0x04U, 0x01U, 0x00U, (uint8_t)(receive_sequence << 1U), (uint8_t)(receive_sequence >> 7U)
    };

    receive(s_frame, sizeof(s_frame));
    iec104_station_poll();
}

/* Veri aktarimini baslatir: STARTDT_ACT alinir, STARTDT_CON ve M_EI gonderilir, kayitlar temizlenir. M_EI
 * onaylanmaz; komut cerceveleri N(R)=0 ile gelir. Sonraki I cercevelerinin N(S) degeri 1'den baslar. */
static void start_transfer(void)
{
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    transport.frame_count = 0U;
}

void setUp(void)
{
    mock_platform_reset();
    mock_platform_set_tick(1000U);
    (void)memset(&transport, 0, sizeof(transport));
    (void)memset(&product, 0, sizeof(product));
    transport.is_writable = true;

    /* Servis sahteleri: varsayilan olarak RF ve guc karti verisi yok, girisler kapali. */
    relay_set_Stub(fake_relay_set);
    digital_input_get_all_Stub(fake_digital_input_get_all);
    power_board_get_snapshot_Stub(fake_power_board_get_snapshot);
    rf_get_phase_data_Stub(fake_rf_get_phase_data);

    const iec104_config_t config = make_config();
    init_station(&config);
}

void tearDown(void)
{
}

/**
 * @brief GSM'den bolunmus gelen execute yalniz poll icinde islenir; role bir kez surulur.
 * On kosul: SBO kapali, aktarim basladi.
 * Yontem:   C_SC_NA_1 execute (IOA=10002, deger 1) iki iec104_station_receive cagrisiyla verilir, sonra poll.
 * Beklenen: poll oncesi role cagrisi ve TX kaydi sifir; poll sonrasi role kanal 0 acik bir kez,
 *           TX'te sirasiyla ACT_CON (COT 7) ve ACT_TERM (COT 10).
 * Kaynak:   Eski iec104.c: iec104_data_received yalniz tamponlar, libiec104_poll isler.
 */
void test_split_execute_is_processed_only_in_poll(void)
{
    uint8_t command[16];

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);

    receive(command, 7U);
    receive(&command[7], sizeof(command) - 7U);
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    TEST_ASSERT_EQUAL(RELAY_CH_1, product.channel);
    TEST_ASSERT_TRUE(product.value);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x07U);
    assert_i_frame(1U, 2U, 1U, 45U, 0x0AU);
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
}

/**
 * @brief Ikinci role IOA'si role kanali 2'yi surer; role servisi basarisiz olursa olumsuz onay gider.
 * On kosul: SBO kapali, aktarim basladi; role servisi ilk komutta false doner.
 * Yontem:   IOA=10003 icin deger 0 ile execute; sonra ayni komutu servis true donerken tekrarla.
 * Beklenen: Iki komutta da relay_set(RELAY_CH_2, false). Ilk yanit ACT_CON P/N=1 (0x47); ikinci yanit ACT_CON
 *           (COT 7) ve ACT_TERM (COT 10).
 * Kaynak:   Eski set_relay(): relay_set((relay_channel_t)channel, on); kanal 1 ikinci roledir.
 *           iec104_execute_c_sc_na_1() relay_set() sonucunu dondurur; kutuphane false icin olumsuz ACT_CON gonderir.
 */
void test_second_relay_drives_channel_2_and_reports_failure(void)
{
    uint8_t command[16];

    start_transfer();
    product.is_relay_failing = true;
    make_i_frame(command, 0U, 45U, RELAY_2_IOA, 0x00U);
    receive(command, sizeof(command));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    TEST_ASSERT_EQUAL(RELAY_CH_2, product.channel);
    TEST_ASSERT_FALSE(product.value);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x47U);

    product.is_relay_failing = false;
    transport.frame_count    = 0U;
    make_i_frame(command, 1U, 45U, RELAY_2_IOA, 0x00U);
    receive(command, sizeof(command));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(2U, product.call_count);
    TEST_ASSERT_EQUAL(RELAY_CH_2, product.channel);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 2U, 2U, 45U, 0x07U);
    assert_i_frame(1U, 3U, 2U, 45U, 0x0AU);
}

/**
 * @brief LINK_ACTIVATED her STARTED gecisinde bir kez gider.
 * On kosul: Aktarim basladi (ilk olay).
 * Yontem:   STARTED iken tekrar STARTDT_ACT; sonra STOPDT_ACT ve yeniden STARTDT_ACT.
 * Beklenen: Tekrarlanan STARTDT yeni olay uretmez; STOPDT sonrasi STARTDT ikinci olayi uretir.
 * Kaynak:   Eski iec104_process_u_frame(): olay yalniz link_active false iken bildirilir.
 */
void test_link_activated_once_per_started_transition(void)
{
    start_transfer();
    acknowledge(1U);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));

    receive(stopdt_act, sizeof(stopdt_act));
    iec104_station_poll();
    TEST_ASSERT_FALSE(iec104_station_is_link_active());

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(2U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
}

/**
 * @brief Giris tamponu tasarsa baglanti RX_OVERFLOW ile bir kez kapatilir; soket reseti nedeni temizler.
 * On kosul: Oturum henuz acilmadi.
 * Yontem:   Poll cagirmadan 1280 bayti asan veri ver; poll; sonra iec104_station_reset.
 * Beklenen: REQUEST_SOCKET_CLOSE bir kez; neden RX_OVERFLOW; oturum acilmaz, TX bos; reset sonrasi neden NONE.
 * Kaynak:   Eski iec104_data_received() IEC104_RX_BUFFER_SIZE denetimi.
 */
void test_rx_overflow_requests_close_once_and_keeps_reason(void)
{
    static uint8_t chunk[MAX_FRAME_LEN];

    (void)memset(chunk, 0x68, sizeof(chunk));
    for (size_t i = 0U; i < 6U; i++) {
        receive(chunk, sizeof(chunk));
    }

    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_RX_OVERFLOW, iec104_station_get_close_reason());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_station_reset();
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_NONE, iec104_station_get_close_reason());
}

/**
 * @brief Protokol kapanisindan sonra soket reseti gelmeden yeni veri oturumu yeniden acmaz.
 * On kosul: Aktarim basladi.
 * Yontem:   Hatali baslangic baytli cerceve; ardindan STARTDT_ACT ve poll; sonra iec104_station_reset ve STARTDT_ACT.
 * Beklenen: Kapanis istegi bir kez, neden INVALID_FRAME; resetten once STARTDT_CON gitmez;
 *           resetten sonra yeni oturum acilir ve STARTDT_CON gider.
 * Kaynak:   Eski close_protocol_session(): ilk neden soket kapanana kadar korunur.
 */
void test_protocol_close_does_not_reopen_before_socket_reset(void)
{
    static const uint8_t invalid_frame[] = {0x00U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};

    start_transfer();
    receive(invalid_frame, sizeof(invalid_frame));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INVALID_FRAME, iec104_station_get_close_reason());
    TEST_ASSERT_FALSE(iec104_station_is_link_active());

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INVALID_FRAME, iec104_station_get_close_reason());

    iec104_station_reset();
    start_transfer();
}

/**
 * @brief Onaylanmayan I cercevesinde t1 dolunca neden ACK_TIMEOUT olarak eslenir.
 * On kosul: Execute yanitlari (ACT_CON, ACT_TERM) gonderildi, SCADA onaylamiyor.
 * Yontem:   Saati t1 kadar ilerlet, poll.
 * Beklenen: Kapanis istegi bir kez; neden IEC104_STATION_CLOSE_ACK_TIMEOUT.
 * Kaynak:   Eski iec104_close_reason_t; yeni oturum nedenleri acik switch ile eslenir.
 */
void test_t1_timeout_is_mapped_to_legacy_close_reason(void)
{
    uint8_t command[16];

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_ACK_TIMEOUT, iec104_station_get_close_reason());
}

/**
 * @brief Reset istegi olumlu ACT_CON TX'e kabul edildikten sonra bir kez bildirilir.
 * On kosul: Aktarim basladi; TX kapali.
 * Yontem:   C_RP_NA_1 (IOA=0, QRP=1) gonder, poll; TX'i ac, poll; bir poll daha.
 * Beklenen: TX kapaliyken olay yok; TX acilinca ACT_CON gider ve REBOOT_REQUESTED tam bir kez gelir.
 * Kaynak:   Eski send_command_reply()/poll_command_reply(): olay onay gonderildiginde bildirilir.
 */
void test_reset_request_is_notified_after_act_con_is_sent(void)
{
    uint8_t reset[16];

    start_transfer();
    transport.is_writable = false;
    make_i_frame(reset, 0U, 105U, 0U, 0x01U);
    receive(reset, sizeof(reset));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, count_events(IEC104_STATION_EVT_REBOOT_REQUESTED));

    transport.is_writable = true;
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 105U, 0x07U);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REBOOT_REQUESTED));
}

/**
 * @brief Yapilandirilmis uc baytlik reset IOA'si kabul edilir; baska IOA olumsuz ACT_CON alir.
 * On kosul: ioa_modem_reset 0x123456 (uc bayti da farkli); aktarim basladi.
 * Yontem:   Sirayla yalniz ust bayti farkli 0x133456, baytlari ters cevrilmis 0x563412 ve 0x123456 ile
 *           C_RP_NA_1 gonder.
 * Beklenen: Ilk ikisi olumsuz ACT_CON (0x47) alir ve reset istenmez; ucuncusu olumlu ACT_CON alir ve
 *           REBOOT_REQUESTED bir kez gelir.
 * Kaynak:   iec104_is_c_rp_na_1_supported(): IOA 0 veya ioa_modem_reset. Eski iec104.c ayni IOA'yi kabul eder.
 */
void test_configured_three_byte_reset_ioa_is_accepted_and_others_rejected(void)
{
    iec104_config_t config = make_config();
    uint8_t         reset[16];

    config.ioa_modem_reset = (ioa_3byte_t){ .ioa_low = 0x56U, .ioa_mid = 0x34U, .ioa_high = 0x12U };
    init_station(&config);
    start_transfer();

    make_i_frame(reset, 0U, 105U, 0x133456U, 0x01U);
    receive(reset, sizeof(reset));
    iec104_station_poll();
    make_i_frame(reset, 1U, 105U, 0x563412U, 0x01U);
    receive(reset, sizeof(reset));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 105U, 0x47U);
    assert_i_frame(1U, 2U, 2U, 105U, 0x47U);
    TEST_ASSERT_EQUAL_UINT(0U, count_events(IEC104_STATION_EVT_REBOOT_REQUESTED));

    make_i_frame(reset, 2U, 105U, 0x123456U, 0x01U);
    receive(reset, sizeof(reset));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_i_frame(2U, 3U, 3U, 105U, 0x07U);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REBOOT_REQUESTED));
}

/* C_CS_NA_1 (IOA=0, COT=6) I cercevesi; time CP56Time2a'nin teldeki yedi baytidir. */
static void make_clock_sync_frame(uint8_t *frame, uint16_t send_sequence, const uint8_t *time)
{
    const uint8_t header[] = {
        0x68U, 0x14U, (uint8_t)(send_sequence << 1U), (uint8_t)(send_sequence >> 7U), 0x00U, 0x00U,
        103U, 0x01U, 0x06U, 0x00U, STATION_ADDRESS, 0x00U, 0x00U, 0x00U, 0x00U
    };

    (void)memcpy(frame, header, sizeof(header));
    (void)memcpy(&frame[sizeof(header)], time, 7U);
}

/**
 * @brief Saat esitleme komutundaki zaman RTC'ye alan alan yazilir.
 * On kosul: Aktarim basladi; RTC yazmasi basarili.
 * Yontem:   12.12.2026 13:45:30.500 tasiyan C_CS_NA_1 gonder.
 * Beklenen: RTC bir kez yazilir: saniye 30, milisaniye 500, dakika 45, saat 13, gun 12, ay 12, yil 26. Yanit
 *           olumlu ACT_CON.
 * Kaynak:   Istasyon iec104_set_clock(): dakika icindeki milisaniye saniye ve milisaniyeye ayrilir. Eski
 *           apply_clock_time() ayni alanlari yazar.
 */
void test_clock_sync_writes_calendar_fields_to_rtc(void)
{
    /* 30500 ms = 0x7724; dakika 45, saat 13, gun 12, ay 12, yil 26. */
    static const uint8_t time[] = {0x24U, 0x77U, 45U, 13U, 12U, 12U, 26U};
    uint8_t              request[22];

    start_transfer();
    make_clock_sync_frame(request, 0U, time);
    receive(request, sizeof(request));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, mock_rtc_sync_count());
    const rtc_t written = mock_rtc_last_sync();
    TEST_ASSERT_EQUAL_UINT16(500U, written.millisec);
    TEST_ASSERT_EQUAL_UINT8(30U, written.second);
    TEST_ASSERT_EQUAL_UINT8(45U, written.minute);
    TEST_ASSERT_EQUAL_UINT8(13U, written.hour);
    TEST_ASSERT_EQUAL_UINT8(12U, written.day);
    TEST_ASSERT_EQUAL_UINT8(12U, written.month);
    TEST_ASSERT_EQUAL_UINT8(26U, written.year);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 103U, 0x07U);
}

/**
 * @brief RTC yazmasi basarisiz olursa saat esitleme olumsuz ACT_CON alir.
 * On kosul: Aktarim basladi; RTC yazmasi hata doner.
 * Yontem:   Gecerli zamanli C_CS_NA_1 gonder.
 * Beklenen: Tek yanit olumsuz ACT_CON (0x47); RTC yazilmis sayilmaz.
 * Kaynak:   iec104_port.h: iec104_set_clock() false donerse olumsuz ACT_CON gider.
 */
void test_clock_sync_is_rejected_when_rtc_write_fails(void)
{
    static const uint8_t time[] = {0x24U, 0x77U, 45U, 13U, 12U, 12U, 26U};
    uint8_t              request[22];

    start_transfer();
    mock_rtc_sync_failure(true);
    make_clock_sync_frame(request, 0U, time);
    receive(request, sizeof(request));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, mock_rtc_sync_count());
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 103U, 0x47U);
}

/**
 * @brief Gecersiz zaman RTC'ye yazilmaz ve olumsuz ACT_CON alir.
 * On kosul: Aktarim basladi; RTC yazmasi basarili.
 * Yontem:   Once ay alani 13 olan, sonra IV biti 1 olan C_CS_NA_1 gonder.
 * Beklenen: Iki yanit da olumsuz ACT_CON (0x47); RTC hic yazilmaz.
 * Kaynak:   iec104_port.h: IV=1 veya hatali takvim alaninda iec104_set_clock() cagrilmaz.
 */
void test_clock_sync_with_invalid_time_does_not_touch_rtc(void)
{
    static const uint8_t bad_month[] = {0x24U, 0x77U, 45U, 13U, 12U, 13U, 26U};
    static const uint8_t invalid[]   = {0x24U, 0x77U, 0x80U | 45U, 13U, 12U, 12U, 26U};
    uint8_t              request[22];

    start_transfer();
    make_clock_sync_frame(request, 0U, bad_month);
    receive(request, sizeof(request));
    iec104_station_poll();
    make_clock_sync_frame(request, 1U, invalid);
    receive(request, sizeof(request));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, mock_rtc_sync_count());
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 103U, 0x47U);
    assert_i_frame(1U, 2U, 2U, 103U, 0x47U);
}

/**
 * @brief Role IOA'si yapilandirilmis bir noktayla cakisirsa iki role de reddedilir.
 * On kosul: Batarya uyari IOA'si ikinci rolenin IOA'si (10003) yapildi.
 * Yontem:   Birinci role (10002) icin execute gonder.
 * Beklenen: Role surulmez; tek yanit COT 47 ve P/N=1 (0x6F).
 * Kaynak:   Eski handle_relay_command() ve configured_ioa_overlaps().
 */
void test_relay_overlap_rejects_both_relays(void)
{
    uint8_t         command[16];
    iec104_config_t config = make_config();

    config.ioa_aku_uyarisi = iec104_make_ioa_3byte(RELAY_2_IOA);
    init_station(&config);

    /* Batarya IOA'si tanimli oldugu icin STARTDT_CON ve M_EI'den sonra batarya (N(S)=1) da gider. */
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    transport.frame_count = 0U;

    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 2U, 1U, 45U, 0x6FU);
}

/**
 * @brief IOA'si 0 birakilmis role, IOA=0 tasiyan tek komutla surulmez.
 * On kosul: Birinci rolenin IOA'si 0 (kullanilmiyor), ikincisi 10003.
 * Yontem:   IOA=0 icin execute gonder.
 * Beklenen: Role surulmez; tek yanit COT 47 ve P/N=1 (0x6F).
 * Kaynak:   iec104_is_c_sc_na_1_supported(): 0 "kullanilmiyor" demektir (cakisma denetimiyle ayni kural).
 */
void test_unconfigured_relay_is_not_driven_by_ioa_zero(void)
{
    uint8_t                        command[16];
    const iec104_local_io_config_t local_io = { .relay = {0U, RELAY_2_IOA} };

    TEST_ASSERT_TRUE(iec104_station_set_io_map(&local_io));
    start_transfer();
    make_i_frame(command, 0U, 45U, 0U, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x6FU);
}

/* Sahte platformun hat deposu; nvram.h eklenirse Ceedling gercek nvram.c'yi baglar. */
breaker_t *nvram_get_breaker_rw(void);

/* Hat 1'i kullanima alir ve istenen alanlara IOA yazar; diger alanlar 0 (kullanilmiyor) kalir. */
static power_line_t *use_line_1(void)
{
    breaker_t *breaker = nvram_get_breaker_rw();

    (void)memset(&breaker->line[1].iec104, 0, sizeof(breaker->line[1].iec104));
    breaker->line[1].iec104.in_use = 1U;

    return &breaker->line[1];
}

/* Birinci role icin execute gonderir. */
static void send_relay_1_execute(void)
{
    uint8_t command[16];

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();
}

/**
 * @brief Role IOA'si kullanilan bir hattin nokta IOA'si olursa iki role de reddedilir.
 * On kosul: Hat 1 kullanimda; enerji var/yok S fazi IOA'si ikinci rolenin IOA'si (10003).
 * Yontem:   Birinci role (10002) icin execute gonder.
 * Beklenen: Role surulmez; tek yanit COT 47 ve P/N=1 (0x6F).
 * Kaynak:   Eski configured_ioa_overlaps(): kullanilan hatlarin nokta IOA'lari.
 */
void test_relay_used_as_line_point_rejects_both_relays(void)
{
    power_line_t *line = use_line_1();

    line->iec104.enerji_varyok[1] = iec104_make_ioa_3byte(RELAY_2_IOA);
    send_relay_1_execute();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x6FU);
}

/**
 * @brief Role IOA'si kullanilmayan bir hattin noktasiyla ayni olsa da komut kabul edilir.
 * On kosul: Hat 1 kullanimda degil; enerji var/yok S fazi IOA'si ikinci rolenin IOA'si.
 * Yontem:   Birinci role icin execute gonder.
 * Beklenen: Role bir kez surulur.
 * Kaynak:   Eski configured_ioa_overlaps(..., true): yalniz kullanilan hatlar.
 */
void test_unused_line_point_does_not_block_relay(void)
{
    power_line_t *line = use_line_1();

    line->iec104.in_use = 0U;
    line->iec104.enerji_varyok[1] = iec104_make_ioa_3byte(RELAY_2_IOA);
    send_relay_1_execute();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
}

/**
 * @brief Role IOA'si bir ariza blogunun son IOA'si ise reddedilir, blogun hemen disindaysa kabul edilir.
 * On kosul: Hat 1 kullanimda; kalici ariza tabani T. Hat 1'in blogu T + 180 .. T + 359'dur.
 * Yontem:   T, birinci rolenin IOA'si blogun son IOA'si olacak sekilde; sonra blogun bir sonrasi olacak sekilde
 *           secilir. Ikinci role (10003) iki durumda da blogun disindadir.
 * Beklenen: Ilkinde COT 47 ret; ikincisinde role surulur.
 * Kaynak:   Web dogrulamasi ve eski getter: blok taban + hat * (15 kayit * 4 alan * 3 faz) adresinden baslar.
 */
void test_relay_inside_fault_block_rejects_relay(void)
{
    const uint32_t block_len = PERMANENT_FAULT_COUNT * PERMANENT_FAULT_FIELDS_PER_RECORD * (uint32_t)PHASE_MAX;
    power_line_t  *line      = use_line_1();

    line->iec104.permanent_fault = iec104_make_ioa_3byte(RELAY_1_IOA - block_len - (block_len - 1U));
    send_relay_1_execute();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x6FU);

    setUp();
    line = use_line_1();
    line->iec104.permanent_fault = iec104_make_ioa_3byte(RELAY_1_IOA - block_len - block_len);
    send_relay_1_execute();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
}

/**
 * @brief Gecersiz istasyon adresli ayar reddedilir ve onceki ayar calismaya devam eder.
 * On kosul: CA=1 ile baslatildi, oturum yok.
 * Yontem:   CA=0 ve CA=65535 ile iec104_station_set_config; sonra CA=1'e execute.
 * Beklenen: Iki cagri da false; execute islenir, role bir kez surulur, ACT_CON gider.
 * Kaynak:   iec104_init(): CA 0 ve 65535 gecersiz; istasyon modulu basari sozlesmesini korur.
 */
void test_rejected_config_keeps_previous_station_address(void)
{
    uint8_t         command[16];
    iec104_config_t config = make_config();

    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_station_set_config(&config));
    config.common_address = UINT16_MAX;
    TEST_ASSERT_FALSE(iec104_station_set_config(&config));

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x07U);
}

/**
 * @brief Aralik disindaki t3 bir kez sinirlanir; oturum ve getter ayni degeri kullanir.
 * On kosul: t3_max=5 s (alt sinirin altinda) ile baslatildi.
 * Yontem:   iec104_station_get_t3_timeout() oku; aktarimi baslat; saati 5 s ve 60 s ilerlet.
 * Beklenen: Getter 60 doner; 5 s'de TESTFR_ACT gitmez, 60 s'de gider.
 * Kaynak:   Eski iec104_init(): aralik disi t3 saklanan ayara varsayilan olarak yazilir.
 */
void test_out_of_range_t3_is_clamped_for_session_and_getter(void)
{
    static const uint8_t testfr_act[] = {0x68U, 0x04U, 0x43U, 0x00U, 0x00U, 0x00U};
    iec104_config_t      config       = make_config();

    config.t3_max = 5U;
    init_station(&config);
    TEST_ASSERT_EQUAL_UINT16(IEC104_T3_DEFAULT_SECONDS, iec104_station_get_t3_timeout());

    start_transfer();
    acknowledge(1U);
    mock_platform_set_tick(1000U + 5000U);
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    mock_platform_set_tick(1000U + (IEC104_T3_DEFAULT_SECONDS * 1000U));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_act, transport.frames[0], sizeof(testfr_act));
}

/**
 * @brief Gecersiz baslangic ayari varsayilanlarla degistirilmez; kurulum reddedilir.
 * On kosul: CA=0, port 2404 ve SBO acik ile baslatildi.
 * Yontem:   Port getter'ini oku; STARTDT_ACT ve execute ver, poll; soket reseti; gecerli ayari uygula
 *           ve aktarimi baslat.
 * Beklenen: Port 2404 kalir; TX bos, role surulmez, kapatma istegi bir kez ve neden NONE;
 *           duzeltilen ayarla yeni baglanti STARTDT_CON alir.
 * Kaynak:   Eski iec104_init() verilen ayari aynen saklar; gecersiz kurulumda baglanti kabul edilmez.
 */
void test_invalid_initial_config_is_kept_and_connection_refused(void)
{
    uint8_t         command[16];
    iec104_config_t config = make_config();

    config.common_address = 0U;
    config.scada_port     = 2404U;
    config.is_sbo_active  = 1U;
    init_station(&config);
    TEST_ASSERT_EQUAL_UINT16(2404U, iec104_station_get_listen_port());

    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(startdt_act, sizeof(startdt_act));
    receive(command, sizeof(command));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_NONE, iec104_station_get_close_reason());
    TEST_ASSERT_FALSE(iec104_station_is_link_active());

    iec104_station_reset();
    config.common_address = STATION_ADDRESS;
    TEST_ASSERT_TRUE(iec104_station_set_config(&config));
    start_transfer();
}

/* Role 1 icin C_SC_NA_1 komutu verir (SCO: 0x81 select, 0x01 execute) ve ilk yanitin COT baytini dondurur. */
static uint8_t send_relay_1_command(uint16_t send_sequence, uint8_t sco)
{
    uint8_t command[16];

    transport.frame_count = 0U;
    make_i_frame(command, send_sequence, 45U, RELAY_1_IOA, sco);
    receive(command, sizeof(command));
    iec104_station_poll();
    TEST_ASSERT_GREATER_THAN_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8(45U, transport.frames[0][6]);

    return transport.frames[0][8];
}

/* SBO acik, select suresi 30 s ile kurar ve aktarimi baslatir. */
static void start_with_sbo(void)
{
    iec104_config_t config = make_config();

    config.is_sbo_active = 1U;
    init_station(&config);
    start_transfer();
}

/**
 * @brief Oturum acikken SBO kapatilirsa bekleyen select'ten sonraki execute dogrudan uygulanir.
 * On kosul: SBO acik, aktarim basladi, role 1 icin select kabul edildi.
 * Yontem:   iec104_station_set_sbo(false, 30) cagir; execute ver.
 * Beklenen: Select olumlu ACT_CON alir. Ayar true doner, baglanti acik kalir. Execute olumlu ACT_CON alir, role
 *           bir kez surulur; yanitin N(S) degeri oturumun sirasini surdurur.
 * Kaynak:   Kullanici karari 2026-12-12: yeni SBO ayari aninda gecerlidir.
 */
void test_sbo_disabled_at_runtime_executes_directly(void)
{
    start_with_sbo();
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(0U, 0x81U));
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);

    TEST_ASSERT_TRUE(iec104_station_set_sbo(false, 30U));
    TEST_ASSERT_TRUE(iec104_station_is_link_active());

    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(1U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    assert_i_frame(0U, 2U, 2U, 45U, 0x07U);
    assert_i_frame(1U, 3U, 2U, 45U, 0x0AU);
}

/**
 * @brief Oturum acikken SBO acilirsa select'siz execute reddedilir; select ve execute sirasi kabul edilir.
 * On kosul: SBO kapali, aktarim basladi.
 * Yontem:   iec104_station_set_sbo(true, 30) cagir; execute ver; sonra select ve execute ver.
 * Beklenen: Ilk execute olumsuz ACT_CON (0x47) alir, role surulmez. Select ve ardindan execute olumlu ACT_CON
 *           alir, role bir kez surulur. Baglanti acik kalir.
 * Kaynak:   Kullanici karari 2026-12-12; handle_c_sc_na_1().
 */
void test_sbo_enabled_at_runtime_requires_select(void)
{
    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 30U));

    TEST_ASSERT_EQUAL_HEX8(0x47U, send_relay_1_command(0U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);

    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(1U, 0x81U));
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(2U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
}

/**
 * @brief Select suresi degisirse bekleyen select gecersizlesir ve yeni sure uygulanir.
 * On kosul: SBO acik (30 s), aktarim basladi, role 1 icin select kabul edildi.
 * Yontem:   iec104_station_set_sbo(true, 5) cagir; execute ver. Sonra select ver, saati 5 s ilerlet, execute
 *           ver. Sonra select ver, saati 4 s ilerlet, execute ver.
 * Beklenen: Ilk execute olumsuz (eski select silindi). Sure dolduktan sonraki execute olumsuz. Sure icindeki
 *           execute olumlu; role yalniz bir kez surulur.
 * Kaynak:   iec104_set_sbo(): ayar degisirse select kayitlari silinir. Sureler host testinin sanal saatidir.
 */
void test_sbo_timeout_change_clears_select_and_applies_new_timeout(void)
{
    start_with_sbo();
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(0U, 0x81U));

    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 5U));
    TEST_ASSERT_EQUAL_HEX8(0x47U, send_relay_1_command(1U, 0x01U));

    /* Toplam ilerleme t1'den (15 s) kisa tutulur: istasyonun cerceveleri bu testte onaylanmaz. */
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(2U, 0x81U));
    mock_platform_set_tick(1000U + 5000U);
    TEST_ASSERT_EQUAL_HEX8(0x47U, send_relay_1_command(3U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);

    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(4U, 0x81U));
    mock_platform_set_tick(1000U + 5000U + 4000U);
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(5U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
}

/**
 * @brief Ayni SBO ayari yeniden verilirse bekleyen select korunur.
 * On kosul: SBO acik (30 s), aktarim basladi, role 1 icin select kabul edildi.
 * Yontem:   iec104_station_set_sbo(true, 30) cagir; execute ver.
 * Beklenen: Execute olumlu ACT_CON alir ve role bir kez surulur.
 * Kaynak:   iec104_set_sbo(): ayni degerlerle cagri kayitlari korur.
 */
void test_same_sbo_setting_keeps_pending_select(void)
{
    start_with_sbo();
    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(0U, 0x81U));

    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 30U));

    TEST_ASSERT_EQUAL_HEX8(0x07U, send_relay_1_command(1U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
}

/**
 * @brief Calisma aninda verilen SBO ayari yeniden baglantida gecerli kalir.
 * On kosul: SBO kapali kuruldu; oturum acikken iec104_station_set_sbo(true, 30) cagrildi.
 * Yontem:   Soketi resetle, aktarimi yeniden baslat, select'siz execute ver.
 * Beklenen: Execute olumsuz ACT_CON alir, role surulmez.
 * Kaynak:   iec104_close() ayarlari korur.
 */
void test_runtime_sbo_setting_survives_reconnect(void)
{
    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 30U));

    iec104_station_reset();
    start_transfer();

    TEST_ASSERT_EQUAL_HEX8(0x47U, send_relay_1_command(0U, 0x01U));
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
}

/**
 * @brief Ilk STARTDT'de sira STARTDT_CON, M_EI_NA_1 ve LINK_ACTIVATED olur.
 * On kosul: Yeni TCP oturumu.
 * Yontem:   STARTDT_ACT ver, poll.
 * Beklenen: TX'te STARTDT_CON ve M_EI (tip 70, COT 4, IOA 0, COI 0, N(S)=0); olay bir kez ve iki cerceveden sonra.
 * Kaynak:   Eski iec104_process_u_frame() ve iec104_send_end_of_initialization().
 */
void test_end_of_initialization_follows_startdt_con(void)
{
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));
    TEST_ASSERT_EQUAL_UINT(2U, product.frames_at_link_event);
}

/**
 * @brief M_EI ayni TCP oturumunda bir kez gider; STOPDT sonrasi STARTDT yeniden gondermez.
 * On kosul: Aktarim basladi, M_EI S cercevesiyle onaylandi.
 * Yontem:   STOPDT_ACT, poll; STARTDT_ACT, poll.
 * Beklenen: TX'te yalniz STOPDT_CON ve STARTDT_CON; LINK_ACTIVATED ikinci kez gelir.
 * Kaynak:   Eski session_started bayragi; soket reseti sonrasi yeni oturum start_transfer() ile sinanir.
 */
void test_end_of_initialization_is_sent_once_per_tcp_session(void)
{
    static const uint8_t stopdt_con[] = {0x68U, 0x04U, 0x23U, 0x00U, 0x00U, 0x00U};

    start_transfer();
    acknowledge(1U);
    receive(stopdt_act, sizeof(stopdt_act));
    iec104_station_poll();
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[0], sizeof(stopdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[1], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_UINT(2U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));
}

/**
 * @brief TX yalniz M_EI'yi reddederse olay yine bir kez gelir, M_EI sonraki poll'da ayni N(S) ile denenir.
 * On kosul: Yeni TCP oturumu; TX M_EI'yi reddediyor.
 * Yontem:   STARTDT_ACT ver, poll; reddi kaldir, poll.
 * Beklenen: Ilk turda yalniz STARTDT_CON ve LINK_ACTIVATED bir kez; ikinci turda M_EI N(S)=0 ile gider.
 * Kaynak:   Eski motor: olay M_EI gonderilemese de bildirilir; libiec104_poll bekleyen M_EI'yi yeniden dener.
 */
void test_end_of_initialization_is_retried_with_same_sequence(void)
{
    transport.should_reject_end_of_init = true;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));

    transport.should_reject_end_of_init = false;
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_LINK_ACTIVATED));
}

/**
 * @brief M_EI t1 icinde gonderilemezse baglanti INIT_TIMEOUT ile kapanir; sinirda yeniden deneme yapilmaz.
 * On kosul: Oturum t=1000 ms'de acildi; TX M_EI'yi reddediyor.
 * Yontem:   t1 bitmeden poll; TX'i yazilabilir yap ve tam t1 sinirinda poll.
 * Beklenen: Sinirdan once kapanis yok; sinirda REQUEST_SOCKET_CLOSE bir kez, neden INIT_TIMEOUT, M_EI gitmez.
 * Kaynak:   Eski libiec104_poll(): zaman asimi bekleyen M_EI'nin yeniden denenmesinden once denetlenir.
 */
void test_init_timeout_closes_when_end_of_initialization_is_not_sent(void)
{
    transport.should_reject_end_of_init = true;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U) - 1U);
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));

    transport.should_reject_end_of_init = false;
    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INIT_TIMEOUT, iec104_station_get_close_reason());
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
}

/**
 * @brief STARTDT ve execute ayni TCP parcasinda gelirse M_EI komut yanitlarindan once gider.
 * On kosul: Yeni TCP oturumu, SBO kapali.
 * Yontem:   STARTDT_ACT ve C_SC_NA_1 execute tek iec104_station_receive ile, sonra poll.
 * Beklenen: Sira STARTDT_CON, M_EI (N(S)=0), ACT_CON (N(S)=1), ACT_TERM (N(S)=2); role bir kez surulur.
 * Kaynak:   Eski motor M_EI'yi STARTDT isleyicisinde, sonraki APDU'dan once gonderir.
 */
void test_end_of_initialization_precedes_command_in_same_chunk(void)
{
    uint8_t chunk[sizeof(startdt_act) + 16U];

    (void)memcpy(chunk, startdt_act, sizeof(startdt_act));
    make_i_frame(&chunk[sizeof(startdt_act)], 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(chunk, sizeof(chunk));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_i_frame(2U, 1U, 1U, 45U, 0x07U);
    assert_i_frame(3U, 2U, 1U, 45U, 0x0AU);
    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
}

/**
 * @brief Onay ve M_EI sureleri ayni turda dolarsa oturumun ilk nedeni (ACK_TIMEOUT) bildirilir.
 * On kosul: TX M_EI'yi reddediyor, komut yanitlarini kabul ediyor; SCADA onay gondermiyor.
 * Yontem:   STARTDT ve execute ver, poll; saati t1 kadar ilerlet, poll.
 * Beklenen: REQUEST_SOCKET_CLOSE bir kez; neden ACK_TIMEOUT.
 * Kaynak:   Eski libiec104_poll(): onay zaman asimi baslatma zaman asimindan once denetlenir.
 */
void test_ack_timeout_takes_precedence_over_init_timeout(void)
{
    uint8_t chunk[sizeof(startdt_act) + 16U];

    transport.should_reject_end_of_init = true;
    (void)memcpy(chunk, startdt_act, sizeof(startdt_act));
    make_i_frame(&chunk[sizeof(startdt_act)], 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(chunk, sizeof(chunk));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_STATION_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_ACK_TIMEOUT, iec104_station_get_close_reason());
}

/* Batarya uyarisi M_SP_NA_1: verilen N(S), N(R)=0, COT 3, OA 1, CA 1, IOA 20001 ve SIQ. */
static void assert_battery_frame(size_t index, uint16_t send_sequence, uint8_t siq)
{
    const uint8_t expected[] = {
        0x68U, 0x0EU, (uint8_t)(send_sequence << 1U), 0x00U, 0x00U, 0x00U, 0x01U, 0x01U, 0x03U, 0x01U,
        STATION_ADDRESS, 0x00U, (uint8_t)BATTERY_IOA, (uint8_t)(BATTERY_IOA >> 8U), (uint8_t)(BATTERY_IOA >> 16U), siq
    };

    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT(sizeof(expected), transport.frame_lens[index]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, transport.frames[index], sizeof(expected));
}

/* Aktarimi baslatir; STARTDT_CON, M_EI (N(S)=0) ve ilk batarya cercevesi (N(S)=1) gider ve onaylanir. */
static void start_with_battery(void)
{
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    acknowledge(2U);
    transport.frame_count = 0U;
}

/**
 * @brief Batarya uyarisi STARTDT_CON ve M_EI'den sonra bir kez gider; deger ayni kaldikca tekrarlanmaz.
 * On kosul: Batarya IOA'si 20001, SIQ=0x01 (uyari var, kalite iyi).
 * Yontem:   STARTDT_ACT al, poll; sonra iki poll daha.
 * Beklenen: Sira STARTDT_CON, M_EI (N(S)=0), batarya (N(S)=1, COT 3, SIQ 0x01); sonraki turlarda yeni cerceve yok.
 * Kaynak:   Eski send_battery_warning() ve libiec104_poll() sirasi (M_EI, yanit, sorgu, batarya).
 */
void test_battery_warning_sent_once_after_end_of_init(void)
{
    init_station_with_battery(BATTERY_ALARM);
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);

    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
}

/**
 * @brief STARTDT_CON ilk denemede reddedilirse batarya M_EI'nin onune gecmez.
 * On kosul: TX kapali; batarya tanimli.
 * Yontem:   STARTDT_ACT al ve poll (STARTDT_CON reddedilir); TX'i ac ve poll.
 * Beklenen: Ilk turda cerceve yok; ikinci turda sira STARTDT_CON, M_EI, batarya.
 * Kaynak:   Oturum STARTDT_CON'u session_poll icinde kabul edince STARTED olur; M_EI bayragi
 *           handle_session_changes() icinde kurulur. Batarya bundan sonra denenir.
 */
void test_battery_waits_for_end_of_init_when_startdt_con_is_delayed(void)
{
    init_station_with_battery(BATTERY_ALARM);
    transport.is_writable = false;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.is_writable = true;
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);
}

/**
 * @brief Batarya yalniz hattaki SIQ degisince yeniden gider; ayni SIQ'yu veren alarm degisikligi gonderim yapmaz.
 * On kosul: Batarya SIQ=0x01 ile gonderildi (alarm biti 0).
 * Yontem:   Aktif alarmi bit 2'ye ve maske disi bitlerle birlikte bit 8'e cevir ve poll; sonra alarm alanini
 *           gecersiz yap ve poll.
 * Beklenen: Deger 1 kaldigi icin yeni cerceve yok; alan gecersiz olunca N(S)=2 ile SIQ 0x80 (IV) gider.
 * Kaynak:   Eski motor SIQ baytini karsilastirir; send_battery_warning() son SIQ'yu saklar.
 */
void test_battery_resent_only_when_line_siq_changes(void)
{
    init_station_with_battery(BATTERY_ALARM);
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    set_battery_alarms(UINT32_C(1) << 2U);
    iec104_station_poll();
    set_battery_alarms((UINT32_C(1) << 8U) | ~BATTERY_ALARM_MASK);
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    product.power.valid_fields = 0U;
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_battery_frame(3U, 2U, 0x80U);
}

/* Poll cagirir. Tek batarya cercevesi gitmisse SIQ baytini dondurur, cerceveyi onaylar ve kaydi temizler; cerceve
 * gitmemisse 0xFF dondurur. send_sequence beklenen N(S) degeridir. */
static uint8_t poll_battery_siq(uint16_t send_sequence)
{
    uint8_t siq = 0xFFU;

    transport.frame_count = 0U;
    iec104_station_poll();

    if (transport.frame_count == 1U)
    {
        assert_battery_frame(0U, send_sequence, transport.frames[0][15]);
        siq = transport.frames[0][15];
        acknowledge((uint16_t)(send_sequence + 1U));
        TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    }

    transport.frame_count = 0U;

    return siq;
}

/**
 * @brief Batarya noktasi guc karti alarm alaninin gecerliligini ve batarya bit maskesini kullanir.
 * On kosul: Batarya IOA'si 20001; aktarim basladi, ilk batarya cercevesi (SIQ 0x00) gitti.
 * Yontem:   Maskedeki her bit icin yalniz o biti, sonra maske disindaki butun bitleri aktif yap ve poll. Ardindan alarm
 *           alani gecersiz, ozet yok ve servis false durumlarini sirayla, aralarinda gecerli ozete donerek dene.
 * Beklenen: Maskedeki her bit SIQ 0x01, maske disi bitler SIQ 0x00 verir. Alan gecersizken, ozet yokken ve servis
 *           false donerken SIQ 0x80 (IV=1, deger 0) gider. Servis istasyonun tick degeriyle cagrilir.
 * Kaynak:   Eski read_battery_warning(): Modbus 50000 ile ayni alarm kumesi; has_summary ve POWER_VALID_ALARMS.
 */
void test_battery_point_uses_alarm_validity_and_battery_mask(void)
{
    const uint8_t battery_bits[] = {0U, 2U, 3U, 4U, 5U, 7U, 8U, 18U, 20U};
    uint16_t      send_sequence  = 2U;

    init_station_with_battery(0U);
    mock_platform_set_tick(4321U);
    start_with_battery();

    for (size_t i = 0U; i < sizeof(battery_bits); i++)
    {
        set_battery_alarms(UINT32_C(1) << battery_bits[i]);
        TEST_ASSERT_EQUAL_HEX8(0x01U, poll_battery_siq(send_sequence));
        send_sequence++;

        set_battery_alarms(~BATTERY_ALARM_MASK);
        TEST_ASSERT_EQUAL_HEX8(0x00U, poll_battery_siq(send_sequence));
        send_sequence++;
    }

    set_battery_alarms(BATTERY_ALARM);
    product.power.valid_fields = 0U;
    TEST_ASSERT_EQUAL_HEX8(0x80U, poll_battery_siq(send_sequence));
    send_sequence++;

    set_battery_alarms(0U);
    TEST_ASSERT_EQUAL_HEX8(0x00U, poll_battery_siq(send_sequence));
    send_sequence++;

    set_battery_alarms(BATTERY_ALARM);
    product.power.has_summary = false;
    TEST_ASSERT_EQUAL_HEX8(0x80U, poll_battery_siq(send_sequence));
    send_sequence++;

    set_battery_alarms(0U);
    TEST_ASSERT_EQUAL_HEX8(0x00U, poll_battery_siq(send_sequence));
    send_sequence++;

    set_battery_alarms(BATTERY_ALARM);
    product.has_power = false;
    TEST_ASSERT_EQUAL_HEX8(0x80U, poll_battery_siq(send_sequence));
}

/**
 * @brief TX batarya cercevesini reddederse sonraki turda yeniden denenir ve bir kez gider.
 * On kosul: Batarya tanimli; TX yalniz M_SP_NA_1 I cercevelerini reddediyor.
 * Yontem:   STARTDT_ACT al ve poll; reddi kaldir ve iki kez poll.
 * Beklenen: Ilk turda STARTDT_CON ve M_EI; sonra batarya N(S)=1 ile bir kez.
 * Kaynak:   Eski motor battery_previous degerini yalniz iec104_send() basarili olunca gunceller.
 */
void test_battery_retried_after_tx_reject(void)
{
    init_station_with_battery(BATTERY_ALARM);
    transport.rejected_type_id = 0x01U;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    transport.rejected_type_id = 0U;
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_battery_frame(2U, 1U, 0x01U);
}

/**
 * @brief M_EI gonderilemedikce batarya gitmez.
 * On kosul: Batarya tanimli; TX M_EI'yi reddediyor.
 * Yontem:   STARTDT_ACT al ve iki kez poll; M_EI reddini kaldir ve poll.
 * Beklenen: Reddedilirken yalniz STARTDT_CON; sonra M_EI (N(S)=0) ve batarya (N(S)=1).
 * Kaynak:   Eski libiec104_poll(): kendiliginden gonderim !initialization_pending kosuluna baglidir.
 */
void test_battery_waits_while_end_of_init_pending(void)
{
    init_station_with_battery(BATTERY_ALARM);
    transport.should_reject_end_of_init = true;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    transport.should_reject_end_of_init = false;
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);
}

/**
 * @brief STOPDT sirasinda degisen batarya gonderilmez; yeniden STARTDT gelince gider.
 * On kosul: Batarya SIQ=0x01 ile gonderildi (M_EI ve batarya onaylanmadi).
 * Yontem:   Alarmi kaldir (SIQ 0x00); STOPDT_ACT al ve poll; iki I cercevesini onayla; STARTDT_ACT al ve poll.
 * Beklenen: STOPDT surerken batarya okunmaz ve gonderilmez (kapi guc karti servisini cagirmadan doner); STOPDT_CON
 *           sonrasi STARTDT_CON ve SIQ 0x00 ile batarya (N(S)=2).
 * Kaynak:   Eski motor kendiliginden gonderimi link_active kosuluna baglar.
 */
void test_battery_not_sent_during_stopdt(void)
{
    static const uint8_t stopdt_con[] = {0x68U, 0x04U, 0x23U, 0x00U, 0x00U, 0x00U};

    init_station_with_battery(BATTERY_ALARM);
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    transport.frame_count = 0U;

    const uint32_t reads_before_stop = product.battery_read_count;

    set_battery_alarms(0U);
    receive(stopdt_act, sizeof(stopdt_act));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(reads_before_stop, product.battery_read_count);

    acknowledge(2U);

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(reads_before_stop, product.battery_read_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[0], sizeof(stopdt_con));

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[1], sizeof(startdt_con));
    assert_battery_frame(2U, 2U, 0x00U);
}

/**
 * @brief Batarya IOA'si 0 ise batarya okunmaz ve gonderilmez.
 * On kosul: Guc karti ozeti gecerli ve batarya alarmi aktif; batarya IOA'si 0.
 * Yontem:   STARTDT_ACT al ve iki kez poll.
 * Beklenen: Yalniz STARTDT_CON ve M_EI; guc karti servisi cagrilmaz.
 * Kaynak:   Eski send_battery_warning(): IOA 0 ise gonderim yok. read_battery_point() IOA'yi servisten once denetler.
 */
void test_battery_skipped_without_ioa(void)
{
    const iec104_config_t config = make_config();

    set_battery_alarms(BATTERY_ALARM);
    init_station(&config);
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(0U, product.battery_read_count);
}

/**
 * @brief Soket resetinden sonraki yeni baglantida ayni batarya degeri bir kez daha gider.
 * On kosul: Batarya SIQ=0x00 ile gonderildi (uyari yok). Deger sifir oldugu icin yalniz gonderildi bayragi
 *           sinanir.
 * Yontem:   iec104_station_reset(); yeni baglantida STARTDT_ACT al ve poll.
 * Beklenen: STARTDT_CON, M_EI (N(S)=0) ve batarya (N(S)=1, SIQ 0x00).
 * Kaynak:   Eski motor soket resetinde battery_sent bayragini temizler.
 */
void test_battery_resent_on_new_connection(void)
{
    init_station_with_battery(0U);
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    iec104_station_reset();
    transport.frame_count = 0U;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x00U);
}

/* ---- Sorgu verisi ---- */

#define CURRENT_IOA      3000U
#define ENERGY_IOA       3100U
#define LOAD_IOA         3200U
#define RF_IOA           3300U
#define TRIP_FAILED_IOA  3400U
#define DIN_STATES       0x05U

/* Nesne boylari: IOA (3 bayt) + bilgi elemani. Deger IOA'dan sonra, zaman kalite baytindan sonra gelir. */
#define SIQ_LEN                 4U      /* M_SP_NA_1: SIQ 3. bayt. */
#define SIQ_TIMED_LEN           11U     /* M_SP_TB_1: SIQ 3., zaman 4. bayt. */
#define MEASURED_LEN            8U      /* M_ME_NC_1: deger 3., QDS 7. bayt. */
#define MEASURED_TIMED_LEN      15U     /* M_ME_TF_1: deger 3., QDS 7., zaman 8. bayt. */
#define SIQ_OFFSET              3U
#define SIQ_TIME_OFFSET         4U
#define MEASURED_VALUE_OFFSET   3U
#define QDS_OFFSET              7U
#define QDS_TIME_OFFSET         8U

/* RF canli verisindeki durum bitleri; uretimdeki RF_FLAG_ENERGY ve RF_FLAG_LOAD ile ayni anlam. */
#define LIVE_FLAG_ENERGY        0x01U
#define LIVE_FLAG_LOAD          0x02U

/* RF verisinin alinma zamani: 10000 ms, 30. dakika, saat 12, ayin 15'i, 6. ay, 2026. */
static const uint8_t data_time[IEC104_CP56TIME2A_LEN]    = {0x10U, 0x27U, 30U, 12U, 15U, 6U, 26U};
/* Gecersiz (IV=1) zaman etiketinin hattaki bicimi. */
static const uint8_t invalid_time[IEC104_CP56TIME2A_LEN] = {0x00U, 0x00U, 0x80U, 0x00U, 0x00U, 0x00U, 0x00U};
/* Platform sahtesinin RTC saati (cp56time2a_now()): 47000 ms, 23. dakika, saat 12, 11 Mart 2026 Carsamba (3). */
static const uint8_t rtc_time[IEC104_CP56TIME2A_LEN]     = {0x98U, 0xB7U, 23U, 12U, 11U | (3U << 5U), 3U, 26U};

/* Hat 1 ve hat 2 icin temel veri setinde beklenen kalite (veya SIQ) baytlari, faz sirasiyla. */
static const uint8_t current_qds[PHASE_MAX] = {0x00U, 0x00U, 0xC0U};
static const uint8_t energy_siq[PHASE_MAX]  = {0x01U, 0x00U, 0xC0U};
static const uint8_t load_siq[PHASE_MAX]    = {0x00U, 0x01U, 0xC0U};
static const uint8_t rf_siq[PHASE_MAX]      = {0x01U, 0x01U, 0x40U};
static const uint8_t trip_siq[PHASE_MAX]    = {0x00U, 0x00U, 0x01U};

/* Hattin bir fazina RTU'nun verilen zamanda aldigi canli veriyi yazar; cevrim ici ve olcum gecerli. */
static rf_phase_data_t *set_rf_live(uint32_t line_index, uint8_t phase, const uint8_t *received_time)
{
    rf_phase_data_t *data = &product.rf[line_index][phase];

    product.has_rf[line_index][phase] = true;
    *data = (rf_phase_data_t){ .has_live = true, .is_online = true, .current_valid = true };
    data->live.current_amps = ((float)line_index * 10.0f) + (float)phase + 0.5f;
    (void)memcpy(&data->received_time, received_time, sizeof(data->received_time));

    return data;
}

/*
 * Hattin temel RF verisi; her faz farkli oldugu icin hat/faz -> IOA eslemesi sinanir. Akim hat * 10 + faz + 0.5 A.
 * Faz 0 enerji var, faz 1 yuk akimi var, faz 2 cevrim disi ve acma basarisiz. Beklenen baytlar yukaridaki
 * tablolardadir.
 */
static void set_rf_line_data(uint32_t line_index)
{
    set_rf_live(line_index, 0U, data_time)->live.flags = LIVE_FLAG_ENERGY;
    set_rf_live(line_index, 1U, data_time)->live.flags = LIVE_FLAG_LOAD;

    rf_phase_data_t *offline = set_rf_live(line_index, 2U, data_time);

    offline->is_online   = false;
    offline->trip_failed = true;
}

/* Hat 1 kullanimda ve RF verisi var; her ailenin IOA'si taban + faz. Batarya IOA'si tanimli, alarm aktif; DIN 0x05. */
static void init_station_with_data(uint32_t periodic_interval_s)
{
    iec104_config_t config = make_config();
    power_line_t   *line   = use_line_1();

    for (uint32_t phase = 0U; phase < (uint32_t)PHASE_MAX; phase++)
    {
        line->iec104.anlik_akim[phase]           = iec104_make_ioa_3byte(CURRENT_IOA + phase);
        line->iec104.enerji_varyok[phase]        = iec104_make_ioa_3byte(ENERGY_IOA + phase);
        line->iec104.yuk_akimi_varyok[phase]     = iec104_make_ioa_3byte(LOAD_IOA + phase);
        line->iec104.rf_haberlesme_varyok[phase] = iec104_make_ioa_3byte(RF_IOA + phase);
        line->iec104.trip_failed[phase]          = iec104_make_ioa_3byte(TRIP_FAILED_IOA + phase);
    }

    set_rf_line_data(1U);
    set_battery_alarms(BATTERY_ALARM);
    product.din_states              = DIN_STATES;
    config.periodical_send_interval = periodic_interval_s;
    config.ioa_aku_uyarisi          = iec104_make_ioa_3byte(BATTERY_IOA);
    init_station(&config);
}

/* Aktarimi baslatir, verilen QOI ile sorgu gonderir ve poll cagirir. Sorgunun ilk yanitinin N(S) degerini
 * dondurur: baslangicta M_EI ve batarya tanimliysa batarya uyarisi gonderilmistir. */
static uint16_t interrogate(uint8_t qoi)
{
    uint8_t interrogation[16];

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    /* Ilk cerceve STARTDT_CON'dur; kalanlar I cercevesidir. */
    const uint16_t first_sequence = (uint16_t)(transport.frame_count - 1U);

    transport.frame_count = 0U;
    make_i_frame(interrogation, 0U, 100U, 0U, qoi);
    receive(interrogation, sizeof(interrogation));
    iec104_station_poll();

    return first_sequence;
}

/* Veri cercevesi: tip, COT, nesne sayisi, ilk IOA ve APDU boyu (nesne basina object_len bayt). */
static void assert_data_frame(size_t index, uint8_t type_id, uint8_t cot, uint8_t object_count, uint32_t first_ioa)
{
    const uint8_t *frame = transport.frames[index];

    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT8(type_id, frame[6]);
    TEST_ASSERT_EQUAL_UINT8(object_count, frame[7]);
    TEST_ASSERT_EQUAL_UINT8(cot, frame[8]);
    TEST_ASSERT_EQUAL_UINT8(STATION_ADDRESS, frame[10]);
    TEST_ASSERT_EQUAL_UINT32(first_ioa, (uint32_t)frame[12] | ((uint32_t)frame[13] << 8U) |
                                        ((uint32_t)frame[14] << 16U));
}

/* Veri cercevesindeki nesnelerin IOA'lari first_ioa'dan baslayarak birer artar; object_len nesne boyudur. */
static void assert_object_ioas(size_t frame_index, size_t first_object, size_t object_count, size_t object_len,
                               uint32_t first_ioa)
{
    const uint8_t *frame = transport.frames[frame_index];

    for (size_t i = 0U; i < object_count; i++)
    {
        const uint8_t *object = &frame[12U + ((first_object + i) * object_len)];

        TEST_ASSERT_EQUAL_UINT32(first_ioa + (uint32_t)i, (uint32_t)object[0] | ((uint32_t)object[1] << 8U) |
                                                          ((uint32_t)object[2] << 16U));
    }
}

/* Nesnelerin offset konumundaki baytlari (SIQ veya QDS) first_object'ten itibaren expected ile ayni. */
static void assert_object_bytes(size_t frame_index, size_t first_object, size_t object_len, size_t offset,
                                const uint8_t *expected, size_t object_count)
{
    const uint8_t *frame = transport.frames[frame_index];

    for (size_t i = 0U; i < object_count; i++) {
        TEST_ASSERT_EQUAL_HEX8(expected[i], frame[12U + ((first_object + i) * object_len) + offset]);
    }
}

/* Nesnelerin offset konumundaki zaman etiketleri first_object'ten itibaren expected ile ayni. */
static void assert_object_times(size_t frame_index, size_t first_object, size_t object_len, size_t offset,
                                const uint8_t *const *expected, size_t object_count)
{
    const uint8_t *frame = transport.frames[frame_index];

    for (size_t i = 0U; i < object_count; i++) {
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected[i], &frame[12U + ((first_object + i) * object_len) + offset],
                                     IEC104_CP56TIME2A_LEN);
    }
}

/* Olcum nesnelerinin float degerleri first_object'ten itibaren expected ile ayni (Cortex-M ve host little-endian). */
static void assert_object_values(size_t frame_index, size_t first_object, size_t object_len, const float *expected,
                                 size_t object_count)
{
    const uint8_t *frame = transport.frames[frame_index];

    for (size_t i = 0U; i < object_count; i++)
    {
        float value = 0.0f;

        (void)memcpy(&value, &frame[12U + ((first_object + i) * object_len) + MEASURED_VALUE_OFFSET], sizeof(value));
        TEST_ASSERT_EQUAL_FLOAT(expected[i], value);
    }
}

/* Hat 2'yi de kullanima alir; her ailenin IOA'si taban + 10 + faz. RF verisi hat 1 ile ayni desende. */
static void use_line_2_with_data(void)
{
    breaker_t *breaker = nvram_get_breaker_rw();

    (void)memset(&breaker->line[2].iec104, 0, sizeof(breaker->line[2].iec104));
    breaker->line[2].iec104.in_use = 1U;
    for (uint32_t phase = 0U; phase < (uint32_t)PHASE_MAX; phase++)
    {
        breaker->line[2].iec104.anlik_akim[phase]           = iec104_make_ioa_3byte(CURRENT_IOA + 10U + phase);
        breaker->line[2].iec104.enerji_varyok[phase]        = iec104_make_ioa_3byte(ENERGY_IOA + 10U + phase);
        breaker->line[2].iec104.yuk_akimi_varyok[phase]     = iec104_make_ioa_3byte(LOAD_IOA + 10U + phase);
        breaker->line[2].iec104.rf_haberlesme_varyok[phase] = iec104_make_ioa_3byte(RF_IOA + 10U + phase);
        breaker->line[2].iec104.trip_failed[phase]          = iec104_make_ioa_3byte(TRIP_FAILED_IOA + 10U + phase);
    }

    set_rf_line_data(2U);
}

/**
 * @brief Istasyon sorgusu butun veri kumelerini zaman etiketsiz tiplerle, eski motorun sirasiyla gonderir.
 * On kosul: Hat 1 kullanimda ve fazlari farkli RF verisi tasiyor; batarya alarmi aktif; DIN 0x05.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON; akim M_ME_NC_1 (3 olcum); enerji, yuk akimi, RF ve acma basarisiz M_SP_NA_1 (3'er nokta);
 *           batarya M_SP_NA_1 (1 nokta, SIQ 0x01); DIN M_SP_NA_1 (4 nokta); ACT_TERM. Veri COT'u 20. Her fazin
 *           degeri ve kalitesi kendi RF verisinden gelir: akim 10.5/11.5/12.5 A, cevrim disi faz 2 IV ve NT.
 * Kaynak:   Eski iec104.c poll_interrogation() ve send_live_snapshot(): QOI 20'de zaman etiketi gonderilmez.
 *           Kalite kurallari eski read_anlik_akim(), read_rf_flag(), read_rf_haberlesme_varyok(), read_trip_failed().
 */
void test_station_interrogation_sends_all_data_sets_untimed(void)
{
    const float   currents[PHASE_MAX] = {10.5f, 11.5f, 12.5f};
    const uint8_t din_siq[]           = {0x01U, 0x00U, 0x01U, 0x00U};

    init_station_with_data(0U);
    const uint16_t first_sequence = interrogate(20U);

    TEST_ASSERT_EQUAL_UINT(9U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x07U);
    assert_data_frame(1U, 13U, 20U, 3U, CURRENT_IOA);
    TEST_ASSERT_EQUAL_UINT8(4U + 6U + (3U * MEASURED_LEN), transport.frames[1][1]);
    assert_object_ioas(1U, 0U, 3U, MEASURED_LEN, CURRENT_IOA);
    assert_object_values(1U, 0U, MEASURED_LEN, currents, PHASE_MAX);
    assert_object_bytes(1U, 0U, MEASURED_LEN, QDS_OFFSET, current_qds, PHASE_MAX);
    assert_data_frame(2U, 1U, 20U, 3U, ENERGY_IOA);
    assert_object_bytes(2U, 0U, SIQ_LEN, SIQ_OFFSET, energy_siq, PHASE_MAX);
    assert_data_frame(3U, 1U, 20U, 3U, LOAD_IOA);
    assert_object_bytes(3U, 0U, SIQ_LEN, SIQ_OFFSET, load_siq, PHASE_MAX);
    assert_data_frame(4U, 1U, 20U, 3U, RF_IOA);
    assert_object_bytes(4U, 0U, SIQ_LEN, SIQ_OFFSET, rf_siq, PHASE_MAX);
    assert_data_frame(5U, 1U, 20U, 3U, TRIP_FAILED_IOA);
    assert_object_bytes(5U, 0U, SIQ_LEN, SIQ_OFFSET, trip_siq, PHASE_MAX);
    assert_data_frame(6U, 1U, 20U, 1U, BATTERY_IOA);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[6][15]);
    assert_data_frame(7U, 1U, 20U, 4U, IEC104_DIN_IOA_FIRST);
    assert_object_bytes(7U, 0U, SIQ_LEN, SIQ_OFFSET, din_siq, sizeof(din_siq));
    assert_i_frame(8U, (uint16_t)(first_sequence + 8U), 1U, 100U, 0x0AU);
}

/**
 * @brief Grup 1 sorgusu yalniz anlik akimlari, zaman etiketli M_ME_TF_1 ile gonderir.
 * On kosul: Hat 1 kullanimda ve fazlari farkli RF verisi tasiyor.
 * Yontem:   QOI=21 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON, uc olcumlu tek M_ME_TF_1 (COT 21) ve ACT_TERM. Degerler 10.5/11.5/12.5 A, kalite 0/0/0xC0,
 *           zaman RF verisinin alinma zamani.
 * Kaynak:   Eski iec104.c poll_interrogation(): QOI_GROUP_1 siniri MAX_POWER_LINE_COUNT (yalniz akim ailesi).
 */
void test_group_1_interrogation_sends_only_timed_currents(void)
{
    const float          currents[PHASE_MAX] = {10.5f, 11.5f, 12.5f};
    const uint8_t *const times[PHASE_MAX]    = {data_time, data_time, data_time};

    init_station_with_data(0U);
    const uint16_t first_sequence = interrogate(21U);

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x07U);
    assert_data_frame(1U, 36U, 21U, 3U, CURRENT_IOA);
    TEST_ASSERT_EQUAL_UINT8(4U + 6U + (3U * MEASURED_TIMED_LEN), transport.frames[1][1]);
    assert_object_ioas(1U, 0U, 3U, MEASURED_TIMED_LEN, CURRENT_IOA);
    assert_object_values(1U, 0U, MEASURED_TIMED_LEN, currents, PHASE_MAX);
    assert_object_bytes(1U, 0U, MEASURED_TIMED_LEN, QDS_OFFSET, current_qds, PHASE_MAX);
    assert_object_times(1U, 0U, MEASURED_TIMED_LEN, QDS_TIME_OFFSET, times, PHASE_MAX);
    assert_i_frame(2U, (uint16_t)(first_sequence + 2U), 1U, 100U, 0x0AU);
}

/**
 * @brief Grup 2 sorgusu DIN disindaki durum kumelerini zaman etiketli tiplerle gonderir; batarya M_SP_NA_1 kalir.
 * On kosul: Hat 1 kullanimda ve fazlari farkli RF verisi tasiyor.
 * Yontem:   QOI=22 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON; enerji, yuk akimi, RF ve acma basarisiz icin M_SP_TB_1 (3'er nokta, alinma zamaniyla);
 *           batarya M_SP_NA_1; ACT_TERM. Akim ve DIN gonderilmez.
 * Kaynak:   Eski iec104.c poll_interrogation(): grup 2 akim turunu atlayarak baslar (next = MAX_POWER_LINE_COUNT);
 *           DIN yalniz QOI_STATION'da. Acma basarisiz ailesi her zaman okunur (eski read_trip_failed() kayitliydi).
 */
void test_group_2_interrogation_sends_timed_states_without_din(void)
{
    const uint8_t *const times[PHASE_MAX] = {data_time, data_time, data_time};

    init_station_with_data(0U);
    const uint16_t first_sequence = interrogate(22U);

    TEST_ASSERT_EQUAL_UINT(7U, transport.frame_count);
    assert_data_frame(1U, 30U, 22U, 3U, ENERGY_IOA);
    assert_object_bytes(1U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, energy_siq, PHASE_MAX);
    assert_object_times(1U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, times, PHASE_MAX);
    assert_data_frame(2U, 30U, 22U, 3U, LOAD_IOA);
    assert_object_bytes(2U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, load_siq, PHASE_MAX);
    assert_data_frame(3U, 30U, 22U, 3U, RF_IOA);
    assert_object_bytes(3U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, rf_siq, PHASE_MAX);
    assert_object_times(3U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, times, PHASE_MAX);
    assert_data_frame(4U, 30U, 22U, 3U, TRIP_FAILED_IOA);
    assert_object_bytes(4U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, trip_siq, PHASE_MAX);
    assert_object_times(4U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, times, PHASE_MAX);
    assert_data_frame(5U, 1U, 22U, 1U, BATTERY_IOA);
    assert_i_frame(6U, (uint16_t)(first_sequence + 6U), 1U, 100U, 0x0AU);
}

/**
 * @brief Kullanilan hat ve batarya yoksa istasyon sorgusunda yalniz DIN gider ve sorgu olumlu biter.
 * On kosul: Varsayilan istasyon: kullanilan hat yok, batarya IOA'si 0; girisler kapali.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON, dort noktali DIN M_SP_NA_1 (hepsi 0) ve olumlu ACT_TERM; RF servisi cagrilmaz.
 * Kaynak:   Eski iec104.c: kullanilmayan hat ve tanimsiz batarya atlanir; DIN girisleri her zaman okunur.
 */
void test_station_interrogation_without_line_data_sends_only_din(void)
{
    const uint8_t din_siq[] = {0x00U, 0x00U, 0x00U, 0x00U};

    const uint16_t first_sequence = interrogate(20U);

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x07U);
    assert_data_frame(1U, 1U, 20U, 4U, IEC104_DIN_IOA_FIRST);
    assert_object_bytes(1U, 0U, SIQ_LEN, SIQ_OFFSET, din_siq, sizeof(din_siq));
    assert_i_frame(2U, (uint16_t)(first_sequence + 2U), 1U, 100U, 0x0AU);
    TEST_ASSERT_EQUAL_UINT32(0U, product.battery_read_count);
}

/**
 * @brief Akim noktasinin degeri ve kalitesi RF canli verisinin durumuna gore belirlenir.
 * On kosul: Hat 1 ve hat 2 kullanimda. Hat 1: faz 0 icin RF verisi yok; faz 1 olcumu gecersiz (cevrim ici);
 *           faz 2 cevrim disi, olcum gecerli. Hat 2: faz 0 veri var ama canli veri yok; faz 1 alinma zamani bozuk
 *           (dakika 60); faz 2 alinma saati bilinmiyor (IV=1).
 * Yontem:   QOI=21 ile C_IC_NA_1 gonder.
 * Beklenen: Alti olcumlu M_ME_TF_1. Hat 1: 0 A QDS 0x80 IV zaman; 0 A QDS 0x80 alinma zamani; 12.5 A QDS 0xC0
 *           alinma zamani. Hat 2: 0 A QDS 0x80 IV zaman; 21.5 A QDS 0 IV zaman; 22.5 A QDS 0 IV zaman.
 * Kaynak:   Eski read_anlik_akim(): canli veri yoksa 0, IV ve IV zaman; deger current_valid ? amps : 0; IV
 *           !current_valid veya cevrim disi; NT cevrim disi. Bilinmeyen alinma saati olcumu gecersiz yapmaz.
 *           Bozuk alanli etiketin IV=1'e cevrilmesi istasyon modulu kararidir (nesne atlanmasin).
 */
void test_current_quality_follows_rf_live_data(void)
{
    static const uint8_t bad_time[IEC104_CP56TIME2A_LEN] = {0x10U, 0x27U, 60U, 12U, 15U, 6U, 26U};
    const float          currents[] = {0.0f, 0.0f, 12.5f, 0.0f, 21.5f, 22.5f};
    const uint8_t        qds[]      = {0x80U, 0x80U, 0xC0U, 0x80U, 0x00U, 0x00U};
    const uint8_t *const times[]    = {invalid_time, data_time, data_time, invalid_time, invalid_time, invalid_time};

    init_station_with_data(0U);
    use_line_2_with_data();
    product.has_rf[1][0] = false;
    set_rf_live(1U, 1U, data_time)->current_valid = false;
    set_rf_live(1U, 2U, data_time)->is_online     = false;
    set_rf_live(2U, 0U, data_time)->has_live      = false;
    (void)set_rf_live(2U, 1U, bad_time);
    set_rf_live(2U, 2U, data_time)->received_time.iv_bit = 1U;

    (void)interrogate(21U);
    nvram_get_breaker_rw()->line[2].iec104.in_use = 0U;

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_data_frame(1U, 36U, 21U, 6U, CURRENT_IOA);
    assert_object_ioas(1U, 3U, 3U, MEASURED_TIMED_LEN, CURRENT_IOA + 10U);
    assert_object_values(1U, 0U, MEASURED_TIMED_LEN, currents, sizeof(qds));
    assert_object_bytes(1U, 0U, MEASURED_TIMED_LEN, QDS_OFFSET, qds, sizeof(qds));
    assert_object_times(1U, 0U, MEASURED_TIMED_LEN, QDS_TIME_OFFSET, times, sizeof(qds));
}

/**
 * @brief Durum ailelerinin degeri, kalitesi ve zamani RF verisinin durumuna gore aileye ozgu kuralla belirlenir.
 * On kosul: Hat 1 ve hat 2 kullanimda. Hat 1: faz 0 sayac duraksadi (uptime_stalled), bayraklar 0x03; faz 1 veri
 *           var ama canli veri yok, acma basarisiz; faz 2 RF verisi yok. Hat 2: faz 0 cevrim disi, enerji bayragi;
 *           faz 1 cevrim ici, yuk bayragi, alinma saati bilinmiyor (IV=1), acma basarisiz; faz 2 RF verisi yok.
 * Yontem:   QOI=22 ile C_IC_NA_1 gonder.
 * Beklenen: Enerji 81 80 80 C1 00 80; yuk 81 80 80 C0 01 80; RF 01 80 80 40 01 80; acma basarisiz 00 01 80 00 81 80.
 *           Canli veri yoksa ve veri yoksa zaman IV; acma basarisiz canli veri yokken RTC zamanini tasir.
 * Kaynak:   Eski read_rf_flag(): uptime_stalled IV, cevrim disi IV+NT. read_rf_haberlesme_varyok(): deger
 *           cevrim ici bilgisi, cevrim disi yalniz NT. read_trip_failed(): canli veri gerekmez, zaman
 *           has_live ? alinma : cp56time2a_now(), IV yalniz zamanin IV biti.
 */
void test_state_quality_follows_rf_live_data(void)
{
    const uint8_t        energy[]      = {0x81U, 0x80U, 0x80U, 0xC1U, 0x00U, 0x80U};
    const uint8_t        load[]        = {0x81U, 0x80U, 0x80U, 0xC0U, 0x01U, 0x80U};
    const uint8_t        rf[]          = {0x01U, 0x80U, 0x80U, 0x40U, 0x01U, 0x80U};
    const uint8_t        trip_failed[] = {0x00U, 0x01U, 0x80U, 0x00U, 0x81U, 0x80U};
    const uint8_t *const live_times[]  = {data_time, invalid_time, invalid_time, data_time, invalid_time,
                                          invalid_time};
    const uint8_t *const trip_times[]  = {data_time, rtc_time, invalid_time, data_time, invalid_time, invalid_time};

    init_station_with_data(0U);
    use_line_2_with_data();

    rf_phase_data_t *stalled = set_rf_live(1U, 0U, data_time);
    stalled->live.flags      = LIVE_FLAG_ENERGY | LIVE_FLAG_LOAD;
    stalled->uptime_stalled  = true;

    /* Canli veri yokken diger alanlar dolu olsa da kullanilmamali. */
    rf_phase_data_t *no_live = set_rf_live(1U, 1U, data_time);
    no_live->live.flags      = LIVE_FLAG_ENERGY | LIVE_FLAG_LOAD;
    no_live->has_live        = false;
    no_live->trip_failed     = true;

    product.has_rf[1][2] = false;

    rf_phase_data_t *offline = set_rf_live(2U, 0U, data_time);
    offline->live.flags      = LIVE_FLAG_ENERGY;
    offline->is_online       = false;

    rf_phase_data_t *unknown_clock      = set_rf_live(2U, 1U, data_time);
    unknown_clock->live.flags           = LIVE_FLAG_LOAD;
    unknown_clock->received_time.iv_bit = 1U;
    unknown_clock->trip_failed          = true;

    product.has_rf[2][2] = false;

    (void)interrogate(22U);
    nvram_get_breaker_rw()->line[2].iec104.in_use = 0U;

    TEST_ASSERT_EQUAL_UINT(7U, transport.frame_count);
    assert_data_frame(1U, 30U, 22U, 6U, ENERGY_IOA);
    assert_object_ioas(1U, 3U, 3U, SIQ_TIMED_LEN, ENERGY_IOA + 10U);
    assert_object_bytes(1U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, energy, sizeof(energy));
    assert_object_times(1U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, live_times, sizeof(energy));
    assert_data_frame(2U, 30U, 22U, 6U, LOAD_IOA);
    assert_object_bytes(2U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, load, sizeof(load));
    assert_object_times(2U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, live_times, sizeof(load));
    assert_data_frame(3U, 30U, 22U, 6U, RF_IOA);
    assert_object_bytes(3U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, rf, sizeof(rf));
    assert_object_times(3U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, live_times, sizeof(rf));
    assert_data_frame(4U, 30U, 22U, 6U, TRIP_FAILED_IOA);
    assert_object_bytes(4U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, trip_failed, sizeof(trip_failed));
    assert_object_times(4U, 0U, SIQ_TIMED_LEN, SIQ_TIME_OFFSET, trip_times, sizeof(trip_failed));
}

/**
 * @brief DIN IOA'si baska bir noktayla cakisiyorsa sorguda DIN gonderilmez.
 * On kosul: Hat 1'in akim IOA'si ilk DIN IOA'siyla ayni.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: Son veri cercevesi batarya; DIN cercevesi yok; sorgu olumlu biter.
 * Kaynak:   Eski iec104_send_din_states(): configured_ioa_overlaps() dogruysa DIN atlanir.
 */
void test_station_interrogation_skips_din_on_ioa_overlap(void)
{
    init_station_with_data(0U);
    use_line_1()->iec104.anlik_akim[0] = iec104_make_ioa_3byte(IEC104_DIN_IOA_FIRST);
    const uint16_t first_sequence = interrogate(20U);

    TEST_ASSERT_EQUAL_UINT(8U, transport.frame_count);
    assert_data_frame(6U, 1U, 20U, 1U, BATTERY_IOA);
    assert_i_frame(7U, (uint16_t)(first_sequence + 7U), 1U, 100U, 0x0AU);
}

/* ---- Periyodik ve kendiliginden gonderim ---- */

/* Aktarimi baslatir; STARTDT_CON, M_EI ve varsa batarya uyarisi kayitlardan silinir. */
static void start_with_data(void)
{
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    transport.frame_count = 0U;
}

/**
 * @brief Periyodik yayin aralik dolunca akim, enerji, yuk akimi ve RF ailelerini COT 3 ile gonderir.
 * On kosul: Hat 1 kullanimda, aralik 2 s, aktarim basladi.
 * Yontem:   Bir tick ve poll; ikinci tick ve poll; tekrar poll; iki tick daha ve poll.
 * Beklenen: Ilk tick'te cerceve yok. Aralik dolunca M_ME_TF_1 ve uc M_SP_TB_1 (ucer nesne); acma basarisiz ailesi
 *           yok. Sayac sifirlandigi icin hemen ardindan gelen poll gondermez; yeni aralik dolunca yayin yinelenir.
 * Kaynak:   Eski iec104.c iec104_send_periodic_update(): PERIODIC_CURRENT, _ENERGY, _LOAD, _RF; sayac yayin
 *           bitince sifirlanir.
 */
void test_periodic_update_sends_line_data_after_interval(void)
{
    init_station_with_data(2U);
    start_with_data();

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 3U, CURRENT_IOA);
    assert_data_frame(1U, 30U, 3U, 3U, ENERGY_IOA);
    assert_data_frame(2U, 30U, 3U, 3U, LOAD_IOA);
    assert_data_frame(3U, 30U, 3U, 3U, RF_IOA);

    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);

    iec104_station_tick();
    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(8U, transport.frame_count);
    assert_data_frame(4U, 36U, 3U, 3U, CURRENT_IOA);
}

/**
 * @brief Periyodik sayac baglantinin ilk STARTDT'sinden once islemez.
 * On kosul: Hat 1 kullanimda, aralik 2 s; baglanti yok.
 * Yontem:   Bes tick; STARTDT ve poll; bir tick ve poll; ikinci tick ve poll.
 * Beklenen: STARTDT turunda ve ilk tick'te M_ME_TF_1 gitmez; yayin STARTDT'den iki tick sonra baslar.
 * Kaynak:   Eski iec104.c iec104_tick(): session_started degilse sayaclar islemez.
 */
void test_periodic_interval_starts_at_first_startdt(void)
{
    init_station_with_data(2U);
    for (uint8_t i = 0U; i < 5U; i++) {
        iec104_station_tick();
    }

    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();
    iec104_station_tick();
    iec104_station_poll();

    /* STARTDT_CON, M_EI ve batarya uyarisi; periyodik veri yok. */
    const size_t start_frame_count = transport.frame_count;

    TEST_ASSERT_EQUAL_UINT(3U, start_frame_count);
    TEST_ASSERT_EQUAL_UINT8(1U, transport.frames[2][6]);

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(start_frame_count + 4U, transport.frame_count);
    assert_data_frame(start_frame_count, 36U, 3U, 3U, CURRENT_IOA);
}

/**
 * @brief Periyodik sayac STOPDT sirasinda islemeye devam eder; yayin aktarim yeniden baslayinca gider.
 * On kosul: Hat 1 kullanimda, aralik 2 s; aktarim basladi ve gonderilen cerceveler onaylandi.
 * Yontem:   STOPDT_ACT al; iki tick ve poll; sonra STARTDT_ACT al ve poll.
 * Beklenen: Aktarim kapaliyken veri gitmez. STARTDT'den sonraki ilk turda, yeni tick beklenmeden periyodik yayin
 *           gider (STARTDT_CON ve dort veri cercevesi).
 * Kaynak:   Eski iec104.c iec104_tick(): sayac session_started ile islemeye devam eder; STOPDT onu sifirlamaz.
 */
void test_periodic_interval_keeps_counting_during_stopdt(void)
{
    static const uint8_t stopdt_con[] = {0x68U, 0x04U, 0x23U, 0x00U, 0x00U, 0x00U};

    init_station_with_data(2U);
    start_with_data();
    acknowledge(2U);

    receive(stopdt_act, sizeof(stopdt_act));
    iec104_station_poll();
    TEST_ASSERT_FALSE(iec104_station_is_link_active());

    iec104_station_tick();
    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[0], sizeof(stopdt_con));

    transport.frame_count = 0U;
    receive(startdt_act, sizeof(startdt_act));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_data_frame(1U, 36U, 3U, 3U, CURRENT_IOA);
    assert_data_frame(4U, 30U, 3U, 3U, RF_IOA);
}

/**
 * @brief Iki hat kullanimdayken bir aile tek ASDU'da, hat sirasiyla gider.
 * On kosul: Hat 1 ve hat 2 kullanimda; hat 2'nin akim IOA'lari CURRENT_IOA + 10 + faz. Aralik 1 s.
 * Yontem:   Tick ve poll.
 * Beklenen: Ilk cerceve alti olcumlu M_ME_TF_1; ilk uc IOA ve deger hat 1'e (10.5/11.5/12.5 A), sonraki uc IOA ve
 *           deger hat 2'ye (20.5/21.5/22.5 A) ait.
 * Kaynak:   Istasyon modulu karari: aile basina tek veri kumesi. Eski motor hat basina ayri ASDU gonderirdi.
 */
void test_periodic_update_packs_lines_in_order(void)
{
    const float currents[] = {10.5f, 11.5f, 12.5f, 20.5f, 21.5f, 22.5f};

    init_station_with_data(1U);
    use_line_2_with_data();

    start_with_data();
    iec104_station_tick();
    iec104_station_poll();
    nvram_get_breaker_rw()->line[2].iec104.in_use = 0U;

    assert_data_frame(0U, 36U, 3U, 6U, CURRENT_IOA);
    TEST_ASSERT_EQUAL_UINT8(4U + 6U + (6U * 15U), transport.frames[0][1]);
    assert_object_ioas(0U, 0U, 3U, 15U, CURRENT_IOA);
    assert_object_ioas(0U, 3U, 3U, 15U, CURRENT_IOA + 10U);
    assert_object_values(0U, 0U, MEASURED_TIMED_LEN, currents, sizeof(currents) / sizeof(currents[0]));
}

/**
 * @brief Iki hat kullanimdayken RF durumu gonderimi once butun RF, sonra butun acma basarisiz noktalarini yazar.
 * On kosul: Hat 1 ve hat 2 kullanimda ve RF verisi var; aktarim basladi.
 * Yontem:   iec104_station_send_rf_communication_states() cagir.
 * Beklenen: true; iki M_SP_TB_1, altisar nokta. Ilki RF (hat 1, hat 2), ikincisi acma basarisiz (hat 1, hat 2);
 *           her noktanin SIQ'su kendi hat ve fazinin verisinden gelir.
 * Kaynak:   Istasyon modulu karari: aile basina tek veri kumesi. Eski motor faz basina RF ve acma basarisiz
 *           noktalarini art arda yazardi.
 */
void test_send_rf_communication_states_packs_lines_in_order(void)
{
    init_station_with_data(0U);
    use_line_2_with_data();

    start_with_data();
    const bool is_sent = iec104_station_send_rf_communication_states();

    nvram_get_breaker_rw()->line[2].iec104.in_use = 0U;

    TEST_ASSERT_TRUE(is_sent);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 6U, RF_IOA);
    assert_object_ioas(0U, 0U, 3U, 11U, RF_IOA);
    assert_object_ioas(0U, 3U, 3U, 11U, RF_IOA + 10U);
    assert_object_bytes(0U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, rf_siq, PHASE_MAX);
    assert_object_bytes(0U, 3U, SIQ_TIMED_LEN, SIQ_OFFSET, rf_siq, PHASE_MAX);
    assert_data_frame(1U, 30U, 3U, 6U, TRIP_FAILED_IOA);
    assert_object_ioas(1U, 0U, 3U, 11U, TRIP_FAILED_IOA);
    assert_object_ioas(1U, 3U, 3U, 11U, TRIP_FAILED_IOA + 10U);
    assert_object_bytes(1U, 0U, SIQ_TIMED_LEN, SIQ_OFFSET, trip_siq, PHASE_MAX);
    assert_object_bytes(1U, 3U, SIQ_TIMED_LEN, SIQ_OFFSET, trip_siq, PHASE_MAX);
}

/**
 * @brief TX bir aileyi reddederse periyodik yayin kaldigi aileden surer; gonderilen aile yinelenmez.
 * On kosul: Aralik 1 s. Tasima M_SP_TB_1 cercevelerini reddediyor.
 * Yontem:   Tick ve poll; sonra reddi kaldir ve poll.
 * Beklenen: Ilk poll yalniz M_ME_TF_1 gonderir. Ikinci poll enerji, yuk akimi ve RF ailelerini gonderir; akim
 *           yeniden gitmez.
 * Kaynak:   Eski iec104.c: periodic_next reddedilen ailede bekler.
 */
void test_periodic_update_resumes_after_tx_reject(void)
{
    init_station_with_data(1U);
    start_with_data();
    transport.rejected_type_id = 30U;

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 3U, CURRENT_IOA);

    transport.rejected_type_id = 0U;
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_data_frame(1U, 30U, 3U, 3U, ENERGY_IOA);
    assert_data_frame(3U, 30U, 3U, 3U, RF_IOA);
}

/**
 * @brief Periyodik yayin ile RF durumu yayini ayri ilerler; biri digerinin kaldigi yeri bozmaz.
 * On kosul: Aralik 1 s. Tasima M_SP_TB_1 cercevelerini reddediyor.
 * Yontem:   Tick ve poll; RF durumu gonderimini dene; reddi kaldir, RF durumu gonderimini yinele; poll.
 * Beklenen: Periyodik yayin akimi gonderip enerji ailesinde bekler. RF gonderimi once false doner, sonra RF ve
 *           acma basarisiz ailelerini gonderip true doner. Ardindan periyodik yayin enerji ailesinden surer; akim
 *           yinelenmez.
 * Kaynak:   iec104_publish(): ayri yapilarla yurutulen yayinlar birbirinden bagimsiz ilerler.
 */
void test_periodic_and_rf_publish_progress_independently(void)
{
    init_station_with_data(1U);
    start_with_data();
    transport.rejected_type_id = 30U;

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_FALSE(iec104_station_send_rf_communication_states());
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 3U, CURRENT_IOA);

    transport.rejected_type_id = 0U;
    TEST_ASSERT_TRUE(iec104_station_send_rf_communication_states());
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_data_frame(1U, 30U, 3U, 3U, RF_IOA);
    assert_data_frame(2U, 30U, 3U, 3U, TRIP_FAILED_IOA);

    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(6U, transport.frame_count);
    assert_data_frame(3U, 30U, 3U, 3U, ENERGY_IOA);
    assert_data_frame(4U, 30U, 3U, 3U, LOAD_IOA);
    assert_data_frame(5U, 30U, 3U, 3U, RF_IOA);
}

/**
 * @brief Soket resetinden sonra yarim kalan periyodik yayin surmez; yeni baglantida yayin bastan baslar.
 * On kosul: Aralik 1 s. Tasima M_SP_TB_1 cercevelerini reddettigi icin yayin enerji ailesinde bekliyor.
 * Yontem:   iec104_station_reset(); reddi kaldir; yeni STARTDT ve poll; tick ve poll.
 * Beklenen: Yeni baglantinin ilk turunda veri cercevesi yok (sayac sifirlandi). Aralik dolunca dort aile akimdan
 *           baslayarak gider.
 * Kaynak:   iec104_publish_t notu: "cagiran baglanti kapandiginda yapiyi sifirlar".
 */
void test_reset_restarts_periodic_publish_from_first_data_set(void)
{
    init_station_with_data(1U);
    start_with_data();
    transport.rejected_type_id = 30U;
    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    iec104_station_reset();
    transport.rejected_type_id = 0U;
    start_with_data();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 3U, CURRENT_IOA);
    assert_data_frame(1U, 30U, 3U, 3U, ENERGY_IOA);
    assert_data_frame(3U, 30U, 3U, 3U, RF_IOA);
}

/**
 * @brief Aralik 0 ise periyodik yayin kapalidir.
 * On kosul: Hat 1 kullanimda, aralik 0, aktarim basladi.
 * Yontem:   Bes tick ve poll.
 * Beklenen: Cerceve gitmez.
 * Kaynak:   Eski iec104.c: periodical_send_interval 0 ise yayin yapilmaz.
 */
void test_periodic_update_is_disabled_with_zero_interval(void)
{
    init_station_with_data(0U);
    start_with_data();

    for (uint8_t i = 0U; i < 5U; i++) {
        iec104_station_tick();
    }

    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief iec104_station_send_din_states() kapi acikken dort DIN noktasini M_SP_NA_1 ile gonderir.
 * On kosul: Dijital giris durumu 0x05.
 * Yontem:   Aktarim baslamadan ve basladiktan sonra cagir.
 * Beklenen: Baslamadan once false ve cerceve yok. Sonra true; tek cerceve, COT 3, dort nokta, ilk IOA 10004,
 *           degerler 1, 0, 1, 0.
 * Kaynak:   Eski iec104_send_din_states(): kapi kapaliyken false; replay sureci sonucu izler.
 */
void test_send_din_states_reports_current_inputs(void)
{
    init_station_with_data(0U);

    TEST_ASSERT_FALSE(iec104_station_send_din_states());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    start_with_data();
    TEST_ASSERT_TRUE(iec104_station_send_din_states());

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 1U, 3U, 4U, IEC104_DIN_IOA_FIRST);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[0][15]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, transport.frames[0][19]);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[0][23]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, transport.frames[0][27]);
}

/**
 * @brief DIN IOA'si baska bir noktayla cakisiyorsa iec104_station_send_din_states() gonderecek veri olmadigi icin
 *        true doner.
 * On kosul: Hat 1'in akim IOA'si ilk DIN IOA'siyla ayni; aktarim basladi.
 * Yontem:   Cagir.
 * Beklenen: true; cerceve yok.
 * Kaynak:   Eski iec104_send_din_states(): configured_ioa_overlaps() dogruysa gonderilecek veri yoktur ve true doner.
 */
void test_send_din_states_on_ioa_overlap_has_nothing_to_send(void)
{
    init_station_with_data(0U);
    use_line_1()->iec104.anlik_akim[0] = iec104_make_ioa_3byte(IEC104_DIN_IOA_FIRST);
    start_with_data();

    TEST_ASSERT_TRUE(iec104_station_send_din_states());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief iec104_station_send_rf_communication_states() RF ve acma basarisiz ailelerini gonderir; ret sonrasi surer.
 * On kosul: Hat 1 kullanimda ve RF verisi var.
 * Yontem:   Aktarim baslamadan cagir; basladiktan sonra M_SP_TB_1 reddedilirken ve ret kalkinca cagir.
 * Beklenen: Baslamadan once ve ret sirasinda false, cerceve yok. Sonra true; iki M_SP_TB_1 (COT 3, ucer nokta):
 *           once RF, sonra acma basarisiz.
 * Kaynak:   Eski iec104_send_rf_communication_states(): tamamlaninca true; rf_snapshot_next ile surer.
 */
void test_send_rf_communication_states_sends_rf_and_trip_failed(void)
{
    init_station_with_data(0U);
    TEST_ASSERT_FALSE(iec104_station_send_rf_communication_states());

    start_with_data();
    transport.rejected_type_id = 30U;
    TEST_ASSERT_FALSE(iec104_station_send_rf_communication_states());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.rejected_type_id = 0U;
    TEST_ASSERT_TRUE(iec104_station_send_rf_communication_states());
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 3U, RF_IOA);
    assert_data_frame(1U, 30U, 3U, 3U, TRIP_FAILED_IOA);
}

/* ---- Kalici kayitlarin SCADA onayina bagli teslimi ---- */

#define RECORD_ID   0x1234U

static struct
{
    size_t      call_count;
    uint16_t    record_id;
} record_ack;

static void on_record_ack(uint16_t record_id)
{
    record_ack.call_count++;
    record_ack.record_id = record_id;
}

/* Hat 1, faz 1 icin gecici ariza kaydi: 12.5 A, 250 ms, enerji var, yuk akimi yok. */
static iec104_event_record_t make_fault_record(void)
{
    iec104_event_record_t record = { .kind = IEC104_EVENT_FAULT };
    fault_log_t           fault  = {0};

    (void)memcpy(&fault.tm, data_time, sizeof(data_time));
    fault_log_set_current_amps(&fault, 12.5f);
    fault.fault_duration_ms = 250U;
    fault.info.feeder       = 1U;
    fault.info.phase        = 1U;
    fault.info.power_status = 1U;
    record.payload.fault    = fault;
    record_ack.call_count   = 0U;

    return record;
}

/**
 * @brief Ariza kaydi iki ASDU olarak gider ve yalniz ikinci ASDU'yu kapsayan onayla tamamlanir.
 * On kosul: Aktarim basladi; M_EI (N(S)=0) onaylanmadi.
 * Yontem:   Ariza kaydini ver; ikinci bir kayit dene; N(R)=2, sonra N(R)=3 ile onayla.
 * Beklenen: M_ME_TF_1 (akim, sure) ve M_SP_TB_1 (enerji, yuk akimi) COT 3 ile gider. Onay beklenirken ikinci kayit
 *           reddedilir. N(R)=2 ilk ASDU'yu kapsar, geri cagri gelmez; N(R)=3 ile kayit numarasiyla cagrilir.
 * Kaynak:   Eski iec104.c iec104_emit_event_record_tracked(), send_fault_record_me(), send_fault_record_sp().
 */
void test_fault_record_is_delivered_after_last_frame_ack(void)
{
    iec104_event_record_t record = make_fault_record();
    /* 12.5f = 0x41480000. */
    const uint8_t current_bytes[] = {0x00U, 0x00U, 0x48U, 0x41U, 0x00U};

    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_ariza_akimi_ioa(1U, 1U, 0U)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(current_bytes, &transport.frames[0][15], sizeof(current_bytes));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data_time, &transport.frames[0][20], sizeof(data_time));
    assert_data_frame(1U, 30U, 3U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_enerji_varyok_ioa(1U, 1U, 0U)));
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[1][15]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, transport.frames[1][12U + 11U + 3U]);

    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());
    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, 7U, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());

    acknowledge(3U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
    TEST_ASSERT_EQUAL_UINT16(RECORD_ID, record_ack.record_id);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());
}

/**
 * @brief k=1 iken ariza kaydinin ikinci ASDU'su pencere acilinca gider; kayit ondan sonra tamamlanir.
 * On kosul: k=1; aktarim basladi, M_EI pencereyi dolduruyor.
 * Yontem:   Kaydi ver; M_EI'yi onayla ve yeniden ver; N(R)=2, sonra N(R)=3 ile onayla.
 * Beklenen: Pencere doluyken kayit reddedilir ve hatta cerceve cikmaz. Sonra yalniz M_ME_TF_1 gider. N(R)=2
 *           pencereyi acar, M_SP_TB_1 gider ama geri cagri gelmez. N(R)=3 ile kayit tamamlanir.
 * Kaynak:   Eski iec104.c: reddedilen ikinci cerceve saklanir ve kabul edilene kadar yeniden denenir.
 */
void test_fault_record_second_frame_waits_for_window(void)
{
    iec104_event_record_t record = make_fault_record();
    iec104_config_t       config = make_config();

    config.k_max = 1U;
    init_station(&config);
    start_transfer();

    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());

    acknowledge(1U);
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(36U, transport.frames[0][6]);

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(30U, transport.frames[1][6]);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);

    acknowledge(3U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
    TEST_ASSERT_EQUAL_UINT16(RECORD_ID, record_ack.record_id);
}

/**
 * @brief Yapisal olarak gecersiz ariza kaydi gonderilmeden tamamlanir.
 * On kosul: Aktarim basladi. Kaydin faz alani 3 (gecersiz).
 * Yontem:   Kaydi ver.
 * Beklenen: true; cerceve yok; geri cagri hemen gelir ve onay beklenmez.
 * Kaynak:   Eski iec104.c emit_fault_record(): gecersiz faz "kayit atlandi" ile true doner; replay kilitlenmez.
 */
void test_invalid_fault_record_is_skipped(void)
{
    iec104_event_record_t record = make_fault_record();

    record.payload.fault.info.phase = 3U;
    start_transfer();

    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());
}

/**
 * @brief Aktarim baslamadan verilen kayit reddedilir.
 * On kosul: Baglanti yok.
 * Yontem:   Ariza kaydini ver.
 * Beklenen: false; cerceve ve geri cagri yok.
 * Kaynak:   Eski iec104.c emit_fault_record(): link_active degilse false.
 */
void test_record_is_rejected_before_transfer_starts(void)
{
    iec104_event_record_t record = make_fault_record();

    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
}

/**
 * @brief Acma basarisiz alarmi hattin IOA'sina tek M_SP_TB_1 olarak gider; IOA yoksa bekler, gecersizse atlanir.
 * On kosul: Hat 1 kullanimda; faz 2'nin acma basarisiz IOA'si tanimli, faz 0'inki tanimsiz. Aktarim basladi.
 * Yontem:   Faz 0, fider 9 ve faz 2 icin alarm kaydi ver; sonuncuyu onayla.
 * Beklenen: Faz 0 reddedilir (false, cerceve yok). Fider 9 atlanir (geri cagri hemen). Faz 2 tek noktali
 *           M_SP_TB_1 olarak gider (SPI=1) ve N(R)=2 ile tamamlanir.
 * Kaynak:   Eski iec104.c emit_alarm_record().
 */
void test_alarm_record_delivery(void)
{
    iec104_event_record_t record = { .kind = IEC104_EVENT_TRIP_FAILURE };
    power_line_t         *line   = use_line_1();

    line->iec104.trip_failed[2] = iec104_make_ioa_3byte(TRIP_FAILED_IOA + 2U);
    (void)memcpy(&record.payload.alarm.time, data_time, sizeof(data_time));
    record.payload.alarm.feeder = 1U;
    record.payload.alarm.active = 1U;
    record_ack.call_count       = 0U;
    start_transfer();

    record.payload.alarm.phase = 0U;
    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);

    record.payload.alarm.feeder = 9U;
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    record.payload.alarm.feeder = 1U;
    record.payload.alarm.phase  = 2U;
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, 55U, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 1U, TRIP_FAILED_IOA + 2U);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[0][15]);

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(2U, record_ack.call_count);
    TEST_ASSERT_EQUAL_UINT16(55U, record_ack.record_id);
}

/**
 * @brief Alarm onayi sabit araliktaki IOA'ya tek M_SP_TB_1 olarak gider.
 * On kosul: Aktarim basladi. Kayit fider 1, faz 2.
 * Yontem:   Kaydi ver ve onayla.
 * Beklenen: IOA 300005 (300000 + 1 * 3 + 2), SPI=1; N(R)=2 ile tamamlanir. Aralik bostayken
 *           iec104_station_is_alarm_ack_range_available() true doner.
 * Kaynak:   Eski iec104.c emit_alarm_ack_record().
 */
void test_alarm_ack_record_delivery(void)
{
    iec104_event_record_t record = { .kind = IEC104_EVENT_TRIP_FAILURE_ACK };

    (void)memcpy(&record.payload.alarm_ack.time, data_time, sizeof(data_time));
    record.payload.alarm_ack.feeder = 1U;
    record.payload.alarm_ack.phase  = 2U;
    record_ack.call_count           = 0U;
    start_transfer();

    TEST_ASSERT_TRUE(iec104_station_is_alarm_ack_range_available());
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 1U, IEC104_ALARM_ACK_IOA_FIRST + 5U);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[0][15]);

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
}

/**
 * @brief Alarm onayi araligi baska bir IOA ile cakisiyorsa kayit bekler.
 * On kosul: Kullanimda olmayan hat 2'nin akim IOA'si 300003. Aktarim basladi.
 * Yontem:   Alarm onayi kaydini ver.
 * Beklenen: iec104_station_is_alarm_ack_range_available() false; kayit reddedilir, cerceve ve geri cagri yok.
 * Kaynak:   Eski iec104.c iec104_alarm_ack_range_available(): kullanilmayan hatlar da denetlenir.
 */
void test_alarm_ack_record_waits_on_ioa_overlap(void)
{
    iec104_event_record_t record  = { .kind = IEC104_EVENT_TRIP_FAILURE_ACK };
    breaker_t            *breaker = nvram_get_breaker_rw();
    const ioa_3byte_t     saved   = breaker->line[2].iec104.anlik_akim[0];

    record_ack.call_count                = 0U;
    breaker->line[2].iec104.anlik_akim[0] = iec104_make_ioa_3byte(IEC104_ALARM_ACK_IOA_FIRST + 3U);
    start_transfer();

    const bool is_available = iec104_station_is_alarm_ack_range_available();
    const bool is_accepted  = iec104_station_send_event_record(&record, RECORD_ID, on_record_ack);

    breaker->line[2].iec104.anlik_akim[0] = saved;

    TEST_ASSERT_FALSE(is_available);
    TEST_ASSERT_FALSE(is_accepted);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
}

/**
 * @brief Dijital giris degisimi kanalin IOA'sina tek M_SP_TB_1 olarak gider.
 * On kosul: Aktarim basladi. Kayit kanal 2, aktif.
 * Yontem:   Kaydi ver ve onayla; sonra gecersiz kanal (4) ile dene.
 * Beklenen: IOA ilk DIN IOA'si + 2, SPI=1, kaydin zaman etiketi; N(R)=2 ile tamamlanir. Gecersiz kanal reddedilir.
 * Kaynak:   Eski iec104.c emit_din_record().
 */
void test_din_record_delivery(void)
{
    iec104_event_record_t record = { .kind = IEC104_EVENT_DIN_CHANGE };

    (void)memcpy(&record.payload.din.time, data_time, sizeof(data_time));
    record.payload.din.channel = 2U;
    record.payload.din.active  = 1U;
    record_ack.call_count      = 0U;
    start_transfer();

    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 1U, IEC104_DIN_IOA_FIRST + 2U);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[0][15]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data_time, &transport.frames[0][16], sizeof(data_time));

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);

    record.payload.din.channel = IEC104_DIN_COUNT;
    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
}

/**
 * @brief Periyodik yayin beklerken batarya uyarisi ve kalici kayit gonderimi onceligini korur.
 * On kosul: Aralik 1 s. Tasima M_SP_TB_1 cercevelerini reddettigi icin periyodik yayin enerji ailesinde bekliyor.
 * Yontem:   Batarya kalitesini degistir ve poll; ariza kaydini ver; reddi kaldir ve poll.
 * Beklenen: Batarya uyarisi yayin bitmeden gider. Kaydin ilk ASDU'su (M_ME_TF_1) kabul edilir. Ret kalkinca once
 *           kaydin ikinci ASDU'su, sonra periyodik yayinin enerji, yuk akimi ve RF aileleri gider.
 * Kaynak:   iec104_station_poll() Adim 5 ve 6: bekleyen kayit, batarya, periyodik yayin sirasi; yayin kapiyi
 *           kapatmaz.
 */
void test_battery_and_record_are_sent_while_periodic_publish_is_pending(void)
{
    iec104_event_record_t record = make_fault_record();

    init_station_with_data(1U);
    start_with_data();
    transport.rejected_type_id = 30U;
    iec104_station_tick();
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 36U, 3U, 3U, CURRENT_IOA);

    product.power.valid_fields = 0U;
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_data_frame(1U, 1U, 3U, 1U, BATTERY_IOA);

    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_data_frame(2U, 36U, 3U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_ariza_akimi_ioa(1U, 1U, 0U)));

    transport.rejected_type_id = 0U;
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(7U, transport.frame_count);
    assert_data_frame(3U, 30U, 3U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_enerji_varyok_ioa(1U, 1U, 0U)));
    assert_data_frame(4U, 30U, 3U, 3U, ENERGY_IOA);
    assert_data_frame(5U, 30U, 3U, 3U, LOAD_IOA);
    assert_data_frame(6U, 30U, 3U, 3U, RF_IOA);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
}

/**
 * @brief 24 biti asan role veya DIN IOA'si tasiyan harita reddedilir; DIN kaydi onceki IOA ile gider ve SCADA
 *        onayindan once tuketilmez.
 * On kosul: Varsayilan IO haritasi yuklu. Yeni haritada ucuncu DIN'in IOA'si 0x01000000 (kodlanamaz).
 * Yontem:   Haritayi ver; ayni sinami role IOA'si icin yinele. Aktarimi baslat, ucuncu DIN icin degisim kaydini
 *           ver; once M_EI'yi, sonra kaydin cercevesini onayla.
 * Beklenen: Iki harita da reddedilir. Kayit varsayilan IOA ile tek cerceve olarak gider; M_EI onayi geri cagri
 *           uretmez, kaydin cercevesini kapsayan onay uretir.
 * Kaynak:   Kanitlanan kusur (2026-12-12): kodlanamayan DIN IOA'siyla kayit cerceve cikmadan kabul ediliyor ve
 *           bekleyen M_EI'nin onayiyla tuketiliyordu. iec104_station_set_io_map() haritayi artik reddeder.
 */
void test_io_map_with_unencodable_ioa_is_rejected_and_record_is_not_lost(void)
{
    iec104_event_record_t          record     = { .kind = IEC104_EVENT_DIN_CHANGE };
    const iec104_local_io_config_t din_map    = { .relay = {RELAY_1_IOA, RELAY_2_IOA},
                                                  .din   = {30001U, 30002U, 0x01000000U, 30004U} };
    const iec104_local_io_config_t relay_map  = { .relay = {RELAY_1_IOA, 0x01000000U},
                                                  .din   = {30001U, 30002U, 30003U, 30004U} };

    (void)memcpy(&record.payload.din.time, data_time, sizeof(data_time));
    record.payload.din.channel = 2U;
    record.payload.din.active  = 1U;
    record_ack.call_count      = 0U;

    TEST_ASSERT_FALSE(iec104_station_set_io_map(&din_map));
    TEST_ASSERT_FALSE(iec104_station_set_io_map(&relay_map));
    start_transfer();

    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 1U, IEC104_DIN_IOA_FIRST + 2U);

    acknowledge(1U);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0U, record_ack.call_count, "kayit SCADA onayindan once tuketildi");

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
}

/**
 * @brief Harita verilmeden role komutu kabul edilmez, DIN noktasi gonderilmez ve DIN kaydi tuketilmeden bekler;
 *        gecerli harita verilince kayit teslim edilir.
 * On kosul: Istasyon haritasiz kuruldu (acilista kayitli harita reddedildi). Aktarim basladi.
 * Yontem:   Varsayilan role IOA'sina execute ver; QOI 20 sorgusu ver; ucuncu DIN icin degisim kaydini ver.
 *           Sonra soketi resetle, gecerli haritayi ver, yeniden baglan, kaydi yeniden ver ve onayla.
 * Beklenen: Role surulmez, yanit COT 47. Sorgu yanitinda DIN ASDU'su yok. Kayit false doner, cerceve ve geri
 *           cagri yok. Gecerli haritadan sonra kayit haritadaki IOA ile gider ve yalniz kendi cercevesini
 *           kapsayan onayla tamamlanir.
 * Kaynak:   Kullanici karari 2026-12-12: gecerli harita saglanana kadar role ve DIN islevleri engellenir; DIN
 *           kaydi RECORD_WAIT ile korunur.
 */
void test_station_without_io_map_blocks_relay_and_din_until_valid_map(void)
{
    iec104_event_record_t          record   = { .kind = IEC104_EVENT_DIN_CHANGE };
    const iec104_config_t          config   = make_config();
    const iec104_local_io_config_t local_io = IEC104_LOCAL_IO_DEFAULTS;
    uint8_t                        command[16];

    (void)memcpy(&record.payload.din.time, data_time, sizeof(data_time));
    record.payload.din.channel = 2U;
    record.payload.din.active  = 1U;
    record_ack.call_count      = 0U;
    product.din_states         = 0x05U;
    init_station_without_io_map(&config);
    start_transfer();

    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8(0x6FU, transport.frames[0][8]);

    transport.frame_count = 0U;
    make_i_frame(command, 1U, 100U, 0U, 20U);
    receive(command, sizeof(command));
    iec104_station_poll();
    for (size_t i = 0U; i < transport.frame_count; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(100U, transport.frames[i][6], "haritasizken veri ASDU'su gitti");
    }

    transport.frame_count = 0U;
    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
    TEST_ASSERT_TRUE(iec104_station_send_din_states());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_station_reset();
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&local_io));
    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 30U, 3U, 1U, IEC104_DIN_IOA_FIRST + 2U);

    acknowledge(1U);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
}

/**
 * @brief IOA'si 0 birakilan tek DIN kanali gonderilmez; diger kanallar gider.
 * On kosul: Haritada ikinci DIN'in IOA'si 0. Girisler 0x0F (hepsi aktif).
 * Yontem:   Aktarimi baslat ve DIN durumlarini gonder; ikinci DIN icin degisim kaydini ver.
 * Beklenen: Tek M_SP_NA_1 cercevesi uc nesne tasir: birinci, ucuncu ve dorduncu DIN'in IOA'lari. Ikinci DIN'in
 *           kaydi false doner ve cerceve cikmaz.
 * Kaynak:   iec104_station_set_io_map(): IOA 0 tanimsizdir.
 */
void test_din_channel_without_ioa_is_not_sent(void)
{
    iec104_event_record_t          record   = { .kind = IEC104_EVENT_DIN_CHANGE };
    const iec104_local_io_config_t local_io = { .relay = {RELAY_1_IOA, RELAY_2_IOA},
                                                .din   = {30001U, 0U, 30003U, 30004U} };

    (void)memcpy(&record.payload.din.time, data_time, sizeof(data_time));
    record.payload.din.channel = 1U;
    record.payload.din.active  = 1U;
    record_ack.call_count      = 0U;
    product.din_states         = 0x0FU;
    TEST_ASSERT_TRUE(iec104_station_set_io_map(&local_io));
    start_transfer();

    TEST_ASSERT_TRUE(iec104_station_send_din_states());
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_data_frame(0U, 1U, 3U, 3U, 30001U);
    TEST_ASSERT_EQUAL_HEX8(0x33U, transport.frames[0][12U + 4U]);
    TEST_ASSERT_EQUAL_HEX8(0x34U, transport.frames[0][12U + 8U]);

    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
}

/**
 * @brief SBO degisikligi onay bekleyen kalici kaydi ve oturumun sira numaralarini bozmaz.
 * On kosul: Aktarim basladi; bir DIN degisim kaydi gonderildi ve onay bekliyor.
 * Yontem:   iec104_station_set_sbo(true, 30) cagir; kaydin cercevesini onayla.
 * Beklenen: Ayar cagrisi cerceve uretmez ve geri cagri yapmaz; baglanti acik kalir. Onaydan sonra kayit geri
 *           cagrisi bir kez gelir.
 * Kaynak:   iec104_set_sbo() yalniz SBO ayarini ve select kayitlarini degistirir.
 */
void test_sbo_change_keeps_pending_record_ack(void)
{
    iec104_event_record_t record = { .kind = IEC104_EVENT_DIN_CHANGE };

    (void)memcpy(&record.payload.din.time, data_time, sizeof(data_time));
    record.payload.din.channel = 0U;
    record.payload.din.active  = 1U;
    record_ack.call_count      = 0U;
    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 30U));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
}

/**
 * @brief SBO degisikligi suren sorguyu kesmez; sorgu olumlu ACT_TERM ile biter.
 * On kosul: Hat 1 verisi tanimli, k=1. QOI 20 sorgusu basladi ve pencere dolu oldugu icin suruyor.
 * Yontem:   iec104_station_set_sbo(true, 30) cagir; her cerceveyi onaylayarak sorguyu ilerlet.
 * Beklenen: Ayar cagrisi cerceve uretmez. Sorgu tip 100, COT 10 (olumlu) ACT_TERM ile biter; baglanti acik.
 * Kaynak:   iec104_set_sbo() sorgu durumuna dokunmaz.
 */
void test_sbo_change_does_not_interrupt_interrogation(void)
{
    uint8_t         interrogation[16];
    iec104_config_t config        = make_config();
    power_line_t   *line          = use_line_1();
    bool            is_terminated = false;
    uint16_t        next_sequence = 1U;

    for (uint32_t phase = 0U; phase < (uint32_t)PHASE_MAX; phase++)
    {
        line->iec104.anlik_akim[phase]    = iec104_make_ioa_3byte(CURRENT_IOA + phase);
        line->iec104.enerji_varyok[phase] = iec104_make_ioa_3byte(ENERGY_IOA + phase);
    }

    set_rf_line_data(1U);
    config.k_max = 1U;
    config.w_max = 1U;
    init_station(&config);
    start_transfer();
    acknowledge(next_sequence);
    make_i_frame(interrogation, 0U, 100U, 0U, 20U);
    interrogation[4] = (uint8_t)(next_sequence << 1U); /* N(R): M_EI onaylandi, geri gidemez. */
    transport.frame_count = 0U;
    receive(interrogation, sizeof(interrogation));
    iec104_station_poll();

    /* w=1 oldugu icin istasyon S cercevesi de gonderir; sayi yerine degismedigi denetlenir. */
    const size_t frame_count = transport.frame_count;

    TEST_ASSERT_GREATER_THAN_UINT(0U, frame_count);
    TEST_ASSERT_TRUE(iec104_station_set_sbo(true, 30U));
    TEST_ASSERT_EQUAL_UINT(frame_count, transport.frame_count);

    for (uint32_t step = 0U; (step < 20U) && !is_terminated; step++)
    {
        const uint8_t *frame = transport.frames[transport.frame_count - 1U];

        is_terminated = (frame[6] == 100U) && (frame[8] == 0x0AU);
        if (!is_terminated)
        {
            next_sequence++;
            transport.frame_count = 0U;
            acknowledge(next_sequence);
            TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0U, transport.frame_count, "sorgu ilerlemedi");
        }
    }

    TEST_ASSERT_TRUE_MESSAGE(is_terminated, "sorgu olumlu ACT_TERM ile bitmedi");
    TEST_ASSERT_TRUE(iec104_station_is_link_active());
}

/**
 * @brief Soket reseti onay beklenen kaydi geri cagri yapmadan birakir.
 * On kosul: Ariza kaydi gonderildi, onay bekleniyor.
 * Yontem:   iec104_station_reset() ve poll.
 * Beklenen: Geri cagri gelmez; bekleyen kayit kalmaz. Kayit kalici gunlukte gonderilmemis kalir.
 * Kaynak:   Eski iec104.h: "Reset abandons the callback without consuming the persistent record."
 */
void test_reset_abandons_pending_record(void)
{
    iec104_event_record_t record = make_fault_record();

    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));

    iec104_station_reset();
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());
}

/**
 * @brief Onay ile baglantiyi kapatan bozuk bayt ayni TCP parcasinda gelirse kayit yine teslim edilmis sayilir.
 * On kosul: Ariza kaydi gonderildi (N(S)=1 ve 2), onay bekleniyor.
 * Yontem:   N(R)=3 tasiyan S cercevesi ile hemen ardindan gecersiz baslangic baytini tek parcada ver; poll.
 * Beklenen: Geri cagri kayit numarasiyla gelir; baglanti INVALID_FRAME ile kapanir.
 * Kaynak:   iec104_session_track_ack() sozlesmesi: SCADA'nin onayladigi kayit yeniden gonderilmez.
 */
void test_record_ack_followed_by_close_in_same_segment_is_delivered(void)
{
    iec104_event_record_t record    = make_fault_record();
    const uint8_t         segment[] = {0x68U, 0x04U, 0x01U, 0x00U, 0x06U, 0x00U, 0x00U};

    start_transfer();
    TEST_ASSERT_TRUE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));

    receive(segment, sizeof(segment));
    iec104_station_poll();

    TEST_ASSERT_EQUAL_UINT(1U, record_ack.call_count);
    TEST_ASSERT_EQUAL_UINT16(RECORD_ID, record_ack.record_id);
    TEST_ASSERT_EQUAL(IEC104_STATION_CLOSE_INVALID_FRAME, iec104_station_get_close_reason());
}

/**
 * @brief Sorgu surerken replay hata saymadan bekler: kayit reddedilir ve "onay bekleniyor" bildirilir.
 * On kosul: k=2; aktarim basladi, M_EI onaylanmadi. QOI 20 sorgusu ACT_CON'dan sonra pencere dolunca duruyor.
 * Yontem:   Sorgu surerken ariza kaydini ver; sonra N(R)=2 ile onayla.
 * Beklenen: Aktarim baslamadan once ve sorgu bittikten sonra (DIN ve ACT_TERM gidince)
 *           iec104_station_is_replay_blocked() false. Sorgu surerken kayit reddedilir, hatta cerceve cikmaz ve
 *           iec104_station_is_replay_blocked() true doner.
 * Kaynak:   iec104_replay.c: iec104_station_is_replay_blocked() true iken fail_count artmaz. Eski iec104_application.c:
 *           grup sorgusu sureci replay ile ayni semaforu tutar.
 */
void test_replay_waits_without_failure_while_interrogation_runs(void)
{
    iec104_event_record_t record = make_fault_record();
    iec104_config_t       config = make_config();
    uint8_t               interrogation[16];

    config.k_max = 2U;
    init_station(&config);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());

    start_transfer();
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());

    make_i_frame(interrogation, 0U, 100U, 0U, 20U);
    receive(interrogation, sizeof(interrogation));
    iec104_station_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 100U, 0x07U);

    TEST_ASSERT_FALSE(iec104_station_send_event_record(&record, RECORD_ID, on_record_ack));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_TRUE(iec104_station_is_replay_blocked());

    acknowledge(2U);
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_data_frame(1U, 1U, 20U, 4U, IEC104_DIN_IOA_FIRST);
    assert_i_frame(2U, 3U, 1U, 100U, 0x0AU);
    TEST_ASSERT_FALSE(iec104_station_is_replay_blocked());
    TEST_ASSERT_EQUAL_UINT(0U, record_ack.call_count);
}

/* ---- Ariza kaydi sorgulari (QOI 23, 24) ---- */

/* Hat 1 kullanimda; gecici ariza blogu 5000, kalici ariza blogu 6000 tabanindan baslar. */
static void use_line_1_with_fault_ioas(void)
{
    power_line_t *line = use_line_1();

    line->iec104.temporary_fault = iec104_make_ioa_3byte(5000U);
    line->iec104.permanent_fault = iec104_make_ioa_3byte(6000U);
}

/**
 * @brief Grup 3 sorgusu gecici ariza kayitlarini hat, faz ve alan sirasiyla gonderir.
 * On kosul: Hat 1 kullanimda; faz 1'de 15, faz 2'de 2 gecici kayit. Ayrica hat 1'de kalici kayitlar ve
 *           kullanilmayan hat 2'de gecici kayit var.
 * Yontem:   QOI=23 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON; faz 1 icin akim ve sure (M_ME_TF_1, 15'er nesne), yuk akimi ve enerji (M_SP_TB_1, 15'er
 *           nokta); faz 2 icin ayni dort ASDU ikiser nesneyle; ACT_TERM. Veri COT'u 23. Kalici kayitlar ve
 *           kullanilmayan hat gonderilmez.
 * Kaynak:   Eski iec104_application.c grup 3 sureci ve iec104.c emit_feeder_faults(): alan sirasi akim, sure,
 *           yuk akimi, enerji.
 */
void test_group_3_interrogation_sends_temporary_fault_records(void)
{
    /* Ikinci kaydin suresi 2 ms: 2.0f = 0x40000000. */
    const uint8_t second_duration[] = {0x00U, 0x00U, 0x00U, 0x40U};

    use_line_1_with_fault_ioas();
    mock_fault_log_fill(1U, 1U, FAULT_LOG_TYPE_TEMPORARY, 15U);
    mock_fault_log_fill(1U, 2U, FAULT_LOG_TYPE_TEMPORARY, 2U);
    mock_fault_log_fill(1U, 1U, FAULT_LOG_TYPE_PERMANENT, 3U);
    mock_fault_log_fill(2U, 0U, FAULT_LOG_TYPE_TEMPORARY, 1U);

    const uint16_t first_sequence = interrogate(23U);

    TEST_ASSERT_EQUAL_UINT(10U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x07U);
    assert_data_frame(1U, 36U, 23U, 15U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_ariza_akimi_ioa(1U, 1U, 0U)));
    assert_data_frame(2U, 36U, 23U, 15U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_ariza_suresi_ioa(1U, 1U, 0U)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(second_duration, &transport.frames[2][12U + 15U + 3U], sizeof(second_duration));
    assert_data_frame(3U, 30U, 23U, 15U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa(1U, 1U, 0U)));
    TEST_ASSERT_EQUAL_HEX8(0x00U, transport.frames[3][15]);
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[3][12U + 11U + 3U]);
    assert_data_frame(4U, 30U, 23U, 15U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_enerji_varyok_ioa(1U, 1U, 0U)));
    TEST_ASSERT_EQUAL_HEX8(0x01U, transport.frames[4][15]);
    assert_data_frame(5U, 36U, 23U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_ariza_akimi_ioa(1U, 2U, 0U)));
    assert_data_frame(8U, 30U, 23U, 2U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_temporary_fault_enerji_varyok_ioa(1U, 2U, 0U)));
    assert_i_frame(9U, (uint16_t)(first_sequence + 9U), 1U, 100U, 0x0AU);
}

/**
 * @brief Grup 4 sorgusu kalici ariza kayitlarini kalici ariza IOA blogundan gonderir.
 * On kosul: Hat 1 kullanimda; faz 0'da 3 kalici ve 5 gecici kayit.
 * Yontem:   QOI=24 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON, ucer nesneli dort ASDU (COT 24, kalici ariza IOA'lari) ve ACT_TERM; gecici kayitlar gitmez.
 * Kaynak:   Eski iec104_application.c grup 4 sureci.
 */
void test_group_4_interrogation_sends_permanent_fault_records(void)
{
    use_line_1_with_fault_ioas();
    mock_fault_log_fill(1U, 0U, FAULT_LOG_TYPE_PERMANENT, 3U);
    mock_fault_log_fill(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 5U);

    const uint16_t first_sequence = interrogate(24U);

    TEST_ASSERT_EQUAL_UINT(6U, transport.frame_count);
    assert_data_frame(1U, 36U, 24U, 3U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_permanent_fault_ariza_akimi_ioa(1U, 0U, 0U)));
    assert_data_frame(2U, 36U, 24U, 3U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_permanent_fault_ariza_suresi_ioa(1U, 0U, 0U)));
    assert_data_frame(3U, 30U, 24U, 3U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa(1U, 0U, 0U)));
    assert_data_frame(4U, 30U, 24U, 3U,
                      iec104_ioa_3byte_to_uint32(iec104_get_feeder_permanent_fault_enerji_varyok_ioa(1U, 0U, 0U)));
    assert_i_frame(5U, (uint16_t)(first_sequence + 5U), 1U, 100U, 0x0AU);
}

/**
 * @brief Ariza kaydi yokken grup 3 sorgusu bos ama olumlu biter.
 * On kosul: Hat 1 kullanimda; ariza gunlugu bos.
 * Yontem:   QOI=23 ile C_IC_NA_1 gonder.
 * Beklenen: Yalniz ACT_CON ve olumlu ACT_TERM.
 * Kaynak:   Eski iec104.c send_fault_me_tf_1(): kayit yoksa cerceve gonderilmez.
 */
void test_group_3_interrogation_without_records_ends_positive(void)
{
    use_line_1_with_fault_ioas();

    const uint16_t first_sequence = interrogate(23U);

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x07U);
    assert_i_frame(1U, (uint16_t)(first_sequence + 1U), 1U, 100U, 0x0AU);
}

/**
 * @brief Desteklenmeyen grup (QOI 25) olumsuz ACT_CON alir.
 * On kosul: Aktarim basladi.
 * Yontem:   QOI=25 ile C_IC_NA_1 gonder.
 * Beklenen: Tek yanit; COT 7 ve P/N=1 (0x47).
 * Kaynak:   iec104_is_interrogation_supported(): yalniz QOI 20-24 desteklenir (eski motorla ayni aralik).
 */
void test_unsupported_group_interrogation_is_rejected(void)
{
    const uint16_t first_sequence = interrogate(25U);

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, first_sequence, 1U, 100U, 0x47U);
}

/*** end of file ***/
