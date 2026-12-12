/*
 * test_iec104_1_command.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kutuphane girisinden (iec104_1.c) komut islemeyi sinar: ret sirasi, tek komut ve SBO, saat, reset, test
 * komutu ve sorgu. Baytlar iec104_data_received_1() ile verilir, sonuc hattaki cercevelerden okunur.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_1.h"
#include "iec104_frame.h"

#include <string.h>

TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")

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
#define NO_BAD_OBJECT        SIZE_MAX
#define DATA_MAX_POINTS      130U
#define DATA_OBJECT_IOA_STEP 0x10000U
#define DATA_UNENCODABLE_IOA 0x1000000U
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
    uint32_t    time_after_execute_ms;  /* 0 degilse komut uygulanirken saat bu degere ilerler. */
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
static uint8_t              unsupported_type_id;    /* 0: uygulama butun tipleri destekler. */
static bool                 should_ack_replies;
static uint32_t             now_ms;
static uint16_t             scada_send_sequence;
static uint16_t             sent_i_frame_count;     /* RTU'nun bu baglantida gonderdigi I cercevesi sayisi. */
static uint16_t             last_ack;               /* SCADA'nin son gonderdigi N(R). */
static uint32_t             reset_event_count;
static uint32_t             close_event_count;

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
    size_t                          asked_indexes[16];  /* Istenen data_index sirasi. */
    uint8_t                         asked_qois[16];     /* Ayni siradaki istegin QOI'si. */
    size_t                          asked_count;
    size_t                          points_per_set;     /* Her kumedeki nesne sayisi. */
    size_t                          bad_object_index;   /* Bu siradaki nesne kodlanamaz; NO_BAD_OBJECT ise yok. */
    uint8_t                         type_id;            /* Kumenin bildirdigi tip. */
    bool                            has_null_objects;   /* Kume OK ile NULL dizi dondurur. */
} data_port_t;

static data_port_t data_port;

static bool send_frame(const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)call_count;

    if (!transport.is_writable) {
        return false;
    }

    if ((frame[2] & 0x01U) == 0U) {
        sent_i_frame_count++;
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
    if (command_port.time_after_execute_ms != 0U) {
        now_ms = command_port.time_after_execute_ms;
    }

    return command_port.is_accepted;
}

/* Uygulamanin destekledigi komut tipleri: unsupported_type_id disindaki butun tipler. */
static bool is_type_supported(uint8_t type_id, int call_count)
{
    (void)call_count;

    return type_id != unsupported_type_id;
}

/* Uygulama reset istegini IOA=0 veya RESET_IOA ile kabul eder. */
static bool is_c_rp_na_1_supported(uint32_t ioa, int call_count)
{
    (void)call_count;

    return (ioa == 0U) || (ioa == RESET_IOA);
}

/* Uygulamanin nokta listesi: IOA=100, 200 ve 250 tek komut olarak tanimli. */
static bool is_c_sc_na_1_supported(uint32_t ioa, int call_count)
{
    (void)call_count;
    command_port.supported_call_count++;

    return is_command_allowed && ((ioa == FIRST_IOA) || (ioa == SECOND_IOA) || (ioa == THIRD_IOA));
}

static iec104_interrogation_data_status_t get_interrogation_data(uint8_t qoi, size_t data_index,
                                                                 iec104_interrogation_data_t *data, int call_count)
{
    static iec104_m_sp_na_1_t points[DATA_MAX_POINTS];

    (void)call_count;
    data_port.call_count++;
    if (data_port.asked_count < (sizeof(data_port.asked_indexes) / sizeof(data_port.asked_indexes[0])))
    {
        data_port.asked_indexes[data_port.asked_count] = data_index;
        data_port.asked_qois[data_port.asked_count]    = qoi;
        data_port.asked_count++;
    }

    if (data_index == data_port.error_index)
    {
        /* Hata sonrasi ilk olumsuz ACT_TERM denemesi TX'te reddedilsin. */
        transport.is_writable = !data_port.should_block_tx_on_error;

        return IEC104_INTERROGATION_DATA_ERROR;
    }

    if (!data_port.is_endless && (data_index >= data_port.count)) {
        return IEC104_INTERROGATION_DATA_END;
    }

    /* Her kume points_per_set nokta tasir; ilk noktanin IOA'si kume sirasini, sonrakiler nesne sirasini gosterir. */
    for (size_t i = 0U; i < data_port.points_per_set; i++)
    {
        points[i] = (iec104_m_sp_na_1_t){
            .ioa = ((DATA_FIRST_IOA + (uint32_t)data_index) & 0xFFFFU) + (uint32_t)(i * DATA_OBJECT_IOA_STEP),
            .value = true
        };
    }

    if (data_port.bad_object_index < data_port.points_per_set) {
        points[data_port.bad_object_index].ioa = DATA_UNENCODABLE_IOA;
    }

    *data = (iec104_interrogation_data_t){
        .type_id = data_port.type_id, .objects = data_port.has_null_objects ? NULL : points,
        .object_count = data_port.points_per_set
    };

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

static void handle_event(iec104_port_event_t event, int call_count)
{
    (void)call_count;
    if (event == IEC104_PORT_EVENT_RESET_CONFIRMED) {
        reset_event_count++;
    } else if (event == IEC104_PORT_EVENT_CLOSED) {
        close_event_count++;
    } else {
        /* LINK_STARTED bu dosyada sayilmaz. */
    }
}

void setUp(void)
{
    now_ms              = 0U;
    scada_send_sequence = 0U;
    reset_event_count   = 0U;
    close_event_count   = 0U;
    is_command_allowed  = true;
    unsupported_type_id = 0U;
    should_ack_replies  = true;
    memset(&transport, 0, sizeof(transport));
    memset(&command_port, 0, sizeof(command_port));
    memset(&clock_port, 0, sizeof(clock_port));
    memset(&data_port, 0, sizeof(data_port));
    transport.is_writable    = true;
    command_port.is_accepted = true;
    clock_port.is_accepted   = true;
    data_port.error_index    = NO_DATA_ERROR;
    data_port.points_per_set   = 1U;
    data_port.bad_object_index = NO_BAD_OBJECT;
    data_port.type_id          = IEC104_ASDU_TYPE_M_SP_NA_1;
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_time_ms);
    iec104_execute_c_sc_na_1_Stub(execute_c_sc_na_1);
    iec104_is_type_supported_Stub(is_type_supported);
    iec104_is_c_rp_na_1_supported_Stub(is_c_rp_na_1_supported);
    iec104_is_c_sc_na_1_supported_Stub(is_c_sc_na_1_supported);
    iec104_set_clock_Stub(set_clock);
    iec104_get_interrogation_data_Stub(get_interrogation_data);
    iec104_is_interrogation_supported_Stub(is_interrogation_supported);
    iec104_handle_event_Stub(handle_event);
}

