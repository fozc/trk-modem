/*
 * iec104_frame.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * APCI kontrol alanini ve ASDU basligini dogrular ve cozer.
 */

#include "iec104_frame.h"

#include "iec104_log.h"

#include <string.h>

/* Kontrol alaninin ilk baytinda bicim bitleri ve N(R) alt baytinda ayrilmis bit. */
#define I_FORMAT_BIT       0x01U
#define FORMAT_MASK        0x03U
#define RESERVED_BIT       0x01U

/* ASDU basligindaki VSQ bitleri. */
#define VSQ_COUNT_MASK     0x7FU
#define VSQ_SEQUENCE_BIT   0x80U
#define CA_LOW_BYTE_MASK   0xFFU

/* CP56Time2a: ms[0..1], IV[2] bit 7, SU[3] bit 7, haftanin gunu[4] bit 5..7. */
#define CP56TIME2A_IV_BIT        0x80U
#define CP56TIME2A_SU_BIT        0x80U
#define CP56TIME2A_MINUTE_MASK   0x3FU
#define CP56TIME2A_HOUR_MASK     0x1FU
#define CP56TIME2A_DAY_MASK      0x1FU
#define CP56TIME2A_WEEKDAY_POS   5U
#define CP56TIME2A_MONTH_MASK    0x0FU
#define CP56TIME2A_YEAR_MASK     0x7FU

/* Baslangic baytini RX dogrular. Cozulen kontrol alanini oturum isler. */
iec104_apci_result_t iec104_frame_parse_apci(const uint8_t *apdu, size_t apdu_len)
{
    iec104_apci_result_t result = { .status = IEC104_APCI_INVALID_ARGUMENT };

    if (apdu == NULL) {
        return result;
    }

    result.status = IEC104_APCI_INVALID_LENGTH;
    if ((apdu_len < IEC104_APCI_LEN) || (apdu_len > IEC104_APDU_MAX_LEN))
    {
        IEC104_LOG_WARN("IEC104 APCI: APDU boyu gecersiz, beklenen=6..255 bayt\r\n");

        return result;
    }

    if (apdu_len != (size_t)apdu[1] + IEC104_APDU_PREFIX_LEN)
    {
        IEC104_LOG_WARN("IEC104 APCI: APDU boyu uzunluk alaniyla uyusmuyor, gelen=%u uzunluk_alani=%u\r\n",
                        (unsigned int)apdu_len, (unsigned int)apdu[1]);

        return result;
    }

    const uint8_t *control = &apdu[IEC104_APDU_PREFIX_LEN];
    bool is_i_format       = (control[0] & I_FORMAT_BIT) == 0U;
    bool is_s_format       = (control[0] & FORMAT_MASK) == IEC104_S_FORMAT_CODE;

    if ((is_i_format && (apdu_len < (IEC104_APCI_LEN + IEC104_ASDU_HEADER_LEN))) ||
        (!is_i_format && (apdu_len != IEC104_APCI_LEN)))
    {
        IEC104_LOG_WARN("IEC104 APCI: Kontrol bicimine uymayan APDU boyu, kontrol=0x%02X boy=%u\r\n",
                        (unsigned int)control[0], (unsigned int)apdu_len);

        return result;
    }

    result.status = IEC104_APCI_INVALID_CONTROL;
    if (is_i_format || is_s_format)
    {
        if ((control[2] & RESERVED_BIT) != 0U)
        {
            IEC104_LOG_WARN("IEC104 APCI: N(R) alaninda ayrilmis bit 1\r\n");

            return result;
        }

        if (is_s_format && ((control[0] != IEC104_S_FORMAT_CODE) || (control[1] != 0U)))
        {
            IEC104_LOG_WARN("IEC104 APCI: S cercevesinde ayrilmis kontrol bitleri sifir degil\r\n");

            return result;
        }

        result.receive_sequence = (uint16_t)((((uint32_t)control[3] << 8U) | control[2]) >> 1U);
        if (is_i_format)
        {
            result.format        = IEC104_APCI_I;
            result.send_sequence = (uint16_t)((((uint32_t)control[1] << 8U) | control[0]) >> 1U);
            IEC104_LOG("IEC104 APCI: I ns=%u nr=%u\r\n", (unsigned int)result.send_sequence,
                       (unsigned int)result.receive_sequence);
        }
        else
        {
            result.format = IEC104_APCI_S;
            IEC104_LOG("IEC104 APCI: S nr=%u\r\n", (unsigned int)result.receive_sequence);
        }

        result.status = IEC104_APCI_OK;

        return result;
    }

    if ((control[1] != 0U) || (control[2] != 0U) || (control[3] != 0U))
    {
        IEC104_LOG_WARN("IEC104 APCI: U cercevesinde ayrilmis kontrol baytlari sifir degil\r\n");

        return result;
    }

    /* U biciminde yalniz alti tanimli kontrol degeri gecerlidir. Ad yalniz log icindir. */
    const char *command_name = NULL;
    switch (control[0])
    {
        case IEC104_U_STARTDT_ACT:
            command_name = "STARTDT_ACT";
        break;

        case IEC104_U_STARTDT_CON:
            command_name = "STARTDT_CON";
        break;

        case IEC104_U_STOPDT_ACT:
            command_name = "STOPDT_ACT";
        break;

        case IEC104_U_STOPDT_CON:
            command_name = "STOPDT_CON";
        break;

        case IEC104_U_TESTFR_ACT:
            command_name = "TESTFR_ACT";
        break;

        case IEC104_U_TESTFR_CON:
            command_name = "TESTFR_CON";
        break;

        default:
            IEC104_LOG_WARN("IEC104 APCI: Gecersiz U komutu, kontrol=0x%02X\r\n", (unsigned int)control[0]);

            return result;
    }

    IEC104_LOG("IEC104 APCI: U %s\r\n", command_name);
    (void)command_name;     /* Yalniz logda kullanilir; log kapaliyken makro kalkar. */
    result.status    = IEC104_APCI_OK;
    result.format    = IEC104_APCI_U;
    result.u_command = (iec104_u_command_t)control[0];

    return result;
}

