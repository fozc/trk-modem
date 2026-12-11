/*
 * test_iec104_rx.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 alim girisini TCP parcalarindan oturum ve ASDU sonucuna kadar sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_frame.h"
#include "iec104_asdu_command.h"
#include "iec104_rx.h"
#include "iec104_session.h"

static uint32_t send_times_ms[1];
static const iec104_session_config_t session_config = {
    .k = 1U, .w = 2U, .t1_ms = 20U, .t2_ms = 5U, .send_times_ms = send_times_ms, .send_time_capacity = 1U
};

static const uint8_t startdt_act[] = {0x68U, 4U, 7U, 0U, 0U, 0U};
static const uint8_t startdt_con[] = {0x68U, 4U, 11U, 0U, 0U, 0U};
static const uint8_t testfr[]      = {0x68U, 4U, 0x43U, 0U, 0U, 0U};
static const uint8_t ack_two[]     = {0x68U, 4U, 1U, 0U, 4U, 0U};

static size_t   tx_count;
static bool     is_tx_checked;
static uint32_t clock_ms;
static uint32_t next_clock_ms;
static bool     should_advance_clock;

/* Saat okunduktan sonra istenirse bir kez ilerler; tur icindeki ikinci okumayi sinamak icindir. */
static uint32_t get_uptime(int call_count)
{
    (void)call_count;
    uint32_t value = clock_ms;

    if (should_advance_clock)
    {
        clock_ms             = next_clock_ms;
        should_advance_clock = false;
    }

    return value;
}

/* Aktarim akisi testleri gonderilen cerceveleri sirayla denetler; RX testleri yalniz kabul eder. */
static bool send_frame(void *context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)context;
    (void)call_count;

    if (is_tx_checked)
    {
        const uint8_t *expected = (tx_count == 0U) ? startdt_con : ack_two;

        TEST_ASSERT_EQUAL_UINT(sizeof(startdt_con), frame_len);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, frame, frame_len);
    }

    tx_count++;

    return true;
}

void setUp(void)
{
    tx_count             = 0U;
    is_tx_checked        = false;
    clock_ms             = 0U;
    should_advance_clock = false;
    iec104_get_uptime_ms_Stub(get_uptime);
    iec104_send_frame_Stub(send_frame);
}

static void open_session(iec104_session_t *session)
{
    TEST_ASSERT_TRUE(iec104_session_open(session, &session_config));
}

static void open_transfer(iec104_rx_t *rx, iec104_session_t *session)
{
    is_tx_checked = true;
    TEST_ASSERT_TRUE(iec104_session_open(session, &session_config));
    iec104_rx_result_t received = iec104_rx_process(rx, session, startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL_UINT(sizeof(startdt_act), received.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, received.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, received.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session->state);
    TEST_ASSERT_EQUAL_UINT(1U, tx_count);
}

/**
 * @brief Baslik ve govde farkli TCP parcalarinda gelebilir.
 * On kosul: Alici bos.
 * Yontem:   Once baslangic baytini, sonra uzunlugu ve govdenin parcalarini ver.
 * Beklenen: Son parcaya kadar alis eksik kalir. Son cagri STARTDT APDU'sunu verir.
 * Kaynak:   iec104_rx_process alim sozlesmesi, IEC 104 referansi bolum 2.1.
 */
void test_split_header_and_body_complete_one_frame(void)
{
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};
    open_session(&session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, startdt_act, 1U);

    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
    result = iec104_rx_process(&rx, &session, &startdt_act[1], 1U);
    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
    result = iec104_rx_process(&rx, &session, &startdt_act[2], 2U);
    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(2U, result.consumed);
    result = iec104_rx_process(&rx, &session, &startdt_act[4], 2U);
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(2U, result.consumed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_act, rx.buffer, sizeof(startdt_act));
}

