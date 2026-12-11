/*
 * test_iec104_station.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Eski libiec104 API'sini yeni kutuphane uzerinde gercekleyen istasyon modulunun host testleri. Gercek kutuphane ve
 * istasyon modulu derlenir; yalniz urunun io callback'leri ve platform saati taklit edilir.
 */

#include "unity.h"
#include "iec104_station.h"
#include "iec104_config.h"
#include "iec104_platform_fake.h"
#include "iec104_util.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104_1.c")
TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_single_point.c")
TEST_SOURCE_FILE("iec104_asdu_measured_value.c")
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
    iec104_event_t  events[MAX_EVENTS];
    size_t          event_count;
    size_t          frames_at_link_event;   /* LINK_ACTIVATED aninda gonderilmis cerceve sayisi. */
    uint32_t        call_count;
    uint8_t         channel;
    bool            value;
    uint8_t         battery_siq;            /* get_battery_warning'in yazdigi SIQ bayti. */
    uint32_t        battery_read_count;     /* get_battery_warning cagri sayisi. */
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

static void on_event(iec104_event_t event)
{
    TEST_ASSERT_LESS_THAN_UINT(MAX_EVENTS, product.event_count);
    product.events[product.event_count] = event;
    if (event == IEC104_EVT_LINK_ACTIVATED) {
        product.frames_at_link_event = transport.frame_count;
    }
    product.event_count++;
}

static bool set_relay(uint8_t channel, bool on)
{
    product.call_count++;
    product.channel = channel;
    product.value   = on;

    return true;
}

static int get_battery_warning(siq_t *value)
{
    product.battery_read_count++;
    (void)memcpy(value, &product.battery_siq, sizeof(product.battery_siq));

    return 0;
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

static void init_station(const iec104_config_t *config)
{
    const iec104_io_t io = {
        .send      = send_frame,
        .on_event  = on_event,
        .set_relay = set_relay
    };

    iec104_init(&io, config);
}

/* Batarya callback'i ve batarya IOA'si tanimli istasyon. */
static void init_station_with_battery(uint8_t battery_siq)
{
    iec104_config_t config = make_config();
    const iec104_io_t io = {
        .send                = send_frame,
        .on_event            = on_event,
        .set_relay           = set_relay,
        .get_battery_warning = get_battery_warning
    };

    config.ioa_aku_uyarisi = iec104_make_ioa_3byte(BATTERY_IOA);
    product.battery_siq    = battery_siq;
    iec104_init(&io, &config);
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

/* SCADA'nin S cercevesi: verilen N(R) ile RTU'nun I cercevelerini onaylar. */
static void acknowledge(uint16_t receive_sequence)
{
    const uint8_t s_frame[] = {
        0x68U, 0x04U, 0x01U, 0x00U, (uint8_t)(receive_sequence << 1U), (uint8_t)(receive_sequence >> 7U)
    };

    receive(s_frame, sizeof(s_frame));
    libiec104_poll();
}

/* Veri aktarimini baslatir: STARTDT_ACT alinir, STARTDT_CON ve M_EI gonderilir, kayitlar temizlenir. M_EI
 * onaylanmaz; komut cerceveleri N(R)=0 ile gelir. Sonraki I cercevelerinin N(S) degeri 1'den baslar. */
static void start_transfer(void)
{
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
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

    const iec104_config_t config = make_config();
    init_station(&config);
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
    assert_i_frame(0U, 1U, 1U, 45U, 0x07U);
    assert_i_frame(1U, 2U, 1U, 45U, 0x0AU);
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
    acknowledge(1U);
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
 * Kaynak:   Istasyon modulu iskeleti: iec104_is_interrogation_supported() false.
 */
void test_interrogation_is_rejected_until_product_data_is_bound(void)
{
    uint8_t interrogation[16];

    start_transfer();
    make_i_frame(interrogation, 0U, 100U, 0U, 20U);
    receive(interrogation, sizeof(interrogation));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 100U, 0x47U);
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
    assert_i_frame(0U, 1U, 1U, 105U, 0x07U);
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
    init_station(&config);
    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT32(0U, product.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x6FU);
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

    TEST_ASSERT_TRUE(iec104_set_io_map(&local_io));
    start_transfer();
    make_i_frame(command, 0U, 45U, 0U, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();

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
    libiec104_poll();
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
 * Yontem:   CA=0 ve CA=65535 ile iec104_set_config; sonra CA=1'e execute.
 * Beklenen: Iki cagri da false; execute islenir, role bir kez surulur, ACT_CON gider.
 * Kaynak:   iec104_init_1(): CA 0 ve 65535 gecersiz; istasyon modulu basari sozlesmesini korur.
 */
void test_rejected_config_keeps_previous_station_address(void)
{
    uint8_t         command[16];
    iec104_config_t config = make_config();

    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_set_config(&config));
    config.common_address = UINT16_MAX;
    TEST_ASSERT_FALSE(iec104_set_config(&config));

    start_transfer();
    make_i_frame(command, 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(command, sizeof(command));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT32(1U, product.call_count);
    assert_i_frame(0U, 1U, 1U, 45U, 0x07U);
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
    init_station(&config);
    TEST_ASSERT_EQUAL_UINT16(IEC104_T3_DEFAULT_SECONDS, iec104_get_t3_timeout());

    start_transfer();
    acknowledge(1U);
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
    init_station(&config);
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
    TEST_ASSERT_TRUE(iec104_set_config(&config));
    start_transfer();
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
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_LINK_ACTIVATED));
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
    libiec104_poll();
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[0], sizeof(stopdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[1], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_UINT(2U, count_events(IEC104_EVT_LINK_ACTIVATED));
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
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_LINK_ACTIVATED));

    transport.should_reject_end_of_init = false;
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_LINK_ACTIVATED));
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
    libiec104_poll();

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U) - 1U);
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(0U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));

    transport.should_reject_end_of_init = false;
    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_INIT_TIMEOUT, iec104_get_close_reason());
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
}

