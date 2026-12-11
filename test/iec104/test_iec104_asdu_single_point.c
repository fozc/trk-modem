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

#include <string.h>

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

/* Kodlayici testleri icin baslik alanlari: COT=3, OA=2, CA=0x0102. */
static iec104_asdu_header_result_t make_build_header(bool is_sequence, uint8_t cause)
{
    iec104_asdu_header_result_t header = {
        .cause = cause, .is_sequence = is_sequence, .originator_address = 2U, .common_address = 0x0102U
    };

    return header;
}

/**
 * @brief SQ=0 ile her noktanin IOA'si ve SIQ'su yazilir.
 * On kosul: Iki nokta; ilkinde IV kalitesi.
 * Yontem:   COT=3 ile M_SP_NA_1 kodla.
 * Beklenen: 14 bayt; baslik, iki IOA ve SIQ baytlari beklenen degerlerde.
 * Kaynak:   IEC 60870-5-101 M_SP_NA_1 nesne duzeni; eski iec104.c DIN gonderimi.
 */
void test_build_sq0_writes_each_ioa_and_siq(void)
{
    const iec104_single_point_t points[] = {{0x011234U, true, 0x80U}, {120U, false, 0x20U}};
    const uint8_t expected[] = {1U, 2U, 3U, 2U, 0x02U, 0x01U, 0x34U, 0x12U, 0x01U, 0x81U, 120U, 0U, 0U, 0x20U};
    iec104_asdu_header_result_t header = make_build_header(false, IEC104_FRAME_COT_SPONTANEOUS);
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), iec104_asdu_build_single_points(&header, points, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief SQ=1 ile ilk IOA bir kez yazilir ve cozucu ayni noktalari geri verir.
 * On kosul: IOA 100, 101 ve 102 ardisik.
 * Yontem:   COT=20 ile kodla, sonra baslik ve nokta cozuculerinden gecir.
 * Beklenen: VSQ 0x83; yalniz ilk IOA yazilir; cozulen noktalar giristekiyle ayni.
 * Kaynak:   lib60870 SQ'ya gore IOA yazimi; iec104_asdu_parse_single_points().
 */
void test_build_sq1_writes_first_ioa_once_and_round_trips(void)
{
    const iec104_single_point_t points[] = {{100U, true, 0U}, {101U, false, 0x10U}, {102U, true, 0x40U}};
    const uint8_t expected[] = {1U, 0x83U, 20U, 2U, 0x02U, 0x01U, 100U, 0U, 0U, 0x01U, 0x10U, 0x41U};
    iec104_asdu_header_result_t header = make_build_header(true, IEC104_FRAME_COT_INTERROGATED_STATION);
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};
    iec104_single_point_t decoded[3] = {0};

    size_t asdu_len = iec104_asdu_build_single_points(&header, points, 3U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), asdu_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
    iec104_asdu_header_result_t parsed = iec104_frame_parse_asdu_header(asdu, asdu_len);
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_single_points(&parsed, decoded, 3U));
    for (size_t i = 0U; i < 3U; i++)
    {
        TEST_ASSERT_EQUAL_UINT32(points[i].ioa, decoded[i].ioa);
        TEST_ASSERT_EQUAL(points[i].value, decoded[i].value);
        TEST_ASSERT_EQUAL_HEX8(points[i].quality, decoded[i].quality);
    }
}

/**
 * @brief Gecersiz nokta veya arguman tampona yazmadan reddedilir.
 * On kosul: Hedef tampon 0xAA ile dolu.
 * Yontem:   SQ=1'de yalniz son IOA ardisik degil; IOA 24 bit disinda; kalitenin alt biti dolu; sayi 0 ve 128;
 *           NULL argumanlar.
 * Beklenen: Her durumda 0 doner, tampon degismez.
 * Kaynak:   iec104_asdu_build_single_points() sozlesmesi: butun noktalar yazmadan once dogrulanir.
 */
void test_build_rejects_invalid_points_without_writing(void)
{
    iec104_single_point_t points[3] = {{100U, true, 0U}, {101U, true, 0U}, {103U, true, 0U}};
    iec104_asdu_header_result_t header = make_build_header(true, IEC104_FRAME_COT_SPONTANEOUS);
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    memset(asdu, 0xAA, sizeof(asdu));
    memset(untouched, 0xAA, sizeof(untouched));

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 3U, asdu, sizeof(asdu)));
    header.is_sequence = false;
    points[2].ioa      = 0x1000000U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 3U, asdu, sizeof(asdu)));
    points[2].ioa     = 103U;
    points[2].quality = 0x01U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 3U, asdu, sizeof(asdu)));
    points[2].quality = 0U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 0U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 128U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(NULL, points, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, NULL, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 3U, NULL, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU sinirlari: SQ=0 ile 60, SQ=1 ile 127 nokta.
 * On kosul: Ardisik IOA'li nokta dizisi.
 * Yontem:   60/61 (SQ=0) ve 127/128 (SQ=1) noktayi kodla; 60 noktayi bir bayt kisa tampona dene.
 * Beklenen: 60 nokta 246, 127 nokta 136 bayt; fazlasi ve kisa tampon 0 dondurur.
 * Kaynak:   249 baytlik ASDU siniri ve 7 bitlik VSQ nesne sayisi.
 */
void test_build_object_count_limits(void)
{
    static iec104_single_point_t points[128];
    iec104_asdu_header_result_t header = make_build_header(false, IEC104_FRAME_COT_INTERROGATED_STATION);
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < 128U; i++) {
        points[i] = (iec104_single_point_t){ .ioa = 1000U + (uint32_t)i, .value = (i % 2U) == 0U };
    }

    TEST_ASSERT_EQUAL_UINT(246U, iec104_asdu_build_single_points(&header, points, 60U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 61U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 60U, asdu, 245U));

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(136U, iec104_asdu_build_single_points(&header, points, 127U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_single_points(&header, points, 128U, asdu, sizeof(asdu)));
}

/*** end of file ***/