/**
 * @brief Ayni TCP parcasindaki ikinci APDU bir sonraki cagriya kalir.
 * On kosul: Ilk APDU'nun baslangic ve uzunluk baytlari alinmis.
 * Yontem:   Ilk APDU'nun kalanini ikinci APDU ile ayni parca icinde ver.
 * Beklenen: Her cagri bir tam APDU verir. Ilk cagri ikinci APDU'dan bayt almaz.
 * Kaynak:   iec104_rx_process alim sozlesmesi.
 */
void test_coalesced_frames_are_returned_individually(void)
{
    const uint8_t data[] = {0x07U, 0U, 0U, 0U, 0x68U, 4U, 0x43U, 0U, 0U, 0U};
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};
    open_session(&session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, startdt_act, 2U);

    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(2U, result.consumed);
    result = iec104_rx_process(&rx, &session, data, sizeof(data));
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(4U, result.consumed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_act, rx.buffer, sizeof(startdt_act));

    size_t offset = result.consumed;
    result = iec104_rx_process(&rx, &session, &data[offset], sizeof(data) - offset);
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(sizeof(testfr), result.consumed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr, rx.buffer, sizeof(testfr));
}

/**
 * @brief 255 baytlik APDU her iki parcali bolunmede ayni baytlarla tamamlanir.
 * On kosul: Her bolunmeyi bos bir alici ile dene.
 * Yontem:   Govdesinde de 0x68 gecen bir APDU'yu her konumdan ikiye bol.
 * Beklenen: Iki cagri da kendi baytlarini alir. Yalniz son cagri tam APDU verir.
 * Kaynak:   IEC 104 referansi bolum 2.1, uzunluk alani 253.
 */
void test_maximum_frame_with_any_split(void)
{
    const uint8_t frame[255] = {0x68U, 253U, 0U, 0U, 0U, 0U, 0x68U, [254] = 0xA5U};

    for (size_t split = 1U; split < sizeof(frame); split++)
    {
        iec104_rx_t rx = {0};
        iec104_session_t session = {0};
        open_session(&session);
        iec104_rx_result_t result = iec104_rx_process(&rx, &session, frame, split);

        TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
        TEST_ASSERT_EQUAL_UINT(split, result.consumed);
        result = iec104_rx_process(&rx, &session, &frame[split], sizeof(frame) - split);
        TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
        TEST_ASSERT_EQUAL_UINT(sizeof(frame) - split, result.consumed);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(frame, rx.buffer, sizeof(frame));
    }
}

/**
 * @brief Hatali baslangictan sonra ayni giriste yeni APDU aranmaz.
 * On kosul: Alici bos.
 * Yontem:   Gecerli APDU'nun onune bir hatali bayt ekle.
 * Beklenen: Yalniz ilk bayt alinir, INVALID_START doner ve APDU cikmaz.
 * Kaynak:   iec104_rx_process alim sozlesmesi, IEC 104 referansi bolum 2.1.
 */
void test_invalid_start_stops_before_next_byte(void)
{
    const uint8_t data[] = {0x00U, 0x68U, 4U, 0x07U, 0U, 0U, 0U};
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};
    open_session(&session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, data, sizeof(data));

    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_START, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
}

/**
 * @brief Gecerli araligin disindaki uzunluklar govde okunmadan reddedilir.
 * On kosul: Alici ilk 0x68 baytini almis.
 * Yontem:   4'un bir altini ve 253'un bir ustunu sonraki parcada ver.
 * Beklenen: Yalniz uzunluk bayti alinir, INVALID_LENGTH doner ve alici
 *           baslangic durumuna doner.
 * Kaynak:   IEC 104 referansi bolum 2.1, uzunluk alani 4-253.
 */