iec104_asdu_header_t iec104_frame_parse_asdu_header(const uint8_t *asdu, size_t asdu_len)
{
    iec104_asdu_header_t result = { .status = IEC104_ASDU_HEADER_INVALID_ARGUMENT };

    if (asdu == NULL) {
        return result;
    }

    if ((asdu_len < IEC104_ASDU_HEADER_LEN) || (asdu_len > IEC104_ASDU_MAX_LEN))
    {
        result.status = IEC104_ASDU_HEADER_INVALID_LENGTH;
        IEC104_LOG_WARN("IEC104 ASDU: Boy gecersiz, beklenen=6..249 bayt\r\n");

        return result;
    }

    /* APCI'den sonraki ilk alti bayt: Type ID, VSQ, COT, OA ve iki baytlik CA. */
    uint8_t vsq          = asdu[1];
    uint8_t cot          = asdu[2];
    uint8_t object_count = vsq & VSQ_COUNT_MASK;
    if (object_count == 0U)
    {
        result.status = IEC104_ASDU_HEADER_INVALID_COUNT;
        IEC104_LOG_WARN("IEC104 ASDU: Nesne sayisi sifir, type=%u\r\n", (unsigned int)asdu[0]);

        return result;
    }

    result.status             = IEC104_ASDU_HEADER_OK;
    result.type_id            = asdu[0];
    result.object_count       = object_count;
    result.is_sequence        = (vsq & VSQ_SEQUENCE_BIT) != 0U;
    result.cause              = cot & IEC104_COT_CAUSE_MASK;
    result.is_test            = (cot & IEC104_COT_TEST_BIT) != 0U;
    result.is_negative        = (cot & IEC104_COT_NEGATIVE_BIT) != 0U;
    result.originator_address = asdu[3];
    result.common_address     = (uint16_t)(((uint32_t)asdu[5] << 8U) | asdu[4]);

    /* Govde ayni tamponda kalir. Sonraki katman tipe gore burada okumaya baslar. */
    result.payload     = &asdu[IEC104_ASDU_HEADER_LEN];
    result.payload_len = asdu_len - IEC104_ASDU_HEADER_LEN;

    IEC104_LOG("IEC104 ASDU: type=%u count=%u sq=%u cot=%u test=%u pn=%u oa=%u ca=%u\r\n",
               (unsigned int)result.type_id, (unsigned int)result.object_count, (unsigned int)result.is_sequence,
               (unsigned int)result.cause, (unsigned int)result.is_test, (unsigned int)result.is_negative,
               (unsigned int)result.originator_address, (unsigned int)result.common_address);

    return result;
}

