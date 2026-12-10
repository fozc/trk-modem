/*
 * test_iec104_asdu_single_point.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * M_SP_NA_1 icin iki SQ bicimini, sinirlari ve cikti dizisini sinar.
 */

#include "unity.h"
#include "iec104_frame.h"
#include "iec104_asdu_single_point.h"

/**
 * @brief SQ=0 ile her IOA telden okunur.
 * On kosul: ASDU iki SIQ ve ayri adresler tasir.
 * Yontem:   0x011234 ve 0x000078 adresleriyle SIQ=0x31 ve SIQ=0x80 ver.
 * Beklenen: Adresler tel sirasinda, deger ve kalite ayri alanlarda doner.
 * Kaynak:   IEC 104 referansi bolum 5 ve 9.1.
 */
void test_parse_sq0_reads_each_ioa_and_siq(void)
{
    const uint8_t asdu[] = {1U, 2U, 3U, 0U, 1U, 0U, 0x34U, 0x12U, 1U, 0x31U, 0x78U, 0U, 0U, 0x80U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t points[3] = { [2] = { .ioa = 7U, .value = true, .quality = 0x40U } };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_single_points(&header, points, 3U));
    TEST_ASSERT_EQUAL_HEX32(0x011234U, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0x30U, points[0].quality);
    TEST_ASSERT_EQUAL_UINT32(120U, points[1].ioa);
    TEST_ASSERT_FALSE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, points[1].quality);
    TEST_ASSERT_EQUAL_UINT32(7U, points[2].ioa);
    TEST_ASSERT_TRUE(points[2].value);
    TEST_ASSERT_EQUAL_HEX8(0x40U, points[2].quality);
}

/**
 * @brief SQ=1 ile son IOA 24 bit sinirina ulasabilir.
 * On kosul: Tek adresi iki SIQ izler.
 * Yontem:   Mevcut stack gonderim testindeki ASDU baytlarini ver.
 * Beklenen: 0xFFFFFE ve 0xFFFFFF adresleri, SIQ'dan ayristirilan deger ve kalite.
 * Kaynak:   test_stack_asdu_sequence_omits_later_ioas_full_frame.
 */
void test_parse_sq1_accepts_last_ioa_at_limit(void)
{
    const uint8_t asdu[] = {1U, 0x82U, 3U, 0x5AU, 0x34U, 0x12U, 0xFEU, 0xFFU, 0xFFU, 1U, 0x80U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t points[2] = {0};

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFEU, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0U, points[0].quality);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFU, points[1].ioa);
    TEST_ASSERT_FALSE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, points[1].quality);
}

/**
 * @brief SQ=1 adres tasmasi ilk nesneyi yazmadan reddedilir.
 * On kosul: Dizi iki nesne icin yeterli ve onceden dolu.
 * Yontem:   0xFFFFFF baslangic adresiyle iki SIQ ver.
 * Beklenen: IOA_OVERFLOW, iki cikti kaydi da korunur.
 * Kaynak:   iec104_asdu_objects_valid ve IOA'nin 24 bit tel alani.
 */
void test_parse_sq1_overflow_preserves_output(void)
{
    const uint8_t asdu[] = {1U, 0x82U, 3U, 0U, 1U, 0U, 0xFFU, 0xFFU, 0xFFU, 1U, 0U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t points[2] = { { .ioa = 4U, .value = false, .quality = 0x20U },
                                       { .ioa = 5U, .value = true,  .quality = 0x40U } };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_IOA_OVERFLOW,
                      iec104_asdu_parse_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_UINT32(4U, points[0].ioa);
    TEST_ASSERT_FALSE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0x20U, points[0].quality);
    TEST_ASSERT_EQUAL_UINT32(5U, points[1].ioa);
    TEST_ASSERT_TRUE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x40U, points[1].quality);
}

/**
 * @brief Her iki SQ biciminde govde boyu tam eslesmelidir.
 * On kosul: Baslik iki nesne bildirir.
 * Yontem:   Bir bayti eksik ve bir bayti fazla govdeler ver.
 * Beklenen: Dort girdi de INVALID_LENGTH dondurur ve dizi korunur.
 * Kaynak:   IEC 104 referansindaki iki SQ govde bicimi.
 */
void test_parse_rejects_short_and_extra_payloads(void)
{
    const uint8_t sq0[] = {1U, 2U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U, 120U, 0U, 0U, 0x80U, 0xFFU};
    const uint8_t sq1[] = {1U, 0x82U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U, 0x80U, 0xFFU};
    iec104_single_point_t points[2] = { { .ioa = 7U }, { .ioa = 8U } };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(sq0, sizeof(sq0) - 2U);

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH, iec104_asdu_parse_single_points(&header, points, 2U));
    header = iec104_frame_parse_asdu_header(sq0, sizeof(sq0));
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH, iec104_asdu_parse_single_points(&header, points, 2U));
    header = iec104_frame_parse_asdu_header(sq1, sizeof(sq1) - 2U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH, iec104_asdu_parse_single_points(&header, points, 2U));
    header = iec104_frame_parse_asdu_header(sq1, sizeof(sq1));
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH, iec104_asdu_parse_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_UINT32(7U, points[0].ioa);
    TEST_ASSERT_EQUAL_UINT32(8U, points[1].ioa);
}