void test_invalid_lengths_are_rejected_at_both_bounds(void)
{
    const uint8_t lengths[] = {3U, 254U};

    for (size_t index = 0U; index < sizeof(lengths); index++)
    {
        uint8_t data[] = {lengths[index], 0x68U};
        iec104_rx_t rx = {0};
        iec104_session_t session = {0};
        open_session(&session);
        iec104_rx_result_t result = iec104_rx_process(&rx, &session, startdt_act, 1U);

        TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
        TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
        result = iec104_rx_process(&rx, &session, data, sizeof(data));
        TEST_ASSERT_EQUAL(IEC104_RX_INVALID_LENGTH, result.rx_status);
        TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
        TEST_ASSERT_EQUAL(FRAMESTART, rx.state);
    }
}

/**
 * @brief Bos ve hatali cagrilar yarim APDU'yu bozmaz.
 * On kosul: APDU'nun iki baslik bayti alinmis.
 * Yontem:   Bos girdi ve NULL veri adresi ver, ardindan eksik govdeyi tamamla.
 * Beklenen: Hata ve bos giriste bayt alinmaz. Son cagri asil APDU'yu verir.
 * Kaynak:   iec104_rx_process alim sozlesmesi.
 */
void test_empty_and_invalid_arguments_preserve_a_partial_frame(void)
{
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};
    open_session(&session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, startdt_act, 2U);

    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(2U, result.consumed);
    result = iec104_rx_process(&rx, &session, NULL, 0U);
    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(0U, result.consumed);
    result = iec104_rx_process(&rx, &session, NULL, 1U);
    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_ARGUMENT, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(0U, result.consumed);
    result = iec104_rx_process(NULL, &session, startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_ARGUMENT, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(0U, result.consumed);
    result = iec104_rx_process(&rx, NULL, startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_ARGUMENT, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(0U, result.consumed);

    result = iec104_rx_process(&rx, &session, &startdt_act[2], 4U);
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(4U, result.consumed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(startdt_act, rx.buffer, sizeof(startdt_act));
}

/**
 * @brief Gecersiz alici durumu yarim APDU'yu birakir ve aliciyi sifirlar.
 * On kosul: APDU basligi alinmis ve alici durumu gecersiz bir deger almis.
 * Yontem:   Aliciya yeni bir APDU ver, hata sonucundan sonra ayni APDU'yu yeniden ver.
 * Beklenen: Ilk cagrida bayt alinmaz ve alici baslangic durumuna doner.
 *           Sonraki cagri APDU'yu tamamlar.
 * Kaynak:   iec104_rx_process alici sifirlama sozlesmesi.
 */
void test_invalid_state_resets_receiver_without_consuming_input(void)
{
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};
    open_session(&session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, startdt_act, 2U);

    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    rx.state = (iec104_rx_state_t)3U;

    result = iec104_rx_process(&rx, &session, testfr, sizeof(testfr));
    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_ARGUMENT, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(0U, result.consumed);
    TEST_ASSERT_EQUAL(FRAMESTART, rx.state);
    TEST_ASSERT_EQUAL_UINT(0U, rx.received_len);
    TEST_ASSERT_EQUAL_UINT(0U, rx.expected_len);

    result = iec104_rx_process(&rx, &session, testfr, sizeof(testfr));
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(sizeof(testfr), result.consumed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(testfr, rx.buffer, sizeof(testfr));
}

/**
 * @brief Parcalanan komut tamamlandiginda ayni TCP parcasindaki ikinci APDU bekler.
 * On kosul: Aktarim acik ve alim penceresi iki I cercevesi.
 * Yontem:   Ilk komutu bol, kalan parcasiyla ikinci komutu beraber ver.
 * Beklenen: Her cagri en fazla bir APDU teslim eder. Ikinci komutta S onayi cikar.
 * Kaynak:   RX consumed sozlesmesi ve mevcut oturum w penceresi.
 */
void test_process_fragment_and_two_commands_from_same_tcp_chunk(void)
{
    const uint8_t first_part[] = {0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1};
    const uint8_t rest[] = {
        1U, 0xC6U, 9U, 0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0x83U,
        0x68U, 14U, 2U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 0x81U, 6U, 0U, 1U, 0U, 120U, 0U, 0U, 0x7CU
    };
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    open_transfer(&rx, &session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, first_part, sizeof(first_part));
    TEST_ASSERT_EQUAL(IEC104_RX_INCOMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(sizeof(first_part), result.consumed);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);

    result = iec104_rx_process(&rx, &session, rest, sizeof(rest));
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(9U, result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_SC_NA_1, result.asdu_type);
    TEST_ASSERT_EQUAL_UINT8(6U, result.asdu_header.cause);
    TEST_ASSERT_TRUE(result.asdu_header.is_test);
    TEST_ASSERT_TRUE(result.asdu_header.is_negative);
    TEST_ASSERT_EQUAL_UINT8(9U, result.asdu_header.originator_address);
    TEST_ASSERT_EQUAL_HEX16(0x1234U, result.asdu_header.common_address);
    TEST_ASSERT_EQUAL_PTR(&rx.buffer[12], result.asdu_header.payload);
    TEST_ASSERT_EQUAL_UINT(4U, result.asdu_header.payload_len);
    iec104_asdu_single_command_result_t command = iec104_asdu_parse_single_command(&result.asdu_header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, command.status);
    TEST_ASSERT_EQUAL_HEX32(0x123456U, command.ioa);
    TEST_ASSERT_TRUE(command.value);
    TEST_ASSERT_TRUE(command.is_select);
    TEST_ASSERT_TRUE(command.is_reserved_set);
    TEST_ASSERT_EQUAL_UINT(1U, tx_count);

    size_t consumed = result.consumed;
    result = iec104_rx_process(&rx, &session, &rest[consumed], sizeof(rest) - consumed);
    TEST_ASSERT_EQUAL_UINT(16U, result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_SC_NA_1, result.asdu_type);
    TEST_ASSERT_TRUE(result.asdu_header.is_sequence);
    command = iec104_asdu_parse_single_command(&result.asdu_header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, command.status);
    TEST_ASSERT_EQUAL_UINT32(120U, command.ioa);
    TEST_ASSERT_FALSE(command.value);
    TEST_ASSERT_FALSE(command.is_select);
    TEST_ASSERT_FALSE(command.is_reserved_set);
    TEST_ASSERT_EQUAL_UINT8(31U, command.qualifier);
    TEST_ASSERT_EQUAL_UINT16(2U, session.receive_sequence);
    TEST_ASSERT_EQUAL_UINT(2U, tx_count);
}

/**
 * @brief Yapisal komut basligi hatasi APCI kabulunden once oturumu kapatir.
 * On kosul: Aktarim acik.
 * Yontem:   Ayni TCP parcasinda iki nesne bildiren komut ve gecerli bir komut gonder.
 * Beklenen: Ilk cagri oturumu kapatir. Sonraki cagri kalan baytlari atar.
 * Kaynak:   Eski is_valid_frame_header() ve yeni kapanis sozlesmesi.
 */
void test_process_invalid_command_header_closes_before_following_frame(void)
{
    const uint8_t frames[] = {
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 2U, 6U, 0U, 1U, 0U, 100U, 0U, 0U, 1U,
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 1U, 6U, 0U, 1U, 0U, 100U, 0U, 0U, 1U
    };
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    open_transfer(&rx, &session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, frames, sizeof(frames));
    TEST_ASSERT_EQUAL_UINT(16U, result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, result.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);

    size_t consumed = result.consumed;
    result = iec104_rx_process(&rx, &session, &frames[consumed], sizeof(frames) - consumed);
    TEST_ASSERT_EQUAL(IEC104_RX_DISCARDED, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(sizeof(frames) - consumed, result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, result.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frames, rx.buffer, consumed);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
    TEST_ASSERT_EQUAL_UINT(1U, tx_count);
}

/**
 * @brief Bilinmeyen tip ve kisa govdeli komut oturumu kapatmadan kontrol katmanina verilir.
 * On kosul: Her iki APDU da gecerli kontrol alanina ve ASDU basligina sahip.
 * Yontem:   Bilinmeyen tip ve SCO'su eksik C_SC_NA_1 gonder.
 * Beklenen: Siralar ilerler, tip ve kisa govde cagirana doner (ret kontrolde verilir), oturum acik kalir.
 * Kaynak:   Eski COT=44 uyumluluk karari.
 */
void test_process_reports_asdu_rejections_without_closing(void)
{
    const uint8_t unsupported[] = {0x68U, 14U, 0U, 0U, 0U, 0U, 200U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 0U};
    const uint8_t short_command[] = {
        0x68U, 13U, 2U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_SC_NA_1, 1U, 6U, 0U, 1U, 0U, 100U, 0U, 0U
    };
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    open_transfer(&rx, &session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, unsupported, sizeof(unsupported));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(200U, result.asdu_type);
    TEST_ASSERT_EQUAL_UINT8(200U, result.asdu_header.type_id);

    result = iec104_rx_process(&rx, &session, short_command, sizeof(short_command));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_SC_NA_1, result.asdu_type);
    TEST_ASSERT_EQUAL_UINT(3U, result.asdu_header.payload_len);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL_UINT16(2U, session.receive_sequence);
}

/**
 * @brief C_IC_NA_1 APCI kabulunden sonra basligi ve govdesiyle cagirana doner.
 * On kosul: Aktarim acik.
 * Yontem:   SQ=1, IOA=0 ve QOI=20 olan tek nesneli sorgu ver.
 * Beklenen: asdu_type C_IC_NA_1; basliktaki govde sorgu cozucusuyle IOA=0 ve QOI=20 verir.
 * Kaynak:   Istasyon sorgusu cozumleyicisinin sozlesmesi.
 */
void test_process_dispatches_interrogation_after_session_acceptance(void)
{
    const uint8_t interrogation[] = {
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_IC_NA_1, 0x81U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U
    };
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    open_transfer(&rx, &session);
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, interrogation, sizeof(interrogation));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, result.session_result);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_IC_NA_1, result.asdu_type);
    TEST_ASSERT_TRUE(result.asdu_header.is_sequence);
    iec104_asdu_interrogation_result_t interrogation_command = iec104_asdu_parse_interrogation(&result.asdu_header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, interrogation_command.status);
    TEST_ASSERT_EQUAL_UINT32(0U, interrogation_command.ioa);
    TEST_ASSERT_EQUAL_UINT8(20U, interrogation_command.qoi);
    TEST_ASSERT_EQUAL_UINT16(1U, session.receive_sequence);
}

