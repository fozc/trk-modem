/*
 * test_iec104_asdu_timed_single_point.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * M_SP_TB_1 icin iki SQ bicimini, SIQ ve zaman durumlarini sinar.
 */

#include "unity.h"
#include "iec104_frame.h"
#include "iec104_asdu_single_point.h"

#include <string.h>

/**
 * @brief SQ=0 ile ayri adresler ve her noktaya ait zaman etiketi okunur.
 * On kosul: ASDU iki nesne tasir.
 * Yontem:   Farkli IOA ve zamanlar ver. Ilk SIQ'da IV, tarih olarak 29 Subat 2024 kullan.
 * Beklenen: Her noktanin IOA'si ve zamani ayri okunur. SIQ IV, zaman durumunu etkilemez.
 * Kaynak:   IEC 104 referansi bolum 8 ve 9.2.
 */
void test_parse_timed_sq0_reads_distinct_ioas_and_times(void)
{
    const uint8_t asdu[] = {
        30U, 2U, 3U, 0U, 1U, 0U,
        0x34U, 0x12U, 1U, 0x81U, 0xE8U, 3U, 34U, 0x8CU, 0x9DU, 2U, 24U,
        120U, 0U, 0U, 0x20U, 42U, 0U, 5U, 6U, 31U, 12U, 25U
    };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_timed_single_point_t points[2] = {0};

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_timed_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_HEX32(0x011234U, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0x80U, points[0].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, points[0].timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(1000U, points[0].timestamp.milliseconds);
    TEST_ASSERT_EQUAL_UINT8(34U, points[0].timestamp.minute);
    TEST_ASSERT_EQUAL_UINT8(12U, points[0].timestamp.hour);
    TEST_ASSERT_EQUAL_UINT8(29U, points[0].timestamp.day);
    TEST_ASSERT_EQUAL_UINT8(4U, points[0].timestamp.day_of_week);
    TEST_ASSERT_EQUAL_UINT8(2U, points[0].timestamp.month);
    TEST_ASSERT_EQUAL_UINT8(24U, points[0].timestamp.year);
    TEST_ASSERT_TRUE(points[0].timestamp.summer_time);
    TEST_ASSERT_EQUAL_UINT32(120U, points[1].ioa);
    TEST_ASSERT_FALSE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x20U, points[1].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, points[1].timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(42U, points[1].timestamp.milliseconds);
    TEST_ASSERT_EQUAL_UINT8(0U, points[1].timestamp.day_of_week);
    TEST_ASSERT_FALSE(points[1].timestamp.summer_time);
}

/**
 * @brief SQ=1 ile yalniz IOA ortak. Kaynak zamaninin IV biti noktayi dusurmez.
 * On kosul: Ilk IOA, 24 bit sinirindan bir eksik.
 * Yontem:   Ilk SIQ gecerli, ilk zaman IV=1 ve diger alanlari sifir. Ikinci zaman gecerli.
 * Beklenen: Iki nokta da doner. Ilk zaman SOURCE_INVALID, ikinci adres 0xFFFFFF.
 * Kaynak:   Urundeki IV=1 zaman temsili ve IEC 104 referansi bolum 9.2.
 */
void test_parse_timed_sq1_keeps_point_with_invalid_source_time(void)
{
    const uint8_t asdu[] = {
        30U, 0x82U, 3U, 0U, 1U, 0U, 0xFEU, 0xFFU, 0xFFU,
        1U, 0U, 0U, 0x80U, 0U, 0U, 0U, 0U,
        0x50U, 0x5FU, 0xEAU, 59U, 23U, 31U, 12U, 99U
    };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_timed_single_point_t points[2] = {0};

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_timed_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFEU, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0U, points[0].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, points[0].timestamp.status);
    TEST_ASSERT_EQUAL_UINT8(0U, points[0].timestamp.month);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFU, points[1].ioa);
    TEST_ASSERT_FALSE(points[1].value);
    TEST_ASSERT_EQUAL_HEX8(0x50U, points[1].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, points[1].timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(59999U, points[1].timestamp.milliseconds);
}

/**
 * @brief Hatali takvim veya zaman araligi yalniz ilgili noktada isaretlenir.
 * On kosul: Govde boyu dogru, uc zamanin da IV biti sifir.
 * Yontem:   29 Subat 2025, 60000 ms ve gecerli bir zaman etiketi ver.
 * Beklenen: Ilk iki zaman INVALID_FIELDS, ucuncu zaman VALID. Uc nokta da doner.
 * Kaynak:   CP56Time2a alan araliklari ve mevcut takvim dogrulamasi.
 */
