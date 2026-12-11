/*
 * test_iec104_1_receive.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kutuphane girisinden (iec104_1.c) bayt alimini sinar: parcali ve birlesik APDU'lar, hatali baslangic ve boy,
 * oturumdan once yapilan komut basligi denetimi. Sonuc hattaki cercevelerden ve kapanma nedeninden okunur.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_1.h"
#include "iec104_frame.h"

#include <string.h>

TEST_SOURCE_FILE("iec104_session.c")
TEST_SOURCE_FILE("iec104_asdu_single_point.c")
TEST_SOURCE_FILE("iec104_asdu_measured_value.c")

#define MAX_TX_FRAMES       8U
#define STATION_ADDRESS     1U
#define FIRST_IOA           100U
#define SECOND_IOA          200U
#define COT_OFFSET          (IEC104_APCI_LEN + IEC104_ASDU_COT_OFFSET)
#define COT_ACT_CON         0x07U
#define COT_UNKNOWN_TYPE    0x6CU
#define COT_UNKNOWN_IOA     0x6FU

/* Aktarim basladiktan sonra hatta iki cerceve vardir: STARTDT_CON ve baslatma sonu (M_EI_NA_1). */
#define START_FRAME_COUNT   2U

static const uint8_t startdt_act[] = {0x68U, 4U, 0x07U, 0U, 0U, 0U};
static const uint8_t startdt_con[] = {0x68U, 4U, 0x0BU, 0U, 0U, 0U};
static const uint8_t testfr_act[]  = {0x68U, 4U, 0x43U, 0U, 0U, 0U};
static const uint8_t testfr_con[]  = {0x68U, 4U, 0x83U, 0U, 0U, 0U};

static uint8_t  frames[MAX_TX_FRAMES][IEC104_APDU_MAX_LEN];
static size_t   frame_lens[MAX_TX_FRAMES];
static size_t   frame_count;
static uint32_t executed_ioas[4];
static size_t   executed_count;
static uint32_t close_event_count;

static bool send_frame(void *tx_context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)tx_context;
    (void)call_count;
    TEST_ASSERT_LESS_THAN_UINT(MAX_TX_FRAMES, frame_count);
    memcpy(frames[frame_count], frame, frame_len);
    frame_lens[frame_count] = frame_len;
    frame_count++;

    return true;
}

static uint32_t get_uptime_ms(int call_count)
{
    (void)call_count;

    return 0U;
}

static bool is_c_sc_na_1_supported(uint32_t ioa, int call_count)
{
    (void)call_count;

    return (ioa == FIRST_IOA) || (ioa == SECOND_IOA);
}

static bool execute_c_sc_na_1(uint32_t ioa, bool value, int call_count)
{
    (void)value;
    (void)call_count;
    TEST_ASSERT_LESS_THAN_UINT(sizeof(executed_ioas) / sizeof(executed_ioas[0]), executed_count);
    executed_ioas[executed_count] = ioa;
    executed_count++;

    return true;
}

static bool is_interrogation_supported(uint8_t qoi, int call_count)
{
    (void)qoi;
    (void)call_count;

    return true;
}

/* Sorgu verisi yoktur; sorgu ACT_CON'dan sonra dogrudan ACT_TERM ile biter. */
static iec104_interrogation_data_status_t build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len, int call_count)
{
    (void)request;
    (void)asdu;
    (void)asdu_size;
    (void)asdu_len;
    (void)call_count;

    return IEC104_INTERROGATION_DATA_END;
}

static void handle_event(iec104_port_event_t event, int call_count)
{
    (void)call_count;
    if (event == IEC104_PORT_EVENT_CLOSED) {
        close_event_count++;
    }
}

/* Ayarlari verir ve baglantiyi acar; aktarim baslamaz. */
static void open_connection(void)
{
    const iec104_config_1_t config = {
        .common_address = STATION_ADDRESS, .k = 12U, .w = 8U, .t1_ms = 15000U, .t2_ms = 10000U
    };

    frame_count       = 0U;
    executed_count    = 0U;
    close_event_count = 0U;
    TEST_ASSERT_TRUE(iec104_init_1(&config));
    TEST_ASSERT_TRUE(iec104_open());
}