/**
 * @brief Alim turunda t1 karari yalniz handle_apci girisinde verilir.
 * On kosul: Aktarim acik, k=1, t1=20 ms; 0 ms'de gonderilen I cercevesi onaysiz.
 * Yontem:   handle_apci 19 ms okusun, sonraki okumalar 20 ms olsun; ayni turda sorgu I cercevesini al.
 * Beklenen: Sorgu uygulamaya verilir ve oturum acik kalir; sonraki poll CLOSED / ACK_TIMEOUT yapar.
 * Kaynak:   Tur kurali: RX, APDU'dan sonra poll yerine t1 karari vermeyen send_pending cagirir.
 */
void test_process_decides_t1_once_per_turn(void)
{
    const uint8_t interrogation[] = {
        0x68U, 14U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_IC_NA_1, 0x01U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U
    };
    const uint8_t event_asdu[] = {IEC104_ASDU_TYPE_M_SP_NA_1, 1U, 3U, 0U, 1U, 0U, 1U, 0U, 0U, 1U};
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    open_transfer(&rx, &session);
    is_tx_checked = false;
    TEST_ASSERT_TRUE(iec104_session_send_asdu(&session, event_asdu, sizeof(event_asdu)));

    clock_ms             = 19U;
    next_clock_ms        = 20U;
    should_advance_clock = true;
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, interrogation, sizeof(interrogation));

    TEST_ASSERT_FALSE(should_advance_clock);
    TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_C_IC_NA_1, result.asdu_type);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_ACK_TIMEOUT, session.close_reason);
}