void tearDown(void)
{
    iec104_close();
}

/* SCADA, RTU'nun gonderdigi butun I cercevelerini S cercevesiyle onaylar. */
static void receive_s_ack(void)
{
    last_ack = sent_i_frame_count;

    const uint8_t s_frame[] = {
        IEC104_FRAME_START_BYTE, IEC104_CONTROL_LEN, 0x01U, 0U, (uint8_t)(last_ack << 1U), (uint8_t)(last_ack >> 7U)
    };

    iec104_data_received_1(s_frame, sizeof(s_frame));
}

/* Olay: M_SP_NA_1, COT=3, IOA=16. Pencereyi doldurmak icin kullanilir. */
static void send_event(void)
{
    const iec104_m_sp_na_1_t point = { .ioa = 0x10U, .value = true };

    TEST_ASSERT_EQUAL_UINT(1U, iec104_send_m_sp_na_1(IEC104_FRAME_COT_SPONTANEOUS, &point, 1U));
}

/* Sorgu suruyorsa veri kapisi kapalidir. Yalniz aktarim acik ve yanit yuvasi bosken anlamlidir. */
static bool is_interrogation_active(void)
{
    return !iec104_can_send_data();
}

/* Ayarlari verir, baglantiyi acar ve aktarimi baslatir. t3 kapali, w yuksek tutulur. Baslatma sonu (M_EI,
 * N(S)=0) onaylanir; testler bos pencereyle ve N(S)=1'den baslar. */
static void start(uint16_t k, bool is_sbo_active)
{
    const iec104_config_1_t config = {
        .common_address    = STATION_ADDRESS,
        .k                 = k,
        .w                 = 8U,
        .t1_ms             = T1_MS,
        .t2_ms             = 500U,
        .t3_ms             = 0U,
        .is_sbo_active     = is_sbo_active,
        .select_timeout_ms = SELECT_TIMEOUT_MS
    };

    scada_send_sequence = 0U;
    sent_i_frame_count  = 0U;
    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    receive_s_ack();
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

/* ASDU'yu SCADA'nin sonraki I cercevesine koyar ve kutuphaneye verir. N(R), istenirse RTU'nun gonderdigi butun
 * I cercevelerini onaylar; istenmezse son onay yinelenir. */
static void receive_asdu(const uint8_t *asdu, size_t asdu_len)
{
    uint8_t frame[IEC104_APDU_MAX_LEN];

    if (should_ack_replies) {
        last_ack = sent_i_frame_count;
    }

    frame[0] = IEC104_FRAME_START_BYTE;
    frame[1] = (uint8_t)(asdu_len + IEC104_CONTROL_LEN);
    frame[2] = (uint8_t)(scada_send_sequence << 1U);
    frame[3] = (uint8_t)(scada_send_sequence >> 7U);
    frame[4] = (uint8_t)(last_ack << 1U);
    frame[5] = (uint8_t)(last_ack >> 7U);
    memcpy(&frame[IEC104_APCI_LEN], asdu, asdu_len);
    scada_send_sequence++;

    iec104_data_received_1(frame, asdu_len + IEC104_APCI_LEN);
}

/* Tek komutu gonderir; uygulama portu bu komutla cagrilip kabul ettiyse true doner. */
static bool receive_single_command(uint32_t ioa, uint8_t sco)
{
    uint8_t  asdu[COMMAND_ASDU_LEN];
    uint32_t call_count = command_port.call_count;

    make_single_command(asdu, ioa, sco);
    transport.frame_count = 0U;
    receive_asdu(asdu, sizeof(asdu));

    return (command_port.call_count != call_count) && command_port.is_accepted;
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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);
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

    bool is_executed = receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    TEST_ASSERT_FALSE(is_executed);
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

    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_SELECT_ON, COT_ACT_CON);

    is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_CON);
    assert_command_reply(1U, FIRST_IOA, SCO_EXECUTE_ON, COT_ACT_TERM);
}

