/*
 * test_iec104.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kutuphane giris dosyasinin (iec104.c) host testleri: akis sirasi, olaylar ve dizi alan gonderim islevleri.
 * Gercek oturum, alim, kontrol ve kodlayicilar derlenir; yalniz uygulama portlari taklit edilir.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_frame.c")
TEST_SOURCE_FILE("iec104_asdu_builder.c")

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
static bool                 is_interrogation_endless;   /* Sorgu verisi portu hep bos kume verir, END donmez. */

/* Yayin portu taklidi. Normal yayin uc kumedir: 70 nokta, bos kume, 1 nokta; IOA = kimlik * 1000 + kume * 100 + i. */
#define PUBLISH_A               7U
#define PUBLISH_B               9U
#define PUBLISH_FIRST_COUNT     70U

typedef enum
{
    PUBLISH_FAKE_NORMAL = 0,
    PUBLISH_FAKE_ERROR_AT_LAST,     /* Son kume yerine ERROR doner. */
    PUBLISH_FAKE_BAD_TYPE,          /* Ilk kume gonderilmeyen bir tip bildirir. */
    PUBLISH_FAKE_NULL_OBJECTS,      /* Ilk kume nesne bildirir ama dizi vermez. */
    PUBLISH_FAKE_NEVER_END,         /* Hep bos kume verir, END donmez. */
    PUBLISH_FAKE_BAD_OBJECT,        /* Ilk kumenin 62. noktasi kodlanamaz (IOA 24 biti asar). */
    PUBLISH_FAKE_MAX_SETS           /* Sinirdaki son kume (255) tek nokta tasir, oncekiler bostur; 256 END doner. */
} publish_fake_mode_t;

static publish_fake_mode_t  publish_fake_mode;
static size_t               publish_call_count;
static iec104_m_sp_na_1_t   publish_points[PUBLISH_FIRST_COUNT];

static const uint8_t startdt_act[] = {0x68U, 0x04U, 0x07U, 0x00U, 0x00U, 0x00U};
static const uint8_t stopdt_act[]  = {0x68U, 0x04U, 0x13U, 0x00U, 0x00U, 0x00U};

/* C_IC_NA_1: N(S)=0, N(R)=0, COT=6, OA=0, CA=5, IOA=0, QOI=20. */
static const uint8_t interrogation[] = {
    0x68U, 0x0EU, 0x00U, 0x00U, 0x00U, 0x00U, TYPE_C_IC_NA_1, 0x01U, 0x06U, 0x00U, STATION_ADDRESS, 0x00U,
    0x00U, 0x00U, 0x00U, 20U
};