/**
 * @brief C_TS_TA_1 boy veya SQ hatasi oturumdan once baglantiyi kapatir.
 * On kosul: Aktarim acik.
 * Yontem:   11 baytlik govdeli (APDU uzunluk alani 21) ve SQ=1 olan test komutlarini ayri oturumlarda gonder.
 * Beklenen: CLOSED / INVALID_FRAME; alim sirasi ilerlemez, ASDU verilmez ve yanit gonderilmez.
 * Kaynak:   Eski iec104.c: C_TS_TA_1 icin APDU uzunluk alani 22 olmalidir (onekle 24 bayt).
 */
void test_process_bad_test_command_length_or_sq_closes_session(void)
{
    const uint8_t short_body[] = {
        0x68U, 21U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_TS_TA_1, 1U, 6U, 0U, 1U, 0U,
        0U, 0U, 0U, 0x34U, 0x12U, 0U, 0U, 0U, 1U, 1U, 26U
    };
    const uint8_t sequence[] = {
        0x68U, 22U, 0U, 0U, 0U, 0U, IEC104_ASDU_TYPE_C_TS_TA_1, 0x81U, 6U, 0U, 1U, 0U,
        0U, 0U, 0U, 0x34U, 0x12U, 0U, 0U, 0U, 0U, 1U, 1U, 26U
    };
    const uint8_t *frames[] = {short_body, sequence};
    const size_t frame_lens[] = {sizeof(short_body), sizeof(sequence)};

    for (size_t i = 0U; i < 2U; i++)
    {
        iec104_rx_t rx = {0};
        iec104_session_t session = {0};

        tx_count = 0U;
        open_transfer(&rx, &session);
        iec104_rx_result_t result = iec104_rx_process(&rx, &session, frames[i], frame_lens[i]);

        TEST_ASSERT_EQUAL_UINT(frame_lens[i], result.consumed);
        TEST_ASSERT_EQUAL(IEC104_ASDU_TYPE_NONE, result.asdu_type);
        TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
        TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
        TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
        TEST_ASSERT_EQUAL_UINT(1U, tx_count);
    }
}

