/*
 * test_iec104_asdu_builder.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Veri ASDU'su kodlayicilarini (M_SP_NA_1, M_SP_TB_1, M_ME_TF_1) sinar: iki SQ bicimi, sinirlar ve reddedilen
 * girdide hedef tamponun korunmasi.
 */

#include "unity.h"
#include "iec104_frame.h"
#include "iec104_asdu_builder.h"

#include <stdint.h>
#include <string.h>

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
void test_m_sp_na_1_sq0_writes_each_ioa_and_siq(void)
{
    const iec104_m_sp_na_1_t points[] = {{0x011234U, true, 0x80U}, {120U, false, 0x20U}};
    const uint8_t expected[] = {1U, 2U, 3U, 2U, 0x02U, 0x01U, 0x34U, 0x12U, 0x01U, 0x81U, 120U, 0U, 0U, 0x20U};
    iec104_asdu_header_result_t header = make_build_header(false, IEC104_FRAME_COT_SPONTANEOUS);
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), iec104_asdu_build_m_sp_na_1(&header, points, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief SQ=1 ile ilk IOA bir kez yazilir.
 * On kosul: IOA 100, 101 ve 102 ardisik.
 * Yontem:   COT=20 ile kodla.
 * Beklenen: VSQ 0x83; yalniz ilk IOA yazilir, ardindan uc SIQ gelir.
 * Kaynak:   lib60870 SQ'ya gore IOA yazimi.
 */
void test_m_sp_na_1_sq1_writes_first_ioa_once(void)
{
    const iec104_m_sp_na_1_t points[] = {{100U, true, 0U}, {101U, false, 0x10U}, {102U, true, 0x40U}};
    const uint8_t expected[] = {1U, 0x83U, 20U, 2U, 0x02U, 0x01U, 100U, 0U, 0U, 0x01U, 0x10U, 0x41U};
    iec104_asdu_header_result_t header = make_build_header(true, IEC104_FRAME_COT_INTERROGATED_STATION);
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    size_t asdu_len = iec104_asdu_build_m_sp_na_1(&header, points, 3U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), asdu_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));

}

/**
 * @brief Gecersiz nokta veya arguman tampona yazmadan reddedilir.
 * On kosul: Hedef tampon 0xAA ile dolu.
 * Yontem:   SQ=1'de yalniz son IOA ardisik degil; IOA 24 bit disinda; kalitenin alt biti dolu; sayi 0 ve 128;
 *           NULL argumanlar.
 * Beklenen: Her durumda 0 doner, tampon degismez.
 * Kaynak:   iec104_asdu_build_m_sp_na_1() sozlesmesi: butun noktalar yazmadan once dogrulanir.
 */
