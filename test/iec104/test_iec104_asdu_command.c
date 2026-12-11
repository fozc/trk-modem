/*
 * test_iec104_asdu_command.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Komut basligi denetimini, komut nesnelerinin cozumunu ve oturumla sirasini sinar.
 */

#include "unity.h"
#include "mock_iec104_port.h"
#include "iec104_frame.h"
#include "iec104_asdu_command.h"
#include "iec104_session.h"

static uint32_t send_times_ms[1];
static const iec104_session_config_t session_config = {
    .k = 1U, .w = 2U, .t1_ms = 20U, .t2_ms = 5U, .send_times_ms = send_times_ms, .send_time_capacity = 1U
};

/**
 * @brief Genel sorguda IOA ve QOI ayri alanlar olarak okunur.
 * On kosul: ASDU basligi cozulmus ve bir nesne tasiyor.
 * Yontem:   IOA=0 ve QOI=20 olan C_IC_NA_1 ASDU'sunu ver.
 * Beklenen: OK, IOA=0 ve QOI=20.
 * Kaynak:   IEC 104 referansi bolum 8.19 ve 10.15.
 */
void test_parse_station_interrogation(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_asdu_interrogation_result_t result = iec104_asdu_parse_interrogation(&header);

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0U, result.ioa);
    TEST_ASSERT_EQUAL_UINT8(20U, result.qoi);
}

/**
 * @brief QOI secimi uygulamaya birakilir.
 * On kosul: Tek nesne, SQ=0, IOA=0.
 * Yontem:   Grup 16 icin QOI=36 gonder.
 * Beklenen: OK ve teldeki QOI degeri aynen doner.
 * Kaynak:   IEC 104 referansi bolum 8.19.
 */
void test_parse_preserves_group_qualifier(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 36U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_asdu_interrogation_result_t result = iec104_asdu_parse_interrogation(&header);

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT8(36U, result.qoi);
}

/**
 * @brief Ayni boydaki sayac sorgusu istasyon sorgusu olarak okunmaz.
 * On kosul: ASDU basligi gecerli.
 * Yontem:   Diger alanlari koruyup Type ID=101 olan ASDU ver.
 * Beklenen: UNSUPPORTED_TYPE.
 * Kaynak:   IEC 104 referansi bolum 10.15 ve 10.16.
 */
void test_parse_rejects_other_type(void)
{
    const uint8_t asdu[] = {101U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_interrogation(&header).status);
}

/**
 * @brief Istasyon sorgusu iki SQ degerinde de tek nesne tasir.
 * On kosul: ASDU basligi SQ ve sayi alanlarini ayristirir.
 * Yontem:   SQ=1 ile once bir, sonra iki nesne bildir.
 * Beklenen: Tek nesnenin IOA ve QOI'si okunur, iki nesne reddedilir.
 * Kaynak:   Mevcut RTU istasyon sorgusu baslik denetimi.
 */
void test_parse_accepts_sequence_flag_for_one_object(void)
{
    uint8_t asdu[] = {100U, 0x81U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    iec104_asdu_interrogation_result_t result = iec104_asdu_parse_interrogation(&header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0U, result.ioa);
    TEST_ASSERT_EQUAL_UINT8(20U, result.qoi);

    asdu[1] = 0x82U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT,
                      iec104_asdu_parse_interrogation(&header).status);
}

/**
 * @brief Govde boyu dort bayt olmalidir.
 * On kosul: Tip, SQ ve nesne sayisi gecerli.
 * Yontem:   QOI eksik ve sonda bir fazla bayt bulunan girdileri ver.
 * Beklenen: Her iki girdi icin INVALID_LENGTH.
 * Kaynak:   IEC 104 referansi bolum 5.3 ve 10.15.
 */
void test_parse_rejects_short_or_extra_payload(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U, 0xFFU};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 2U);

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_interrogation(&header).status);

    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_interrogation(&header).status);
}

/**
 * @brief IOA'nin en yuksek bayti da sifir denetimine katilir.
 * On kosul: ASDU alani ve govde boyu gecerli.
 * Yontem:   Telde 00 00 01 ile IOA=65536 gonder.
 * Beklenen: INVALID_IOA.
 * Kaynak:   IEC 104 referansi bolum 10.15 ve lib60870 istasyon sorgusu denetimi.
 */