static bool send_frame(const uint8_t *frame, size_t frame_len, int call_count)
{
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

/* Her index icin tek noktali bir M_SP_NA_1 kumesi secer; data_asdu_count'tan sonra END doner. */
static iec104_data_status_t get_interrogation_data(uint8_t qoi, size_t data_index,
                                                                 iec104_data_set_t *data, int call_count)
{
    static iec104_m_sp_na_1_t point;

    (void)qoi;
    (void)call_count;
    if (is_interrogation_endless)
    {
        *data = (iec104_data_set_t){0};

        return IEC104_DATA_OK;
    }

    if (data_index >= data_asdu_count) {
        return IEC104_DATA_END;
    }

    point = (iec104_m_sp_na_1_t){ .ioa = 1000U + (uint32_t)data_index, .value = true };
    *data = (iec104_data_set_t){
        .type_id = IEC104_ASDU_TYPE_M_SP_NA_1, .objects = &point, .object_count = 1U
    };

    return IEC104_DATA_OK;
}

static iec104_data_status_t get_publish_data(uint8_t publish_id, size_t data_index, iec104_data_set_t *data,
                                             int call_count)
{
    const uint32_t base_ioa     = ((uint32_t)publish_id * 1000U) + ((uint32_t)data_index * 100U);
    size_t         object_count = 0U;

    (void)call_count;
    publish_call_count++;
    *data = (iec104_data_set_t){ .type_id = IEC104_ASDU_TYPE_M_SP_NA_1, .objects = publish_points };

    if (publish_fake_mode == PUBLISH_FAKE_NEVER_END) {
        return IEC104_DATA_OK;
    }

    if (publish_fake_mode == PUBLISH_FAKE_MAX_SETS)
    {
        if (data_index >= IEC104_MAX_DATA_SET_COUNT) {
            return IEC104_DATA_END;
        }

        if (data_index == (IEC104_MAX_DATA_SET_COUNT - 1U))
        {
            publish_points[0]  = (iec104_m_sp_na_1_t){ .ioa = base_ioa, .value = true };
            data->object_count = 1U;
        }

        return IEC104_DATA_OK;
    }

    switch (data_index)
    {
        case 0U:
            object_count = PUBLISH_FIRST_COUNT;
        break;

        case 1U:
            object_count = 0U;
        break;

        case 2U:
            object_count = 1U;
        break;

        default:
            return IEC104_DATA_END;
    }

    if ((publish_fake_mode == PUBLISH_FAKE_ERROR_AT_LAST) && (data_index == 2U)) {
        return IEC104_DATA_ERROR;
    }

    for (size_t i = 0U; i < object_count; i++) {
        publish_points[i] = (iec104_m_sp_na_1_t){ .ioa = base_ioa + (uint32_t)i, .value = true };
    }

    if ((publish_fake_mode == PUBLISH_FAKE_BAD_OBJECT) && (data_index == 0U)) {
        publish_points[61].ioa = 0x01000000U;
    }

    data->object_count = object_count;
    if (publish_fake_mode == PUBLISH_FAKE_BAD_TYPE) {
        data->type_id = 99U;
    } else if (publish_fake_mode == PUBLISH_FAKE_NULL_OBJECTS) {
        data->objects = NULL;
    } else {
        /* Normal kume. */
    }

    return IEC104_DATA_OK;
}

static iec104_protocol_config_t make_config(uint16_t k)
{
    return (iec104_protocol_config_t){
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
    const iec104_protocol_config_t config = make_config(k);

    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_receive(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active());
    transport.frame_count = 0U;
    event_count           = 0U;
}

/* SCADA'nin S onayi: verilen N(R)'ye kadar gonderilen I cerceveleri onaylanir. */
static void receive_s_ack(uint16_t receive_sequence)
{
    const uint16_t control   = (uint16_t)(receive_sequence << 1U);
    const uint8_t  s_frame[] = {0x68U, 0x04U, 0x01U, 0x00U, (uint8_t)control, (uint8_t)(control >> 8U)};

    iec104_receive(s_frame, sizeof(s_frame));
}

/* Aktarim basladiktan sonra kaydedilen I cercevelerinin sayisi. */
static size_t count_i_frames(void)
{
    size_t count = 0U;

    for (size_t i = 0U; i < transport.frame_count; i++)
    {
        if ((transport.frame_lens[i] > IEC104_APCI_LEN) && ((transport.frames[i][2] & 0x01U) == 0U)) {
            count++;
        }
    }

    return count;
}

/* Gonderilen butun I cercevelerini onaylar: M_EI (N(S)=0) ve start() sonrasinda kaydedilenler. */
static void acknowledge_all(void)
{
    /* Guvenli: testlerde en fazla MAX_TX_FRAMES cerceve kaydedilir. */
    receive_s_ack((uint16_t)(count_i_frames() + 1U));
}

/* Ilk IOA'si verilen deger olan, kaydedilmis M_SP_NA_1 I cercevelerinin sayisi. */
static size_t count_frames_with_first_ioa(uint32_t ioa)
{
    size_t count = 0U;

    for (size_t i = 0U; i < transport.frame_count; i++)
    {
        const uint8_t *frame      = transport.frames[i];
        const bool     is_i_frame = (transport.frame_lens[i] > IOA_OFFSET) && ((frame[2] & 0x01U) == 0U);
        const uint32_t first_ioa  = (uint32_t)frame[IOA_OFFSET] | ((uint32_t)frame[IOA_OFFSET + 1U] << 8U) |
                                    ((uint32_t)frame[IOA_OFFSET + 2U] << 16U);

        if (is_i_frame && (frame[TYPE_OFFSET] == TYPE_M_SP_NA_1) && (frame[COT_OFFSET] == COT_SPONTANEOUS) &&
            (first_ioa == ioa))
        {
            count++;
        }
    }

    return count;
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
    is_interrogation_endless = false;
    publish_fake_mode        = PUBLISH_FAKE_NORMAL;
    publish_call_count       = 0U;
    (void)memset(&transport, 0, sizeof(transport));
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_uptime_ms);
    iec104_handle_event_Stub(handle_event);
    iec104_is_type_supported_IgnoreAndReturn(true);
    iec104_is_interrogation_supported_Stub(is_interrogation_supported);
    iec104_get_interrogation_data_Stub(get_interrogation_data);
    iec104_get_publish_data_Stub(get_publish_data);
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
 * Kaynak:   iec104_receive() Adim 1 ve handle_session_changes() Adim 2.
 */
void test_startdt_sends_confirmation_then_end_of_initialization(void)
{
    const iec104_protocol_config_t config = make_config(12U);

    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_FALSE(iec104_can_send_data());

    iec104_receive(startdt_act, sizeof(startdt_act));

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
 * Yontem:   iec104_init() ve iec104_open() cagir.
 * Beklenen: Ikisi de false; gelen STARTDT yanitlanmaz.
 * Kaynak:   iec104_init(): oturum ve kontrol ayar denetimi.
 */
void test_invalid_config_does_not_open(void)
{
    iec104_protocol_config_t config = make_config(12U);

    config.t2_ms = T1_MS;
    TEST_ASSERT_FALSE(iec104_init(&config));
    TEST_ASSERT_FALSE(iec104_open());

    config                = make_config(12U);
    config.common_address = 0U;
    TEST_ASSERT_FALSE(iec104_init(&config));
    TEST_ASSERT_FALSE(iec104_open());

    iec104_receive(startdt_act, sizeof(startdt_act));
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

    iec104_receive(garbage, sizeof(garbage));
    iec104_poll();
    iec104_receive(startdt_act, sizeof(startdt_act));

    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, iec104_get_close_reason());
    TEST_ASSERT_EQUAL_UINT(1U, event_count);
    TEST_ASSERT_EQUAL(IEC104_PORT_EVENT_CLOSED, events[0]);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_FALSE(iec104_is_link_active());
}

/**
 * @brief M_EI t1 icinde gonderilemezse oturum INIT_TIMEOUT ile kapanir.
 * On kosul: TX M_EI cercevelerini reddediyor; STARTDT kabul edildi.
 * Yontem:   t1 dolmadan ve dolduktan sonra poll cagir.
 * Beklenen: t1 oncesinde oturum acik ve veri kapisi kapali; t1 sonunda neden INIT_TIMEOUT ve CLOSED olayi.
 * Kaynak:   iec104_poll() Adim 2; eski urun IEC104_CLOSE_INIT_TIMEOUT.
 */
void test_end_of_initialization_timeout_closes_session(void)
{
    const iec104_protocol_config_t config = make_config(12U);

    transport.rejected_type_id = TYPE_M_EI_NA_1;
    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_receive(startdt_act, sizeof(startdt_act));

    now_ms = T1_MS - 1U;
    iec104_poll();
    TEST_ASSERT_TRUE(iec104_is_link_active());
    TEST_ASSERT_FALSE(iec104_can_send_data());

    now_ms = T1_MS;
    iec104_poll();
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INIT_TIMEOUT, iec104_get_close_reason());
    TEST_ASSERT_EQUAL(IEC104_PORT_EVENT_CLOSED, events[event_count - 1U]);
}

/**
 * @brief M_EI beklerken gelen sorgunun hicbir cercevesi M_EI'den once gitmez.
 * On kosul: TX M_EI cercevelerini reddediyor; STARTDT kabul edildi; veri portu iki ASDU uretir.
 * Yontem:   C_IC_NA_1 (QOI=20) ver ve poll cagir; sonra TX'i ac ve poll cagir.
 * Beklenen: TX kapaliyken I cercevesi yok. Acilinca sira: M_EI, ACT_CON, iki veri, ACT_TERM.
 * Kaynak:   iec104_receive() Adim 4 ve iec104_poll() Adim 3: M_EI kapisi.
 */
void test_interrogation_waits_for_end_of_initialization(void)
{
    const iec104_protocol_config_t config = make_config(12U);

    transport.rejected_type_id = TYPE_M_EI_NA_1;
    data_asdu_count            = 2U;
    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    iec104_receive(startdt_act, sizeof(startdt_act));
    transport.frame_count = 0U;

    iec104_receive(interrogation, sizeof(interrogation));
    iec104_poll();
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    transport.rejected_type_id = 0U;
    iec104_poll();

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
    iec104_m_me_tf_1_t values[20];

    for (size_t i = 0U; i < 20U; i++)
    {
        values[i] = (iec104_m_me_tf_1_t){
            .ioa       = 5000U + (uint32_t)(i * 3U),
            .value     = (float)i,
            .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
        };
    }

    start(12U);
    TEST_ASSERT_EQUAL_UINT(16U, IEC104_M_ME_TF_1_MAX_VALUES);

    const iec104_send_result_t result = iec104_send_m_me_tf_1(COT_SPONTANEOUS, values, 20U);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(20U, result.sent);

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
    iec104_m_sp_tb_1_t points[23];

    for (size_t i = 0U; i < 23U; i++)
    {
        points[i] = (iec104_m_sp_tb_1_t){
            .ioa       = 300U + (uint32_t)i,
            .value     = true,
            .timestamp = { .status = IEC104_CP56TIME2A_SOURCE_INVALID }
        };
    }

    start(12U);
    TEST_ASSERT_EQUAL_UINT(22U, IEC104_M_SP_TB_1_MAX_POINTS);

    const iec104_send_result_t result = iec104_send_m_sp_tb_1(COT_SPONTANEOUS, points, 23U);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(23U, result.sent);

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
    iec104_m_sp_na_1_t points[70];

    for (size_t i = 0U; i < 70U; i++) {
        points[i] = (iec104_m_sp_na_1_t){ .ioa = 100U + (uint32_t)i, .value = (i % 2U) == 0U };
    }

    start(2U);
    TEST_ASSERT_EQUAL_UINT(60U, IEC104_M_SP_NA_1_MAX_POINTS);

    iec104_send_result_t result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, points, 70U);
    const size_t         sent_count = result.sent;

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT(60U, sent_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);
    result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[sent_count], 70U - sent_count);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);

    /* M_EI (N(S)=0) ve ilk veri cercevesi (N(S)=1) onaylanir. */
    receive_s_ack(2U);

    result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[sent_count], 70U - sent_count);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(10U, result.sent);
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
    const iec104_protocol_config_t     config = make_config(2U);
    const iec104_m_sp_na_1_t point  = { .ioa = 100U, .value = true };

    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_BUSY, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U).status);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    /* k=2: M_EI ve ACT_CON pencereyi doldurur, sorgu veri asamasinda bekler. */
    data_asdu_count = 2U;
    iec104_receive(startdt_act, sizeof(startdt_act));
    iec104_receive(interrogation, sizeof(interrogation));
    transport.frame_count = 0U;

    TEST_ASSERT_FALSE(iec104_can_send_data());
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_BUSY, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U).status);
    TEST_ASSERT_EQUAL_UINT(0U, iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U).sent);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief M_ME_NC_1 olcumleri dogrudan gonderilir ve ASDU sinirinda bolunur.
 * On kosul: Aktarim basladi, pencere genis. Bir ASDU en fazla IEC104_M_ME_NC_1_MAX_VALUES olcum tasir.
 * Yontem:   Sinirdan bir fazla olcumu M_ME_NC_1 ile gonder.
 * Beklenen: OK ve sent = olcum sayisi; iki cerceve, tip 13, COT 3; ikincisi tek olcum tasir.
 * Kaynak:   iec104_send_m_me_nc_1(); IEC 60870-5-101 7.3.1.13.
 */