void test_parse_timed_bad_clock_fields_keep_all_points(void)
{
    const uint8_t asdu[] = {
        30U, 0x83U, 3U, 0U, 1U, 0U, 100U, 0U, 0U,
        0x11U, 0U, 0U, 0U, 0U, 29U, 2U, 25U,
        0x20U, 0x60U, 0xEAU, 0U, 0U, 1U, 3U, 25U,
        0x41U, 42U, 0U, 5U, 6U, 1U, 3U, 25U
    };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_timed_single_point_t points[3] = {0};

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_timed_single_points(&header, points, 3U));
    TEST_ASSERT_EQUAL_UINT32(100U, points[0].ioa);
    TEST_ASSERT_TRUE(points[0].value);
    TEST_ASSERT_EQUAL_HEX8(0x10U, points[0].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_INVALID_FIELDS, points[0].timestamp.status);
    TEST_ASSERT_EQUAL_UINT8(29U, points[0].timestamp.day);
    TEST_ASSERT_EQUAL_UINT32(101U, points[1].ioa);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_INVALID_FIELDS, points[1].timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(60000U, points[1].timestamp.milliseconds);
    TEST_ASSERT_EQUAL_UINT32(102U, points[2].ioa);
    TEST_ASSERT_TRUE(points[2].value);
    TEST_ASSERT_EQUAL_HEX8(0x40U, points[2].quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, points[2].timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(42U, points[2].timestamp.milliseconds);
}

/**
 * @brief Zaman etiketindeki eksik veya fazla bayt govde hatasidir.
 * On kosul: Baslik tek zamanli nokta bildirir.
 * Yontem:   Ayni govdeyi bir bayt kisa ve bir bayt uzun ver.
 * Beklenen: INVALID_LENGTH, cikti kaydi korunur.
 * Kaynak:   IEC 104 referansi bolum 9.2 ve cikti dizisi sozlesmesi.
 */
void test_parse_timed_rejects_short_and_extra_payload(void)
{
    const uint8_t asdu[] = {30U, 1U, 3U, 0U, 1U, 0U, 100U, 0U, 0U, 1U, 0U, 0U, 0U, 0U, 1U, 1U, 25U, 0xFFU};
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu) - 2U);
    iec104_timed_single_point_t point = { .ioa = 7U, .timestamp = { .year = 9U } };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH,
                      iec104_asdu_parse_timed_single_points(&header, &point, 1U));
    header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH,
                      iec104_asdu_parse_timed_single_points(&header, &point, 1U));
    TEST_ASSERT_EQUAL_UINT32(7U, point.ioa);
    TEST_ASSERT_EQUAL_UINT8(9U, point.timestamp.year);
}

/**
 * @brief Kapasite ve IOA araligi ilk nesneden once denetlenir.
 * On kosul: SQ=1 govde boyu iki nesne icin dogru.
 * Yontem:   Once tek elemanlik kapasite ver, sonra 0xFFFFFF adresinden iki nokta iste.
 * Beklenen: Kapasite ve tasma hatalari ayri doner. Dizi korunur.
 * Kaynak:   Cikti dizisi sozlesmesi ve IOA'nin 24 bit tel alani.
 */
void test_parse_timed_checks_capacity_and_ioa_before_writing(void)
{
    uint8_t asdu[] = {
        30U, 0x82U, 3U, 0U, 1U, 0U, 0xFEU, 0xFFU, 0xFFU,
        1U, 0U, 0U, 0U, 0U, 1U, 1U, 25U,
        0U, 0U, 0U, 0U, 0U, 1U, 1U, 25U
    };
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(asdu, sizeof(asdu));
    iec104_timed_single_point_t points[2] = { { .ioa = 7U }, { .ioa = 8U } };

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_INSUFFICIENT_CAPACITY,
                      iec104_asdu_parse_timed_single_points(&header, points, 1U));
    asdu[6] = 0xFFU;
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_IOA_OVERFLOW,
                      iec104_asdu_parse_timed_single_points(&header, points, 2U));
    TEST_ASSERT_EQUAL_UINT32(7U, points[0].ioa);
    TEST_ASSERT_EQUAL_UINT32(8U, points[1].ioa);
}