static void start_transfer(void)
{
    open_connection();
    iec104_data_received_1(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
}

static void assert_closed_with_invalid_frame(void)
{
    TEST_ASSERT_FALSE(iec104_is_link_active_1());
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, iec104_get_close_reason_1());
    TEST_ASSERT_EQUAL_UINT32(1U, close_event_count);
}

void setUp(void)
{
    iec104_send_frame_Stub(send_frame);
    iec104_get_uptime_ms_Stub(get_uptime_ms);
    iec104_is_c_sc_na_1_supported_Stub(is_c_sc_na_1_supported);
    iec104_execute_c_sc_na_1_Stub(execute_c_sc_na_1);
    iec104_is_interrogation_supported_Stub(is_interrogation_supported);
    iec104_build_interrogation_asdu_Stub(build_interrogation_asdu);
    iec104_handle_event_Stub(handle_event);
}

void tearDown(void)
{
    iec104_close();
}

/**
 * @brief Baslik ve govde farkli TCP parcalarinda gelebilir.
 * On kosul: Baglanti acik, aktarim baslamadi.
 * Yontem:   STARTDT_ACT'i 1, 1, 2 ve 2 baytlik parcalarla ver.
 * Beklenen: Son parcaya kadar cerceve gitmez; son parcada STARTDT_CON gider.
 * Kaynak:   assemble_apdu(): APDU tamamlanmadan islenmez.
 */
void test_split_header_and_body_complete_one_frame(void)
{
    open_connection();

    iec104_data_received_1(startdt_act, 1U);
    iec104_data_received_1(&startdt_act[1], 1U);
    iec104_data_received_1(&startdt_act[2], 2U);
    TEST_ASSERT_EQUAL_UINT(0U, frame_count);

    iec104_data_received_1(&startdt_act[4], 2U);

    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, frames[0], sizeof(startdt_con));
}

/**
 * @brief Ayni TCP parcasindaki ikinci APDU da ayni cagrida islenir.
 * On kosul: STARTDT_ACT'in ilk iki bayti onceki parcada geldi.
 * Yontem:   STARTDT_ACT'in kalanini ve tam bir TESTFR_ACT'i tek parcada ver.
 * Beklenen: STARTDT_CON, baslatma sonu ve TESTFR_CON gider.
 * Kaynak:   iec104_data_received_1(): girdideki butun APDU'lar sirayla islenir.
 */
void test_coalesced_frames_are_processed_in_one_call(void)
{
    const uint8_t data[] = {0x07U, 0U, 0U, 0U, 0x68U, 4U, 0x43U, 0U, 0U, 0U};

    open_connection();
    iec104_data_received_1(startdt_act, 2U);

    iec104_data_received_1(data, sizeof(data));

    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_con, frames[0], sizeof(startdt_con));

    bool is_test_confirmed = false;

    for (size_t i = 1U; i < frame_count; i++)
    {
        if ((frame_lens[i] == sizeof(testfr_con)) && (memcmp(frames[i], testfr_con, sizeof(testfr_con)) == 0)) {
            is_test_confirmed = true;
        }
    }

    TEST_ASSERT_TRUE(is_test_confirmed);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
}

/**
 * @brief 255 baytlik APDU her iki parcali bolunmede ayni baytlarla tamamlanir.
 * On kosul: Aktarim basladi.
 * Yontem:   Desteklenmeyen tipte 255 baytlik I cercevesini her bolunme noktasindan iki parcada ver.
 * Beklenen: Ilk parcada yanit gitmez; ikinci parcada 255 baytlik COT=44 yaniti son bayti koruyarak gider.
 * Kaynak:   assemble_apdu() tampon siniri; handle_command() Adim 1.
 */