/**
 * @brief SBO calisma aninda acilinca secimsiz execute reddedilir.
 * On kosul: SBO kapali.
 * Yontem:   Execute gonder, iec104_set_sbo() ile SBO'yu ac, ayni execute'u tekrar gonder.
 * Beklenen: Ilk execute uygulanir; SBO acildiktan sonra execute olumsuz ACT_CON alir ve uygulama cagrilmaz.
 * Kaynak:   Eski iec104.c iec104_set_sbo_state(); WEB kilavuzu SBO ayari.
 */
void test_set_sbo_on_at_runtime_requires_select(void)
{
    start(12U, false);
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON));

    TEST_ASSERT_TRUE(iec104_set_sbo(true, SELECT_TIMEOUT_MS));
    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(is_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief SBO ayari degisince bekleyen secim silinir; ayni degerlerle cagri secimi korur.
 * On kosul: SBO acik, IOA=100 secildi.
 * Yontem:   Ayni ayarla set_sbo cagir ve execute et; sonra yeniden sec, SBO'yu kapatip ac, execute gonder.
 * Beklenen: Degismeyen ayarda execute uygulanir; kapat-ac sonrasinda onceki secim gecersizdir.
 * Kaynak:   iec104_set_sbo() sozlesmesi.
 */
void test_set_sbo_change_clears_selections(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    TEST_ASSERT_TRUE(iec104_set_sbo(true, SELECT_TIMEOUT_MS));
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON));

    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    TEST_ASSERT_TRUE(iec104_set_sbo(false, 0U));
    TEST_ASSERT_TRUE(iec104_set_sbo(true, SELECT_TIMEOUT_MS));
    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(is_executed);
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
}

/**
 * @brief Gecersiz SBO ayari reddedilir; onceki ayar ve select kayitlari korunur.
 * On kosul: Once ayarlar yok; sonra SBO acik ve IOA=100 secildi.
 * Yontem:   Ayarlar verilmeden iec104_set_sbo() cagir; sonra SBO acik ve sure 0 ver; ardindan execute gonder.
 * Beklenen: Ikisi de false; execute onceki select ile uygulanir.
 * Kaynak:   iec104_set_sbo() donus sozlesmesi.
 */
void test_set_sbo_rejects_invalid_setting_and_keeps_state(void)
{
    TEST_ASSERT_FALSE(iec104_init_1(NULL));
    TEST_ASSERT_FALSE(iec104_set_sbo(false, 0U));

    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    TEST_ASSERT_FALSE(iec104_set_sbo(true, 0U));
    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON));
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
    receive_asdu(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8(COT_NEGATIVE_CON, transport.frames[0][IEC104_APCI_LEN + IEC104_ASDU_COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);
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
    bool is_executed = receive_single_command(SECOND_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);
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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(is_executed);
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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(is_executed);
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
 * Kaynak:   Eski iec104.c iki bagimsiz role secimi; iec104_1.c select tablosu (SELECT_COUNT).
 */
void test_third_select_is_rejected_and_keeps_existing_selections(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_OFF);

    (void)receive_single_command(THIRD_IOA, SCO_SELECT_ON);
    assert_command_reply(0U, THIRD_IOA, SCO_SELECT_ON, COT_NEGATIVE_CON);

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);
    TEST_ASSERT_EQUAL_UINT32(FIRST_IOA, command_port.ioa);

    is_executed = receive_single_command(SECOND_IOA, SCO_EXECUTE_OFF);

    TEST_ASSERT_TRUE(is_executed);
    TEST_ASSERT_EQUAL_UINT32(SECOND_IOA, command_port.ioa);
    TEST_ASSERT_FALSE(command_port.value);
    TEST_ASSERT_EQUAL_UINT32(2U, command_port.call_count);
}

/**
 * @brief Suresi dolmus secimin yeri baska IOA'ya verilir.
 * On kosul: SBO acik; IOA=100 ve IOA=200 secildi.
 * Yontem:   Sureyi doldur, IOA=250 icin select ve execute gonder; sonra IOA=100 icin execute gonder.
 * Beklenen: IOA=250 secilir ve uygulanir; suresi dolan IOA=100 execute'u reddedilir.
 * Kaynak:   iec104_1.c select tablosu: suresi dolan kaydin yeri yeniden kullanilir.
 */
void test_expired_selection_slot_is_reused(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    (void)receive_single_command(THIRD_IOA, SCO_SELECT_ON);
    assert_command_reply(0U, THIRD_IOA, SCO_SELECT_ON, COT_ACT_CON);

    bool is_executed = receive_single_command(THIRD_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_TRUE(is_executed);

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
    const uint8_t s_frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)(sent_i_frame_count << 1U), 0U};
    iec104_data_received_1(s_frame, sizeof(s_frame));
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
 * Kaynak:   process_apdu() Adim 3: her APDU'da suresi dolan select kayitlari silinir.
 */
