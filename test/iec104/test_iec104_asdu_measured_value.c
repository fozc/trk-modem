/*
 * test_iec104_asdu_measured_value.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * M_ME_TF_1 kodlayicisinin bayt duzeni, QDS ve zaman kurallari ile boy sinirlarini sinar.
 */

#include "unity.h"
#include "iec104_frame.h"
#include "iec104_asdu_measured_value.h"

#include <stdint.h>
#include <string.h>

#define SQ0_MAX_VALUES     16U
#define SQ1_MAX_VALUES     20U

void setUp(void)
{
}

void tearDown(void)
{
}

/* Gecerli zaman etiketli olcum: 1 Ocak 2026 Persembe 00:00:00.000. */
static iec104_timed_measured_float_t make_value(uint32_t ioa)
{
    iec104_timed_measured_float_t value = {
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
void test_build_sq0_writes_float_qds_and_time(void)
{
    const uint8_t expected[] = {
        36U, 2U, 3U, 0U, 1U, 0U,
        0x34U, 0x12U, 1U, 0x00U, 0x00U, 0x48U, 0x41U, 0x01U, 0xE8U, 3U, 34U, 0x8CU, 0x9DU, 2U, 24U,
        120U, 0U, 0U, 0x00U, 0x00U, 0x80U, 0xBFU, 0x80U, 42U, 0U, 5U, 6U, 31U, 12U, 25U
    };
    const iec104_timed_measured_float_t values[] = {
        { 0x011234U, 12.5F, IEC104_QDS_OVERFLOW,
          { IEC104_CP56TIME2A_VALID, 1000U, 34U, 12U, 29U, 4U, 2U, 24U, true } },
        { 120U, -1.0F, IEC104_QDS_INVALID, { IEC104_CP56TIME2A_VALID, 42U, 5U, 6U, 31U, 0U, 12U, 25U, false } }
    };
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    TEST_ASSERT_EQUAL_UINT(sizeof(expected),
                           iec104_asdu_build_timed_measured_floats(&header, values, 2U, asdu, sizeof(asdu)));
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
void test_build_sq1_writes_single_ioa_and_fixed_invalid_tag(void)
{
    const uint8_t invalid_tag[] = {0U, 0U, 0x80U, 0U, 0U, 0U, 0U};
    const uint8_t one[]         = {0x00U, 0x00U, 0x80U, 0x3FU};    /* 1.0 */
    iec104_timed_measured_float_t values[2] = {make_value(500U), make_value(501U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                           .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN] = {0};

    values[0].timestamp.status = IEC104_CP56TIME2A_SOURCE_INVALID;
    values[0].timestamp.minute = 59U;

    size_t asdu_len = iec104_asdu_build_timed_measured_floats(&header, values, 2U, asdu, sizeof(asdu));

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
 * Kaynak:   iec104_asdu_measured_value.h sozlesmesi; IEC 60870-5-101 7.2.6.3 (QDS ayrilmis bitleri).
 */
void test_build_rejects_bad_last_value_without_writing(void)
{
    iec104_timed_measured_float_t values[3] = {make_value(10U), make_value(11U), make_value(12U)};
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));

    values[2].quality = 0x02U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].quality = 0U;

    values[2].timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].timestamp.status = IEC104_CP56TIME2A_VALID;

    values[2].ioa = IEC104_IOA_MAX + 1U;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, 3U, asdu, sizeof(asdu)));
    values[2].ioa = 13U;

    header.is_sequence = true;
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, 3U, asdu, sizeof(asdu)));

    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Tek ASDU SQ=0 ile 16, SQ=1 ile 20 olcum tasir; bir fazlasi ve kisa tampon reddedilir.
 * On kosul: Ardisik IOA'li gecerli olcumler.
 * Yontem:   Sinirda ve bir fazlasiyla kodla; sinirdaki ASDU'yu bir bayt kisa tamponla dene.
 * Beklenen: Sinir kodlanir, bir fazlasi 0; kisa tampon 0 ve tampon degismez.
 * Kaynak:   IEC104_ASDU_MAX_LEN (249): SQ=0 nesne 15 bayt, SQ=1 nesne 12 bayt ve bir IOA.
 */
void test_build_object_count_limits(void)
{
    iec104_timed_measured_float_t values[SQ1_MAX_VALUES + 1U];
    iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    for (size_t i = 0U; i < (sizeof(values) / sizeof(values[0])); i++) {
        values[i] = make_value(1000U + (uint32_t)i);
    }

    size_t sq0_len = IEC104_ASDU_HEADER_LEN + (SQ0_MAX_VALUES * 15U);
    TEST_ASSERT_EQUAL_UINT(sq0_len, iec104_asdu_build_timed_measured_floats(&header, values, SQ0_MAX_VALUES, asdu,
                                                                            sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, SQ0_MAX_VALUES + 1U, asdu,
                                                                       sizeof(asdu)));

    header.is_sequence = true;
    size_t sq1_len = IEC104_ASDU_HEADER_LEN + IEC104_IOA_LEN + (SQ1_MAX_VALUES * 12U);
    TEST_ASSERT_EQUAL_UINT(sq1_len, iec104_asdu_build_timed_measured_floats(&header, values, SQ1_MAX_VALUES, asdu,
                                                                            sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, SQ1_MAX_VALUES + 1U, asdu,
                                                                       sizeof(asdu)));

    uint8_t untouched[IEC104_ASDU_MAX_LEN];
    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, values, SQ1_MAX_VALUES, asdu,
                                                                       sq1_len - 1U));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Boy hesabini sardiracak olcum sayisi, boy hesabindan ve dizi erisiminden once reddedilir.
 * On kosul: SQ=1; value_count * 12 size_t'de sifira sarar (SIZE_MAX / 4 + 1); dizide yalniz bir olcum var.
 * Yontem:   Kodla.
 * Beklenen: 0 doner ve hedef tampon degismez; dizi disina okunmaz.
 * Kaynak:   iec104_asdu_measured_value.h: tek ASDU SQ=1 ile en fazla 20 olcum tasir.
 */
void test_build_rejects_count_that_wraps_body_length(void)
{
    const iec104_timed_measured_float_t value  = make_value(1U);
    const size_t                        count  = (SIZE_MAX / 4U) + 1U;
    iec104_asdu_header_result_t         header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .is_sequence = true,
                                                   .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];
    uint8_t untouched[IEC104_ASDU_MAX_LEN];

    (void)memset(asdu, 0xAA, sizeof(asdu));
    (void)memcpy(untouched, asdu, sizeof(asdu));

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, &value, count, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(untouched, asdu, sizeof(asdu));
}

/**
 * @brief Gecersiz argumanlar 0 dondurur.
 * On kosul: Gecerli tek olcum.
 * Yontem:   NULL baslik, NULL olcum, NULL tampon ve sifir olcumle cagir.
 * Beklenen: Hepsi 0.
 * Kaynak:   iec104_asdu_measured_value.h sozlesmesi.
 */
void test_build_rejects_invalid_arguments(void)
{
    const iec104_timed_measured_float_t value = make_value(1U);
    const iec104_asdu_header_result_t header = { .cause = IEC104_FRAME_COT_SPONTANEOUS, .common_address = 1U };
    uint8_t asdu[IEC104_ASDU_MAX_LEN];

    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(NULL, &value, 1U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, NULL, 1U, asdu, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, &value, 1U, NULL, sizeof(asdu)));
    TEST_ASSERT_EQUAL_UINT(0U, iec104_asdu_build_timed_measured_floats(&header, &value, 0U, asdu, sizeof(asdu)));
}

/*** end of file ***/
