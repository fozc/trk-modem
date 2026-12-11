/*
 * iec104_asdu_single_point.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Tek nokta nesnelerinin IOA, SIQ ve varsa CP56Time2a alanlarini cozer ve kodlar.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_asdu_single_point.h"

#include "console_logger_config.h"

#define IOA_MAX            0xFFFFFFU
#define SIQ_LEN            1U
#define SIQ_VALUE_BIT      0x01U
#define SIQ_QUALITY_MASK   0xF0U
#define CP56TIME2A_LEN      7U
#define CP56TIME2A_IV_BIT   0x80U
#define CP56TIME2A_SU_BIT   0x80U
#define MAX_OBJECT_COUNT    127U
#define MAX_BODY_LEN        (IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN)

static iec104_asdu_single_point_status_t validate_single_points(const iec104_asdu_header_result_t *header,
                                                               size_t point_capacity, iec104_asdu_type_t type_id,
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

/* Takvim alanlarini dogrular; cozucu ve kodlayici ayni kurali kullanir. */
static bool are_cp56time2a_fields_valid(const iec104_cp56time2a_t *timestamp)
{
    static const uint8_t month_days[] = {31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U};

    if ((timestamp->milliseconds > 59999U) || (timestamp->minute > 59U) || (timestamp->hour > 23U) ||
        (timestamp->day == 0U) || (timestamp->day_of_week > 7U) || (timestamp->month == 0U) ||
        (timestamp->month > 12U) || (timestamp->year > 99U))
    {
        return false;
    }

    /* Artik gun kontrolunde, mevcut takvim kodundaki 2000-2099 yorumu kullanilir. */
    uint8_t days = month_days[timestamp->month - 1U];
    if ((timestamp->month == 2U) && ((timestamp->year % 4U) == 0U)) {
        days++;
    }

    return timestamp->day <= days;
}

static iec104_cp56time2a_t parse_cp56time2a(const uint8_t data[CP56TIME2A_LEN])
{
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
    if ((data[2] & CP56TIME2A_IV_BIT) != 0U) {
        timestamp.status = IEC104_CP56TIME2A_SOURCE_INVALID;
    } else if (!are_cp56time2a_fields_valid(&timestamp)) {
        timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    } else {
        /* Zaman gecerli. */
    }

    return timestamp;
}

/* Gecersiz kaynak saati eski urunle ayni bicimde yazilir: alanlar sifir, IV=1, SU=0. */
static void encode_cp56time2a(const iec104_cp56time2a_t *timestamp, uint8_t data[CP56TIME2A_LEN])
{
    if (timestamp->status == IEC104_CP56TIME2A_SOURCE_INVALID)
    {
        for (size_t i = 0U; i < CP56TIME2A_LEN; i++) {
            data[i] = 0U;
        }

        data[2] = CP56TIME2A_IV_BIT;

        return;
    }

    data[0] = (uint8_t)(timestamp->milliseconds & 0xFFU);
    data[1] = (uint8_t)(timestamp->milliseconds >> 8U);
    data[2] = timestamp->minute;
    data[3] = (uint8_t)(timestamp->hour | (timestamp->summer_time ? CP56TIME2A_SU_BIT : 0U));
    data[4] = (uint8_t)(timestamp->day | (uint8_t)(timestamp->day_of_week << 5U));
    data[5] = timestamp->month;
    data[6] = timestamp->year;
}

static void write_ioa(uint8_t *bytes, uint32_t ioa)
{
    bytes[0] = (uint8_t)(ioa & 0xFFU);
    bytes[1] = (uint8_t)((ioa >> 8U) & 0xFFU);
    bytes[2] = (uint8_t)((ioa >> 16U) & 0xFFU);
}

/* Kodlanacak noktanin IOA'si 24 bite sigmali, kalitesi yalniz SIQ ust bitlerini tasimali. SQ=1'de IOA'lar
 * ilk noktadan baslayarak ardisik olmalidir. */