void test_maximum_frame_with_any_split(void)
{
    const uint8_t frame[255] = {
        0x68U, 253U, 0U, 0U, 0U, 0U, 0x68U, 1U, 0x06U, 0U, STATION_ADDRESS, [254] = 0xA5U
    };

    for (size_t split = 1U; split < sizeof(frame); split++)
    {
        start_transfer();

        iec104_data_received_1(frame, split);
        TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);

        iec104_data_received_1(&frame[split], sizeof(frame) - split);

        TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 1U, frame_count);
        TEST_ASSERT_EQUAL_UINT(sizeof(frame), frame_lens[START_FRAME_COUNT]);
        TEST_ASSERT_EQUAL_HEX8(COT_UNKNOWN_TYPE, frames[START_FRAME_COUNT][COT_OFFSET]);
        TEST_ASSERT_EQUAL_HEX8(0xA5U, frames[START_FRAME_COUNT][254]);
    }
}

/**
 * @brief Hatali baslangic baytindan sonra ayni girdideki gecerli APDU islenmez.
 * On kosul: Aktarim basladi.
 * Yontem:   Hatali bir bayt ve ardindan tam bir TESTFR_ACT ver.
 * Beklenen: Oturum INVALID_FRAME ile kapanir, kapanma bir kez bildirilir ve TESTFR_CON gitmez.
 * Kaynak:   iec104_data_received_1(): hatali baytta baglanti kapanir, kalan baytlar atilir.
 */
void test_invalid_start_closes_and_discards_following_frame(void)
{
    const uint8_t data[] = {0x00U, 0x68U, 4U, 0x43U, 0U, 0U, 0U};

    start_transfer();

    iec104_data_received_1(data, sizeof(data));

    assert_closed_with_invalid_frame();
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);

    iec104_data_received_1(testfr_act, sizeof(testfr_act));
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
    TEST_ASSERT_EQUAL_UINT32(1U, close_event_count);
}

/**
 * @brief Gecerli araligin disindaki uzunluklar govde okunmadan reddedilir.
 * On kosul: Aktarim basladi.
 * Yontem:   Uzunluk alani 3 ve 254 olan iki baslik ver.
 * Beklenen: Ikisinde de oturum INVALID_FRAME ile kapanir.
 * Kaynak:   IEC 60870-5-104 APDU uzunluk alani 4..253.
 */
void test_invalid_lengths_are_rejected_at_both_bounds(void)
{
    const uint8_t lengths[] = {3U, 254U};

    for (size_t i = 0U; i < sizeof(lengths); i++)
    {
        const uint8_t data[] = {0x68U, lengths[i], 0x43U};

        start_transfer();

        iec104_data_received_1(data, sizeof(data));

        assert_closed_with_invalid_frame();
    }
}

/**
 * @brief Bos ve NULL girdiler yarim APDU'yu bozmaz.
 * On kosul: Aktarim basladi; TESTFR_ACT'in ilk iki bayti geldi.
 * Yontem:   (NULL, 0) ve (NULL, 1) ile cagir; sonra kalan dort bayti ver.
 * Beklenen: Ara cagrilarda cerceve gitmez ve oturum acik kalir; son cagrida TESTFR_CON gider.
 * Kaynak:   iec104_data_received_1() arguman denetimi.
 */
void test_empty_and_null_input_preserve_a_partial_frame(void)
{
    start_transfer();
    iec104_data_received_1(testfr_act, 2U);

    iec104_data_received_1(NULL, 0U);
    iec104_data_received_1(NULL, 1U);
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());

    iec104_data_received_1(&testfr_act[2], 4U);

    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 1U, frame_count);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr_con, frames[START_FRAME_COUNT], sizeof(testfr_con));
}

/**
 * @brief Parcalanan komut tamamlandiginda ayni TCP parcasindaki ikinci komut da islenir.
 * On kosul: Aktarim basladi, SBO kapali; ilk komutun ilk yedi bayti onceki parcada geldi.
 * Yontem:   Ilk komutun kalanini ve ikinci komutun tamamini tek parcada ver.
 * Beklenen: Uygulama IOA=100 ve IOA=200 icin sirayla cagrilir; dort yanit (iki ACT_CON, iki ACT_TERM) gider.
 * Kaynak:   iec104_data_received_1() dongusu; her APDU kendi yaniti gonderildikten sonra siradaki islenir.
 */
