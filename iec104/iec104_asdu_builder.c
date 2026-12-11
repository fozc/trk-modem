/*
 * iec104_asdu_builder.c
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Izleme yonundeki veri ASDU'larini kodlar. Her kodlayici ayni uc adimi izler: nesneleri denetle, basligi yaz,
 * nesneleri teldeki sirayla yaz.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_asdu_builder.h"

#include "console_logger_config.h"

#include <string.h>

#define MAX_OBJECT_COUNT    127U
#define MAX_BODY_LEN        (IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN)

/* Tek nokta: SIQ'nun en dusuk biti deger, ust dort biti kalitedir. */
#define SIQ_LEN             1U
#define SIQ_VALUE_BIT       0x01U
#define SIQ_QUALITY_MASK    0xF0U

/* Olcum: deger[4] + QDS[1] + CP56Time2a[7]. */
#define FLOAT_LEN           4U
#define QDS_LEN             1U
#define QDS_RESERVED_MASK   0x0EU
#define VALUE_LEN           (FLOAT_LEN + QDS_LEN + IEC104_CP56TIME2A_LEN)

/* Tek ASDU'ya sigan olcum sayisi: SQ=0'da her olcum IOA tasir (16), SQ=1'de yalniz ilk IOA yazilir (20). */
#define MAX_VALUES_SQ0      IEC104_M_ME_TF_1_MAX_VALUES
#define MAX_VALUES_SQ1      ((MAX_BODY_LEN - IEC104_IOA_LEN) / VALUE_LEN)

_Static_assert(sizeof(float) == FLOAT_LEN, "IEEE 754 kisa kayan nokta 4 bayt olmalidir");

/* Kodlanacak noktanin IOA'si 24 bite sigmali, kalitesi yalniz SIQ ust bitlerini tasimali. SQ=1'de IOA'lar
 * ilk noktadan baslayarak ardisik olmalidir. */
static bool is_point_encodable(uint32_t ioa, uint8_t quality, uint32_t first_ioa, size_t point_index,
                               bool is_sequence)
{
    if ((ioa > IEC104_IOA_MAX) || ((quality & (uint8_t)~SIQ_QUALITY_MASK) != 0U)) {
        return false;
    }

    return !is_sequence || (ioa == (first_ioa + (uint32_t)point_index));
}

/* Boy sinirlarini denetler ve basligi yazar. Donen deger ilk nesnenin konumudur; hatada 0 doner ve hedef
 * tampona yazilmaz. */
static size_t start_asdu(const iec104_asdu_header_result_t *fields, size_t body_len, uint8_t *asdu,
                         size_t asdu_size)
{
    size_t header_len = 0U;

    if ((asdu == NULL) || (body_len > MAX_BODY_LEN) || ((IEC104_ASDU_HEADER_LEN + body_len) > asdu_size)) {
        return 0U;
    }

    if (!iec104_frame_build_asdu(fields, asdu, asdu_size, &header_len)) {
        return 0U;
    }

    return header_len;
}

/* Kodlanacak olcumun IOA'si 24 bite sigmali, QDS ayrilmis bit tasimamali ve zaman etiketi yazilabilir olmali.
 * SQ=1'de IOA'lar ilk olcumden baslayarak ardisik olmalidir. */
static bool is_value_encodable(const iec104_m_me_tf_1_t *value, uint32_t first_ioa, size_t value_index,
                               bool is_sequence)
{
    const iec104_cp56time2a_t *timestamp = &value->timestamp;
    bool is_time_encodable = (timestamp->status == IEC104_CP56TIME2A_SOURCE_INVALID) ||
                             ((timestamp->status == IEC104_CP56TIME2A_VALID) &&
                              iec104_frame_is_cp56time2a_valid(timestamp));

    if ((value->ioa > IEC104_IOA_MAX) || ((value->quality & QDS_RESERVED_MASK) != 0U) || !is_time_encodable) {
        return false;
    }

    return !is_sequence || (value->ioa == (first_ioa + (uint32_t)value_index));
}

