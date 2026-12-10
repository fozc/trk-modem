/*
 * iec104_asdu_single_point.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Tek nokta nesnelerinin IOA, SIQ ve varsa CP56Time2a alanlarini cozer.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_asdu_single_point.h"

#include "console_logger_config.h"

#define M_SP_NA_1_TYPE_ID   1U
#define M_SP_TB_1_TYPE_ID   30U
#define IOA_MAX            0xFFFFFFU
#define SIQ_LEN            1U
#define SIQ_VALUE_BIT      0x01U
#define SIQ_QUALITY_MASK   0xF0U
#define CP56TIME2A_LEN      7U
#define CP56TIME2A_IV_BIT   0x80U
#define CP56TIME2A_SU_BIT   0x80U

static iec104_asdu_single_point_status_t validate_single_points(const iec104_asdu_header_result_t *header,
                                                               size_t point_capacity, uint8_t type_id,
                                                               size_t element_len, uint32_t *first_ioa)
{
    if ((header == NULL) || (header->status != IEC104_ASDU_HEADER_OK) || (header->payload == NULL) ||
        (header->object_count == 0U))
    {
        return IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT;
    }

    if (header->type_id != type_id)
    {
        CSLOG_WARN("IEC104 Tek nokta: Tip uyusmuyor, beklenen=%u gelen=%u\r\n",
                   (unsigned int)type_id, (unsigned int)header->type_id);

        return IEC104_ASDU_SINGLE_POINT_UNSUPPORTED_TYPE;
    }

    /* SQ=1 icin IOA bir kez, SQ=0 icin her elemandan once gelir. */
    size_t object_count = header->object_count;
    size_t ioa_bytes    = header->is_sequence ? IEC104_IOA_LEN : (object_count * IEC104_IOA_LEN);
    size_t expected_len = (object_count * element_len) + ioa_bytes;

    if (header->payload_len != expected_len)
    {
        CSLOG_WARN("IEC104 Tek nokta: Govde boyu gecersiz, tip=%u SQ=%u nesne=%u beklenen=%u bayt\r\n",
                   (unsigned int)type_id, (unsigned int)header->is_sequence, (unsigned int)header->object_count,
                   (unsigned int)expected_len);

        return IEC104_ASDU_SINGLE_POINT_INVALID_LENGTH;
    }

    if (point_capacity < object_count)
    {
        CSLOG_WARN("IEC104 Tek nokta: Cikti dizisi yetersiz, tip=%u kapasite=%u nesne=%u\r\n",
                   (unsigned int)type_id, (unsigned int)point_capacity, (unsigned int)header->object_count);

        return IEC104_ASDU_SINGLE_POINT_INSUFFICIENT_CAPACITY;
    }

    if (header->is_sequence)
    {
        /* Ilk nesneyi yazmadan once son ortuk adresin 24 bite sigdigini denetle. */
        *first_ioa = iec104_frame_read_ioa(header->payload);
        if (*first_ioa + (uint32_t)object_count - 1U > IOA_MAX)
        {
            CSLOG_WARN("IEC104 Tek nokta: SQ=1 IOA araligi tasiyor, tip=%u ilk=0x%06lX nesne=%u\r\n",
                       (unsigned int)type_id, (unsigned long)*first_ioa, (unsigned int)header->object_count);

            return IEC104_ASDU_SINGLE_POINT_IOA_OVERFLOW;
        }
    }

    return IEC104_ASDU_SINGLE_POINT_OK;
}

static iec104_cp56time2a_t parse_cp56time2a(const uint8_t data[CP56TIME2A_LEN])
{
    static const uint8_t month_days[] = {31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};

    /* Ilk iki bayt dakika icindeki milisaniyeyi, kalan baytlar takvim alanlarini tasir. */
    iec104_cp56time2a_t timestamp = {
        .status       = IEC104_CP56TIME2A_VALID,
        .milliseconds = (uint16_t)((uint32_t)data[0] | ((uint32_t)data[1] << 8U)),
        .minute       = data[2] & 0x3FU,
        .hour         = data[3] & 0x1FU,
        .day          = data[4] & 0x1FU,
        .day_of_week  = data[4] >> 5U,
        .month        = data[5] & 0x0FU,
        .year         = data[6] & 0x7FU,
        .summer_time  = (data[3] & CP56TIME2A_SU_BIT) != 0U
    };

    /* Kaynak saati gecersizse takvim alanlari sifir olarak gelebilir. */
    if ((data[2] & CP56TIME2A_IV_BIT) != 0U)
    {
        timestamp.status = IEC104_CP56TIME2A_SOURCE_INVALID;

        return timestamp;
    }

    if ((timestamp.milliseconds > 59999U) || (timestamp.minute > 59U) || (timestamp.hour > 23U) ||
        (timestamp.day == 0U) || (timestamp.month == 0U) || (timestamp.month > 12U) || (timestamp.year > 99U))
    {
        timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;

        return timestamp;
    }

    /* Artik gun kontrolunde, mevcut takvim kodundaki 2000-2099 yorumu kullanilir. */
    uint8_t days = month_days[timestamp.month - 1U];
    if ((timestamp.month == 2U) && ((timestamp.year % 4U) == 0U)) {
        days++;
    }

    if (timestamp.day > days) {
        timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    }

    return timestamp;
}

