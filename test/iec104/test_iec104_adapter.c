/*
 * test_iec104_adapter.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Eski libiec104 API'sini yeni kutuphane uzerinde gercekleyen adaptorun host testleri. Gercek kutuphane ve
 * adaptor derlenir; yalniz urunun io callback'leri ve platform saati taklit edilir.
 */

#include "unity.h"
#include "iec104_adapter.h"
#include "iec104_config.h"
#include "iec104_platform_fake.h"
#include "iec104_util.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104_rx.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_control.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_command.c")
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

/* Urunun io.send'i: slot tamponuna yazilan cerceveleri kaydeder. 0 basari, -1 ret. */
typedef struct
{
    uint8_t     frames[MAX_TX_FRAMES][MAX_FRAME_LEN];
    size_t      frame_lens[MAX_TX_FRAMES];
    size_t      frame_count;
    bool        is_writable;
} transport_t;

typedef struct
{
    iec104_event_t  events[MAX_EVENTS];
    size_t          event_count;
    uint32_t        call_count;
    uint8_t         channel;
    bool            value;
} product_t;

static transport_t  transport;
static product_t    product;

static const uint8_t startdt_act[] = {0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};
static const uint8_t startdt_con[] = {0x68U, 0x04U, 0x0BU, 0x00U, 0x00U, 0x00U};
static const uint8_t stopdt_act[]  = {0x68U, 0x04U, 0x13U, 0x00U, 0x00U, 0x00U};

static int send_frame(const uint8_t *data, uint16_t length)
{
    if (!transport.is_writable) {
        return -1;
    }

    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    (void)memcpy(transport.frames[transport.frame_count], data, length);
    transport.frame_lens[transport.frame_count] = length;
    transport.frame_count++;

    return 0;
}

static void on_event(iec104_event_t event)
{
    TEST_ASSERT_LESS_THAN_UINT(MAX_EVENTS, product.event_count);
    product.events[product.event_count] = event;
    product.event_count++;
}

static bool set_relay(uint8_t channel, bool on)
{
    product.call_count++;
    product.channel = channel;
    product.value   = on;

    return true;
}

static size_t count_events(iec104_event_t event)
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

static void init_adapter(const iec104_config_t *config)
{
    const iec104_io_t io = {
        .send      = send_frame,
        .on_event  = on_event,
        .set_relay = set_relay
    };

    iec104_init(&io, config);
}

static void receive(const uint8_t *data, size_t length)
{
    iec104_data_received(data, (uint16_t)length);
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

/* Veri aktarimini baslatir: STARTDT_ACT alinir, STARTDT_CON gonderilir, kayitlar temizlenir. */
static void start_transfer(void)
{
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    transport.frame_count = 0U;
}

void setUp(void)
{
    mock_platform_reset();
    mock_platform_set_tick(1000U);
    (void)memset(&transport, 0, sizeof(transport));
    (void)memset(&product, 0, sizeof(product));
    transport.is_writable = true;

    const iec104_config_t config = make_config();
    init_adapter(&config);
}

void tearDown(void)
{
}

/**
 * @brief GSM'den bolunmus gelen execute yalniz poll icinde islenir; role bir kez surulur.
 * On kosul: SBO kapali, aktarim basladi.
 * Yontem:   C_SC_NA_1 execute (IOA=10002, deger 1) iki iec104_data_received cagrisiyla verilir, sonra poll.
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

    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    TEST_ASSERT_EQUAL_UINT8(0U, product.channel);
    TEST_ASSERT_TRUE(product.value);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_i_frame(0U, 0U, 1U, 45U, 0x07U);
    assert_i_frame(1U, 1U, 1U, 45U, 0x0AU);
    TEST_ASSERT_TRUE(iec104_is_link_active());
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
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_LINK_ACTIVATED));

    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_LINK_ACTIVATED));

    receive(stopdt_act, sizeof(stopdt_act));
    libiec104_poll();
    TEST_ASSERT_FALSE(iec104_is_link_active());

    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(2U, count_events(IEC104_EVT_LINK_ACTIVATED));
    TEST_ASSERT_TRUE(iec104_is_link_active());
}

/**
 * @brief GI urun verisine baglanana kadar olumsuz ACT_CON alir.
 * On kosul: Aktarim basladi.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: Tek yanit; COT 7 ve P/N=1 (0x47). Olumlu ama bos sorgu gitmez.
 * Kaynak:   Adaptor iskeleti: iec104_is_interrogation_supported() false.
 */
void test_interrogation_is_rejected_until_product_data_is_bound(void)
{
    uint8_t interrogation[16];

    start_transfer();
    make_i_frame(interrogation, 0U, 100U, 0U, 20U);
    receive(interrogation, sizeof(interrogation));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 0U, 1U, 100U, 0x47U);
}