/* IEEE 754 bitleri memcpy ile alinir ve little-endian sirayla yazilir; hedef bayt sirasina bagli degildir. */
static void write_float_little_endian(uint8_t *data, float value)
{
    uint32_t bits = 0U;

    (void)memcpy(&bits, &value, sizeof(bits));
    data[0] = (uint8_t)(bits & 0xFFU);
    data[1] = (uint8_t)((bits >> 8U) & 0xFFU);
    data[2] = (uint8_t)((bits >> 16U) & 0xFFU);
    data[3] = (uint8_t)((bits >> 24U) & 0xFFU);
}

size_t iec104_asdu_build_m_sp_na_1(const iec104_asdu_header_result_t *header,
                                       const iec104_m_sp_na_1_t *points, size_t point_count,
                                       uint8_t *asdu, size_t asdu_size)
{
    if ((header == NULL) || (points == NULL) || (point_count == 0U) || (point_count > MAX_OBJECT_COUNT)) {
        return 0U;
    }

    /* Adim 1: Butun noktalar yazmadan once denetlenir. */
    for (size_t point_index = 0U; point_index < point_count; point_index++)
    {
        if (!is_point_encodable(points[point_index].ioa, points[point_index].quality, points[0].ioa, point_index,
                                header->is_sequence))
        {
            CSLOG_WARN("IEC104 M_SP_NA_1: Nokta %u kodlanamaz, IOA=0x%06lX\r\n", (unsigned int)point_index,
                       (unsigned long)points[point_index].ioa);

            return 0U;
        }
    }

    /* Adim 2: Baslik yazilir. SQ=1 icin IOA bir kez, SQ=0 icin her SIQ'dan once gelir. */
    size_t ioa_bytes = header->is_sequence ? IEC104_IOA_LEN : (point_count * IEC104_IOA_LEN);
    iec104_asdu_header_result_t fields = *header;

    fields.type_id      = IEC104_ASDU_TYPE_M_SP_NA_1;
    fields.object_count = (uint8_t)point_count;   /* 1..127 araligi yukarida denetlendi. */
    fields.payload      = NULL;
    fields.payload_len  = 0U;

    size_t byte_index = start_asdu(&fields, ioa_bytes + (point_count * SIQ_LEN), asdu, asdu_size);
    if (byte_index == 0U) {
        return 0U;
    }

    /* Adim 3: Nesneler teldeki sirayla yazilir. */
    for (size_t point_index = 0U; point_index < point_count; point_index++)
    {
        if (!header->is_sequence || (point_index == 0U))
        {
            iec104_frame_write_ioa(&asdu[byte_index], points[point_index].ioa);
            byte_index += IEC104_IOA_LEN;
        }

        asdu[byte_index] = (uint8_t)(points[point_index].quality |
                                     (points[point_index].value ? SIQ_VALUE_BIT : 0U));
        byte_index++;
    }

    CSLOG("IEC104 M_SP_NA_1: Kodlandi, COT=%u SQ=%u nesne=%u\r\n", (unsigned int)header->cause,
          (unsigned int)header->is_sequence, (unsigned int)point_count);

    return byte_index;
}