void test_send_m_me_nc_1_splits_values_into_frames(void)
{
    iec104_m_me_nc_1_t values[IEC104_M_ME_NC_1_MAX_VALUES + 1U];
    const size_t       count = IEC104_M_ME_NC_1_MAX_VALUES + 1U;

    for (size_t i = 0U; i < count; i++) {
        values[i] = (iec104_m_me_nc_1_t){ .ioa = 500U + (uint32_t)i, .value = (float)i };
    }

    start(12U);

    const iec104_send_result_t result = iec104_send_m_me_nc_1(COT_SPONTANEOUS, values, count);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(count, result.sent);
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(IEC104_ASDU_TYPE_M_ME_NC_1, transport.frames[0][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, transport.frames[0][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(IEC104_M_ME_NC_1_MAX_VALUES, transport.frames[0][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(1U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(500U + (uint32_t)IEC104_M_ME_NC_1_MAX_VALUES, read_first_ioa(1U));
}

/**
 * @brief Gonderim kodlanamayan nesnede durur; sent yalniz TX'e verilen nesneleri sayar.
 * On kosul: Aktarim basladi, pencere genis. Dizide tek bozuk nokta var (IOA 24 biti asiyor).
 * Yontem:   Bozuk nokta basta, ortada (7. nokta) ve sonda iken 10 noktayi M_SP_NA_1 ile gonder.
 * Beklenen: INVALID ve sent = bozuk noktanin indeksi (0, 6, 9). Bozuk nokta ve arkasindakiler hatta yok.
 * Kaynak:   Kullanici karari 2026-12-12: public gonderim gecersiz nesnede durur, atlama karari uygulamanindir.
 */
void test_send_stops_at_unencodable_point_and_reports_its_index(void)
{
    static const size_t bad_indexes[] = { 0U, 6U, 9U };

    for (size_t test = 0U; test < 3U; test++)
    {
        iec104_m_sp_na_1_t points[10];

        for (size_t i = 0U; i < 10U; i++) {
            points[i] = (iec104_m_sp_na_1_t){ .ioa = 100U + (uint32_t)i, .value = true };
        }

        points[bad_indexes[test]].ioa = 0x01000000U;
        start(64U);

        const size_t               frames_before = count_i_frames();
        const iec104_send_result_t result        = iec104_send_m_sp_na_1(COT_SPONTANEOUS, points, 10U);

        TEST_ASSERT_EQUAL_INT(IEC104_SEND_INVALID, result.status);
        TEST_ASSERT_EQUAL_UINT(bad_indexes[test], result.sent);
        /* Bozuk noktadan onceki noktalar nesne basina bir cerceveyle gider. */
        TEST_ASSERT_EQUAL_UINT(bad_indexes[test], count_i_frames() - frames_before);
        TEST_ASSERT_EQUAL_UINT(0U, count_frames_with_first_ioa(100U + (uint32_t)bad_indexes[test] + 1U));
    }
}

/**
 * @brief Uygulama INVALID sonucunda bozuk noktayi atlayip kalanini gonderebilir.
 * On kosul: Aktarim basladi. 62 noktanin 61.'si bozuk.
 * Yontem:   Gonder; INVALID donunce sent + 1'den surdur.
 * Beklenen: Ilk cagri INVALID, sent 60 (tek cerceve); ikinci cagri OK, sent 1 ve IOA=161.
 * Kaynak:   iec104_send_result_t sozlesmesi.
 */
void test_application_can_skip_the_unencodable_point_and_continue(void)
{
    iec104_m_sp_na_1_t points[62];

    for (size_t i = 0U; i < 62U; i++) {
        points[i] = (iec104_m_sp_na_1_t){ .ioa = 100U + (uint32_t)i, .value = true };
    }

    points[60].ioa = 0x01000000U;
    start(12U);

    iec104_send_result_t result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, points, 62U);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_INVALID, result.status);
    TEST_ASSERT_EQUAL_UINT(60U, result.sent);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);

    result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, &points[61], 1U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(1U, result.sent);
    TEST_ASSERT_EQUAL_UINT32(161U, read_first_ioa(1U));
}

/**
 * @brief Gecersiz cagri INVALID ve sent 0 doner; bos dizi OK'dir.
 * On kosul: Aktarim basladi.
 * Yontem:   NULL dizi ve sayi 1; gecersiz iletim nedeni (0); sayi 0.
 * Beklenen: Ilk ikisi INVALID, sent 0; ucuncusu OK, sent 0. Hatta veri cercevesi yok.
 * Kaynak:   iec104_send_status_t; iec104_frame_build_asdu() iletim nedeni denetimi.
 */
void test_send_rejects_invalid_call_without_sending(void)
{
    const iec104_m_sp_tb_1_t point = { .ioa = 0x10U, .value = true };

    start(12U);

    const size_t         frames_before = count_i_frames();
    iec104_send_result_t result        = iec104_send_m_sp_tb_1(COT_SPONTANEOUS, NULL, 1U);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_INVALID, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    result = iec104_send_m_sp_tb_1(0U, &point, 1U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_INVALID, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    result = iec104_send_m_sp_tb_1(COT_SPONTANEOUS, NULL, 0U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    TEST_ASSERT_EQUAL_UINT(frames_before, count_i_frames());
}

/**
 * @brief Nesne sayisi 0 olan gonderim, aktarim baslamamisken de OK ve sent = 0 doner.
 * On kosul: Oturum acik, STARTDT gelmedi; gonderim kapisi kapali.
 * Yontem:   Dort gonderim islevini 0 nesneyle, bir kez de bir nesneyle cagir.
 * Beklenen: 0 nesnede OK; bir nesnede BUSY. Hatta I cercevesi yok.
 * Kaynak:   iec104.h gonderim sozlesmesi: nesne sayisi 0 ise sonuc OK'dir.
 */
void test_send_with_zero_objects_is_ok_before_data_transfer_starts(void)
{
    const iec104_m_sp_na_1_t point = { .ioa = 100U, .value = true };
    iec104_send_result_t     result;

    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_FALSE(iec104_can_send_data());

    result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 0U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    result = iec104_send_m_sp_tb_1(COT_SPONTANEOUS, NULL, 0U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    result = iec104_send_m_me_nc_1(COT_SPONTANEOUS, NULL, 0U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    result = iec104_send_m_me_tf_1(COT_SPONTANEOUS, NULL, 0U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);

    result = iec104_send_m_sp_na_1(COT_SPONTANEOUS, &point, 1U);
    TEST_ASSERT_EQUAL_INT(IEC104_SEND_BUSY, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    TEST_ASSERT_EQUAL_UINT(0U, count_i_frames());
}

/**
 * @brief Gonderilmeyen (kodlanamayan) kayit icin onay izlemesi baslatan uygulama onay alinmis sanmaz.
 * On kosul: Aktarim basladi, onceki cerceveler onayli. Kayit noktasi bozuk.
 * Yontem:   Gonder; sonuc OK degilse izleme baslatma.
 * Beklenen: INVALID, sent 0; hatta cerceve yok. Uygulama sonucu OK ile sinadigi icin kaydi tuketmez.
 * Kaynak:   iec104_send_result_t sozlesmesi; bagimsiz ornekte bulunan sessiz kayip (2026-12-12).
 */
void test_unencodable_record_is_not_reported_as_sent(void)
{
    const iec104_m_sp_tb_1_t record = { .ioa = 0x01000000U, .value = true };

    start(12U);
    acknowledge_all();

    const size_t               frames_before = count_i_frames();
    const iec104_send_result_t result        = iec104_send_m_sp_tb_1(COT_SPONTANEOUS, &record, 1U);

    TEST_ASSERT_EQUAL_INT(IEC104_SEND_INVALID, result.status);
    TEST_ASSERT_EQUAL_UINT(0U, result.sent);
    TEST_ASSERT_EQUAL_UINT(frames_before, count_i_frames());
}

/* ---- Yayin: iec104_publish() ---- */

/**
 * @brief Yayin kumeleri sirayla COT 3 ile gonderir, bos kumeyi atlar ve bitince yapiyi sifirlar.
 * On kosul: Aktarim basladi, pencere genis.
 * Yontem:   Uc kumeli yayini (70 nokta, bos, 1 nokta) tek cagriyla yurut.
 * Beklenen: DONE. Uc cerceve: 60 ve 10 nokta (ilk kume), sonra ucuncu kumenin tek noktasi. Port dort kez cagrilir
 *           (uc kume ve END). Yapi sifirlanir.
 * Kaynak:   iec104_publish() sozlesmesi; iec104_get_publish_data() "bos kume atlanir".
 */
void test_publish_sends_data_sets_in_order_and_resets_position(void)
{
    iec104_publish_t publish = {0};

    start(12U);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));

    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(TYPE_M_SP_NA_1, transport.frames[0][TYPE_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(COT_SPONTANEOUS, transport.frames[0][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(ORIGINATOR_ADDRESS, transport.frames[0][OA_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(7000U, read_first_ioa(0U));
    TEST_ASSERT_EQUAL_UINT8(10U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(7060U, read_first_ioa(1U));
    TEST_ASSERT_EQUAL_UINT8(1U, transport.frames[2][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(7200U, read_first_ioa(2U));
    TEST_ASSERT_EQUAL_UINT(4U, publish_call_count);
    TEST_ASSERT_EQUAL_UINT(0U, publish.data_index);
    TEST_ASSERT_EQUAL_UINT(0U, publish.offset);
}

/**
 * @brief Pencere dolunca yayin bekler ve sonraki cagrida kaldigi nesneden surer; gonderilen nesne yinelenmez.
 * On kosul: k=2; M_EI onaysiz oldugu icin pencerede bir yer var.
 * Yontem:   Yayini yurut; yeniden cagir; S onayi ver; yeniden cagir.
 * Beklenen: Ilk cagri PENDING ve 60 noktalik tek cerceve. Onaysiz ikinci cagri PENDING, cerceve yok. Onaydan
 *           sonra DONE: 61. noktadan baslayan 10 noktalik cerceve ve ucuncu kumenin noktasi.
 * Kaynak:   iec104_publish(): "pencere doldu; yapi korunur ve sonraki cagri kaldigi nesneden surer".
 */
void test_publish_continues_from_saved_position_when_window_fills(void)
{
    iec104_publish_t publish = {0};

    start(2U);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);

    /* M_EI (N(S)=0) ve ilk veri cercevesi (N(S)=1) onaylanir. */
    receive_s_ack(2U);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(10U, transport.frames[1][VSQ_OFFSET]);
    TEST_ASSERT_EQUAL_UINT32(7060U, read_first_ioa(1U));
    TEST_ASSERT_EQUAL_UINT32(7200U, read_first_ioa(2U));
}

/**
 * @brief Kapi kapaliyken yayin bekler ve veri portu cagrilmaz.
 * On kosul: Once oturum acik ama STARTDT yok; sonra aktarim basladi ve pencere dolu oldugu icin sorgu suruyor.
 * Yontem:   Her durumda yayini yurut.
 * Beklenen: PENDING; cerceve yok, port cagrilmaz, yapi degismez.
 * Kaynak:   iec104_publish() Adim 1: kapi iec104_can_send_data() ile aynidir.
 */
void test_publish_waits_without_reading_data_when_gate_is_closed(void)
{
    const iec104_protocol_config_t config  = make_config(2U);
    iec104_publish_t               publish = {0};

    TEST_ASSERT_TRUE(iec104_init(&config));
    TEST_ASSERT_TRUE(iec104_open());
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));

    /* k=2: M_EI ve ACT_CON pencereyi doldurur, sorgu veri asamasinda bekler. */
    data_asdu_count = 2U;
    iec104_receive(startdt_act, sizeof(startdt_act));
    iec104_receive(interrogation, sizeof(interrogation));
    transport.frame_count = 0U;

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, publish_call_count);
    TEST_ASSERT_EQUAL_UINT(0U, publish.data_index);
    TEST_ASSERT_EQUAL_UINT(0U, publish.offset);
}

/**
 * @brief Port hatasi yayini ERROR ile bitirir ve yapiyi sifirlar; sonraki yayin bastan baslar.
 * On kosul: Aktarim basladi, pencere genis. Port ucuncu kume yerine ERROR donuyor.
 * Yontem:   Yayini yurut; portu duzelt ve ayni yapiyla yeniden yurut.
 * Beklenen: Ilk cagri ERROR; ilk kumenin iki cercevesi gitmistir, yapi sifirdir. Ikinci cagri DONE ve ilk
 *           kumenin ilk noktasindan baslar.
 * Kaynak:   iec104_publish_result_t: "ERROR: yayin birakildi, yapi sifirlandi".
 */
void test_publish_reports_port_error_and_restarts_from_first_data_set(void)
{
    iec104_publish_t publish = {0};

    start(12U);
    publish_fake_mode = PUBLISH_FAKE_ERROR_AT_LAST;

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_ERROR, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, publish.data_index);
    TEST_ASSERT_EQUAL_UINT(0U, publish.offset);

    publish_fake_mode = PUBLISH_FAKE_NORMAL;
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7000U, read_first_ioa(2U));
}

/**
 * @brief Gecersiz veri kumesi ve NULL yapi basari olarak bildirilmez.
 * On kosul: Aktarim basladi, pencere genis.
 * Yontem:   Gonderilmeyen tip bildiren kume, nesne bildirip dizi vermeyen kume ve NULL yapi ile yayini yurut.
 * Beklenen: Ucunde de ERROR; cerceve yok; yapi sifirlanir.
 * Kaynak:   iec104_publish(): "nesne bildiren kume dizi vermedi, tip gonderilemiyor ... publish NULL".
 */
void test_publish_rejects_invalid_data_set(void)
{
    iec104_publish_t publish = { .data_index = 0U, .offset = 5U };

    start(12U);

    publish_fake_mode = PUBLISH_FAKE_BAD_TYPE;
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_ERROR, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(0U, publish.offset);

    publish_fake_mode = PUBLISH_FAKE_NULL_OBJECTS;
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_ERROR, iec104_publish(&publish, PUBLISH_A));

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_ERROR, iec104_publish(NULL, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
}

/**
 * @brief Yayin kodlanamayan nesnede takilmaz: nesne atlanir, arkasindakiler ve sonraki kumeler gider.
 * On kosul: Aktarim basladi, pencere genis. Ilk kumenin 62. noktasi kodlanamaz.
 * Yontem:   Yayini tek cagriyla yurut.
 * Beklenen: DONE. Bozuk nokta hatta yok; 61. ve 63. noktalar (IOA 7060 ve 7062) ile son kumenin noktasi (7200) gider.
 * Kaynak:   Kullanici karari 2026-12-12: public gonderim gecersiz nesnede durur, sorgu ve yayin atlayip surdurur.
 */
void test_publish_skips_unencodable_object_and_finishes(void)
{
    iec104_publish_t publish = {0};

    publish_fake_mode = PUBLISH_FAKE_BAD_OBJECT;
    start(64U);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7000U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7060U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7062U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7200U));
    TEST_ASSERT_EQUAL_UINT(0U, publish.data_index);
    TEST_ASSERT_EQUAL_UINT(0U, publish.offset);
}

/**
 * @brief Hic END donmeyen port yayini kilitlemez; kume siniri asilinca yayin ERROR ile biter.
 * On kosul: Aktarim basladi. Port her sira icin bos kume veriyor.
 * Yontem:   Yayini yurut.
 * Beklenen: ERROR. Port IEC104_MAX_DATA_SET_COUNT + 1 kez cagrilir: sinirdaki cagri END icin son firsattir.
 *           Cerceve yok, yapi sifirlanir.
 * Kaynak:   IEC104_MAX_DATA_SET_COUNT notu: "bu sinirda END donmeyen port hatali sayilir".
 */
void test_publish_stops_when_port_never_ends(void)
{
    iec104_publish_t publish = {0};

    start(12U);
    publish_fake_mode = PUBLISH_FAKE_NEVER_END;

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_ERROR, iec104_publish(&publish, PUBLISH_A));

    TEST_ASSERT_EQUAL_UINT(IEC104_MAX_DATA_SET_COUNT + 1U, publish_call_count);
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, publish.data_index);
}

/**
 * @brief Ayri yapilarla yurutulen iki yayin birbirinin kaldigi yeri bozmaz.
 * On kosul: k=2; M_EI onaysiz oldugu icin pencerede bir yer var.
 * Yontem:   A ve B yayinlarini donusumlu yurut; aralarda S onayi ver.
 * Beklenen: A ilk 60 noktasini gonderir ve bekler. Onaydan sonra B iki cercevesini gonderir; A cagrisi cerceve
 *           uretmez ve A'nin yeri korunur. Sonraki onayda A 61. noktasindan surer ve biter; son onayda B biter.
 * Kaynak:   iec104_publish(): "Kutuphane yayin durumu tutmaz; ayri yapilarla yurutulen yayinlar bagimsiz ilerler".
 */
void test_two_publishes_progress_independently(void)
{
    iec104_publish_t publish_a = {0};
    iec104_publish_t publish_b = {0};

    start(2U);

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish_a, PUBLISH_A));
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish_b, PUBLISH_B));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7000U, read_first_ioa(0U));

    receive_s_ack(2U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish_b, PUBLISH_B));
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish_a, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(9000U, read_first_ioa(1U));
    TEST_ASSERT_EQUAL_UINT32(9060U, read_first_ioa(2U));

    receive_s_ack(4U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish_a, PUBLISH_A));
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish_b, PUBLISH_B));
    TEST_ASSERT_EQUAL_UINT(5U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7060U, read_first_ioa(3U));
    TEST_ASSERT_EQUAL_UINT32(7200U, read_first_ioa(4U));

    receive_s_ack(6U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish_b, PUBLISH_B));
    TEST_ASSERT_EQUAL_UINT(6U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(9200U, read_first_ioa(5U));
}

