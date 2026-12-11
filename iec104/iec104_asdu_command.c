/*
 * iec104_asdu_command.c
 *
 *  Created on: Dec 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Komut ASDU basligini denetler ve C_IC_NA_1 ile C_SC_NA_1 nesnelerini cozer.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_asdu_command.h"

#include "console_logger_config.h"

/* Tipe gore govde boylari: IOA[3] ve tipe ozel alanlar. */
#define C_TS_TA_1_BODY_LEN       12U
#define CLOCK_SYNC_BODY_LEN      (IEC104_IOA_LEN + IEC104_CP56TIME2A_LEN)
#define RESET_PROCESS_BODY_LEN   (IEC104_IOA_LEN + 1U)
#define INTERROGATION_BODY_LEN   4U
#define SINGLE_COMMAND_BODY_LEN  4U

/* SCO alanindaki bitler. */
#define SCO_VALUE_BIT            0x01U
#define SCO_RESERVED_BIT         0x02U
#define SCO_QUALIFIER_MASK       0x1FU
#define SCO_QUALIFIER_SHIFT      2U
#define SCO_SELECT_BIT           0x80U

/* Cozuculer public oldugu icin baslik, tip ve tek nesne kosulu yeniden denetlenir. */
static bool is_single_object_of_type(const iec104_asdu_header_result_t *header, iec104_asdu_type_t type_id)
{
    return (header != NULL) && (header->status == IEC104_ASDU_HEADER_OK) && (header->payload != NULL) &&
           (header->type_id == (uint8_t)type_id) && (header->object_count == 1U);
}

bool iec104_asdu_validate_command_header(const iec104_asdu_header_result_t *header)
{
    if ((header == NULL) || (header->status != IEC104_ASDU_HEADER_OK)) {
        return false;
    }

    switch (header->type_id)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:
        case IEC104_ASDU_TYPE_C_DC_NA_1:
        case IEC104_ASDU_TYPE_C_IC_NA_1:
        case IEC104_ASDU_TYPE_C_CS_NA_1:
        case IEC104_ASDU_TYPE_C_RP_NA_1:
        case IEC104_ASDU_TYPE_C_TS_TA_1:
        break;

        default:
            /* Tip destegi, oturum kabulunden sonra belli olur. */

            return true;
    }

    if (header->object_count != 1U)
    {
        CSLOG_WARN("IEC104 ASDU: Komut tek nesne bekliyor, tip=%u nesne=%u\r\n",
                   (unsigned int)header->type_id, (unsigned int)header->object_count);

        return false;
    }

    /* Bu tipte IOA[3], TSC[2] ve CP56Time2a[7] oturumdan once denetlenir. */
    if ((header->type_id == IEC104_ASDU_TYPE_C_TS_TA_1) &&
        (header->is_sequence || (header->payload_len != C_TS_TA_1_BODY_LEN)))
    {
        CSLOG_WARN("IEC104 ASDU: C_TS_TA_1 icin SQ=0 ve 12 bayt govde gerekli\r\n");

        return false;
    }

    return true;
}

iec104_asdu_interrogation_result_t iec104_asdu_parse_interrogation(const iec104_asdu_header_result_t *header)
{
    iec104_asdu_interrogation_result_t result = { .status = IEC104_ASDU_COMMAND_INVALID_ARGUMENT };

    if (!is_single_object_of_type(header, IEC104_ASDU_TYPE_C_IC_NA_1)) {
        return result;
    }

    if (header->payload_len != INTERROGATION_BODY_LEN)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_LENGTH;
        CSLOG_WARN("IEC104 C_IC_NA_1: Govde boyu gecersiz, 4 bayt bekleniyor\r\n");

        return result;
    }

    /* Bilgi nesnesinde uc baytlik IOA'yi bir baytlik QOI izler. */
    uint32_t ioa = iec104_frame_read_ioa(header->payload);

    if (ioa != 0U)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_IOA;
        CSLOG_WARN("IEC104 C_IC_NA_1: IOA sifir olmali, gelen=0x%06lX\r\n", (unsigned long)ioa);

        return result;
    }

    /* QOI teldeki degeriyle dondurulur. Sorgu grubunu uygulama degerlendirir. */
    result.status = IEC104_ASDU_COMMAND_OK;
    result.ioa    = ioa;
    result.qoi    = header->payload[IEC104_IOA_LEN];
    CSLOG("IEC104 C_IC_NA_1: IOA=%lu QOI=%u\r\n", (unsigned long)result.ioa, (unsigned int)result.qoi);

    return result;
}

