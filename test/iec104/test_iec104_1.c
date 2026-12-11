/*
 * test_iec104_1.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kutuphane giris dosyasinin (iec104_1.c) host testleri: akis sirasi, olaylar ve dizi alan gonderim islevleri.
 * Gercek oturum, alim, kontrol ve kodlayicilar derlenir; yalniz uygulama portlari taklit edilir.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_1.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_single_point.c")
TEST_SOURCE_FILE("iec104_asdu_measured_value.c")

#define MAX_TX_FRAMES       16U
#define MAX_EVENTS          8U
#define STATION_ADDRESS     5U
#define ORIGINATOR_ADDRESS  9U
#define T1_MS               1000U

/* I cercevesindeki alanlarin konumu: APCI[6], sonra tip, VSQ, COT, OA, CA[2], ilk IOA[3]. */
#define TYPE_OFFSET         6U
#define VSQ_OFFSET          7U
#define COT_OFFSET          8U
#define OA_OFFSET           9U
#define CA_OFFSET           10U
#define IOA_OFFSET          12U

#define TYPE_M_SP_NA_1      1U
#define TYPE_M_SP_TB_1      30U
#define TYPE_M_ME_TF_1      36U
#define TYPE_M_EI_NA_1      70U
#define TYPE_C_IC_NA_1      100U
#define COT_SPONTANEOUS     3U
#define COT_ACT_CON         7U
#define COT_ACT_TERM        10U

typedef struct
{
    uint8_t     frames[MAX_TX_FRAMES][IEC104_APDU_MAX_LEN];
    size_t      frame_lens[MAX_TX_FRAMES];
    size_t      frame_count;
    uint8_t     rejected_type_id;   /* Bu tipteki I cercevelerini reddet; 0 ise kapali. */
} transport_t;

static transport_t          transport;
static iec104_port_event_t  events[MAX_EVENTS];
static size_t               event_count;
static uint32_t             now_ms;
static size_t               data_asdu_count;    /* Sorgu verisi portunun uretecegi ASDU sayisi. */

static const uint8_t startdt_act[] = {0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};

/* C_IC_NA_1: N(S)=0, N(R)=0, COT=6, OA=0, CA=5, IOA=0, QOI=20. */
static const uint8_t interrogation[] = {
    0x68U, 0x0EU, 0x00U, 0x00U, 0x00U, 0x00U, TYPE_C_IC_NA_1, 0x01U, 0x06U, 0x00U, STATION_ADDRESS, 0x00U,
    0x00U, 0x00U, 0x00U, 20U
};

static bool send_frame(void *tx_context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)tx_context;
    (void)call_count;

    bool is_i_frame = (frame_len > IEC104_APCI_LEN) && ((frame[2] & 0x01U) == 0U);

    if (is_i_frame && (transport.rejected_type_id != 0U) && (frame[TYPE_OFFSET] == transport.rejected_type_id)) {
        return false;
    }

    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, transport.frame_count);
    (void)memcpy(transport.frames[transport.frame_count], frame, frame_len);
    transport.frame_lens[transport.frame_count] = frame_len;
    transport.frame_count++;

    return true;
}

static uint32_t get_uptime_ms(int call_count)
{
    (void)call_count;

    return now_ms;
}

static void handle_event(iec104_port_event_t event, int call_count)
{
    (void)call_count;
    TEST_ASSERT_LESS_THAN_UINT(MAX_EVENTS, event_count);
    events[event_count] = event;
    event_count++;
}

static bool is_interrogation_supported(uint8_t qoi, int call_count)
{
    (void)call_count;

    return qoi == 20U;
}

/* Her index icin tek noktali bir M_SP_NA_1 uretir; data_asdu_count'tan sonra END doner. */
static iec104_interrogation_data_status_t build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len, int call_count)
{
    (void)call_count;
    if (request->asdu_index >= data_asdu_count) {
        return IEC104_INTERROGATION_DATA_END;
    }

    const iec104_single_point_t point = { .ioa = 1000U + (uint32_t)request->asdu_index, .value = true };

    *asdu_len = iec104_asdu_build_single_points(&request->response_header, &point, 1U, asdu, asdu_size);

    return (*asdu_len != 0U) ? IEC104_INTERROGATION_DATA_OK : IEC104_INTERROGATION_DATA_ERROR;
}

static iec104_config_1_t make_config(uint16_t k)
{
    return (iec104_config_1_t){
        .common_address     = STATION_ADDRESS,
        .originator_address = ORIGINATOR_ADDRESS,
        .k                  = k,
        .w                  = 8U,
        .t1_ms              = T1_MS,
        .t2_ms              = 500U,
        .t3_ms              = 0U
    };
}