/**
 * @brief STARTDT ve execute ayni TCP parcasinda gelirse M_EI komut yanitlarindan once gider.
 * On kosul: Yeni TCP oturumu, SBO kapali.
 * Yontem:   STARTDT_ACT ve C_SC_NA_1 execute tek iec104_data_received ile, sonra poll.
 * Beklenen: Sira STARTDT_CON, M_EI (N(S)=0), ACT_CON (N(S)=1), ACT_TERM (N(S)=2); role bir kez surulur.
 * Kaynak:   Eski motor M_EI'yi STARTDT isleyicisinde, sonraki APDU'dan once gonderir.
 */
void test_end_of_initialization_precedes_command_in_same_chunk(void)
{
    uint8_t chunk[sizeof(startdt_act) + 16U];

    (void)memcpy(chunk, startdt_act, sizeof(startdt_act));
    make_i_frame(&chunk[sizeof(startdt_act)], 0U, 45U, RELAY_1_IOA, 0x01U);
    receive(chunk, sizeof(chunk));
    libiec104_poll();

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
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    mock_platform_set_tick(1000U + (T1_SECONDS * 1000U));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, count_events(IEC104_EVT_REQUEST_SOCKET_CLOSE));
    TEST_ASSERT_EQUAL(IEC104_CLOSE_ACK_TIMEOUT, iec104_get_close_reason());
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

/**
 * @brief Batarya uyarisi STARTDT_CON ve M_EI'den sonra bir kez gider; deger ayni kaldikca tekrarlanmaz.
 * On kosul: Batarya IOA'si 20001, SIQ=0x01 (uyari var, kalite iyi).
 * Yontem:   STARTDT_ACT al, poll; sonra iki poll daha.
 * Beklenen: Sira STARTDT_CON, M_EI (N(S)=0), batarya (N(S)=1, COT 3, SIQ 0x01); sonraki turlarda yeni cerceve yok.
 * Kaynak:   Eski send_battery_warning() ve libiec104_poll() sirasi (M_EI, yanit, sorgu, batarya).
 */
void test_battery_warning_sent_once_after_end_of_init(void)
{
    init_station_with_battery(0x01U);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);

    libiec104_poll();
    libiec104_poll();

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
    init_station_with_battery(0x01U);
    transport.is_writable = false;
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.is_writable = true;
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[0], sizeof(startdt_con));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);
}