iec104_asdu_single_command_result_t iec104_asdu_parse_single_command(const iec104_asdu_header_result_t *header)
{
    iec104_asdu_single_command_result_t result = { .status = IEC104_ASDU_COMMAND_INVALID_ARGUMENT };

    if (!is_single_object_of_type(header, IEC104_ASDU_TYPE_C_SC_NA_1)) {
        return result;
    }

    if (header->payload_len != SINGLE_COMMAND_BODY_LEN)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_LENGTH;
        CSLOG_WARN("IEC104 C_SC_NA_1: Govde boyu gecersiz, 4 bayt bekleniyor\r\n");

        return result;
    }

    /* Tek nesnede SQ degerinden bagimsiz olarak uc bayt IOA'yi SCO izler. */
    uint8_t sco = header->payload[IEC104_IOA_LEN];

    result.status          = IEC104_ASDU_COMMAND_OK;
    result.ioa             = iec104_frame_read_ioa(header->payload);
    result.qualifier       = (sco >> SCO_QUALIFIER_SHIFT) & SCO_QUALIFIER_MASK;
    result.value           = (sco & SCO_VALUE_BIT) != 0U;
    result.is_select       = (sco & SCO_SELECT_BIT) != 0U;
    result.is_reserved_set = (sco & SCO_RESERVED_BIT) != 0U;
    CSLOG("IEC104 C_SC_NA_1: IOA=%lu deger=%u QU=%u select=%u reserved=%u\r\n", (unsigned long)result.ioa,
          (unsigned int)result.value, (unsigned int)result.qualifier, (unsigned int)result.is_select,
          (unsigned int)result.is_reserved_set);

    return result;
}

iec104_asdu_test_command_result_t iec104_asdu_parse_test_command(const iec104_asdu_header_result_t *header)
{
    iec104_asdu_test_command_result_t result = { .status = IEC104_ASDU_COMMAND_INVALID_ARGUMENT };

    if (!is_single_object_of_type(header, IEC104_ASDU_TYPE_C_TS_TA_1)) {
        return result;
    }

    if (header->is_sequence || (header->payload_len != C_TS_TA_1_BODY_LEN))
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_LENGTH;
        CSLOG_WARN("IEC104 C_TS_TA_1: SQ=0 ve 12 bayt govde bekleniyor\r\n");

        return result;
    }

    /* Govde: IOA[3], TSC[2], CP56Time2a[7]. Yalniz IOA denetlenir; yanit govdeyi aynen geri gonderir. */
    result.ioa = iec104_frame_read_ioa(header->payload);

    if (result.ioa != 0U)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_IOA;
        CSLOG_WARN("IEC104 C_TS_TA_1: IOA sifir olmali, gelen=0x%06lX\r\n", (unsigned long)result.ioa);

        return result;
    }

    result.status = IEC104_ASDU_COMMAND_OK;
    CSLOG("IEC104 C_TS_TA_1: Test komutu cozuldu, IOA=0\r\n");

    return result;
}

iec104_asdu_clock_sync_result_t iec104_asdu_parse_clock_sync(const iec104_asdu_header_result_t *header)
{
    iec104_asdu_clock_sync_result_t result = { .status = IEC104_ASDU_COMMAND_INVALID_ARGUMENT };

    if (!is_single_object_of_type(header, IEC104_ASDU_TYPE_C_CS_NA_1)) {
        return result;
    }

    if (header->payload_len != CLOCK_SYNC_BODY_LEN)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_LENGTH;
        CSLOG_WARN("IEC104 C_CS_NA_1: Govde boyu gecersiz, 10 bayt bekleniyor\r\n");

        return result;
    }

    /* Govde: IOA[3], CP56Time2a[7]. */
    result.ioa = iec104_frame_read_ioa(header->payload);

    if (result.ioa != 0U)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_IOA;
        CSLOG_WARN("IEC104 C_CS_NA_1: IOA sifir olmali, gelen=0x%06lX\r\n", (unsigned long)result.ioa);

        return result;
    }

    result.status = IEC104_ASDU_COMMAND_OK;
    result.time   = iec104_frame_parse_cp56time2a(&header->payload[IEC104_IOA_LEN]);
    CSLOG("IEC104 C_CS_NA_1: %02u.%02u.%02u %02u:%02u:%02u.%03u zaman durumu=%u\r\n",
          (unsigned int)result.time.day, (unsigned int)result.time.month, (unsigned int)result.time.year,
          (unsigned int)result.time.hour, (unsigned int)result.time.minute,
          (unsigned int)(result.time.milliseconds / 1000U), (unsigned int)(result.time.milliseconds % 1000U),
          (unsigned int)result.time.status);

    return result;
}

iec104_asdu_reset_process_result_t iec104_asdu_parse_reset_process(const iec104_asdu_header_result_t *header)
{
    iec104_asdu_reset_process_result_t result = { .status = IEC104_ASDU_COMMAND_INVALID_ARGUMENT };

    if (!is_single_object_of_type(header, IEC104_ASDU_TYPE_C_RP_NA_1)) {
        return result;
    }

    if (header->payload_len != RESET_PROCESS_BODY_LEN)
    {
        result.status = IEC104_ASDU_COMMAND_INVALID_LENGTH;
        CSLOG_WARN("IEC104 C_RP_NA_1: 4 bayt govde bekleniyor, gelen=%u\r\n", (unsigned int)header->payload_len);

        return result;
    }

    /* Govde: IOA[3], QRP[1]. */
    result.ioa    = iec104_frame_read_ioa(header->payload);
    result.qrp    = header->payload[IEC104_IOA_LEN];
    result.status = IEC104_ASDU_COMMAND_OK;
    CSLOG("IEC104 C_RP_NA_1: Reset komutu cozuldu, IOA=0x%06lX QRP=%u\r\n", (unsigned long)result.ioa,
          (unsigned int)result.qrp);

    return result;
}

/*** end of file ***/