/**
 * @brief Tam Tip 30 APDU'sundan zamanli nokta cozulur.
 * On kosul: Yok.
 * Yontem:   Golden vector APDU'sunu APCI ve ASDU basligindan gecir.
 * Beklenen: I bicimi; IOA, deger, kalite ve zaman ayni tampondan okunur.
 * Kaynak:   test_golden_type30_single_point_full_frame.
 */
void test_parse_timed_single_point_from_complete_apdu(void)
{
    const uint8_t frame[] = {
        0x68U, 0x15U, 0U, 0U, 0U, 0U, 0x1EU, 1U, 3U, 0x5AU,
        0x34U, 0x12U, 0x56U, 0x34U, 0x12U, 0xF1U, 0x98U, 0xB7U, 0x17U, 0x0CU, 0x6BU, 3U, 0x1AU
    };
    iec104_timed_single_point_t point = {0};

    iec104_apci_result_t apci = iec104_frame_parse_apci(frame, sizeof(frame));
    TEST_ASSERT_EQUAL(IEC104_APCI_OK, apci.status);
    TEST_ASSERT_EQUAL(IEC104_APCI_I, apci.format);
    iec104_asdu_header_result_t header = iec104_frame_parse_asdu_header(&frame[6], sizeof(frame) - 6U);
    TEST_ASSERT_EQUAL(IEC104_ASDU_HEADER_OK, header.status);

    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_timed_single_points(&header, &point, 1U));
    TEST_ASSERT_EQUAL_HEX32(0x123456U, point.ioa);
    TEST_ASSERT_TRUE(point.value);
    TEST_ASSERT_EQUAL_HEX8(0xF0U, point.quality);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, point.timestamp.status);
    TEST_ASSERT_EQUAL_UINT16(47000U, point.timestamp.milliseconds);
    TEST_ASSERT_EQUAL_UINT8(26U, point.timestamp.year);
}

/* Kodlayici testleri icin gecerli zaman: 1 Ocak 2026 Persembe 00:00:00.000. */
static iec104_timed_single_point_t make_timed_point(uint32_t ioa)
{
    iec104_timed_single_point_t point = {
        .ioa       = ioa,
        .value     = true,
        .timestamp = { .status = IEC104_CP56TIME2A_VALID, .day = 1U, .day_of_week = 4U, .month = 1U, .year = 26U }
    };

    return point;
}

/**
 * @brief SQ=0 kodlamasi, cozucunun kullandigi tel ornegini bayt bayt uretir.
 * On kosul: Iki nokta; ilkinde IV kalitesi, SU ve 29 Subat 2024.
 * Yontem:   Cozucu testindeki ASDU'nun alanlariyla kodla.
 * Beklenen: Cikti, test_parse_timed_sq0_reads_distinct_ioas_and_times ornegiyle ayni.
 * Kaynak:   IEC 60870-5-101 CP56Time2a duzeni; iec104_asdu_parse_timed_single_points().
 */
