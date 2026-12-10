/*
 * test_iec104_frame.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * APCI kontrol alanini ve ASDU basligini referans cercevelerle sinar.
 */

#include "unity.h"
#include "iec104_frame.h"

static const uint8_t i_frame[] = {
    0x68U, 0x0EU, 0x4EU, 0x14U, 0x7CU, 0x00U, 0x65U, 0x01U,
    0x0AU, 0x00U, 0x0CU, 0x00U, 0x00U, 0x00U, 0x00U, 0x05U
};
static const uint8_t ack_frame[] = {0x68U, 0x04U, 0x01U, 0x00U, 0x7EU, 0x14U};

/**
 * @brief I cercevesi iki sira numarasini da verir.
 * On kosul: Referanstaki I cercevesi tam alinmis.
 * Yontem:   Cerceveyi APCI cozumleyicisine ver.
 * Beklenen: I bicimi, N(S)=2599 ve N(R)=62.
 * Kaynak:   IEC 104 referansi bolum 13, ornek 1.
 */
void test_parse_i_frame_decodes_both_sequence_numbers(void)
{
    iec104_apci_result_t result = iec104_frame_parse_apci(i_frame, sizeof(i_frame));

    TEST_ASSERT_EQUAL(IEC104_APCI_OK, result.status);
    TEST_ASSERT_EQUAL(IEC104_APCI_I, result.format);
    TEST_ASSERT_EQUAL_UINT16(2599U, result.send_sequence);
    TEST_ASSERT_EQUAL_UINT16(62U, result.receive_sequence);
}

/**
 * @brief S cercevesi onay sira numarasini verir.
 * On kosul: Referanstaki S cercevesi tam alinmis.
 * Yontem:   Cerceveyi APCI cozumleyicisine ver.
 * Beklenen: S bicimi ve N(R)=2623.
 * Kaynak:   IEC 104 referansi bolum 13, ornek 3.
 */
void test_parse_s_frame_decodes_receive_sequence(void)
{
    iec104_apci_result_t result = iec104_frame_parse_apci(ack_frame, sizeof(ack_frame));

    TEST_ASSERT_EQUAL(IEC104_APCI_OK, result.status);
    TEST_ASSERT_EQUAL(IEC104_APCI_S, result.format);
    TEST_ASSERT_EQUAL_UINT16(2623U, result.receive_sequence);
}

/**
 * @brief Alti U komutu da kendi koduyla doner.
 * On kosul: Ayrilmis kontrol baytlari sifir.
 * Yontem:   STARTDT, STOPDT ve TESTFR'nin ACT ve CON cercevelerini ver.
 * Beklenen: Her cerceve U bicimi ve ilgili komut olarak cozulur.
 * Kaynak:   IEC 104 referansi bolum 13, ornek 4.
 */
void test_parse_u_frames_distinguishes_each_control_command(void)
{
    const struct
    {
        uint8_t            code;
        iec104_u_command_t command;
    } commands[] = {
        {0x07U, IEC104_U_STARTDT_ACT},
        {0x0BU, IEC104_U_STARTDT_CON},
        {0x13U, IEC104_U_STOPDT_ACT},
        {0x23U, IEC104_U_STOPDT_CON},
        {0x43U, IEC104_U_TESTFR_ACT},
        {0x83U, IEC104_U_TESTFR_CON}
    };
    for (size_t i = 0U; i < sizeof(commands) / sizeof(commands[0]); i++)
    {
        const uint8_t frame[] = {0x68U, 0x04U, commands[i].code, 0U, 0U, 0U};
        iec104_apci_result_t result = iec104_frame_parse_apci(frame, sizeof(frame));

        TEST_ASSERT_EQUAL(IEC104_APCI_OK, result.status);
        TEST_ASSERT_EQUAL(IEC104_APCI_U, result.format);
        TEST_ASSERT_EQUAL(commands[i].command, result.u_command);
    }
}

/**
 * @brief Eksik veya uyusmayan APDU boyunda kontrol alani cozulmez.
 * On kosul: Cerceve uzunluk bayti gercek boyla karsilastirilabilir.
 * Yontem:   Alti bayttan kisa, 255 bayttan uzun ve uzunluk alani uyusmayan girdi ver.
 * Beklenen: Her girdi INVALID_LENGTH alir.
 * Kaynak:   IEC 104 referansi bolum 2.1, APDU uzunlugu.
 */