/**
 * @brief Giris tamponu tasarsa baglanti RX_OVERFLOW ile bir kez kapatilir; soket reseti nedeni temizler.
 * On kosul: Oturum henuz acilmadi.
 * Yontem:   Poll cagirmadan 1280 bayti asan veri ver; poll; sonra iec104_reset.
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

    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_RX_OVERFLOW, iec104_get_close_reason());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    iec104_reset();
    TEST_ASSERT_EQUAL(IEC104_CLOSE_NONE, iec104_get_close_reason());
}

/**
 * @brief Protokol kapanisindan sonra soket reseti gelmeden yeni veri oturumu yeniden acmaz.
 * On kosul: Aktarim basladi.
 * Yontem:   Hatali baslangic baytli cerceve; ardindan STARTDT_ACT ve poll; sonra iec104_reset ve STARTDT_ACT.
 * Beklenen: Kapanis istegi bir kez, neden INVALID_FRAME; resetten once STARTDT_CON gitmez;
 *           resetten sonra yeni oturum acilir ve STARTDT_CON gider.
 * Kaynak:   Eski close_protocol_session(): ilk neden soket kapanana kadar korunur.
 */
void test_protocol_close_does_not_reopen_before_socket_reset(void)
{
    static const uint8_t invalid_frame[] = {0x00U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};

    start_transfer();
    receive(invalid_frame, sizeof(invalid_frame));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_INVALID_FRAME, iec104_get_close_reason());
    TEST_ASSERT_FALSE(iec104_is_link_active());

    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_INVALID_FRAME, iec104_get_close_reason());

    iec104_reset();
    start_transfer();
}

/**
 * @brief Onaylanmayan I cercevesinde t1 dolunca neden ACK_TIMEOUT olarak eslenir.
 * On kosul: Execute yanitlari (ACT_CON, ACT_TERM) gonderildi, SCADA onaylamiyor.
 * Yontem:   Saati t1 kadar ilerlet, poll.
 * Beklenen: Kapanis istegi bir kez; neden IEC104_CLOSE_ACK_TIMEOUT.
 * Kaynak:   Eski iec104_close_reason_t; yeni oturum nedenleri acik switch ile eslenir.
 */
void test_t1_timeout_is_mapped_to_legacy_close_reason(void)
{
    uint8_t command[16];

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_ACK_TIMEOUT, iec104_get_close_reason());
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
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(0U, count_events(IEC104_EVT_REBOOT_REQUESTED));

    transport.is_writable = true;
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 0U, 1U, 105U, 0x07U);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REBOOT_REQUESTED));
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
    init_adapter(&config);
    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 0U, 1U, 45U, 0x6FU);
}

/**
 * @brief Gecersiz istasyon adresli ayar reddedilir ve onceki ayar calismaya devam eder.
 * On kosul: CA=1 ile baslatildi, oturum yok.
 * Yontem:   CA=0 ve CA=65535 ile iec104_apply_config; sonra CA=1'e execute.
 * Beklenen: Iki cagri da false; execute islenir, role bir kez surulur, ACT_CON gider.
 * Kaynak:   iec104_control_init(): CA 0 ve 65535 gecersiz; adaptor basari sozlesmesini korur.
 */
void test_rejected_config_keeps_previous_station_address(void)
{
    uint8_t         command[16];
    iec104_config_t config = make_config();

    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_apply_config(&config));
    config.common_address = UINT16_MAX;
    TEST_ASSERT_FALSE(iec104_apply_config(&config));

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    assert_i_frame(0U, 0U, 1U, 45U, 0x07U);
}

/**
 * @brief Aralik disindaki t3 bir kez sinirlanir; oturum ve getter ayni degeri kullanir.
 * On kosul: t3_max=5 s (alt sinirin altinda) ile baslatildi.
 * Yontem:   iec104_get_t3_timeout() oku; aktarimi baslat; saati 5 s ve 60 s ilerlet.
 * Beklenen: Getter 60 doner; 5 s'de TESTFR_ACT gitmez, 60 s'de gider.
 * Kaynak:   Eski iec104_init(): aralik disi t3 saklanan ayara varsayilan olarak yazilir.
 */
void test_out_of_range_t3_is_clamped_for_session_and_getter(void)
{
    static const uint8_t testfr_act[] = {0x68U, 0x04U, 0x43U, 0x00U, 0x00U, 0x00U};
    iec104_config_t      config       = make_config();

    config.t3_max = 5U;
    init_adapter(&config);
    TEST_ASSERT_EQUAL_UINT16(IEC104_T3_DEFAULT_SECONDS, iec104_get_t3_timeout());

    start_transfer();
    mock_platform_set_tick(1000U + 5000U);
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    mock_platform_set_tick(1000U + (IEC104_T3_DEFAULT_SECONDS * 1000U));
    libiec104_poll();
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
    init_adapter(&config);
    TEST_ASSERT_EQUAL_UINT16(2404U, iec104_get_listen_port());

    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(startdt_act, sizeof(startdt_act));
    receive(command, sizeof(command));
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_NONE, iec104_get_close_reason());
    TEST_ASSERT_FALSE(iec104_is_link_active());

    iec104_reset();
    config.common_address = STATION_ADDRESS;
    TEST_ASSERT_TRUE(iec104_apply_config(&config));
    start_transfer();
}

/*** end of file ***/