void test_build_timed_sq0_matches_parser_vector(void)
{
    const uint8_t expected[] = {
        30U, 2U, 3U, 0U, 1U, 0U,
        0x34U, 0x12U, 1U, 0x81U, 0xE8U, 3U, 34U, 0x8CU, 0x9DU, 2U, 24U,
        120U, 0U, 0U, 0x20U, 42U, 0U, 5U, 6U, 31U, 12U, 25U
    };
    const iec104_timed_single_point_t points[] = {
        { 0x011234U, true, 0x80U, { IEC104_CP56TIME2A_VALID, 1000U, 34U, 12U, 29U, 4U, 2U, 24U, true } },
        { 120U, false, 0x20U, { IEC104_CP56TIME2A_VALID, 42U, 5U, 6U, 31U, 0U, 12U, 25U, false } }
    };
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                           iec104_asdu_build_timed_single_points(&header, points, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief Gecersiz kaynak saati sabit etiketle yazilir ve cozucu durumu korur.
 * On kosul: SQ=1; ilk noktanin zamani SOURCE_INVALID, alanlari sifirdan farkli ve SU acik.
 * Yontem:   Kodla, sonra cozucuden gecir.
 * Beklenen: Ilk etiket 00 00 80 00 00 00 00; cozulen durum SOURCE_INVALID ve alanlar sifir; ikinci nokta ayni.
 * Kaynak:   Eski cp56time2a.c make_invalid_timestamp(): alanlar sifir, IV=1.
 */
void test_build_timed_source_invalid_writes_fixed_tag(void)
{
    const uint8_t invalid_tag[] = {0U, 0U, 0x80U, 0U, 0U, 0U, 0U};
    iec104_timed_single_point_t points[2] = {make_timed_point(500U), make_timed_point(501U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                           .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};
    iec104_timed_single_point_t decoded[2] = {0};

    points[0].timestamp.status      = IEC104_CP56TIME2A_SOURCE_INVALID;
    points[0].timestamp.minute      = 59U;
    points[0].timestamp.summer_time = true;

    size_t asdu_len = iec104_asdu_build_timed_single_points(&header, points, 2U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + (2U * 8U), asdu_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_tag, &asdu[IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + 1U], sizeof(invalid_tag));
    iec104_asdu_header_result_t parsed = iec104_frame_parse_asdu_header(asdu, asdu_len);
    TEST_ASSERT_EQUAL(IEC104_ASDU_SINGLE_POINT_OK, iec104_asdu_parse_timed_single_points(&parsed, decoded, 2U));
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, decoded[0].timestamp.status);
    TEST_ASSERT_EQUAL_UINT8(0U, decoded[0].timestamp.minute);
    TEST_ASSERT_FALSE(decoded[0].timestamp.summer_time);
    TEST_ASSERT_EQUAL_UINT32(501U, decoded[1].ioa);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, decoded[1].timestamp.status);
    TEST_ASSERT_EQUAL_UINT8(1U, decoded[1].timestamp.day);
    TEST_ASSERT_EQUAL_UINT8(4U, decoded[1].timestamp.day_of_week);
    TEST_ASSERT_EQUAL_UINT8(1U, decoded[1].timestamp.month);
    TEST_ASSERT_EQUAL_UINT8(26U, decoded[1].timestamp.year);
}

/**
 * @brief Son noktadaki zaman hatasi, ilk noktalar gecerli olsa da tampona yazmadan reddedilir.
 * On kosul: Hedef tampon 0xAA ile dolu; ilk iki nokta gecerli.
 * Yontem:   Son noktaya 29 Subat 2027, sonra INVALID_FIELDS durumu, sonra haftanin gunu 8 ver.
 * Beklenen: Her durumda 0 doner, tampon degismez.
 * Kaynak:   iec104_asdu_build_timed_single_points() sozlesmesi; artik yil kurali.
 */
void test_build_timed_rejects_bad_last_time_without_writing(void)
{
    iec104_timed_single_point_t points[3] = {make_timed_point(1U), make_timed_point(2U), make_timed_point(3U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    memset(asdu, 0xAA, sizeof(asdu));
    memset(untouched, 0xAA, sizeof(untouched));

    points[2].timestamp.day   = 29U;
    points[2].timestamp.month = 2U;
    points[2].timestamp.year  = 27U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_single_points(&header, points, 3U, asdu, sizeof(asdu)));

    points[2] = make_timed_point(3U);
    points[2].timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_single_points(&header, points, 3U, asdu, sizeof(asdu)));

    points[2] = make_timed_point(3U);
    points[2].timestamp.day_of_week = 8U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_single_points(&header, points, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU sinirlari: SQ=0 ile 22, SQ=1 ile 30 zamanli nokta.
 * On kosul: Ardisik IOA'li ve gecerli zamanli nokta dizisi.
 * Yontem:   22/23 (SQ=0) ve 30/31 (SQ=1) noktayi kodla.
 * Beklenen: 22 nokta 248, 30 nokta 249 bayt; fazlasi 0 dondurur.
 * Kaynak:   249 baytlik ASDU siniri.
 */
void test_build_timed_object_count_limits(void)
{
    static iec104_timed_single_point_t points[31];
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_INTERROGATED_STATION, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < 31U; i++) {
        points[i] = make_timed_point(2000U + (uint32_t)i);
    }

    TEST_ASSERT_EQUAL_UINT(248U, iec104_asdu_build_timed_single_points(&header, points, 22U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_single_points(&header, points, 23U, asdu, sizeof(asdu)));

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(249U, iec104_asdu_build_timed_single_points(&header, points, 30U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_single_points(&header, points, 31U, asdu, sizeof(asdu)));
}

/*** end of file ***/