void test_parse_rejects_invalid_apdu_extent(void)
{
    const uint8_t short_frame[] = {0x68U, 0x04U, 0x01U, 0U, 0U};
    const uint8_t long_frame[256] = {0x68U, 0xFEU};
    const uint8_t mismatched[] = {0x68U, 0x05U, 0x01U, 0U, 0U, 0U};

    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(short_frame, sizeof(short_frame)).status);
    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(long_frame, sizeof(long_frame)).status);
    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(mismatched, sizeof(mismatched)).status);
    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_ARGUMENT, iec104_frame_parse_apci(NULL, sizeof(short_frame)).status);
}

/**
 * @brief APDU boyu kontrol bicimine uymalidir.
 * On kosul: Her cercevenin boyu uzunluk baytiyla uyumlu.
 * Yontem:   ASDU basligi eksik bir I cercevesi ve fazladan baytli S ile U cerceveleri ver.
 * Beklenen: Her cerceve INVALID_LENGTH alir.
 * Kaynak:   IEC 104 referansi bolum 2.1 ve 5.1.
 */
void test_parse_rejects_length_that_does_not_fit_format(void)
{
    const uint8_t short_i[] = {0x68U, 0x09U, 0U, 0U, 0U, 0U, 0x65U, 0x01U, 0x06U, 0U, 0x0CU};
    const uint8_t long_s[]  = {0x68U, 0x05U, 0x01U, 0U, 0U, 0U, 0U};
    const uint8_t long_u[]  = {0x68U, 0x05U, 0x07U, 0U, 0U, 0U, 0U};

    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(short_i, sizeof(short_i)).status);
    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(long_s, sizeof(long_s)).status);
    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_LENGTH, iec104_frame_parse_apci(long_u, sizeof(long_u)).status);
}

/**
 * @brief Ayrilmis kontrol alanlari ve tanimsiz U kodlari reddedilir.
 * On kosul: Tum APDU boylari kendi bicimlerine uyuyor.
 * Yontem:   I ve S icin N(R) alt bitini, S ve U icin ayrilmis alanlari
 *           ve U icin birden fazla islev secen komut kodunu ver.
 * Beklenen: Her cerceve INVALID_CONTROL alir.
 * Kaynak:   IEC 104 referansi bolum 2.2.
 */
void test_parse_rejects_invalid_control_fields(void)
{
    const uint8_t invalid_i[] = {0x68U, 0x0AU, 0U, 0U, 1U, 0U, 0x65U, 0x01U, 0x06U, 0U, 0x0CU, 0U};
    const uint8_t invalid_frames[][6] = {
        {0x68U, 0x04U, 0x01U, 0U, 1U, 0U},
        {0x68U, 0x04U, 0x05U, 0U, 0U, 0U},
        {0x68U, 0x04U, 0x01U, 1U, 0U, 0U},
        {0x68U, 0x04U, 0x07U, 0U, 0U, 1U},
        {0x68U, 0x04U, 0x47U, 0U, 0U, 0U}
    };

    TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_CONTROL, iec104_frame_parse_apci(invalid_i, sizeof(invalid_i)).status);
    for (size_t i = 0U; i < sizeof(invalid_frames) / sizeof(invalid_frames[0]); i++)
    {
        iec104_apci_result_t result = iec104_frame_parse_apci(invalid_frames[i], sizeof(invalid_frames[i]));
        TEST_ASSERT_EQUAL(IEC104_APCI_INVALID_CONTROL, result.status);
    }
}

/**
 * @brief Referans cercevesinin ASDU basligi ve govde konumu cozulur.
 * On kosul: I cercevesinden APCI ayrilmis.
 * Yontem:   Referanstaki sayac sorgusu ASDU'sunu coz.
 * Beklenen: Type ID=101, COT=10, CA=12, bir nesne ve dort bayt govde.
 * Kaynak:   IEC 104 referansi bolum 13, ornek 1.
 */