/**
 * @brief k=1 iken cok parcali yayin her onayda bir cerceve ilerler; nesne atlanmaz ve yinelenmez.
 * On kosul: k=1; M_EI onaysiz oldugu icin pencere dolu.
 * Yontem:   Yayini yurut; her adimda gonderilenleri onayla ve yeniden yurut.
 * Beklenen: Onaysiz cagri PENDING ve cerceve yok. Sonra sirayla 60 noktalik, 10 noktalik ve tek noktalik cerceve;
 *           ilk ikisinde PENDING, sonuncusunda DONE.
 * Kaynak:   iec104_publish(): her cagri en fazla k penceresi kadar ASDU gonderir, kaldigi yer yapida durur.
 */
void test_publish_advances_one_frame_per_ack_with_single_window(void)
{
    iec104_publish_t publish = {0};

    start(1U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(0U, transport.frame_count);

    receive_s_ack(1U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7000U, read_first_ioa(0U));
    TEST_ASSERT_EQUAL_UINT8(60U, transport.frames[0][VSQ_OFFSET]);

    receive_s_ack(2U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7060U, read_first_ioa(1U));
    TEST_ASSERT_EQUAL_UINT8(10U, transport.frames[1][VSQ_OFFSET]);

    receive_s_ack(3U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(3U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7200U, read_first_ioa(2U));
}

/**
 * @brief Yarim kalan yayin STOPDT sirasinda bekler ve STARTDT'den sonra kaldigi nesneden surer.
 * On kosul: k=2; yayin ilk 60 noktasini gonderdi ve pencere doldugu icin bekliyor.
 * Yontem:   STOPDT ver, gonderilenleri onayla ve yayini yurut; STARTDT ver ve yayini yurut.
 * Beklenen: STOPDT sirasinda PENDING; port cagrilmaz, veri cercevesi cikmaz. STARTDT'den sonra DONE: 61. noktadan
 *           baslayan cerceve ve ucuncu kumenin noktasi birer kez gider; ilk 60 nokta yinelenmez.
 * Kaynak:   iec104_publish() Adim 1: kapi kapaliyken yapi korunur.
 */
void test_pending_publish_resumes_after_stopdt_and_startdt(void)
{
    iec104_publish_t publish = {0};

    start(2U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(1U, count_i_frames());

    iec104_receive(stopdt_act, sizeof(stopdt_act));
    acknowledge_all();
    iec104_poll();
    TEST_ASSERT_FALSE(iec104_can_send_data());

    const size_t calls_before_stop = publish_call_count;

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(calls_before_stop, publish_call_count);
    TEST_ASSERT_EQUAL_UINT(1U, count_i_frames());

    iec104_receive(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(3U, count_i_frames());
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7000U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7060U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7200U));
}

/**
 * @brief Yarim kalan yayin sorgu surerken bekler ve sorgu bitince kaldigi nesneden surer.
 * On kosul: k=2; yayin ilk 60 noktasini gonderdi ve bekliyor. Sorgu verisi tek kumedir.
 * Yontem:   QOI 20 sorgusu ver ve yayini yurut; sorgu bitene kadar onayla ve poll cagir; yayini bitene kadar
 *           onaylayarak yurut.
 * Beklenen: Sorgu surerken PENDING ve port cagrilmaz. Sorgu ACT_TERM ile bittikten sonra yayin DONE olur; ilk 60
 *           nokta yinelenmez, 61. noktadan baslayan cerceve ve ucuncu kumenin noktasi birer kez gider.
 * Kaynak:   iec104_can_send_data(): sorgu izleme verisinden once gider; yayin kapiyi beklerken yerini korur.
 */
void test_pending_publish_resumes_after_interrogation(void)
{
    iec104_publish_t        publish = {0};
    iec104_publish_result_t result  = IEC104_PUBLISH_PENDING;

    start(2U);
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));

    const size_t calls_before_interrogation = publish_call_count;

    data_asdu_count = 1U;
    iec104_receive(interrogation, sizeof(interrogation));
    TEST_ASSERT_FALSE(iec104_can_send_data());
    TEST_ASSERT_EQUAL(IEC104_PUBLISH_PENDING, iec104_publish(&publish, PUBLISH_A));
    TEST_ASSERT_EQUAL_UINT(calls_before_interrogation, publish_call_count);

    /* Sorgu: ACT_CON, bir veri ASDU'su ve ACT_TERM; k=2 oldugu icin onaylarla ilerler. */
    for (uint8_t i = 0U; (i < 4U) && !iec104_can_send_data(); i++)
    {
        acknowledge_all();
        iec104_poll();
    }

    TEST_ASSERT_TRUE(iec104_can_send_data());
    TEST_ASSERT_EQUAL_UINT8(COT_ACT_TERM, transport.frames[transport.frame_count - 1U][COT_OFFSET]);

    for (uint8_t i = 0U; (i < 4U) && (result == IEC104_PUBLISH_PENDING); i++)
    {
        acknowledge_all();
        result = iec104_publish(&publish, PUBLISH_A);
    }

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, result);
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7000U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7060U));
    TEST_ASSERT_EQUAL_UINT(1U, count_frames_with_first_ioa(7200U));
}