/* Ayarlari verir, oturumu acar ve STARTDT ile aktarimi baslatir. Kayitli cerceveler ve olaylar silinir. */
static void start(uint16_t k)
{
    const iec104_config_1_t config = make_config(k);

    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    transport.frame_count = 0U;
    event_count           = 0U;
}

/* SCADA'nin S onayi: verilen N(R)'ye kadar gonderilen I cerceveleri onaylanir. */
static void receive_s_ack(uint16_t receive_sequence)
{
    const uint16_t control   = (uint16_t)(receive_sequence << 1U);
    const uint8_t  s_frame[] = {0x68U, 0x04U, 0x01U, 0x00U, (uint8_t)control, (uint8_t)(control >> 8U)};

    iec104_data_received_1(s_frame, sizeof(s_frame));
}

static uint32_t read_first_ioa(size_t frame_index)
{
    const uint8_t *bytes = &transport.frames[frame_index][IOA_OFFSET];

    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8U) | ((uint32_t)bytes[2] << 16U);
}

void setUp(void)
{
    now_ms          = 0U;
    event_count     = 0U;
    data_asdu_count = 0U;
    (void)memset(&transport, 0, sizeof(transport));
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_uptime_ms);
    iec104_handle_event_Stub(handle_event);
    iec104_is_interrogation_supported_Stub(is_interrogation_supported);
    iec104_build_interrogation_asdu_Stub(build_interrogation_asdu);
}

void tearDown(void)
{
    iec104_close();
}

/**
 * @brief STARTDT kabul edilince STARTDT_CON ve M_EI_NA_1 gider, LINK_STARTED bir kez bildirilir.
 * On kosul: Ayarlar gecerli, oturum acik.
 * Yontem:   STARTDT_ACT ver.
 * Beklenen: Iki cerceve: STARTDT_CON, sonra M_EI (COT=4, OA ve CA ayarlardan); tek LINK_STARTED olayi.
 * Kaynak:   iec104_data_received_1() Adim 1 ve handle_session_changes() Adim 2.
 */