bool iec104_frame_build_asdu(const iec104_asdu_header_t *header, uint8_t *asdu, size_t asdu_size,
                             size_t *asdu_len)
{
    if ((header == NULL) || (asdu == NULL) || (asdu_len == NULL)) {
        return false;
    }

    if ((header->payload == NULL) && (header->payload_len != 0U)) {
        return false;
    }

    /* Nesne sayisi cozucudeki gibi 1..127 araligindadir; sifir sayili ASDU karsi tarafta reddedilir. */
    if ((header->cause > IEC104_COT_CAUSE_MASK) || (header->object_count == 0U) ||
        (header->object_count > VSQ_COUNT_MASK))
    {
        return false;
    }

    /* Govde boyu ust sinirla karsilastirilarak toplamada tasma onlenir. */
    if (header->payload_len > (IEC104_ASDU_MAX_LEN - IEC104_ASDU_HEADER_LEN)) {
        return false;
    }

    size_t total_len = IEC104_ASDU_HEADER_LEN + header->payload_len;
    if (total_len > asdu_size) {
        return false;
    }

    uint8_t vsq = header->object_count;
    if (header->is_sequence) {
        vsq |= VSQ_SEQUENCE_BIT;
    }

    uint8_t cot = header->cause;
    if (header->is_negative) {
        cot |= IEC104_COT_NEGATIVE_BIT;
    }

    if (header->is_test) {
        cot |= IEC104_COT_TEST_BIT;
    }

    asdu[0] = header->type_id;
    asdu[1] = vsq;
    asdu[2] = cot;
    asdu[3] = header->originator_address;
    asdu[4] = (uint8_t)(header->common_address & CA_LOW_BYTE_MASK);
    asdu[5] = (uint8_t)(header->common_address >> 8U);
    if (header->payload_len != 0U) {
        (void)memcpy(&asdu[IEC104_ASDU_HEADER_LEN], header->payload, header->payload_len);
    }

    *asdu_len = total_len;
    IEC104_LOG("IEC104 ASDU: Kodlandi type=%u cot=%u pn=%u len=%u\r\n", (unsigned int)header->type_id,
               (unsigned int)header->cause, (unsigned int)header->is_negative, (unsigned int)total_len);

    return true;
}

iec104_cp56time2a_t iec104_frame_parse_cp56time2a(const uint8_t *data)
{
    /* Ilk iki bayt dakika icindeki milisaniyeyi, kalan baytlar takvim alanlarini tasir. */
    iec104_cp56time2a_t timestamp = {
        .status       = IEC104_CP56TIME2A_VALID,
        .milliseconds = (uint16_t)((uint32_t)data[0] | ((uint32_t)data[1] << 8U)),
        .minute       = data[2] & CP56TIME2A_MINUTE_MASK,
        .hour         = data[3] & CP56TIME2A_HOUR_MASK,
        .day          = data[4] & CP56TIME2A_DAY_MASK,
        .day_of_week  = data[4] >> CP56TIME2A_WEEKDAY_POS,
        .month        = data[5] & CP56TIME2A_MONTH_MASK,
        .year         = data[6] & CP56TIME2A_YEAR_MASK,
        .summer_time  = (data[3] & CP56TIME2A_SU_BIT) != 0U
    };

    /* Kaynak saati gecersizse takvim alanlari sifir olarak gelebilir. */
    if ((data[2] & CP56TIME2A_IV_BIT) != 0U) {
        timestamp.status = IEC104_CP56TIME2A_SOURCE_INVALID;
    } else if (!iec104_frame_is_cp56time2a_valid(&timestamp)) {
        timestamp.status = IEC104_CP56TIME2A_INVALID_FIELDS;
    } else {
        /* Zaman gecerli. */
    }

    return timestamp;
}

bool iec104_frame_is_cp56time2a_valid(const iec104_cp56time2a_t *timestamp)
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

void iec104_frame_write_cp56time2a(const iec104_cp56time2a_t *timestamp, uint8_t *data)
{
    /* Gecersiz kaynak saati eski urunle ayni bicimde yazilir: alanlar sifir, IV=1, SU=0. */
    if (timestamp->status == IEC104_CP56TIME2A_SOURCE_INVALID)
    {
        (void)memset(data, 0, IEC104_CP56TIME2A_LEN);
        data[2] = CP56TIME2A_IV_BIT;

        return;
    }

    data[0] = (uint8_t)(timestamp->milliseconds & 0xFFU);
    data[1] = (uint8_t)(timestamp->milliseconds >> 8U);
    data[2] = timestamp->minute;
    data[3] = (uint8_t)(timestamp->hour | (timestamp->summer_time ? CP56TIME2A_SU_BIT : 0U));
    data[4] = (uint8_t)(timestamp->day | (uint8_t)(timestamp->day_of_week << CP56TIME2A_WEEKDAY_POS));
    data[5] = timestamp->month;
    data[6] = timestamp->year;
}

/*** end of file ***/