void test_parse_rejects_nonzero_high_ioa_byte(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 1U, 20U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_IOA, iec104_asdu_parse_interrogation(&header).status);
}

/**
 * @brief Cozulememis baslikla nesne okunmaz.
 * On kosul: ASDU basligi boy hatasiyla donmus.
 * Yontem:   Hata sonucunu ve NULL basligi ayri cagrilarda ver.
 * Beklenen: Her iki girdi icin INVALID_ARGUMENT.
 * Kaynak:   Istasyon sorgusu ve ASDU basligi arayuz sozlesmeleri.
 */
void test_parse_rejects_missing_or_invalid_header(void)
{
    const uint8_t asdu[] = {100U, 1U, 6U, 0U, 1U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_INVALID_LENGTH, header.status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_interrogation(&header).status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_interrogation(NULL).status);
}

static bool send_startdt_con(void *tx_context, const uint8_t *frame, size_t frame_len, int call_count)
{
    (void)tx_context;
    (void)call_count;
    const uint8_t expected[] = {0x68U, 4U, 0x0BU, 0U, 0U, 0U};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), frame_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, frame, sizeof(expected));
    return true;
}

/**
 * @brief RTU komutlari sira denetiminden once tek nesne gerektirir.
 * On kosul: ASDU baslik cozumleyicisi iki nesneyi okuyabiliyor.
 * Yontem:   Eski urunun baslikta kontrol ettigi her komut tipini iki nesneyle ver.
 * Beklenen: Komut basligi reddedilir. Cagiran INVALID_FRAME ile kapatir.
 * Kaynak:   Eski is_valid_frame_header() ve is_command_asdu() kurallari.
 */
void test_command_header_rejects_multiple_objects_before_sequence(void)
{
    const uint8_t types[] = {IEC104_ASDU_TYPE_C_SC_NA_1, IEC104_ASDU_TYPE_C_DC_NA_1, IEC104_ASDU_TYPE_C_IC_NA_1,
                             IEC104_ASDU_TYPE_C_CS_NA_1, IEC104_ASDU_TYPE_C_RP_NA_1, IEC104_ASDU_TYPE_C_TS_TA_1};
    uint8_t asdu[18] = {0U, 2U, 6U, 0U, 1U, 0U};
    for (size_t type_index = 0U; type_index < sizeof(types); type_index++)
    {
        asdu[0] = types[type_index];
        iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
        TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
        TEST_ASSERT_FALSE(iec104_asdu_validate_command_header(&header));
    }

    iec104_session_t session = { .state = IEC104_SESSION_STARTED };
    iec104_session_close(&session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_INVALID_FRAME, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);
}

/**
 * @brief C_TS_TA_1 basligi tam 12 bayt govde ve SQ=0 gerektirir.
 * On kosul: VSQ bir nesne bildirir.
 * Yontem:   Tam, eksik ve fazla govdeyi, sonra tam govdeyle SQ=1'i dene.
 * Beklenen: Yalniz tam ve SQ=0 olan komut basligi kabul edilir.
 * Kaynak:   Eski is_valid_frame_header() icindeki C_TS_TA_1 kontrolu.
 */
void test_test_command_header_requires_exact_body_and_no_sequence(void)
{
    uint8_t asdu[19] = {IEC104_ASDU_TYPE_C_TS_TA_1, 1U, 6U, 0U, 1U, 0U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 1U);
    TEST_ASSERT_TRUE(iec104_asdu_validate_command_header(&header));
    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 2U);
    TEST_ASSERT_FALSE(iec104_asdu_validate_command_header(&header));
    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_FALSE(iec104_asdu_validate_command_header(&header));
    asdu[1] = 0x81U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 1U);
    TEST_ASSERT_FALSE(iec104_asdu_validate_command_header(&header));
}

/**
 * @brief C_TS_TA_1 cozucusu IOA'yi denetler ve savunma amacli boy, SQ ve tip kosullarini yeniden uygular.
 * On kosul: 12 baytlik gecerli govde.
 * Yontem:   IOA=0, IOA=1, SQ=1, eksik govde ve baska tip ile coz.
 * Beklenen: OK, INVALID_IOA, INVALID_LENGTH, INVALID_LENGTH ve INVALID_ARGUMENT.
 * Kaynak:   Eski iec104.c: C_TS_TA_1 icin IOA 0 olmalidir.
 */