void test_any_apdu_clears_expired_selection(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    now_ms = SELECT_TIMEOUT_MS;
    const uint8_t s_frame[] = {0x68U, 4U, 0x01U, 0U, (uint8_t)(sent_i_frame_count << 1U), 0U};
    iec104_data_received_1(s_frame, sizeof(s_frame));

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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);

    TEST_ASSERT_FALSE(is_executed);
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

    bool is_executed = receive_single_command(FIRST_IOA, SCO_EXECUTE_OFF);

    TEST_ASSERT_TRUE(is_executed);
    TEST_ASSERT_FALSE(command_port.value);
}

/**
 * @brief Kabul edilen STOPDT_ACT select kaydini STOPDT_CON gonderilmeden siler.
 * On kosul: SBO acik, IOA=100 secildi; select yaniti henuz onaylanmadi.
 * Yontem:   STOPDT_ACT ver; S onayi ve STARTDT ile aktarimi yeniden baslat; execute gonder.
 * Beklenen: STOPDT_CON onaydan once gitmez ve aktarim durur; yeniden baslayinca execute olumsuz ACT_CON alir.
 * Kaynak:   Eski iec104.c: STOPDT_ACT role secimlerini temizler; process_apdu() Adim 3.
 */
void test_stopdt_act_clears_selection_before_stopdt_con(void)
{
    start(12U, true);
    (void)receive_single_command(FIRST_IOA, SCO_SELECT_ON);

    transport.frame_count = 0U;
    iec104_data_received_1(stopdt_act, sizeof(stopdt_act));

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_FALSE(iec104_is_link_active_1());

    receive_s_ack();
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());

    (void)receive_single_command(FIRST_IOA, SCO_EXECUTE_ON);
    assert_command_reply(0U, FIRST_IOA, SCO_EXECUTE_ON, COT_NEGATIVE_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Yeni baglanti onceki baglantidan kalan select kaydini siler.
 * On kosul: SBO acik, IOA=200 secildi.
 * Yontem:   Baglantiyi yeniden ac ve aktarimi baslat; execute gonder.
 * Beklenen: Execute olumsuz ACT_CON alir, uygulama cagrilmaz.
 * Kaynak:   iec104_open(): onceki baglantinin durumu silinir.
 */
void test_new_connection_clears_selection(void)
{
    start(12U, true);
    (void)receive_single_command(SECOND_IOA, SCO_SELECT_ON);

    start(12U, true);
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

    receive_asdu(request, sizeof(request));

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

    receive_asdu(test_command, sizeof(test_command));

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
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CA);

    request[4] = STATION_ADDRESS;
    request[5] = 0U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, test_command, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);

    memcpy(request, test_command, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x86U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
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

    receive_asdu(test_command, sizeof(test_command));

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.is_writable = true;
    iec104_poll_1();

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, test_command, sizeof(test_command), COT_ACT_CON);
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

    receive_asdu(clock_sync, sizeof(clock_sync));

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

    receive_asdu(clock_sync, sizeof(clock_sync));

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
    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);

    memcpy(request, clock_sync, sizeof(request));
    request[13] = 30U;
    request[14] = 2U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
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

    receive_asdu(request, sizeof(request));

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
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, clock_sync, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);

    memcpy(request, clock_sync, sizeof(request));
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request) - 1U);
    assert_reply(0U, request, sizeof(request) - 1U, COT_UNKNOWN_TYPE);
    TEST_ASSERT_EQUAL_UINT32(0U, clock_port.call_count);
}

/* C_RP_NA_1: COT=6, CA=1, IOA=0, QRP=1 (genel reset). */
static const uint8_t reset_request[] = {0x69U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 1U};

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

    receive_asdu(reset_request, sizeof(reset_request));

    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, reset_request, sizeof(reset_request), COT_ACT_CON);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/**
 * @brief Uygulamanin desteklemedigi komut tipi bilinmeyen tip olarak reddedilir.
 * On kosul: Uygulama portu C_SC_NA_1 icin false, diger tipler icin true doner.
 * Yontem:   Tanimli IOA'ya gecerli bir tek komut, sonra bir reset komutu gonder.
 * Beklenen: Tek komut COT=44 ve P/N=1 alir, IOA ve execute portu cagrilmaz. Reset islenir.
 * Kaynak:   iec104_port.h: iec104_is_type_supported() false ise komut COT=44 ile reddedilir.
 */
void test_type_not_supported_by_application_is_rejected_as_unknown_type(void)
{
    uint8_t asdu[COMMAND_ASDU_LEN];

    start(12U, false);
    unsupported_type_id = 45U;
    make_single_command(asdu, FIRST_IOA, SCO_EXECUTE_ON);
    receive_asdu(asdu, sizeof(asdu));

    assert_reply(0U, asdu, sizeof(asdu), 0x40U | 44U);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.supported_call_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);

    receive_asdu(reset_request, sizeof(reset_request));
    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);
}