void test_parse_reference_asdu_header(void)
{
    const uint8_t asdu[]    = {0x65U, 1U, 0x0AU, 0U, 0x0CU, 0U, 0U, 0U, 0U, 5U};
    const uint8_t payload[] = {0U, 0U, 0U, 5U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_EQUAL_UINT8(101U, header.type_id);
    TEST_ASSERT_EQUAL_UINT8(1U, header.object_count);
    TEST_ASSERT_FALSE(header.is_sequence);
    TEST_ASSERT_EQUAL_UINT8(10U, header.cause);
    TEST_ASSERT_FALSE(header.is_test);
    TEST_ASSERT_FALSE(header.is_negative);
    TEST_ASSERT_EQUAL_UINT8(0U, header.originator_address);
    TEST_ASSERT_EQUAL_UINT16(12U, header.common_address);
    TEST_ASSERT_EQUAL_PTR(&asdu[6], header.payload);
    TEST_ASSERT_EQUAL_UINT(sizeof(payload), header.payload_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, header.payload, sizeof(payload));
}

/**
 * @brief VSQ ve COT bayraklari kendi alanlarindan ayrilir.
 * On kosul: Baslikta SQ, T ve P/N isaretli, CA iki bayta yayilmis.
 * Yontem:   Olcum ASDU'sunun basligini coz.
 * Beklenen: SQ=1, sayi=2, T=1, P/N=1, COT=3, OA=0x5A ve CA=0x1234.
 * Kaynak:   IEC 104 referansi bolum 5.1, alan yerlesimi.
 */
void test_parse_vsq_cot_flags_and_station_addresses(void)
{
    const uint8_t asdu[19] = {0x0DU, 0x82U, 0xC3U, 0x5AU, 0x34U, 0x12U, 0x10U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_EQUAL_UINT8(13U, header.type_id);
    TEST_ASSERT_EQUAL_UINT8(2U, header.object_count);
    TEST_ASSERT_TRUE(header.is_sequence);
    TEST_ASSERT_EQUAL_UINT8(3U, header.cause);
    TEST_ASSERT_TRUE(header.is_test);
    TEST_ASSERT_TRUE(header.is_negative);
    TEST_ASSERT_EQUAL_UINT8(0x5AU, header.originator_address);
    TEST_ASSERT_EQUAL_UINT16(0x1234U, header.common_address);
    TEST_ASSERT_EQUAL_UINT(13U, header.payload_len);
}

/**
 * @brief Protokol boy sinirlari disindaki girdi reddedilir.
 * On kosul: Cozumleyici tipten bagimsiz ASDU boyunu kontrol eder.
 * Yontem:   Eksik baslik, 250 baytlik ASDU ve NULL veri adresi ver.
 * Beklenen: Iki gecersiz boy icin INVALID_LENGTH, NULL icin INVALID_ARGUMENT.
 * Kaynak:   IEC 104 referansi bolum 2.1 ve 5.1.
 */
void test_parse_rejects_invalid_length_or_address(void)
{
    const uint8_t short_asdu[] = {0x65U, 1U, 0x0AU, 0U, 0x0CU};
    const uint8_t long_asdu[250] = {0x65U, 1U};

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_INVALID_LENGTH,
                      iec104_frame_parse_asdu_header(short_asdu, sizeof(short_asdu)).status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_INVALID_LENGTH,
                      iec104_frame_parse_asdu_header(long_asdu, sizeof(long_asdu)).status);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_INVALID_ARGUMENT,
                      iec104_frame_parse_asdu_header(NULL, sizeof(short_asdu)).status);
}

/**
 * @brief SQ set olsa bile sifir nesne sayisi reddedilir.
 * On kosul: ASDU basligi tam.
 * Yontem:   VSQ alanina 0x80 ver.
 * Beklenen: INVALID_COUNT, govde adresi yok.
 * Kaynak:   Mevcut iec104_asdu_parse() baslik kontrolu ve IEC 104 referansi bolum 5.
 */
void test_parse_rejects_zero_objects_with_sequence_bit_set(void)
{
    const uint8_t asdu[] = {0x65U, 0x80U, 0x0AU, 0U, 0x0CU, 0U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_INVALID_COUNT, header.status);
    TEST_ASSERT_NULL(header.payload);
    TEST_ASSERT_EQUAL_UINT(0U, header.payload_len);
}

/**
 * @brief Baslik cozumleyicisi izin verilen boy sinirlarinda calisir.
 * On kosul: Iki girdide de nesne sayisi gecerli.
 * Yontem:   Yalniz alti baytlik baslik ve 249 baytlik ASDU ver.
 * Beklenen: Iki baslik da cozulur. Govde uzunluklari 0 ve 243 bayttir.
 * Kaynak:   IEC 104 referansi bolum 2.1 ve 5.1.
 */
void test_parse_accepts_minimum_and_maximum_header_extents(void)
{
    const uint8_t header_only[] = {0x65U, 1U, 0x0AU, 0U, 0x0CU, 0U};
    const uint8_t max_asdu[249] = {0x0DU, 0xB0U, 3U, 0U, 1U, 0U, 0x10U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(header_only, sizeof(header_only));

    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_EQUAL_UINT(0U, header.payload_len);

    header = iec104_frame_parse_asdu_header(max_asdu, sizeof(max_asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);
    TEST_ASSERT_EQUAL_UINT(243U, header.payload_len);
}

/*** end of file ***/