void test_m_sp_na_1_rejects_invalid_points_without_writing(void)
{
    iec104_m_sp_na_1_t points[3] = {{100U, true, 0U}, {101U, true, 0U}, {103U, true, 0U}};
    iec104_asdu_header_result_t header = make_build_header(true, IEC104_FRAME_COT_SPONTANEOUS);
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    memset(asdu, 0xAA, sizeof(asdu));
    memset(untouched, 0xAA, sizeof(untouched));

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 3U, asdu, sizeof(asdu)));
    header.is_sequence = false;
    points[2].ioa      = 0x1000000U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 3U, asdu, sizeof(asdu)));
    points[2].ioa     = 103U;
    points[2].quality = 0x01U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 3U, asdu, sizeof(asdu)));
    points[2].quality = 0U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 0U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 128U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(NULL, points, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, NULL, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 3U, NULL, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU sinirlari: SQ=0 ile 60, SQ=1 ile 127 nokta.
 * On kosul: Ardisik IOA'li nokta dizisi.
 * Yontem:   60/61 (SQ=0) ve 127/128 (SQ=1) noktayi kodla; 60 noktayi bir bayt kisa tampona dene.
 * Beklenen: 60 nokta 246, 127 nokta 136 bayt; fazlasi ve kisa tampon 0 dondurur.
 * Kaynak:   249 baytlik ASDU siniri ve 7 bitlik VSQ nesne sayisi.
 */
void test_m_sp_na_1_object_count_limits(void)
{
    static iec104_m_sp_na_1_t points[128];
    iec104_asdu_header_result_t header = make_build_header(false, IEC104_FRAME_COT_INTERROGATED_STATION);
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < 128U; i++) {
        points[i] = (iec104_m_sp_na_1_t){ .ioa = 1000U + (uint32_t)i, .value = (i % 2U) == 0U };
    }

    TEST_ASSERT_EQUAL_UINT(246U, iec104_asdu_build_m_sp_na_1(&header, points, 60U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 61U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 60U, asdu, 245U));

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(136U, iec104_asdu_build_m_sp_na_1(&header, points, 127U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_na_1(&header, points, 128U, asdu, sizeof(asdu)));
}

/* Kodlayici testleri icin gecerli zaman: 1 Ocak 2026 Persembe 00:00:00.000. */
static iec104_m_sp_tb_1_t make_timed_point(uint32_t ioa)
{
    iec104_m_sp_tb_1_t point = {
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
 * Beklenen: Cikti, beklenen bayt dizisiyle ayni.
 * Kaynak:   IEC 60870-5-101 CP56Time2a duzeni.
 */
void test_m_sp_tb_1_sq0_writes_each_ioa_siq_and_time(void)
{
    const uint8_t expected[] = {
        30U, 2U, 3U, 0U, 1U, 0U,
        0x34U, 0x12U, 1U, 0x81U, 0xE8U, 3U, 34U, 0x8CU, 0x9DU, 2U, 24U,
        120U, 0U, 0U, 0x20U, 42U, 0U, 5U, 6U, 31U, 12U, 25U
    };
    const iec104_m_sp_tb_1_t points[] = {
        { 0x011234U, true, 0x80U, { IEC104_CP56TIME2A_VALID, 1000U, 34U, 12U, 29U, 4U, 2U, 24U, true } },
        { 120U, false, 0x20U, { IEC104_CP56TIME2A_VALID, 42U, 5U, 6U, 31U, 0U, 12U, 25U, false } }
    };
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                           iec104_asdu_build_m_sp_tb_1(&header, points, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief Gecersiz kaynak saati sabit etiketle yazilir; gecerli noktanin etiketi etkilenmez.
 * On kosul: SQ=1; ilk noktanin zamani SOURCE_INVALID, alanlari sifirdan farkli ve SU acik.
 * Yontem:   Kodla, sonra iki zaman etiketini iec104_frame_parse_cp56time2a() ile oku.
 * Beklenen: Ilk etiket 00 00 80 00 00 00 00; cozulen durum SOURCE_INVALID ve alanlar sifir; ikinci nokta ayni.
 * Kaynak:   Eski cp56time2a.c make_invalid_timestamp(): alanlar sifir, IV=1.
 */
void test_m_sp_tb_1_source_invalid_writes_fixed_tag(void)
{
    const uint8_t invalid_tag[] = {0U, 0U, 0x80U, 0U, 0U, 0U, 0U};
    iec104_m_sp_tb_1_t points[2] = {make_timed_point(500U), make_timed_point(501U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                           .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    points[0].timestamp.status      = IEC104_CP56TIME2A_SOURCE_INVALID;
    points[0].timestamp.minute      = 59U;
    points[0].timestamp.summer_time = true;

    size_t asdu_len = iec104_asdu_build_m_sp_tb_1(&header, points, 2U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + (2U * 8U), asdu_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_tag, &asdu[IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + 1U], sizeof(invalid_tag));
    /* SQ=1: ortak IOA'dan sonra her nokta SIQ[1] + CP56Time2a[7] tasir. */
    const size_t first_tag  = IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + 1U;
    const size_t second_tag = first_tag + IEC104_CP56TIME2A_LEN + 1U;

    iec104_cp56time2a_t decoded = iec104_frame_parse_cp56time2a(&asdu[first_tag]);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, decoded.status);
    TEST_ASSERT_EQUAL_UINT8(0U, decoded.minute);
    TEST_ASSERT_FALSE(decoded.summer_time);

    decoded = iec104_frame_parse_cp56time2a(&asdu[second_tag]);
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_VALID, decoded.status);
    TEST_ASSERT_EQUAL_UINT8(1U, decoded.day);
    TEST_ASSERT_EQUAL_UINT8(4U, decoded.day_of_week);
    TEST_ASSERT_EQUAL_UINT8(1U, decoded.month);
    TEST_ASSERT_EQUAL_UINT8(26U, decoded.year);
}

/**
 * @brief Son noktadaki zaman hatasi, ilk noktalar gecerli olsa da tampona yazmadan reddedilir.
 * On kosul: Hedef tampon 0xAA ile dolu; ilk iki nokta gecerli.
 * Yontem:   Son noktaya 29 Subat 2027, sonra INVALID_FIELDS durumu, sonra haftanin gunu 8 ver.
 * Beklenen: Her durumda 0 doner, tampon degismez.
 * Kaynak:   iec104_asdu_build_m_sp_tb_1() sozlesmesi; artik yil kurali.
 */
void test_m_sp_tb_1_rejects_bad_last_time_without_writing(void)
{
    iec104_m_sp_tb_1_t points[3] = {make_timed_point(1U), make_timed_point(2U), make_timed_point(3U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    memset(asdu, 0xAA, sizeof(asdu));
    memset(untouched, 0xAA, sizeof(untouched));

    points[2].timestamp.day   = 29U;
    points[2].timestamp.month = 2U;
    points[2].timestamp.year  = 27U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_tb_1(&header, points, 3U, asdu, sizeof(asdu)));

    points[2] = make_timed_point(3U);
    points[2].timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_tb_1(&header, points, 3U, asdu, sizeof(asdu)));

    points[2] = make_timed_point(3U);
    points[2].timestamp.day_of_week = 8U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_tb_1(&header, points, 3U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU sinirlari: SQ=0 ile 22, SQ=1 ile 30 zamanli nokta.
 * On kosul: Ardisik IOA'li ve gecerli zamanli nokta dizisi.
 * Yontem:   22/23 (SQ=0) ve 30/31 (SQ=1) noktayi kodla.
 * Beklenen: 22 nokta 248, 30 nokta 249 bayt; fazlasi 0 dondurur.
 * Kaynak:   249 baytlik ASDU siniri.
 */
void test_m_sp_tb_1_object_count_limits(void)
{
    static iec104_m_sp_tb_1_t points[31];
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_INTERROGATED_STATION, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < 31U; i++) {
        points[i] = make_timed_point(2000U + (uint32_t)i);
    }

    TEST_ASSERT_EQUAL_UINT(248U, iec104_asdu_build_m_sp_tb_1(&header, points, 22U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_tb_1(&header, points, 23U, asdu, sizeof(asdu)));

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(249U, iec104_asdu_build_m_sp_tb_1(&header, points, 30U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_sp_tb_1(&header, points, 31U, asdu, sizeof(asdu)));
}

#define SQ0_MAX_VALUES     16U
#define SQ1_MAX_VALUES     20U

void setUp(void)
{
}

void tearDown(void)
{
}

/* Gecerli zaman etiketli olcum: 1 Ocak 2026 Persembe 00:00:00.000. */
static iec104_m_me_tf_1_t make_value(uint32_t ioa)
{
    iec104_m_me_tf_1_t value = {
        .ioa       = ioa,
        .value     = 1.0F,
        .quality   = 0U,
        .timestamp = { IEC104_CP56TIME2A_VALID, 0U, 0U, 0U, 1U, 4U, 1U, 26U, false }
    };

    return value;
}

/**
 * @brief SQ=0 iki olcum teldeki sirayla ve IEEE 754 little-endian olarak yazilir; OV biti korunur.
 * On kosul: COT=3, CA=1; ilk olcum 12.5 ve QDS=OV, ikinci -1.0 ve QDS=IV.
 * Yontem:   Iki olcumu kodla.
 * Beklenen: Tip 36, VSQ 2; her nesne IOA, 4 bayt deger, QDS ve 7 bayt zaman; 12.5 = 00 00 48 41, -1.0 = 00 00 80 BF.
 * Kaynak:   IEC 60870-5-101 7.3.1.28 (M_ME_TF_1), 7.2.6.3 (QDS), 7.2.6.8 (IEEE STD 754).
 */
void test_m_me_tf_1_sq0_writes_float_qds_and_time(void)
{
    const uint8_t expected[] = {
        36U, 2U, 3U, 0U, 1U, 0U,
        0x34U, 0x12U, 1U, 0x00U, 0x00U, 0x48U, 0x41U, 0x01U, 0xE8U, 3U, 34U, 0x8CU, 0x9DU, 2U, 24U,
        120U, 0U, 0U, 0x00U, 0x00U, 0x80U, 0xBFU, 0x80U, 42U, 0U, 5U, 6U, 31U, 12U, 25U
    };
    const iec104_m_me_tf_1_t values[] = {
        { 0x011234U, 12.5F, IEC104_QDS_OVERFLOW,
          { IEC104_CP56TIME2A_VALID, 1000U, 34U, 12U, 29U, 4U, 2U, 24U, true } },
        { 120U, -1.0F, IEC104_QDS_INVALID, { IEC104_CP56TIME2A_VALID, 42U, 5U, 6U, 31U, 0U, 12U, 25U, false } }
    };
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                           iec104_asdu_build_m_me_tf_1(&header, values, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief SQ=1'de IOA bir kez yazilir; gecersiz kaynak saati sabit etiketle yazilir.
 * On kosul: SQ=1; IOA 500 ve 501; ilk olcumun zamani SOURCE_INVALID ve alanlari sifirdan farkli.
 * Yontem:   Iki olcumu kodla.
 * Beklenen: Boy 6 + 3 + 2 x 12; VSQ 0x82; ilk etiket 00 00 80 00 00 00 00; ikinci olcum (1.0 = 00 00 80 3F)
 *           IOA'siz hemen arkasindan gelir.
 * Kaynak:   Eski cp56time2a.c make_invalid_timestamp(); IEC 60870-5-101 7.2.2.1 (SQ).
 */
void test_m_me_tf_1_sq1_writes_single_ioa_and_fixed_invalid_tag(void)
{
    const uint8_t invalid_tag[] = {0U, 0U, 0x80U, 0U, 0U, 0U, 0U};
    const uint8_t one[]         = {0x00U, 0x00U, 0x80U, 0x3FU};    /* 1.0 */
    iec104_m_me_tf_1_t values[2] = {make_value(500U), make_value(501U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                           .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    values[0].timestamp.status = IEC104_CP56TIME2A_SOURCE_INVALID;
    values[0].timestamp.minute = 59U;

    size_t asdu_len = iec104_asdu_build_m_me_tf_1(&header, values, 2U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + (2U * 12U), asdu_len);
    TEST_ASSERT_EQUAL_HEX8(0x82U, asdu[1]);
    TEST_ASSERT_EQUAL_HEX8(0xF4U, asdu[IEC104_ASDU_HEADER_LEN]);
    TEST_ASSERT_EQUAL_HEX8(0x01U, asdu[IEC104_ASDU_HEADER_LEN + 1U]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(invalid_tag, &asdu[IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + 5U],
                                 sizeof(invalid_tag));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(one, &asdu[IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + 12U], sizeof(one));
}

/**
 * @brief Son olcumdeki hata, ilk olcumler gecerli olsa da tampona yazmadan reddedilir.
 * On kosul: Hedef tampon 0xAA ile dolu; ilk olcumler gecerli.
 * Yontem:   Son olcumde sirayla ayrilmis QDS biti, INVALID_FIELDS zaman, 24 biti asan IOA ve SQ=1'de atlanan IOA ver.
 * Beklenen: Her durumda 0 doner ve tampon degismez.
 * Kaynak:   iec104_asdu_builder.h sozlesmesi; IEC 60870-5-101 7.2.6.3 (QDS ayrilmis bitleri).
 */
void test_m_me_tf_1_rejects_bad_last_value_without_writing(void)
{
    iec104_m_me_tf_1_t values[3] = {make_value(10U), make_value(11U), make_value(12U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));

    values[2].quality = 0x02U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].quality = 0U;

    values[2].timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].timestamp.status = IEC104_CP56TIME2A_VALID;

    values[2].ioa = IEC104_IOA_MAX + 1U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].ioa = 13U;

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, 3U, asdu, sizeof(asdu)));

    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU SQ=0 ile 16, SQ=1 ile 20 olcum tasir; bir fazlasi ve kisa tampon reddedilir.
 * On kosul: Ardisik IOA'li gecerli olcumler.
 * Yontem:   Sinirda ve bir fazlasiyla kodla; sinirdaki ASDU'yu bir bayt kisa tamponla dene.
 * Beklenen: Sinir kodlanir, bir fazlasi 0; kisa tampon 0 ve tampon degismez.
 * Kaynak:   IEC104_ASDU_MAX_LEN (249): SQ=0 nesne 15 bayt, SQ=1 nesne 12 bayt ve bir IOA.
 */
void test_m_me_tf_1_object_count_limits(void)
{
    iec104_m_me_tf_1_t values[SQ1_MAX_VALUES + 1U];
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < (sizeof(values) / sizeof(values[0])); i++) {
        values[i] = make_value(1000U + (uint32_t)i);
    }

    size_t sq0_len = IEC104_ASDU_HEADER_LEN + (SQ0_MAX_VALUES * 15U);
    TEST_ASSERT_EQUAL_UINT(sq0_len, iec104_asdu_build_m_me_tf_1(&header, values, SQ0_MAX_VALUES, asdu,
                                                                            sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, SQ0_MAX_VALUES + 1U, asdu,
                                                                       sizeof(asdu)));

    header.is_sequence = true;
    size_t sq1_len = IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + (SQ1_MAX_VALUES * 12U);
    TEST_ASSERT_EQUAL_UINT(sq1_len, iec104_asdu_build_m_me_tf_1(&header, values, SQ1_MAX_VALUES, asdu,
                                                                            sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, SQ1_MAX_VALUES + 1U, asdu,
                                                                       sizeof(asdu)));

    uint8_t untouched[IEC104_ASDU_MAX_LEN];
    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, values, SQ1_MAX_VALUES, asdu,
                                                                       sq1_len - 1U));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Boy hesabini sardiracak olcum sayisi, boy hesabindan ve dizi erisiminden once reddedilir.
 * On kosul: SQ=1; value_count * 12 size_t'de sifira sarar (SIZE_MAX / 4 + 1); dizide yalniz bir olcum var.
 * Yontem:   Kodla.
 * Beklenen: 0 doner ve hedef tampon degismez; dizi disina okunmaz.
 * Kaynak:   iec104_asdu_builder.h: tek ASDU SQ=1 ile en fazla 20 olcum tasir.
 */
void test_m_me_tf_1_rejects_count_that_wraps_body_length(void)
{
    const iec104_m_me_tf_1_t value  = make_value(1U);
    const size_t                        count  = (SIZE_MAX / 4U) + 1U;
    iec104_asdu_header_result_t         header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                                   .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, &value, count, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Gecersiz argumanlar 0 dondurur.
 * On kosul: Gecerli tek olcum.
 * Yontem:   NULL baslik, NULL olcum, NULL tampon ve sifir olcumle cagir.
 * Beklenen: Hepsi 0.
 * Kaynak:   iec104_asdu_builder.h sozlesmesi.
 */
void test_m_me_tf_1_rejects_invalid_arguments(void)
{
    const iec104_m_me_tf_1_t value = make_value(1U);
    const iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(NULL, &value, 1U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, NULL, 1U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, &value, 1U, NULL, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_tf_1(&header, &value, 0U, asdu, sizeof(asdu)));
}

/**
 * @brief M_ME_NC_1 her olcum icin IOA, little-endian deger ve QDS yazar; zaman etiketi yoktur.
 * On kosul: Iki olcum; ikincisi IV kalitesi tasir.
 * Yontem:   COT=20 ile kodla.
 * Beklenen: Tip 13, VSQ 2, 6 + 2 * 8 = 22 bayt; 1.0f = 00 00 80 3F.
 * Kaynak:   IEC 60870-5-101 7.3.1.13 (M_ME_NC_1): IOA, IEEE STD 754 deger, QDS.
 */
void test_m_me_nc_1_writes_ioa_float_and_qds(void)
{
    const iec104_asdu_header_result_t header = { .cause = 20U, .originator_address = 7U, .common_address = 1U };
    const iec104_m_me_nc_1_t values[2] = {
        { .ioa = 0x010203U, .value = 1.0f },
        { .ioa = 0x000004U, .value = 0.0f, .quality = IEC104_QDS_INVALID }
    };
    const uint8_t expected[] = {
        13U, 2U, 20U, 7U, 1U, 0U,
        0x03U, 0x02U, 0x01U, 0x00U, 0x00U, 0x80U, 0x3FU, 0x00U,
        0x04U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x80U
    };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    size_t asdu_len = iec104_asdu_build_m_me_nc_1(&header, values, 2U, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(sizeof(expected), asdu_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, asdu, sizeof(expected));
}

/**
 * @brief M_ME_NC_1 sinir disi sayiyi, ayrilmis QDS bitini, buyuk IOA'yi ve kisa tamponu yazmadan reddeder.
 * On kosul: Hedef tampon 0xA5 ile dolu.
 * Yontem:   31 olcum, QDS=0x02, IOA=0x1000000 ve bir bayt kisa tampon ile kodla; sonra 30 olcum kodla.
 * Beklenen: Dort ret 0 doner ve tampon degismez; 30 olcum 6 + 30 * 8 = 246 bayt yazar.
 * Kaynak:   iec104_asdu_build_m_me_nc_1() sozlesmesi.
 */
void test_m_me_nc_1_rejects_invalid_input_without_writing(void)
{
    const iec104_asdu_header_result_t header = { .cause = 20U, .common_address = 1U };
    iec104_m_me_nc_1_t values[IEC104_M_ME_NC_1_MAX_VALUES + 1U];
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < (IEC104_M_ME_NC_1_MAX_VALUES + 1U); i++) {
        values[i] = (iec104_m_me_nc_1_t){ .ioa = 100U + (uint32_t)i, .value = 2.5f };
    }

    (void)memset(asdu, 0xA5, sizeof(asdu));
    (void)memset(untouched, 0xA5, sizeof(untouched));

    TEST_ASSERT_EQUAL_UINT(30U, IEC104_M_ME_NC_1_MAX_VALUES);
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_nc_1(&header, values, 31U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_nc_1(&header, values, 2U, asdu, 21U));

    values[1].quality = 0x02U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_nc_1(&header, values, 2U, asdu, sizeof(asdu)));
    values[1].quality = 0U;
    values[1].ioa     = 0x1000000U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_nc_1(&header, values, 2U, asdu, sizeof(asdu)));
    values[1].ioa     = 101U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_m_me_nc_1(&header, NULL, 2U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(246U, iec104_asdu_build_m_me_nc_1(&header, values, 30U, asdu, sizeof(asdu)));
}

/*** end of file ***/