/**
 * @brief Reset istegini uygulama kabul eder; kabul etmedigi IOA olumsuz ACT_CON alir.
 * On kosul: Uygulama portu IOA=0 ve RESET_IOA icin true doner.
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
    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);

    memcpy(request, reset_request, sizeof(request));
    request[6] = 1U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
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
        receive_asdu(request, sizeof(request));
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

    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);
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
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_CAUSE);

    memcpy(request, reset_request, sizeof(request));
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request) - 1U);
    assert_reply(0U, request, sizeof(request) - 1U, COT_UNKNOWN_TYPE);

    memcpy(request, reset_request, sizeof(request));
    request[IEC104_ASDU_COT_OFFSET] = 0x86U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), 0xC7U);
}

/**
 * @brief Yuvada bekleyen reset onayi sonraki I cercevesinin N(R)'si ile giderse reset komuttan once bildirilir.
 * On kosul: k=1; onaylanmamis bir olay pencereyi dolduruyor, reset onayi yuvada bekliyor.
 * Yontem:   Olayi onaylayan bir test komutu gonder; sonra S onayi ver.
 * Beklenen: Reset tam bir kez bildirilir; reset onayi test komutunun yanitindan once gider, test komutunun
 *           yaniti pencere acilinca gider.
 * Kaynak:   process_apdu() Adim 6: reset karari yeni komut yuvayi doldurmadan once verilir.
 */
void test_reset_request_is_consumed_before_next_command(void)
{
    start(1U, false);
    should_ack_replies = false;
    send_event();

    receive_asdu(reset_request, sizeof(reset_request));
    TEST_ASSERT_EQUAL_UINT32(0U, reset_event_count);

    should_ack_replies    = true;
    transport.frame_count = 0U;
    receive_asdu(test_command, sizeof(test_command));

    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, reset_request, sizeof(reset_request), COT_ACT_CON);

    receive_s_ack();

    TEST_ASSERT_EQUAL_UINT32(1U, reset_event_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_reply(1U, test_command, sizeof(test_command), COT_ACT_CON);
}

/**
 * @brief Reset onayi TX'e kabul edilmeden oturum kapanirsa istek silinir.
 * On kosul: k=1; onaylanmamis bir olay pencereyi dolduruyor, reset onayi yuvada bekliyor.
 * Yontem:   t1 dolunca poll cagir.
 * Beklenen: Oturum ACK_TIMEOUT ile kapanir; reset bildirilmez.
 * Kaynak:   notify_reset_when_confirmed(): baglanti once kapanirsa istek silinir.
 */
void test_reset_request_is_dropped_when_session_closes_before_confirmation(void)
{
    start(1U, false);
    should_ack_replies = false;
    send_event();
    receive_asdu(reset_request, sizeof(reset_request));

    now_ms = T1_MS;
    iec104_poll_1();

    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, iec104_get_close_reason_1());
    TEST_ASSERT_EQUAL_UINT32(1U, close_event_count);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_event_count);
}

/**
 * @brief Telden gelen Type ID 0, ASDU yok anlamina gelmez; COT=44 ile reddedilir.
 * On kosul: SBO kapali.
 * Yontem:   Type ID=0, COT=6 ile bir ASDU gonder.
 * Beklenen: Ayni ASDU COT=44 ve P/N=1 ile doner; oturum acik kalir ve yanitin N(R)'si alim sirasinin
 *           ilerledigini gosterir.
 * Kaynak:   handle_command() Adim 1: listede olmayan tip desteklenmez.
 */
void test_type_id_zero_is_rejected_with_unknown_type(void)
{
    const uint8_t request[] = {0x00U, 1U, 0x06U, 0U, STATION_ADDRESS, 0U, 0x10U, 0U, 0U, 0x01U};

    start(12U, false);

    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_TYPE);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(scada_send_sequence << 1U), transport.frames[0][4]);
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

    receive_asdu(request, sizeof(request));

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

    receive_asdu(request, sizeof(request));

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

    receive_asdu(request, sizeof(request));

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

    receive_asdu(request, sizeof(request));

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
    receive_asdu(request, sizeof(request));
    assert_reply(0U, request, sizeof(request), 0xC7U);

    request[IEC104_ASDU_COT_OFFSET] = 0x46U;
    transport.frame_count = 0U;
    receive_asdu(request, sizeof(request));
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

    bool is_executed = receive_single_command(FIRST_IOA, 0x0DU);

    TEST_ASSERT_TRUE(is_executed);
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

    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 20U, 7U);
    assert_data_frame(1U, 0U, 20U, 7U);
    assert_data_frame(2U, 1U, 20U, 7U);
    assert_data_frame(3U, 2U, 20U, 7U);
    assert_interrogation_frame(4U, COT_ACT_TERM, 20U, 7U);
    TEST_ASSERT_EQUAL_UINT8(20U, data_port.asked_qois[0]);
    TEST_ASSERT_FALSE(is_interrogation_active());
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
    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_TRUE(is_interrogation_active());

    transport.is_writable = true;
    iec104_poll_1();
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 21U, 0U);
    assert_data_frame(1U, 0U, 21U, 0U);

    receive_s_ack();
    iec104_poll_1();
    receive_s_ack();
    iec104_poll_1();

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_data_frame(2U, 1U, 21U, 0U);
    assert_data_frame(3U, 2U, 21U, 0U);
    assert_interrogation_frame(4U, COT_ACT_TERM, 21U, 0U);
    TEST_ASSERT_FALSE(is_interrogation_active());

    /* Pencere doluyken reddedilen data_index=1 ayni QOI ile tekrar istenir; sira atlanmaz. Her istegin
     * (qoi, data_index) cifti ayri denetlenir. */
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
    receive_asdu(first, sizeof(first));

    receive_asdu(second, sizeof(second));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());

    transport.is_writable = true;
    iec104_poll_1();
    iec104_poll_1();

    assert_reply(0U, second, sizeof(second), COT_NEGATIVE_CON);
    assert_interrogation_frame(1U, COT_ACT_CON, 20U, 7U);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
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
    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    uint32_t port_calls = data_port.call_count;

    transport.is_writable = true;
    iec104_poll_1();

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    assert_interrogation_frame(2U, 0x4AU, 20U, 0U);
    TEST_ASSERT_EQUAL_UINT32(port_calls, data_port.call_count);
    TEST_ASSERT_FALSE(is_interrogation_active());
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
        receive_asdu(request, sizeof(request));
        assert_reply(0U, request, sizeof(request), COT_NEGATIVE_CON);
    }

    TEST_ASSERT_FALSE(is_interrogation_active());
    TEST_ASSERT_EQUAL_UINT32(1U, data_port.supported_call_count);
    TEST_ASSERT_EQUAL_UINT8(25U, data_port.last_asked_qoi);
    TEST_ASSERT_EQUAL_UINT32(0U, data_port.call_count);
}