void test_parse_test_command_checks_ioa_and_layout(void)
{
    uint8_t asdu[18] = {IEC104_ASDU_TYPE_C_TS_TA_1, 1U, 6U, 0U, 1U, 0U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, iec104_asdu_parse_test_command(&header).status);
    asdu[6] = 1U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_IOA, iec104_asdu_parse_test_command(&header).status);
    asdu[6] = 0U;
    asdu[1] = 0x81U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_test_command(&header).status);
    asdu[1] = 1U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 1U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_test_command(&header).status);
    asdu[0] = IEC104_ASDU_TYPE_C_SC_NA_1;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_test_command(&header).status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_test_command(NULL).status);
}

/**
 * @brief C_RP_NA_1 cozucusu IOA ve QRP'yi dondurur; IOA'yi denetlemez.
 * On kosul: 4 baytlik govde.
 * Yontem:   IOA=0x000102 ve QRP=2 ile, sonra eksik govde ve baska tip ile coz.
 * Beklenen: OK ve alanlar; INVALID_LENGTH; INVALID_ARGUMENT.
 * Kaynak:   Eski iec104.c: reset IOA kurali yapilandirmaya bagli oldugu icin kontrol katmanindadir.
 */
void test_parse_reset_process_returns_ioa_and_qrp(void)
{
    uint8_t asdu[10] = {IEC104_ASDU_TYPE_C_RP_NA_1, 1U, 6U, 0U, 1U, 0U, 0x02U, 0x01U, 0U, 2U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_asdu_reset_process_result_t result = iec104_asdu_parse_reset_process(&header);

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0x000102U, result.ioa);
    TEST_ASSERT_EQUAL_UINT8(2U, result.qrp);
    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 1U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_reset_process(&header).status);
    asdu[0] = IEC104_ASDU_TYPE_C_TS_TA_1;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_reset_process(&header).status);
}

/**
 * @brief C_CS_NA_1 cozucusu IOA, boy ve zamani ayri sonuclarla dondurur.
 * On kosul: 10 baytlik govde.
 * Yontem:   Gecerli zaman, IV bitli zaman, IOA=1, eksik govde ve baska tip ile coz.
 * Beklenen: OK/VALID, OK/SOURCE_INVALID, INVALID_IOA, INVALID_LENGTH ve INVALID_ARGUMENT.
 * Kaynak:   Eski iec104.c: IOA 0 olmali; gecersiz zaman ret durumu degil, olumsuz ACT_CON nedenidir.
 */
void test_parse_clock_sync_separates_body_and_time_status(void)
{
    uint8_t asdu[16] = {
        IEC104_ASDU_TYPE_C_CS_NA_1, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 0x24U, 0x77U, 20U, 10U, 0xEFU, 3U, 26U
    };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_asdu_clock_sync_result_t result = iec104_asdu_parse_clock_sync(&header);

    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, result.time.status);
    TEST_ASSERT_EQUAL_UINT16(30500U, result.time.milliseconds);
    asdu[11] = (uint8_t)(20U | 0x80U);
    header   = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    result   = iec104_asdu_parse_clock_sync(&header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, result.time.status);
    asdu[6] = 1U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_IOA, iec104_asdu_parse_clock_sync(&header).status);
    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 1U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, iec104_asdu_parse_clock_sync(&header).status);
    asdu[0] = IEC104_ASDU_TYPE_C_TS_TA_1;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_ARGUMENT, iec104_asdu_parse_clock_sync(&header).status);
}

/**
 * @brief Baslik oturumdan once, sorgu nesnesi oturumdan sonra cozulur.
 * On kosul: Aktarim STARTDT ile acilmis.
 * Yontem:   Ilk I cercevesini adim adim coz, ardindan QOI'si eksik bir I cercevesi ver.
 * Beklenen: Ilk nesnede IOA=0 ve QOI=20. Ikinci nesne reddedilse de oturum sirasi ilerler.
 * Kaynak:   APCI, ASDU basligi, oturum ve istasyon sorgusu sozlesmeleri.
 */