/**
 * @brief Kucuk bir cikti dizisine kismi cozumleme yapilmaz.
 * On kosul: Iki nesneli govde gecerli.
 * Yontem:   Tek elemanlik hedef dizi ver.
 * Beklenen: INSUFFICIENT_CAPACITY, hedef eleman degismez.
 * Kaynak:   Cikti dizisi sozlesmesi.
 */
void test_parse_insufficient_capacity_preserves_output(void)
{
    const uint8_t asdu[] = {1U, 0x82U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U, 0x80U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t point = { .ioa = 7U, .value = false, .quality = 0x20U };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INSUFFICIENT_CAPACITY,
                      iec104_asdu_parse_single_points(&header, &point, 1U));
    TEST_ASSERT_EQUAL_UINT32(7U, point.ioa);
    TEST_ASSERT_FALSE(point.value);
    TEST_ASSERT_EQUAL_HEX8(0x20U, point.quality);
}

/**
 * @brief Bu cozumleyici yalniz gecerli M_SP_NA_1 basligini kabul eder.
 * On kosul: Cikti alani bir nesne alabilir.
 * Yontem:   Baska tip, cozumleme hatali baslik, NULL baslik ve NULL cikti ver.
 * Beklenen: Tip hatasi ve gecersiz arguman ayri durumlarla doner.
 * Kaynak:   ASDU basligi ve tek nokta cozumleyicisi sozlesmeleri.
 */
void test_parse_checks_type_and_arguments(void)
{
    uint8_t asdu[] = {3U, 1U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t point = { .ioa = 7U };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_UNSUPPORTED_TYPE, iec104_asdu_parse_single_points(&header, &point, 1U));
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT, iec104_asdu_parse_single_points(NULL, &point, 1U));
    asdu[0] = 1U;
    header  = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT, iec104_asdu_parse_single_points(&header, NULL, 1U));
    header = iec104_frame_parse_asdu_header(asdu, 5U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT, iec104_asdu_parse_single_points(&header, &point, 1U));
    TEST_ASSERT_EQUAL_UINT32(7U, point.ioa);
}

/**
 * @brief SQ=1 ile VSQ sayacinin ust sinirina kadar cozumleme yapilir.
 * On kosul: VSQ=0xFF, tek IOA'yi 127 SIQ izler.
 * Yontem:   127 elemanlik diziye IOA=256 ile baslayan ASDU'yu ver.
 * Beklenen: Ilk adres 256, son adres 382. Son SIQ dogru konumdan alinir.
 * Kaynak:   VSQ'nun yedi bitlik nesne sayisi ve SQ=1 tel sirasi.
 */
void test_parse_sq1_maximum_object_count(void)
{
    const uint8_t asdu[136] = {1U, 0xFFU, 3U, 0U, 1U, 0U, 0U, 1U, 0U, [135] = 0x11U};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_single_point_t points[127] = {0};

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_single_points(&header, points, 127U));
    TEST_ASSERT_EQUAL_UINT32(256U, points[0].ioa);
    TEST_ASSERT_FALSE(points[0].value);
    TEST_ASSERT_EQUAL_UINT32(382U, points[126].ioa);
    TEST_ASSERT_TRUE(points[126].value);
    TEST_ASSERT_EQUAL_HEX8(0x10U, points[126].quality);
}

/**
 * @brief Tam APDU'dan cok nesneli M_SP_NA_1 cozulur.
 * On kosul: Yok.
 * Yontem:   Iki M_SP_NA_1 nesnesi tasiyan SQ=1 APDU'sunu APCI ve ASDU basligindan gecir.
 * Beklenen: I bicimi, iki ardisik IOA ve SIQ alanlari ayristirilir.
 * Kaynak:   ASDU basligi ve tek nokta cozumleyicisi sozlesmeleri.
 */
void test_parse_single_points_from_complete_apdu(void)
{
    const uint8_t frame[] = {0x68U, 15U, 0U, 0U, 0U, 0U, 1U, 0x82U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U, 0x80U};
    iec104_single_point_t points[2] = {0};

    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_APCI_I, apci.format);
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(&frame[6], sizeof(frame) - 6U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_UINT32(100U, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_UINT32(101U, points[1].ioa);
    TEST_ASSERT_FALSE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, points[1].quality);
}

/*** end of file ***/
