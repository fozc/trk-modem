/*
 * iec104_port.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Tasima, zaman ve tek komut portunun uygulamaya uyarlanacak baslangic islevleri.
 */

#include "iec104_port.h"

bool iec104_send_frame(void *tx_context, const uint8_t *frame, size_t frame_len)
{
    (void)tx_context;
    (void)frame;
    (void)frame_len;

    return false;
}

/* Bu govde port edilirken monoton milisaniye sayacina baglanir. */
uint32_t iec104_get_uptime_ms(void)
{
    return 0U;
}

/* Bu govde port edilirken uygulamanin tek komut IOA listesine ve cakisma denetimine baglanir. */
bool iec104_is_c_sc_na_1_supported(uint32_t ioa)
{
    (void)ioa;

    return false;
}

/* Bu govde port edilirken IOA'ya gore role, dijital cikis veya diger islemlere baglanir. */
bool iec104_execute_c_sc_na_1(uint32_t ioa, bool value)
{
    (void)ioa;
    (void)value;

    return false;
}

/* Bu govde port edilirken urunun RTC okumasina (cp56time2a_now ile ayni kaynak) baglanir. */
iec104_cp56time2a_t iec104_get_clock(void)
{
    iec104_cp56time2a_t time = { .status = IEC104_CP56TIME2A_SOURCE_INVALID };

    return time;
}

/* Bu govde port edilirken urunun RTC esitleme islevine (rtc_sync_with_source) baglanir. */
bool iec104_set_clock(const iec104_cp56time2a_t *time)
{
    (void)time;

    return false;
}

/* Bu govde port edilirken urunun destekledigi sorgu gruplarina baglanir. Sablon hicbir grubu desteklemez. */
bool iec104_is_interrogation_supported(uint8_t qoi)
{
    (void)qoi;

    return false;
}

/* Bu govde port edilirken urunun destekledigi gruplarin veri kumelerine baglanir. Sablon veri gondermez. */
iec104_interrogation_data_status_t iec104_build_interrogation_asdu(const iec104_interrogation_request_t *request,
                                                                   uint8_t *asdu, size_t asdu_size,
                                                                   size_t *asdu_len)
{
    (void)request;
    (void)asdu;
    (void)asdu_size;
    (void)asdu_len;

    return IEC104_INTERROGATION_DATA_END;
}

/* Bu govde port edilirken urunun baglanti olaylarina (soket kapatma, reset, replay sayaci) baglanir. */
void iec104_handle_event(iec104_port_event_t event)
{
    (void)event;
}

/*** end of file ***/