void test_fragment_and_two_commands_from_same_tcp_chunk(void)
{
    const uint8_t first_part[] = {0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1};
    const uint8_t rest[] = {
        1U, 0x06U, 0U, STATION_ADDRESS, 0U, FIRST_IOA, 0U, 0U, 0x01U,
        0x68U, 14U, 2U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 1U, 0x06U, 0U, STATION_ADDRESS, 0U,
        SECOND_IOA, 0U, 0U, 0x00U
    };

    start_transfer();

    iec104_data_received_1(first_part, sizeof(first_part));
    TEST_ASSERT_EQUAL_UINT(0U, executed_count);

    iec104_data_received_1(rest, sizeof(rest));

    TEST_ASSERT_EQUAL_UINT(2U, executed_count);
    TEST_ASSERT_EQUAL_UINT32(FIRST_IOA, executed_ioas[0]);
    TEST_ASSERT_EQUAL_UINT32(SECOND_IOA, executed_ioas[1]);
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 4U, frame_count);
    TEST_ASSERT_EQUAL_HEX8(COT_ACT_CON, frames[START_FRAME_COUNT][COT_OFFSET]);
    TEST_ASSERT_EQUAL_HEX8(FIRST_IOA, frames[START_FRAME_COUNT][IEC104_APCI_LEN + 6U]);
    TEST_ASSERT_EQUAL_HEX8(SECOND_IOA, frames[START_FRAME_COUNT + 2U][IEC104_APCI_LEN + 6U]);
}

/**
 * @brief Birden fazla nesneli komut oturum sirasi ilerlemeden baglantiyi kapatir.
 * On kosul: Aktarim basladi.
 * Yontem:   Nesne sayisi 2 olan C_SC_NA_1 ve ardindan gecerli bir C_SC_NA_1'i tek parcada ver.
 * Beklenen: Oturum INVALID_FRAME ile kapanir; yanit gitmez, ikinci komut uygulanmaz.
 * Kaynak:   is_command_header_valid(): komut tipleri tek nesne tasir; denetim oturum kabulunden oncedir.
 */
void test_command_with_two_objects_closes_before_following_frame(void)
{
    const uint8_t data[] = {
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 2U, 6U, 0U, STATION_ADDRESS, 0U, FIRST_IOA, 0U, 0U, 1U,
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 1U, 6U, 0U, STATION_ADDRESS, 0U, FIRST_IOA, 0U, 0U, 1U
    };

    start_transfer();

    iec104_data_received_1(data, sizeof(data));

    assert_closed_with_invalid_frame();
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
    TEST_ASSERT_EQUAL_UINT(0U, executed_count);
}

/**
 * @brief C_TS_TA_1 boy veya SQ hatasi oturumdan once baglantiyi kapatir.
 * On kosul: Aktarim basladi.
 * Yontem:   Govdesi 11 bayt olan ve SQ=1 tasiyan iki ayri C_TS_TA_1 gonder.
 * Beklenen: Ikisinde de oturum INVALID_FRAME ile kapanir ve yanit gitmez.
 * Kaynak:   Eski iec104.c: C_TS_TA_1 icin APDU uzunluk alani 22 olmalidir (onekle 24 bayt).
 */
void test_bad_test_command_length_or_sq_closes_session(void)
{
    const uint8_t short_body[] = {
        0x68U, 21U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_TS_TA_1, 1U, 6U, 0U, STATION_ADDRESS, 0U,
        0U, 0U, 0U, 0x34U, 0x12U, 0U, 0U, 0U, 1U, 1U, 26U
    };
    const uint8_t sequence[] = {
        0x68U, 22U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_TS_TA_1, 0x81U, 6U, 0U, STATION_ADDRESS, 0U,
        0U, 0U, 0U, 0x34U, 0x12U, 0U, 0U, 0U, 0U, 1U, 1U, 26U
    };

    start_transfer();
    iec104_data_received_1(short_body, sizeof(short_body));
    assert_closed_with_invalid_frame();
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);

    start_transfer();
    iec104_data_received_1(sequence, sizeof(sequence));
    assert_closed_with_invalid_frame();
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT, frame_count);
}