static bool is_point_encodable(uint32_t ioa, uint8_t quality, uint32_t first_ioa, size_t point_index,
                               bool is_sequence)
{
    if ((ioa > IOA_MAX) || ((quality & (uint8_t)~SIQ_QUALITY_MASK) != 0U)) {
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

iec104_asdu_single_point_status_t iec104_asdu_parse_single_points(const iec104_asdu_header_result_t *header,
                                                                 iec104_single_point_t *points,
                                                                 size_t point_capacity)
{
    if (points == NULL) {
        return IEC104_ASDU_SINGLE_POINT_INVALID_ARGUMENT;
    }

    uint32_t first_ioa = 0U;
    iec104_asdu_single_point_status_t status =
        validate_single_points(header, point_capacity, IEC104_ASDU_TYPE_M_SP_NA_1, SIQ_LEN, &first_ioa);
    if (status != IEC104_ASDU_SINGLE_POINT_OK) {
        return status;
    }

    const uint8_t *payload_ptr = header->payload + (header->is_sequence ? IEC104_IOA_LEN : 0U);
    for (size_t point_index = 0U; point_index < header->object_count; point_index++)
    {
        uint32_t ioa;

        if (header->is_sequence)
        {
            ioa = first_ioa + (uint32_t)point_index;
        }
        else
        {
            ioa = iec104_frame_read_ioa(payload_ptr);
            payload_ptr += IEC104_IOA_LEN;
        }

        uint8_t siq = *payload_ptr++;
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
    iec104_asdu_single_point_status_t status = validate_single_points(header, point_capacity,
                                                                    IEC104_ASDU_TYPE_M_SP_TB_1,
                                                                    SIQ_LEN + CP56TIME2A_LEN, &first_ioa);
    if (status != IEC104_ASDU_SINGLE_POINT_OK) {
        return status;
    }

    const uint8_t *payload_ptr = header->payload + (header->is_sequence ? IEC104_IOA_LEN : 0U);
    for (size_t point_index = 0U; point_index < header->object_count; point_index++)
    {
        uint32_t ioa;
        if (header->is_sequence)
        {
            ioa = first_ioa + (uint32_t)point_index;
        }
        else
        {
            ioa = iec104_frame_read_ioa(payload_ptr);
            payload_ptr += IEC104_IOA_LEN;
        }

        /* SQ yalniz IOA'yi etkiler. Her SIQ'dan sonra o noktaya ait zaman etiketi gelir. */
        uint8_t siq = *payload_ptr++;
        iec104_cp56time2a_t timestamp = parse_cp56time2a(payload_ptr);
        payload_ptr += CP56TIME2A_LEN;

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

size_t iec104_asdu_build_single_points(const iec104_asdu_header_result_t *header,
                                       const iec104_single_point_t *points, size_t point_count,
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
            write_ioa(&asdu[byte_index], points[point_index].ioa);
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

size_t iec104_asdu_build_timed_single_points(const iec104_asdu_header_result_t *header,
                                             const iec104_timed_single_point_t *points, size_t point_count,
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
                                  are_cp56time2a_fields_valid(timestamp));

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

    size_t body_len   = ioa_bytes + (point_count * (SIQ_LEN + CP56TIME2A_LEN));
    size_t byte_index = start_asdu(&fields, body_len, asdu, asdu_size);
    if (byte_index == 0U) {
        return 0U;
    }

    /* Adim 3: Nesneler teldeki sirayla yazilir. */
    for (size_t point_index = 0U; point_index < point_count; point_index++)
    {
        if (!header->is_sequence || (point_index == 0U))
        {
            write_ioa(&asdu[byte_index], points[point_index].ioa);
            byte_index += IEC104_IOA_LEN;
        }

        asdu[byte_index] = (uint8_t)(points[point_index].quality |
                                     (points[point_index].value ? SIQ_VALUE_BIT : 0U));
        byte_index++;
        encode_cp56time2a(&points[point_index].timestamp, &asdu[byte_index]);
        byte_index += CP56TIME2A_LEN;
    }

    CSLOG("IEC104 M_SP_TB_1: Kodlandi, COT=%u SQ=%u nesne=%u\r\n", (unsigned int)header->cause,
          (unsigned int)header->is_sequence, (unsigned int)point_count);

    return byte_index;
}

/*** end of file ***/