void test_i_header_is_decoded_before_session_accepts_sequence(void)
{
    const uint8_t startdt_act[] = {0x68U, 4U, 7U, 0U, 0U, 0U};
    const uint8_t interrogation[] = {
        0x68U, 0x0EU, 0U, 0U, 0U, 0U, 100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 20U
    };
    const uint8_t missing_qoi[] = {
        0x68U, 0x0DU, 2U, 0U, 0U, 0U, 100U, 1U, 6U, 0U, 1U, 0U, 0U, 0U, 0U
    };
    iec104_session_t session = {0};

    iec104_get_uptime_ms_IgnoreAndReturn(0U);
    iec104_send_frame_Stub(send_startdt_con);
    TEST_ASSERT_TRUE(iec104_session_open(&session, &session_config));
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);

    apci = iec104_frame_parse_apci(interrogation, sizeof(interrogation));
    TEST_ASSERT_EQUAL(IEC104_APCI_OK, apci.status);
    TEST_ASSERT_EQUAL(IEC104_APCI_I, apci.format);

    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(&interrogation[6], sizeof(interrogation) - 6U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_TRUE(iec104_asdu_validate_command_header(&header));
    TEST_ASSERT_EQUAL_UINT8(100U, header.type_id);
    TEST_ASSERT_EQUAL_UINT8(6U, header.cause);
    TEST_ASSERT_EQUAL_PTR(&interrogation[12], header.payload);
    TEST_ASSERT_EQUAL_UINT(4U, header.payload_len);
    TEST_ASSERT_EQUAL_UINT16(0U, session.receive_sequence);

    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL_UINT16(1U, session.receive_sequence);

    iec104_asdu_interrogation_result_t result = iec104_asdu_parse_interrogation(&header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_OK, result.status);
    TEST_ASSERT_EQUAL_UINT32(0U, result.ioa);
    TEST_ASSERT_EQUAL_UINT8(20U, result.qoi);

    apci   = iec104_frame_parse_apci(missing_qoi, sizeof(missing_qoi));
    header = iec104_frame_parse_asdu_header(&missing_qoi[6], sizeof(missing_qoi) - 6U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_TRUE(iec104_asdu_validate_command_header(&header));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));

    result = iec104_asdu_parse_interrogation(&header);
    TEST_ASSERT_EQUAL(IEC104_ASDU_COMMAND_INVALID_LENGTH, result.status);
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(2U, session.receive_sequence);
    TEST_ASSERT_EQUAL_UINT16(2U, session.unacked_rx_count);
}

/**
 * @brief Bilinmeyen tip, gecerli I cercevesinin sira kabulunu engellemez.
 * On kosul: STARTDT tamamlanmis ve gecerli ASDU basligi aliniyor.
 * Yontem:   Type ID 200 olan I cercevesine yapisal baslik kontrolu ve APCI islemi yap.
 * Beklenen: Oturum acik, alim sirasi ilerler. Tip yaniti bu akisa ait degildir.
 * Kaynak:   Urundeki bilinmeyen Type ID ve olumsuz COT akisinin ayrimi.
 */
void test_unknown_type_with_valid_header_advances_session_sequence(void)
{
    const uint8_t startdt_act[] = {0x68U, 4U, 7U, 0U, 0U, 0U};
    const uint8_t frame[] = {0x68U, 14U, 0U, 0U, 0U, 0U, 200U, 2U, 6U, 0U, 1U, 0U, 0U, 0U, 0U, 0U};
    iec104_session_t session = {0};

    iec104_get_uptime_ms_IgnoreAndReturn(0U);
    iec104_send_frame_Stub(send_startdt_con);
    TEST_ASSERT_TRUE(iec104_session_open(&session, &session_config));
    iec104_apci_result_t apci = iec104_frame_parse_apci(startdt_act, sizeof(startdt_act));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    iec104_session_poll(&session);

    apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_APCI_OK, apci.status);
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(&frame[6], sizeof(frame) - 6U);
    TEST_ASSERT_TRUE(iec104_asdu_validate_command_header(&header));
    TEST_ASSERT_EQUAL(IEC104_SESSION_ACCEPTED, iec104_session_handle_apci(&session, &apci));
    TEST_ASSERT_EQUAL(IEC104_SESSION_STARTED, session.state);
    TEST_ASSERT_EQUAL(IEC104_SESSION_CLOSE_NONE, session.close_reason);
    TEST_ASSERT_EQUAL_UINT16(1U, session.receive_sequence);
}

/*** end of file ***/