iec104_asdu_single_point_status_t iec104_asdu_parse_single_points(const iec104_asdu_header_result_t *header,
                                                                 iec104_single_point_t *points,
                                                                 size_t point_capacity)
{
    if (points == NULL) {
        return IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT;
    }

    uint32_t first_ioa = 0U;
    iec104_asdu_single_point_status_t status = validate_single_points(header, point_capacity, M_SP_NA_1_TYPE_ID,
                                                                    SIQ_LEN, &first_ioa);
    if (status != IEC104_ASDU_SINGLE_POINT_OK) {
        return status;
    }

    const uint8_t *cursor = header->payload + (header->is_sequence ? IEC104_IOA_LEN : 0U);
    for (size_t point_index = 0U; point_index < header->object_count; point_index++)
    {
        uint32_t ioa;

        if (header->is_sequence)
        {
            ioa = first_ioa + (uint32_t)point_index;
        }
        else
        {
            ioa = iec104_frame_read_ioa(cursor);
            cursor += IEC104_IOA_LEN;
        }

        uint8_t siq = *cursor++;
        points[point_index].ioa     = ioa;
        points[point_index].value   = (siq & SIQ_VALUE_BIT) != 0U;
        points[point_index].quality = siq & SIQ_QUALITY_MASK;
    }

    CSLOG("IEC104 M_SP_NA_1: Cozuldu, SQ=%u nesne=%u\r\n",
          (unsigned int)header->is_sequence, (unsigned int)header->object_count);

    return IEC104_ASDU_SINGLE_POINT_OK;
}

iec104_asdu_single_point_status_t iec104_asdu_parse_timed_single_points(const iec104_asdu_header_result_t *header,
                                                                       iec104_timed_single_point_t *points,
                                                                       size_t point_capacity)
{
    if (points == NULL) {
        return IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT;
    }

    uint32_t first_ioa = 0U;
    iec104_asdu_single_point_status_t status = validate_single_points(header, point_capacity, M_SP_TB_1_TYPE_ID,
                                                                    SIQ_LEN + CP56TIME2A_LEN, &first_ioa);
    if (status != IEC104_ASDU_SINGLE_POINT_OK) {
        return status;
    }

    const uint8_t *cursor = header->payload + (header->is_sequence ? IEC104_IOA_LEN : 0U);
    for (size_t point_index = 0U; point_index < header->object_count; point_index++)
    {
        uint32_t ioa;
        if (header->is_sequence)
        {
            ioa = first_ioa + (uint32_t)point_index;
        }
        else
        {
            ioa = iec104_frame_read_ioa(cursor);
            cursor += IEC104_IOA_LEN;
        }

        /* SQ yalniz IOA'yi etkiler. Her SIQ'dan sonra o noktaya ait zaman etiketi gelir. */
        uint8_t siq = *cursor++;
        iec104_cp56time2a_t timestamp = parse_cp56time2a(cursor);
        cursor += CP56TIME2A_LEN;

        points[point_index].ioa       = ioa;
        points[point_index].value     = (siq & SIQ_VALUE_BIT) != 0U;
        points[point_index].quality   = siq & SIQ_QUALITY_MASK;
        points[point_index].timestamp = timestamp;

        if (timestamp.status == IEC104_CP56TIME2A_INVALID_FIELDS) {
            CSLOG_WARN("IEC104 M_SP_TB_1: Zaman alanlari gecersiz, IOA=0x%06lX\r\n", (unsigned long)ioa);
        }
    }

    CSLOG("IEC104 M_SP_TB_1: Cozuldu, SQ=%u nesne=%u\r\n",
          (unsigned int)header->is_sequence, (unsigned int)header->object_count);

    return IEC104_ASDU_SINGLE_POINT_OK;
}

/*** end of file ***/

