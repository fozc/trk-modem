/*
 * iec104_rx.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * TCP baytlarindan APDU toplar ve APDU'yu APCI, oturum ve komut cozumleme adimlarindan sirayla gecirir.
 */

#define CSLOG_MODULE LOG_MOD_IEC104

#include "iec104_rx.h"

#include "console_logger_config.h"

#include <string.h>

/* Uzunluk alaninin sinirlari: yalniz kontrol alani ile en buyuk APDU arasi. */
#define LENGTH_FIELD_MIN  IEC104_CONTROL_LEN
#define LENGTH_FIELD_MAX  (IEC104_APDU_MAX_LEN - IEC104_APDU_PREFIX_LEN)

/* Bayt birlestirme adiminin sonucu. frame_len yalniz COMPLETE ile sifirdan buyuktur. */
typedef struct
{
    iec104_rx_status_t status;
    size_t             consumed;
    size_t             frame_len;
} frame_result_t;

/*
 * Adim 1: TCP parcalari bir APDU tamamlanana kadar rx->buffer icinde birikir.
 * Hatali baslangic veya uzunlukta consumed hatali bayti da sayar ve alici FRAMESTART'a doner.
 * Ayni girdideki sonraki APDU'ya dokunulmaz; cagiran data + consumed ile devam eder.
 */
static frame_result_t receive_frame(iec104_rx_t *rx, const uint8_t *data, size_t length)
{
    frame_result_t result     = { .status = IEC104_RX_INCOMPLETE };
    const uint8_t  *data_ptr  = data;
    size_t         bytes_left = length;

    if ((rx == NULL) || ((data == NULL) && (length != 0U)))
    {
        result.status = IEC104_RX_INVALID_ARGUMENT;

        return result;
    }

    while ((bytes_left > 0U) && (result.status == IEC104_RX_INCOMPLETE))
    {
        size_t bytes_read;
        switch (rx->state)
        {
            case FRAMESTART:
            {
                uint8_t start_byte = *data_ptr++;
                bytes_read = 1U;
                if (start_byte == IEC104_START_BYTE)
                {
                    rx->buffer[0]    = start_byte;
                    rx->received_len = 1U;
                    rx->state        = FRAMELENGTH;
                }
                else
                {
                    result.status = IEC104_RX_INVALID_START;
                    CSLOG_WARN("IEC104 RX: Gecersiz APDU baslangici, gelen=0x%02X beklenen=0x68\r\n",
                               (unsigned int)start_byte);
                }
            }
            break;

            case FRAMELENGTH:
            {
                /* Uzunluk bayti dort kontrol baytini ve varsa ASDU'yu sayar. */
                uint8_t length_field = *data_ptr++;
                bytes_read = 1U;
                if ((length_field < LENGTH_FIELD_MIN) || (length_field > LENGTH_FIELD_MAX))
                {
                    result.status = IEC104_RX_INVALID_LENGTH;
                    CSLOG_WARN("IEC104 RX: Gecersiz APDU uzunlugu, gelen=%u beklenen=%u..%u\r\n",
                               (unsigned int)length_field, LENGTH_FIELD_MIN, LENGTH_FIELD_MAX);
                }
                else
                {
                    rx->buffer[1]    = length_field;
                    rx->received_len = IEC104_APDU_PREFIX_LEN;
                    rx->expected_len = (size_t)length_field + IEC104_APDU_PREFIX_LEN;
                    rx->state        = FRAMEBODY;
                }
            }
            break;

            case FRAMEBODY:
            {
                bytes_read = rx->expected_len - rx->received_len;
                if (bytes_read > bytes_left) {
                    bytes_read = bytes_left;
                }

                (void)memcpy(&rx->buffer[rx->received_len], data_ptr, bytes_read);
                rx->received_len += bytes_read;
                data_ptr         += bytes_read;

                if (rx->received_len == rx->expected_len)
                {
                    result.status    = IEC104_RX_COMPLETE;
                    result.frame_len = rx->expected_len;
                    CSLOG("IEC104 RX: APDU tamam, %u bayt\r\n", (unsigned int)result.frame_len);
                }
            }
            break;

            default:
                bytes_read    = 0U;
                result.status = IEC104_RX_INVALID_ARGUMENT;
                CSLOG_ERR("IEC104 RX: Gecersiz alici durumu\r\n");
            break;
        }

        bytes_left -= bytes_read;
    }

    result.consumed = length - bytes_left;
    if (result.status != IEC104_RX_INCOMPLETE)
    {
        rx->state        = FRAMESTART;
        rx->received_len = 0U;
        rx->expected_len = 0U;

        return result;
    }

    if (result.consumed > 0U)
    {
        if (rx->state == FRAMELENGTH)
        {
            CSLOG("IEC104 RX: APDU uzunluk bayti bekleniyor\r\n");
        }
        else
        {
            CSLOG("IEC104 RX: APDU eksik, %u/%u bayt alindi\r\n",
                  (unsigned int)rx->received_len, (unsigned int)rx->expected_len);
        }
    }

    return result;
}