/**
 * @brief Yalniz kalite biti degisince batarya yeniden gider; yalniz ayrilmis bit degisince gitmez.
 * On kosul: Batarya SIQ=0x01 ile gonderildi.
 * Yontem:   SIQ'yu 0x03 yap (yalniz ayrilmis bit 1) ve poll; sonra 0x81 yap (IV) ve poll.
 * Beklenen: 0x03 icin yeni cerceve yok; 0x81 icin N(S)=2 ile SIQ 0x81 gider.
 * Kaynak:   Eski motor SIQ baytinin tamamini karsilastirir; hattaki bayt ayrilmis bitleri tasimaz.
 */
void test_battery_resent_only_when_line_siq_changes(void)
{
    init_station_with_battery(0x01U);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    product.battery_siq = 0x03U;
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    product.battery_siq = 0x81U;
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_battery_frame(3U, 2U, 0x81U);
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
    init_station_with_battery(0x01U);
    transport.rejected_type_id = 0x01U;
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    transport.rejected_type_id = 0U;
    libiec104_poll();
    libiec104_poll();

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
    init_station_with_battery(0x01U);
    transport.should_reject_end_of_init = true;
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    transport.should_reject_end_of_init = false;
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x01U);
}

/**
 * @brief STOPDT sirasinda degisen batarya gonderilmez; yeniden STARTDT gelince gider.
 * On kosul: Batarya SIQ=0x01 ile gonderildi (M_EI ve batarya onaylanmadi).
 * Yontem:   SIQ'yu 0x00 yap; STOPDT_ACT al ve poll; iki I cercevesini onayla; STARTDT_ACT al ve poll.
 * Beklenen: STOPDT surerken batarya okunmaz ve gonderilmez (kapi callback'i cagirmadan doner); STOPDT_CON
 *           sonrasi STARTDT_CON ve SIQ 0x00 ile batarya (N(S)=2).
 * Kaynak:   Eski motor kendiliginden gonderimi link_active kosuluna baglar.
 */
void test_battery_not_sent_during_stopdt(void)
{
    static const uint8_t stopdt_con[] = {0x68U, 0x04U, 0x23U, 0x00U, 0x00U, 0x00U};

    init_station_with_battery(0x01U);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    transport.frame_count = 0U;

    const uint32_t reads_before_stop = product.battery_read_count;

    product.battery_siq = 0x00U;
    receive(stopdt_act, sizeof(stopdt_act));
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(reads_before_stop, product.battery_read_count);

    acknowledge(2U);

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(reads_before_stop, product.battery_read_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(stopdt_con, transport.frames[0], sizeof(stopdt_con));

    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, transport.frames[1], sizeof(startdt_con));
    assert_battery_frame(2U, 2U, 0x00U);
}

/**
 * @brief Batarya IOA'si 0 ise veya callback yoksa batarya gonderilmez.
 * On kosul: (1) callback var, IOA 0; (2) IOA var, callback yok.
 * Yontem:   Her durumda STARTDT_ACT al ve iki kez poll.
 * Beklenen: Yalniz STARTDT_CON ve M_EI.
 * Kaynak:   Eski send_battery_warning(): callback NULL veya IOA 0 ise gonderim yok.
 */
void test_battery_skipped_without_ioa_or_callback(void)
{
    init_station_with_battery(0x01U);
    iec104_config_t config = make_config();
    const iec104_io_t io = { .send = send_frame, .on_event = on_event, .get_battery_warning = get_battery_warning };

    iec104_init(&io, &config);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    setUp();
    config.ioa_aku_uyarisi = iec104_make_ioa_3byte(BATTERY_IOA);
    init_station(&config);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
}

/**
 * @brief Soket resetinden sonraki yeni baglantida ayni batarya degeri bir kez daha gider.
 * On kosul: Batarya SIQ=0x00 ile gonderildi (uyari yok). Deger sifir oldugu icin yalniz gonderildi bayragi
 *           sinanir.
 * Yontem:   iec104_reset(); yeni baglantida STARTDT_ACT al ve poll.
 * Beklenen: STARTDT_CON, M_EI (N(S)=0) ve batarya (N(S)=1, SIQ 0x00).
 * Kaynak:   Eski motor soket resetinde battery_sent bayragini temizler.
 */
void test_battery_resent_on_new_connection(void)
{
    init_station_with_battery(0x00U);
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);

    iec104_reset();
    transport.frame_count = 0U;
    receive(startdt_act, sizeof(startdt_act));
    libiec104_poll();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(end_of_init, transport.frames[1], sizeof(end_of_init));
    assert_battery_frame(2U, 1U, 0x00U);
}

/*** end of file ***/