size_t iec104_asdu_build_m_sp_tb_1(const iec104_asdu_header_result_t *header,
                                             const iec104_m_sp_tb_1_t *points, size_t point_count,
                                             uint8_t *asdu, size_t asdu_size)
{
    if ((header == NULL) || (points == NULL) || (point_count == 0U) || (point_count > MAX_OBJECT_COUNT)) {
        return 0U;
    }

    /* Adim 1: Butun noktalar ve zaman etiketleri yazmadan once denetlenir. */
    for (size_t point_index = 0U; point_index < point_count; point_index++)
    {
        const iec104_cp56time2a_t *timestamp = &points[point_index].timestamp;
        bool is_time_encodable = (timestamp->status == IEC104_CP56TIME2A_SOURCE_INVALID) ||
                                 ((timestamp->status == IEC104_CP56TIME2A_VALID) &&
                                  iec104_frame_is_cp56time2a_valid(timestamp));

        if (!is_time_encodable ||
            !is_point_encodable(points[point_index].ioa, points[point_index].quality, points[0].ioa, point_index,
                                header->is_sequence))
        {
            CSLOG_WARN("IEC104 M_SP_TB_1: Nokta %u kodlanamaz, IOA=0x%06lX\r\n", (unsigned int)point_index,
                       (unsigned long)points[point_index].ioa);

            return 0U;
        }
    }

    /* Adim 2: Baslik yazilir. SQ yalniz IOA'yi etkiler; her noktanin zaman etiketi ayri yazilir. */
    size_t ioa_bytes = header->is_sequence ? IEC104_IOA_LEN : (point_count * IEC104_IOA_LEN);
    iec104_asdu_header_result_t fields = *header;

    fields.type_id      = IEC104_ASDU_TYPE_M_SP_TB_1;
    fields.object_count = (uint8_t)point_count;   /* 1..127 araligi yukarida denetlendi. */
    fields.payload      = NULL;
    fields.payload_len  = 0U;

    size_t body_len   = ioa_bytes + (point_count * (SIQ_LEN + IEC104_CP56TIME2A_LEN));
    size_t byte_index = start_asdu(&fields, body_len, asdu, asdu_size);
    if (byte_index == 0U) {
        return 0U;
    }

    /* Adim 3: Nesneler teldeki sirayla yazilir. */
    for (size_t point_index = 0U; point_index < point_count; point_index++)
    {
        if (!header->is_sequence || (point_index == 0U))
        {
            iec104_frame_write_ioa(&asdu[byte_index], points[point_index].ioa);
            byte_index += IEC104_IOA_LEN;
        }

        asdu[byte_index] = (uint8_t)(points[point_index].quality |
                                     (points[point_index].value ? SIQ_VALUE_BIT : 0U));
        byte_index++;
        iec104_frame_write_cp56time2a(&points[point_index].timestamp, &asdu[byte_index]);
        byte_index += IEC104_CP56TIME2A_LEN;
    }

    CSLOG("IEC104 M_SP_TB_1: Kodlandi, COT=%u SQ=%u nesne=%u\r\n", (unsigned int)header->cause,
          (unsigned int)header->is_sequence, (unsigned int)point_count);

    return byte_index;
}

size_t iec104_asdu_build_m_me_tf_1(const iec104_asdu_header_result_t *header,
                                               const iec104_m_me_tf_1_t *values, size_t value_count,
                                               uint8_t *asdu, size_t asdu_size)
{
    if ((header == NULL) || (values == NULL) || (asdu == NULL) || (value_count == 0U)) {
        return 0U;
    }

    /* Adim 1: Boy siniri. Sayi carpimdan once sinirlanir; buyuk bir value_count boy hesabini sardiramaz. */
    size_t max_values = header->is_sequence ? MAX_VALUES_SQ1 : MAX_VALUES_SQ0;

    if (value_count > max_values)
    {
        CSLOG_WARN("IEC104 M_ME_TF_1: Olcum sayisi siniri asiyor, SQ=%u sinir=%u\r\n",
                   (unsigned int)header->is_sequence, (unsigned int)max_values);

        return 0U;
    }

    size_t ioa_bytes = header->is_sequence ? IEC104_IOA_LEN : (value_count * IEC104_IOA_LEN);
    size_t body_len  = ioa_bytes + (value_count * VALUE_LEN);

    if ((IEC104_ASDU_HEADER_LEN + body_len) > asdu_size)
    {
        CSLOG_WARN("IEC104 M_ME_TF_1: Hedef tampon kisa, gereken=%u\r\n",
                   (unsigned int)(IEC104_ASDU_HEADER_LEN + body_len));

        return 0U;
    }

    /* Adim 2: Butun olcumler yazmadan once denetlenir. */
    for (size_t value_index = 0U; value_index < value_count; value_index++)
    {
        if (!is_value_encodable(&values[value_index], values[0].ioa, value_index, header->is_sequence))
        {
            CSLOG_WARN("IEC104 M_ME_TF_1: Olcum %u kodlanamaz, IOA=0x%06lX\r\n", (unsigned int)value_index,
                       (unsigned long)values[value_index].ioa);

            return 0U;
        }
    }

    /* Adim 3: Baslik yazilir. SQ yalniz IOA'yi etkiler; her olcumun zaman etiketi ayri yazilir. */
    iec104_asdu_header_result_t fields     = *header;
    size_t                      byte_index = 0U;

    fields.type_id      = IEC104_ASDU_TYPE_M_ME_TF_1;
    fields.object_count = (uint8_t)value_count;   /* Boy siniri en fazla 20 olcume izin verir. */
    fields.payload      = NULL;
    fields.payload_len  = 0U;

    if (!iec104_frame_build_asdu(&fields, asdu, asdu_size, &byte_index)) {
        return 0U;
    }

    /* Adim 4: Olcumler teldeki sirayla yazilir: IOA, deger, QDS, zaman. */
    for (size_t value_index = 0U; value_index < value_count; value_index++)
    {
        if (!header->is_sequence || (value_index == 0U))
        {
            iec104_frame_write_ioa(&asdu[byte_index], values[value_index].ioa);
            byte_index += IEC104_IOA_LEN;
        }

        write_float_little_endian(&asdu[byte_index], values[value_index].value);
        byte_index += FLOAT_LEN;
        asdu[byte_index] = values[value_index].quality;
        byte_index += QDS_LEN;
        iec104_frame_write_cp56time2a(&values[value_index].timestamp, &asdu[byte_index]);
        byte_index += IEC104_CP56TIME2A_LEN;
    }

    CSLOG("IEC104 M_ME_TF_1: Kodlandi, COT=%u SQ=%u olcum=%u\r\n", (unsigned int)header->cause,
          (unsigned int)header->is_sequence, (unsigned int)value_count);

    return byte_index;
}