/**
 * @brief Ayrilmis APCI bayti olan U cercevesi baglantiyi kapatir.
 * On kosul: Baglanti acik, aktarim baslamadi.
 * Yontem:   Son kontrol bayti 1 olan STARTDT_ACT gonder.
 * Beklenen: Oturum INVALID_FRAME ile kapanir; STARTDT_CON gitmez.
 * Kaynak:   iec104_frame_parse_apci() bicim denetimi; process_apdu() Adim 1.
 */
void test_reserved_apci_byte_closes_session(void)
{
    const uint8_t bad_apci[] = {0x68U, 4U, 0x07U, 0U, 0U, 1U};

    open_connection();

    iec104_data_received_1(bad_apci, sizeof(bad_apci));

    assert_closed_with_invalid_frame();
    TEST_ASSERT_EQUAL_UINT(0U, frame_count);
}

/**
 * @brief Istasyon sorgusu SQ=1 ile de tek nesne tasir ve kabul edilir.
 * On kosul: Aktarim basladi; sorgu verisi yok.
 * Yontem:   VSQ=0x81, IOA=0 ve QOI=20 olan C_IC_NA_1 gonder.
 * Beklenen: Olumlu ACT_CON ve ACT_TERM gider.
 * Kaynak:   Tek nesnede SQ bitinin anlami yoktur; yalniz C_TS_TA_1 SQ=0 ister.
 */
void test_interrogation_accepts_sequence_flag_for_one_object(void)
{
    const uint8_t interrogation[] = {
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_IC_NA_1, 0x81U, 6U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 20U
    };

    start_transfer();

    iec104_data_received_1(interrogation, sizeof(interrogation));

    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 2U, frame_count);
    TEST_ASSERT_EQUAL_HEX8(IEC104_ASDU_TYPE_C_IC_NA_1, frames[START_FRAME_COUNT][IEC104_APCI_LEN]);
    TEST_ASSERT_EQUAL_HEX8(COT_ACT_CON, frames[START_FRAME_COUNT][COT_OFFSET]);
}

/**
 * @brief Sorgunun govde boyu tam dort bayttir ve IOA'nin en yuksek bayti da sifir olmalidir.
 * On kosul: Aktarim basladi.
 * Yontem:   Govdesi bes bayt olan bir sorgu ve IOA'sinin ucuncu bayti 1 olan bir sorgu gonder.
 * Beklenen: Ilki COT=44, ikincisi COT=47 ile reddedilir; oturum acik kalir.
 * Kaynak:   handle_command() ortak ret sirasi: govde boyu 44, IOA 47.
 */
void test_interrogation_rejects_extra_body_and_high_ioa_byte(void)
{
    const uint8_t extra_body[] = {
        0x68U, 15U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_IC_NA_1, 1U, 6U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 0U, 20U, 0U
    };
    const uint8_t high_ioa[] = {
        0x68U, 14U, 2U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_IC_NA_1, 1U, 6U, 0U, STATION_ADDRESS, 0U, 0U, 0U, 1U, 20U
    };

    start_transfer();

    iec104_data_received_1(extra_body, sizeof(extra_body));
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 1U, frame_count);
    TEST_ASSERT_EQUAL_HEX8(COT_UNKNOWN_TYPE, frames[START_FRAME_COUNT][COT_OFFSET]);

    iec104_data_received_1(high_ioa, sizeof(high_ioa));
    TEST_ASSERT_EQUAL_UINT(START_FRAME_COUNT + 2U, frame_count);
    TEST_ASSERT_EQUAL_HEX8(COT_UNKNOWN_IOA, frames[START_FRAME_COUNT + 1U][COT_OFFSET]);
    TEST_ASSERT_TRUE(iec104_is_link_active_1());
}

/*** end of file ***/