/**
 * @brief STOPDT sirasinda sorgu duraklar, veri portu cagrilmaz; STARTDT sonrasinda kaldigi yerden surer.
 * On kosul: k=2; ACT_CON ve veri 0 gitti, pencere dolu.
 * Yontem:   STOPDT_ACT al, S onayi ver, poll cagir; STARTDT_ACT al, S onayi ver.
 * Beklenen: Durmusken port cagrilmaz; STARTDT_CON'dan sonra veri 1, veri 2 ve onaydan sonra ACT_TERM gider.
 * Kaynak:   Eski iec104.c: STOPDT_ACT yalniz role secimlerini temizler, sorguya dokunmaz.
 */
void test_interrogation_pauses_during_stopdt_and_resumes(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(2U, false);
    data_port.count = 3U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);

    iec104_data_received_1(stopdt_act, sizeof(stopdt_act));
    receive_s_ack();
    TEST_ASSERT_FALSE(iec104_is_link_active_1());

    uint32_t port_calls = data_port.call_count;
    iec104_poll_1();
    TEST_ASSERT_EQUAL_UINT32(port_calls, data_port.call_count);

    transport.frame_count = 0U;
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    receive_s_ack();

    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_data_frame(1U, 1U, 20U, 0U);
    assert_data_frame(2U, 2U, 20U, 0U);
    assert_interrogation_frame(3U, COT_ACT_TERM, 20U, 0U);
    TEST_ASSERT_FALSE(is_interrogation_active());
}

/**
 * @brief SBO ayari sorguyu iptal etmez; yeni baglanti ve kapanan oturum sorguyu siler.
 * On kosul: TX kapali; sorgu ACT_CON'u bekliyor.
 * Yontem:   SBO ayarini degistir; baglantiyi yeniden ac; yeni sorguyu hatali baytla kapanan oturumda birak.
 * Beklenen: SBO degisikliginden sonra sorgu surer; yeni baglantida ve kapali oturumda sorgu cercevesi gitmez,
 *           veri portu cagrilmaz.
 * Kaynak:   Eski iec104.c: STOPDT ve SBO sorguya dokunmaz; iec104_open() ve run_interrogation() CLOSED dali.
 */
void test_interrogation_survives_sbo_change_and_is_cleared_on_reset_or_close(void)
{
    const uint8_t garbage[] = {0x00U};
    uint8_t       request[INTERROGATION_LEN];

    start(12U, false);
    transport.is_writable = false;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);
    receive_asdu(request, sizeof(request));

    TEST_ASSERT_TRUE(iec104_set_sbo(true, SELECT_TIMEOUT_MS));
    TEST_ASSERT_TRUE(is_interrogation_active());

    /* Yeni baglanti: onceki sorgu silinir, veri kapisi aciktir. */
    transport.is_writable = true;
    start(12U, false);
    iec104_poll_1();
    TEST_ASSERT_FALSE(is_interrogation_active());
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    /* Kapanan oturum: bekleyen sorgunun cercevesi TX acilinca da gitmez. */
    transport.is_writable = false;
    receive_asdu(request, sizeof(request));
    iec104_data_received_1(garbage, sizeof(garbage));
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, iec104_get_close_reason_1());

    transport.is_writable = true;
    iec104_poll_1();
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

    receive_asdu(request, sizeof(request));

    assert_reply(0U, request, sizeof(request), COT_UNKNOWN_IOA);
}

/**
 * @brief Oturum REPLY_OVERLOAD ile kapanirsa tek komut portu cagrilmaz.
 * On kosul: k=1; onaylanmamis bir olay pencereyi dolduruyor, ilk komutun yaniti yuvada bekliyor.
 * Yontem:   Ikinci tek komutu gonder.
 * Beklenen: Oturum REPLY_OVERLOAD ile kapanir; uygulama yalniz ilk komutta cagrildi.
 * Kaynak:   process_apdu() Adim 5; eski iec104.c dolu yuva yolu.
 */
void test_reply_overload_does_not_execute_command(void)
{
    start(1U, false);
    should_ack_replies = false;
    send_event();

    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    TEST_ASSERT_FALSE(receive_single_command(SECOND_IOA, SCO_EXECUTE_ON));

    TEST_ASSERT_FALSE(iec104_is_link_active_1());
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_REPLY_OVERLOAD, iec104_get_close_reason_1());
    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
}

