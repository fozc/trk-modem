/*
 * iec104_port.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Tasima ve zaman portunun uygulamaya uyarlanacak baslangic islevleri.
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
uint32_t iec104_get_time_ms(void)
{
    return 0U;
}

/*** end of file ***/