size_t iec104_asdu_build_m_me_nc_1(const iec104_asdu_header_result_t *header, const iec104_m_me_nc_1_t *values,
                                   size_t value_count, uint8_t *asdu, size_t asdu_size)
{
    if ((header == NULL) || (values == NULL) || (asdu == NULL) || (value_count == 0U)) {
        return 0U;
    }

    /* Adim 1: Boy siniri. Sayi carpimdan once sinirlanir. */
    if (value_count > IEC104_M_ME_NC_1_MAX_VALUES)
    {
        CSLOG_WARN("IEC104 M_ME_NC_1: Olcum sayisi siniri asiyor, sinir=%u\r\n",
                   (unsigned int)IEC104_M_ME_NC_1_MAX_VALUES);

        return 0U;
    }

    size_t body_len = value_count * (IEC104_IOA_LEN + FLOAT_LEN + QDS_LEN);

    if ((IEC104_ASDU_HEADER_LEN + body_len) > asdu_size)
    {
        CSLOG_WARN("IEC104 M_ME_NC_1: Hedef tampon kisa, gereken=%u\r\n",
                   (unsigned int)(IEC104_ASDU_HEADER_LEN + body_len));

        return 0U;
    }

    /* Adim 2: Butun olcumler yazmadan once denetlenir. */
    for (size_t value_index = 0U; value_index < value_count; value_index++)
    {
        if ((values[value_index].ioa > IEC104_IOA_MAX) || ((values[value_index].quality & QDS_RESERVED_MASK) != 0U))
        {
            CSLOG_WARN("IEC104 M_ME_NC_1: Olcum %u kodlanamaz, IOA=0x%06lX\r\n", (unsigned int)value_index,
                       (unsigned long)values[value_index].ioa);

            return 0U;
        }
    }

    /* Adim 3: Baslik yazilir; bu tip yalniz SQ=0 ile kodlanir. */
    iec104_asdu_header_result_t fields     = *header;
    size_t                      byte_index = 0U;

    fields.type_id      = IEC104_ASDU_TYPE_M_ME_NC_1;
    fields.is_sequence  = false;
    fields.object_count = (uint8_t)value_count;   /* Boy siniri en fazla 30 olcume izin verir. */
    fields.payload      = NULL;
    fields.payload_len  = 0U;

    if (!iec104_frame_build_asdu(&fields, asdu, asdu_size, &byte_index)) {
        return 0U;
    }

    /* Adim 4: Olcumler teldeki sirayla yazilir: IOA, deger, QDS. */
    for (size_t value_index = 0U; value_index < value_count; value_index++)
    {
        iec104_frame_write_ioa(&asdu[byte_index], values[value_index].ioa);
        byte_index += IEC104_IOA_LEN;
        write_float_little_endian(&asdu[byte_index], values[value_index].value);
        byte_index += FLOAT_LEN;
        asdu[byte_index] = values[value_index].quality;
        byte_index += QDS_LEN;
    }

    CSLOG("IEC104 M_ME_NC_1: Kodlandi, COT=%u olcum=%u\r\n", (unsigned int)header->cause,
          (unsigned int)value_count);

    return byte_index;
}

/*** end of file ***/