/**
 * @brief t1 tur icinde dolarsa komut yaniti tamamlanir, oturum sonraki turda kapanir.
 * On kosul: t=0'da gonderilen olay onaylanmadi; komut uygulanirken saat t1'e ilerler.
 * Yontem:   Tek komutu gonder; sonra poll cagir.
 * Beklenen: Uygulama bir kez cagrilir, ACT_CON ve ACT_TERM gider, oturum acik kalir; poll'da ACK_TIMEOUT.
 * Kaynak:   Oturumun tur kurali: t1 kararini handle_apci veya poll girisi verir.
 */
void test_t1_expiring_within_turn_lets_reply_complete(void)
{
    start(12U, false);
    should_ack_replies = false;
    send_event();
    command_port.time_after_execute_ms = T1_MS;

    TEST_ASSERT_TRUE(receive_single_command(FIRST_IOA, SCO_EXECUTE_ON));

    TEST_ASSERT_EQUAL_UINT32(1U, command_port.call_count);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());

    iec104_poll_1();

    TEST_ASSERT_FALSE(iec104_is_link_active_1());
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, iec104_get_close_reason_1());
}

/**
 * @brief Gecersiz komut ayarlari reddedilir ve basarisiz init sonrasinda baglanti acilmaz.
 * On kosul: Gecerli oturum ayarlari.
 * Yontem:   CA=0, CA=65535, SBO acik ve sure 0 ayarlarini ver; sonra komut gonder.
 * Beklenen: Hepsi false; SBO kapaliyken sure 0 kabul edilir; basarisiz init sonrasi
 *           iec104_open() false doner, komut islenmez ve yanit gitmez.
 * Kaynak:   iec104_init_1() ayar denetimi.
 */
void test_init_rejects_invalid_config(void)
{
    iec104_config_1_t config = {
        .common_address = STATION_ADDRESS, .k = 12U, .w = 8U, .t1_ms = T1_MS, .t2_ms = 500U
    };
    uint8_t asdu[COMMAND_ASDU_LEN];

    TEST_ASSERT_TRUE(iec104_init_1(&config));

    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_init_1(&config));
    config.common_address = 0xFFFFU;
    TEST_ASSERT_FALSE(iec104_init_1(&config));
    config.common_address = STATION_ADDRESS;

    config.is_sbo_active = true;
    TEST_ASSERT_FALSE(iec104_init_1(&config));
    config.is_sbo_active = false;

    TEST_ASSERT_FALSE(iec104_init_1(NULL));
    TEST_ASSERT_FALSE(iec104_open());

    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    make_single_command(asdu, FIRST_IOA, SCO_EXECUTE_ON);
    receive_asdu(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(0U, command_port.call_count);
}

/* Veri cercevesindeki nesne sayisi (VSQ) ve ilk nesnenin IOA'sinin ust bayti (kume icindeki nesne sirasi). */
static void assert_data_objects(size_t index, uint8_t object_count, uint8_t first_object_index)
{
    const uint8_t *asdu = &transport.frames[index][IEC104_APCI_LEN];

    TEST_ASSERT_LESS_THAN_UINT(transport.frame_count, index);
    TEST_ASSERT_EQUAL_UINT8(object_count, asdu[1]);
    TEST_ASSERT_EQUAL_UINT8(first_object_index, asdu[8]);
}

/**
 * @brief Tek ASDU'ya sigmayan veri kumesini kutuphane boler; uygulama yalniz diziyi verir.
 * On kosul: Aktarim basladi, pencere genis. Veri portu 130 noktalik tek kume secer.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON, 60 + 60 + 10 noktali uc M_SP_NA_1 (COT=20, sorgunun OA'si) ve ACT_TERM. Port kumeyi bir
 *           kez, sonu ogrenmek icin bir kez daha sorulur.
 * Kaynak:   iec104_get_interrogation_data() sozlesmesi: basligi, kodlamayi ve bolmeyi kutuphane yapar.
 */
void test_interrogation_splits_large_data_set_into_frames(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count          = 1U;
    data_port.points_per_set = 130U;
    make_interrogation(request, 20U, 7U, STATION_ADDRESS);

    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 20U, 7U);
    assert_data_frame(1U, 0U, 20U, 7U);
    assert_data_objects(1U, 60U, 0U);
    assert_data_objects(2U, 60U, 60U);
    assert_data_objects(3U, 10U, 120U);
    assert_interrogation_frame(4U, COT_ACT_TERM, 20U, 7U);
    TEST_ASSERT_EQUAL_UINT(2U, data_port.asked_count);
    TEST_ASSERT_EQUAL_UINT(0U, data_port.asked_indexes[0]);
    TEST_ASSERT_EQUAL_UINT(1U, data_port.asked_indexes[1]);
}

/**
 * @brief Pencere kume ortasinda dolarsa sorgu kaldigi nesneden surer; nesne yinelenmez ve atlanmaz.
 * On kosul: k=2, veri portu 130 noktalik tek kume secer.
 * Yontem:   Sorguyu al; her pencere dolusunda S onayi verip poll cagir.
 * Beklenen: Ilk tur ACT_CON ve ilk 60 nokta; ikinci tur 60. ve 120. noktadan baslayan iki cerceve; ucuncu tur
 *           ACT_TERM. Kume bitene kadar ayni data_index=0 yeniden istenir; sonra data_index=1 sorulur.
 * Kaynak:   iec104_get_interrogation_data() sozlesmesi: pencere dolarsa ayni kume tekrar istenir.
 */