void test_startdt_sends_confirmation_then_end_of_initialization(void)
{
    const iec104_config_1_t config = make_config(12U);

    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_FALSE(iec104_can_send_data());

    iec104_data_received_1(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_HEX8(0x0BU, transport.frames[0][2]);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_EI_NA_1, transport.frames[1][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(4U, transport.frames[1][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(ORIGINATOR_ADDRESS, transport.frames[1][OA_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(STATION_ADDRESS, transport.frames[1][CA_OFFSET]);
    TEST_ASSERT_EQUAL_UINT(1U, event_count);
    TEST_ASSERT_EQUAL(IEC104_PORT_EVENT_LINK_STARTED, events[0]);
    TEST_ASSERT_TRUE(iec104_can_send_data());
}

/**
 * @brief Gecersiz ayar baglanti acmaz.
 * On kosul: t2 >= t1 veya CA=0.
 * Yontem:   iec104_init_1() ve iec104_open() cagir.
 * Beklenen: Ikisi de false; gelen STARTDT yanitlanmaz.
 * Kaynak:   iec104_init_1(): oturum ve kontrol ayar denetimi.
 */
void test_invalid_config_does_not_open(void)
{
    iec104_config_1_t config = make_config(12U);

    config.t2_ms = T1_MS;
    TEST_ASSERT_FALSE(iec104_init_1(&config));
    TEST_ASSERT_FALSE(iec104_open());

    config                = make_config(12U);
    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_init_1(&config));
    TEST_ASSERT_FALSE(iec104_open());

    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief Hatali baslangic bayti oturumu kapatir ve CLOSED bir kez bildirilir.
 * On kosul: Aktarim basladi.
 * Yontem:   0x68 yerine 0x00 ile baslayan veri ver; sonra poll cagir ve yeni veri ver.
 * Beklenen: Neden INVALID_FRAME; tek CLOSED olayi; sonraki veri islenmez.
 * Kaynak:   handle_session_changes() Adim 3.
 */
void test_invalid_frame_closes_and_notifies_once(void)
{
    const uint8_t garbage[] = {0x00U, 0x04U};

    start(12U);

    iec104_data_received_1(garbage, sizeof(garbage));
    iec104_poll_1();
    iec104_data_received_1(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, iec104_get_close_reason_1());
    TEST_ASSERT_EQUAL_UINT(1U, event_count);
    TEST_ASSERT_EQUAL(IEC104_PORT_EVENT_CLOSED, events[0]);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_FALSE(iec104_is_link_active_1());
}

/**
 * @brief M_EI t1 icinde gonderilemezse oturum INIT_TIMEOUT ile kapanir.
 * On kosul: TX M_EI cercevelerini reddediyor; STARTDT kabul edildi.
 * Yontem:   t1 dolmadan ve dolduktan sonra poll cagir.
 * Beklenen: t1 oncesinde oturum acik ve veri kapisi kapali; t1 sonunda neden INIT_TIMEOUT ve CLOSED olayi.
 * Kaynak:   iec104_poll_1() Adim 2; eski urun IEC104_CLOSE_INIT_TIMEOUT.
 */
void test_end_of_initialization_timeout_closes_session(void)
{
    const iec104_config_1_t config = make_config(12U);

    transport.rejected_type_id = TYPE_M_EI_NA_1;
    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_data_received_1(startdt_act, sizeof(startdt_act));

    now_ms = T1_MS - 1U;
    iec104_poll_1();
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    TEST_ASSERT_FALSE(iec104_can_send_data());

    now_ms = T1_MS;
    iec104_poll_1();
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INIT_TIMEOUT, iec104_get_close_reason_1());
    TEST_ASSERT_EQUAL(IEC104_PORT_EVENT_CLOSED, events[event_count - 1U]);
}

/**
 * @brief M_EI beklerken gelen sorgunun hicbir cercevesi M_EI'den once gitmez.
 * On kosul: TX M_EI cercevelerini reddediyor; STARTDT kabul edildi; veri portu iki ASDU uretir.
 * Yontem:   C_IC_NA_1 (QOI=20) ver ve poll cagir; sonra TX'i ac ve poll cagir.
 * Beklenen: TX kapaliyken I cercevesi yok. Acilinca sira: M_EI, ACT_CON, iki veri, ACT_TERM.
 * Kaynak:   iec104_data_received_1() Adim 4 ve iec104_poll_1() Adim 3: M_EI kapisi.
 */
void test_interrogation_waits_for_end_of_initialization(void)
{
    const iec104_config_1_t config = make_config(12U);

    transport.rejected_type_id = TYPE_M_EI_NA_1;
    data_asdu_count            = 2U;
    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    transport.frame_count = 0U;

    iec104_data_received_1(interrogation, sizeof(interrogation));
    iec104_poll_1();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.rejected_type_id = 0U;
    iec104_poll_1();

    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_EI_NA_1, transport.frames[0][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(TYPE_C_IC_NA_1, transport.frames[1][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_ACT_CON, transport.frames[1][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_SP_NA_1, transport.frames[2][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_SP_NA_1, transport.frames[3][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(TYPE_C_IC_NA_1, transport.frames[4][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_ACT_TERM, transport.frames[4][COT_OFFSET]);
}

/**
 * @brief Tek ASDU'ya sigmayan olcum dizisi iki I cercevesine bolunur.
 * On kosul: Aktarim basladi, pencere genis.
 * Yontem:   20 olcumu M_ME_TF_1 ile gonder (bir ASDU en fazla 16 olcum tasir).
 * Beklenen: Donus 20; iki cerceve: 16 ve 4 nesne, SQ=0, COT=3, OA ve CA ayarlardan; ikinci cerceve 17. olcumun
 *           IOA'siyla baslar.
 * Kaynak:   iec104_send_m_me_tf_1() ve IEC104_M_ME_TF_1_MAX_VALUES.
 */
void test_send_m_me_tf_1_splits_values_into_frames(void)
{
    iec104_timed_measured_float_t values[20];

    for (size_t i = 0U; i < 20U; i++)
    {
        values[i] = (iec104_timed_measured_float_t){
            .ioa       = 5000U + (uint32_t)(i * 3U),
            .value     = (float)i,
            .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
        };
    }

    start(12U);
    TEST_ASSERT_EQUAL_UINT(16U, IEC104_M_ME_TF_1_MAX_VALUES);

    TEST_ASSERT_EQUAL_UINT(20U, iec104_send_m_me_tf_1(COT_SPONTANEOUS, values, 20U));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_ME_TF_1, transport.frames[0][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(16U, transport.frames[0][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, transport.frames[0][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(ORIGINATOR_ADDRESS, transport.frames[0][OA_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(STATION_ADDRESS, transport.frames[0][CA_OFFSET]);
    TEST_ASSERT_EQUAL_UINT(IEC104_APCI_LEN + IEC104_ASDU_HEADER_LEN + (16U * 15U), transport.frame_lens[0]);
    TEST_ASSERT_EQUAL_UINT8(4U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(values[16].ioa, read_first_ioa(1U));
}

/**
 * @brief Zaman etiketli tek nokta dizisi 22 noktada bolunur.
 * On kosul: Aktarim basladi, pencere genis.
 * Yontem:   23 noktayi M_SP_TB_1 ile gonder.
 * Beklenen: Donus 23; iki cerceve: 22 ve 1 nesne.
 * Kaynak:   iec104_send_m_sp_tb_1() ve IEC104_M_SP_TB_1_MAX_POINTS.
 */
void test_send_m_sp_tb_1_splits_points_into_frames(void)
{
    iec104_timed_single_point_t points[23];

    for (size_t i = 0U; i < 23U; i++)
    {
        points[i] = (iec104_timed_single_point_t){
            .ioa       = 300U + (uint32_t)i,
            .value     = true,
            .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
        };
    }

    start(12U);
    TEST_ASSERT_EQUAL_UINT(22U, IEC104_M_SP_TB_1_MAX_POINTS);

    TEST_ASSERT_EQUAL_UINT(23U, iec104_send_m_sp_tb_1(COT_SPONTANEOUS, points, 23U));

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_SP_TB_1, transport.frames[0][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(22U, transport.frames[0][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(1U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(points[22].ioa, read_first_ioa(1U));
}

/**
 * @brief Pencere dolunca gonderim durur, kabul edilen sayi doner ve kalan noktalar onaydan sonra gider.
 * On kosul: k=2; M_EI onaysiz oldugu icin pencerede bir yer var.
 * Yontem:   70 noktayi M_SP_NA_1 ile gonder (bir ASDU en fazla 60 nokta tasir); S onayi ver; kalani gonder.
 * Beklenen: Ilk donus 60 ve tek cerceve; onaydan sonra donus 10 ve cerceve 61. noktanin IOA'siyla baslar.
 * Kaynak:   iec104_send_m_sp_na_1() donus sozlesmesi; iec104_session_send_asdu() pencere denetimi.
 */
void test_send_reports_accepted_count_when_window_fills(void)
{
    iec104_single_point_t points[70];

    for (size_t i = 0U; i < 70U; i++) {
        points[i] = (iec104_single_point_t){ .ioa = 100U + (uint32_t)i, .value = (i % 2U) == 0U };
    }

    start(2U);
    TEST_ASSERT_EQUAL_UINT(60U, IEC104_M_SP_NA_1_MAX_POINTS);

    size_t sent_count = iec104_send_m_sp_na_1(COT_SPONTANEOUS, points, 70U);

    TEST_ASSERT_EQUAL_UINT(60U, sent_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[sent_count], 70U - sent_count));

    /* M_EI (N(S)=0) ve ilk veri cercevesi (N(S)=1) onaylanir. */
    receive_s_ack(2U);

    TEST_ASSERT_EQUAL_UINT(10U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[sent_count], 70U - sent_count));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(10U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(points[60].ioa, read_first_ioa(1U));
}

/**
 * @brief Aktarim baslamadan, sorgu surerken ve gecersiz argumanla veri gonderilmez.
 * On kosul: Once oturum acik ama STARTDT yok; sonra aktarim basladi ve pencere dolu oldugu icin sorgu suruyor.
 * Yontem:   Her durumda tek nokta gondermeyi dene.
 * Beklenen: Donus 0, cerceve yok; iec104_can_send_data() false.
 * Kaynak:   iec104_can_send_data(): yanit ve sorgu izleme verisinden once gider.
 */
void test_send_is_gated_before_start_and_during_interrogation(void)
{
    const iec104_config_1_t     config = make_config(2U);
    const iec104_single_point_t point  = { .ioa = 100U, .value = true };

    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    /* k=2: M_EI ve ACT_CON pencereyi doldurur, sorgu veri asamasinda bekler. */
    data_asdu_count = 2U;
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    iec104_data_received_1(interrogation, sizeof(interrogation));
    transport.frame_count = 0U;

    TEST_ASSERT_FALSE(iec104_can_send_data());
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, NULL, 1U));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief Kodlanamayan nokta bulundugu parcayi durdurur; onceki parcalar gider ve donus o parcanin basini gosterir.
 * On kosul: Aktarim basladi, pencere genis. 61. noktanin IOA'si 24 biti asiyor.
 * Yontem:   62 noktayi M_SP_NA_1 ile gonder; sonra kalan parcayi yeniden dene.
 * Beklenen: Ilk donus 60 ve tek cerceve; yeniden denemede donus 0 ve yeni cerceve yok (hata loglanir).
 * Kaynak:   iec104_send_m_sp_na_1(): kodlama hatasi pencere dolmasindan ayri dalda ele alinir.
 */
void test_send_stops_at_chunk_with_unencodable_point(void)
{
    iec104_single_point_t points[62];

    for (size_t i = 0U; i < 62U; i++) {
        points[i] = (iec104_single_point_t){ .ioa = 100U + (uint32_t)i, .value = true };
    }

    points[60].ioa = 0x01000000U;
    start(12U);

    size_t sent_count = iec104_send_m_sp_na_1(COT_SPONTANEOUS, points, 62U);

    TEST_ASSERT_EQUAL_UINT(60U, sent_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[sent_count], 62U - sent_count));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
}

/*** end of file ***/