iec104_rx_result_t iec104_rx_process(iec104_rx_t *rx, iec104_session_t *session,
                                              const uint8_t *data, size_t length)
{
    iec104_rx_result_t result = {
        .rx_status   = IEC104_RX_INVALID_ARGUMENT,
        .apci        = { .status = IEC104_APCI_INVALID_ARGUMENT },
        .asdu_header = { .status = IEC104_ASDU_HEADER_INVALID_ARGUMENT },
        .asdu_type   = IEC104_ASDU_TYPE_NONE
    };

    if ((session == NULL) || (rx == NULL) || ((data == NULL) && (length != 0U))) {
        return result;
    }

    if (session->state == IEC104_SESSION_CLOSED)
    {
        result.consumed  = length;
        result.rx_status = IEC104_RX_DISCARDED;

        return result;
    }

    frame_result_t received = receive_frame(rx, data, length);
    result.consumed  = received.consumed;
    result.rx_status = received.status;
    if ((received.status == IEC104_RX_INVALID_START) || (received.status == IEC104_RX_INVALID_LENGTH)) {
        iec104_session_close(session, IEC104_SESSION_CLOSE_INVALID_FRAME);
    }

    if (received.status != IEC104_RX_COMPLETE) {
        return result;
    }

    /* Adim 2: Tam APDU'nun kontrol alani, I cercevesinde ASDU basligi cozulur. */
    result.apci = iec104_frame_parse_apci(rx->buffer, received.frame_len);
    bool is_i_frame = (result.apci.status == IEC104_APCI_OK) && (result.apci.format == IEC104_APCI_I);
    if (is_i_frame)
    {
        /* Komut basligi, I cercevesi alim sirasini ilerletmeden once dogrulanir. */
        result.asdu_header = iec104_frame_parse_asdu_header(&rx->buffer[IEC104_APCI_LEN],
                                                      received.frame_len - IEC104_APCI_LEN);
        if (!iec104_asdu_validate_command_header(&result.asdu_header))
        {
            iec104_session_close(session, IEC104_SESSION_CLOSE_INVALID_FRAME);

            return result;
        }
    }

    /* Adim 3: Oturum turun t1 kararini verir, sira numaralarini ve kontrol isteklerini isler, bekleyen
     * onaylari ikinci t1 karari vermeden gonderir. */
    result.session_result = iec104_session_handle_apci(session, &result.apci);
    if (session->state != IEC104_SESSION_CLOSED) {
        iec104_session_send_pending(session);
    }

    if ((session->state == IEC104_SESSION_CLOSED) ||
        (result.session_result != IEC104_SESSION_ACCEPTED) || !is_i_frame)
    {
        return result;
    }

    /* Adim 4: Onceki komutun yaniti bekleyen gonderimden sonra hala yuvadaysa yeni komut uygulamaya verilmez. */
    if (session->reply_len != 0U)
    {
        CSLOG_ERR("IEC104 RX: Onceki komut yaniti gonderilemedi, yeni I cercevesi islenmiyor\r\n");
        iec104_session_close(session, IEC104_SESSION_CLOSE_REPLY_OVERLOAD);

        return result;
    }

    /* Adim 5: Bu satirdan sonra ASDU hatalari kabul edilmis I cercevesinin sirasini degistirmez.
     * Type ID bayti enum'a dogrudan atanir; enum 0..256 araligini tasir, listede olmayan tip (0 dahil) default'a
     * duser. */
    result.asdu_type = (iec104_asdu_type_t)result.asdu_header.type_id;

    switch (result.asdu_type)
    {
        case IEC104_ASDU_TYPE_C_SC_NA_1:
        {
            result.asdu.single_command = iec104_asdu_parse_single_command(&result.asdu_header);
        }
        break;

        case IEC104_ASDU_TYPE_C_IC_NA_1:
        {
            result.asdu.interrogation = iec104_asdu_parse_interrogation(&result.asdu_header);
        }
        break;

        case IEC104_ASDU_TYPE_C_TS_TA_1:
        {
            result.asdu.test_command = iec104_asdu_parse_test_command(&result.asdu_header);
        }
        break;

        case IEC104_ASDU_TYPE_C_CS_NA_1:
        {
            result.asdu.clock_sync = iec104_asdu_parse_clock_sync(&result.asdu_header);
        }
        break;

        case IEC104_ASDU_TYPE_C_RP_NA_1:
        {
            result.asdu.reset_process = iec104_asdu_parse_reset_process(&result.asdu_header);
        }
        break;

        default:
        {
            CSLOG_WARN("IEC104 RX: ASDU tipi desteklenmiyor, tip=%u\r\n", (unsigned int)result.asdu_header.type_id);
        }
        break;
    }

    return result;
}

/*** end of file ***/