/**
 * @brief Kume sinirini tam dolduran yayin basariyla biter.
 * On kosul: Aktarim basladi. Port 256 kume verir: ilk 255'i bos, sonuncusu tek nokta; 257. cagrida END doner.
 * Yontem:   Yayini yurut.
 * Beklenen: DONE; son kumenin noktasi gider; port IEC104_MAX_DATA_SET_COUNT + 1 kez cagrilir.
 * Kaynak:   IEC104_MAX_DATA_SET_COUNT notu: portlar 0..sinir-1 icin kume verebilir, sinirda END donmelidir.
 */
void test_publish_accepts_exactly_max_data_sets(void)
{
    iec104_publish_t publish = {0};

    start(12U);
    publish_fake_mode = PUBLISH_FAKE_MAX_SETS;

    TEST_ASSERT_EQUAL(IEC104_PUBLISH_DONE, iec104_publish(&publish, PUBLISH_A));

    TEST_ASSERT_EQUAL_UINT(IEC104_MAX_DATA_SET_COUNT + 1U, publish_call_count);
    TEST_ASSERT_EQUAL_UINT(1U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT32(7000U + ((IEC104_MAX_DATA_SET_COUNT - 1U) * 100U), read_first_ioa(0U));
}

/**
 * @brief Hic END donmeyen sorgu verisi portu sorguyu kilitlemez; sorgu olumsuz ACT_TERM ile biter.
 * On kosul: Aktarim basladi, pencere genis. Sorgu verisi portu her sira icin bos kume veriyor.
 * Yontem:   QOI 20 sorgusu ver ve poll cagir.
 * Beklenen: Iki cerceve: olumlu ACT_CON ve P/N=1 tasiyan ACT_TERM. Kapi yeniden acilir.
 * Kaynak:   run_interrogation() Adim 2: kume sirasi sinirinda END donmeyen port hatadir.
 */
void test_interrogation_ends_negative_when_port_never_ends(void)
{
    start(12U);
    is_interrogation_endless = true;

    iec104_receive(interrogation, sizeof(interrogation));
    iec104_poll();

    TEST_ASSERT_EQUAL_UINT(2U, transport.frame_count);
    TEST_ASSERT_EQUAL_UINT8(COT_ACT_CON, transport.frames[0][COT_OFFSET]);
    TEST_ASSERT_EQUAL_UINT8(0x40U | COT_ACT_TERM, transport.frames[1][COT_OFFSET]);
    TEST_ASSERT_TRUE(iec104_can_send_data());
}

/*** end of file ***/