/**
 * @brief Hem RX hem APCI bicim hatasi INVALID_FRAME ile kapanir.
 * On kosul: Basariyla acilmis iki baglanti ayri alicilarla denenir.
 * Yontem:   Hatali baslangic bayti ve ayrilmis APCI bayti olan U cercevesi gonder.
 * Beklenen: RX hatasinda bir bayt, APCI hatasinda tam APDU tuketilir. TX cagrilmaz.
 * Kaynak:   RX ve APCI hata sozlesmeleri.
 */
void test_process_closes_on_rx_and_apci_format_errors(void)
{
    const uint8_t bad_start[] = {0U, 0x68U};
    const uint8_t bad_apci[]  = {0x68U, 4U, 7U, 0U, 0U, 1U};
    iec104_rx_t rx = {0};
    iec104_session_t session = {0};

    TEST_ASSERT_TRUE(iec104_session_open(&session, &session_config));
    iec104_rx_result_t result = iec104_rx_process(&rx, &session, bad_start, sizeof(bad_start));
    TEST_ASSERT_EQUAL(IEC104_RX_INVALID_START, result.rx_status);
    TEST_ASSERT_EQUAL_UINT(1U, result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);

    rx = (iec104_rx_t){0};
    TEST_ASSERT_TRUE(iec104_session_open(&session, &session_config));
    result = iec104_rx_process(&rx, &session, bad_apci, sizeof(bad_apci));
    TEST_ASSERT_EQUAL(IEC104_RX_COMPLETE, result.rx_status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_REJECTED, result.session_result);
    TEST_ASSERT_EQUAL_UINT(sizeof(bad_apci), result.consumed);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
    TEST_ASSERT_EQUAL_UINT(0U, tx_count);
}

/*** end of file ***/