void test_interrogation_resumes_data_set_after_window_fills(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(2U, false);
    data_port.count          = 1U;
    data_port.points_per_set = 130U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);

    receive_asdu(request, sizeof(request));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_data_objects(1U, 60U, 0U);

    receive_s_ack();
    iec104_poll_1();
    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_data_objects(2U, 60U, 60U);
    assert_data_objects(3U, 10U, 120U);
    TEST_ASSERT_TRUE(is_interrogation_active());

    receive_s_ack();
    iec104_poll_1();
    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    assert_interrogation_frame(4U, COT_ACT_TERM, 20U, 0U);
    TEST_ASSERT_FALSE(is_interrogation_active());
    TEST_ASSERT_EQUAL_UINT(0U, data_port.asked_indexes[0]);
    TEST_ASSERT_EQUAL_UINT(0U, data_port.asked_indexes[1]);
    TEST_ASSERT_EQUAL_UINT(1U, data_port.asked_indexes[2]);
}

/**
 * @brief Sorgu verisindeki kodlanamayan nesne atlanir; diger nesneler gider ve sorgu olumlu biter.
 * On kosul: Aktarim basladi. Uc noktalik kumenin ortadaki noktasinin IOA'si 24 biti asiyor.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON, 0. ve 2. noktayi tasiyan iki veri cercevesi ve olumlu ACT_TERM.
 * Kaynak:   Kullanici karari 2026-12-11: kodlanamayan nesne loglanir, atlanir, gonderim surer.
 */
void test_interrogation_skips_unencodable_object(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count            = 1U;
    data_port.points_per_set   = 3U;
    data_port.bad_object_index = 1U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);

    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(4U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 20U, 0U);
    assert_data_objects(1U, 1U, 0U);
    assert_data_objects(2U, 1U, 2U);
    assert_interrogation_frame(3U, COT_ACT_TERM, 20U, 0U);
    TEST_ASSERT_FALSE(is_interrogation_active());
}

/**
 * @brief Port OK ile kullanilamayan kume verirse sorgu olumsuz ACT_TERM ile biter.
 * On kosul: Aktarim basladi. Port sirasiyla NULL dizi ve gonderilmeyen tip (C_SC_NA_1) dondurur.
 * Yontem:   Her durum icin QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: Her sorguda ACT_CON ve olumsuz ACT_TERM; veri cercevesi yok.
 * Kaynak:   iec104_get_interrogation_data() sozlesmesi: nesne bildirip NULL dizi veya gonderilmeyen tip ERROR.
 */
void test_interrogation_with_unusable_data_set_ends_negative(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count = 1U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);

    for (uint8_t scenario = 0U; scenario < 2U; scenario++)
    {
        data_port.has_null_objects = (scenario == 0U);
        data_port.type_id          = (scenario == 1U) ? IEC104_ASDU_TYPE_C_SC_NA_1 : IEC104_ASDU_TYPE_M_SP_NA_1;
        transport.frame_count      = 0U;

        receive_asdu(request, sizeof(request));

        TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
        assert_interrogation_frame(0U, COT_ACT_CON, 20U, 0U);
        TEST_ASSERT_EQUAL_UINT8(COT_ACT_TERM | 0x40U, transport.frames[1][IEC104_APCI_LEN + IEC104_ASDU_COT_OFFSET]);
        TEST_ASSERT_FALSE(is_interrogation_active());
    }
}

/**
 * @brief Bos veri kumesi atlanir; sorgu siradaki kumeyle surer ve olumlu biter.
 * On kosul: Aktarim basladi. Port iki kume icin OK ile object_count=0 dondurur.
 * Yontem:   QOI=20 ile C_IC_NA_1 gonder.
 * Beklenen: ACT_CON ve olumlu ACT_TERM; veri cercevesi yok. Port 0, 1 ve 2 siralarini bir kez sorar.
 * Kaynak:   iec104_get_interrogation_data() sozlesmesi: object_count 0 ise kume atlanir.
 */
void test_interrogation_skips_empty_data_set(void)
{
    uint8_t request[INTERROGATION_LEN];

    start(12U, false);
    data_port.count          = 2U;
    data_port.points_per_set = 0U;
    make_interrogation(request, 20U, 0U, STATION_ADDRESS);

    receive_asdu(request, sizeof(request));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    assert_interrogation_frame(0U, COT_ACT_CON, 20U, 0U);
    assert_interrogation_frame(1U, COT_ACT_TERM, 20U, 0U);
    TEST_ASSERT_EQUAL_UINT(3U, data_port.asked_count);
    TEST_ASSERT_EQUAL_UINT(2U, data_port.asked_indexes[2]);
}

/**
 * @brief NULL veri islenmez.
 * On kosul: Aktarim basladi.
 * Yontem:   iec104_data_received_1(NULL, 4) cagir.
 * Beklenen: Cerceve gitmez, oturum acik kalir.
 * Kaynak:   iec104_data_received_1() arguman denetimi.
 */
void test_null_data_is_ignored(void)
{
    start(12U, false);

    iec104_data_received_1(NULL, 4U);

    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
}

/*** end of file ***/
