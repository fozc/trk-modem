/*
 * test_iec104_port.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Bos tasima portunun TX sonucunu sinar.
 */

#include "unity.h"
#include "iec104_port.h"

/**
 * @brief Bos TX portu APDU kabul etmez.
 * On kosul: Tasima portu sablon uygulamasiyla derlenmis.
 * Yontem:   Tam bir STARTDT_CON gondermeyi dene.
 * Beklenen: TX sonucu false.
 * Kaynak:   iec104_send_frame sozlesmesi.
 */
void test_unimplemented_tx_does_not_accept_a_frame(void)
{
    const uint8_t frame[] = {0x68U, 4U, 0x0BU, 0U, 0U, 0U};

    TEST_ASSERT_FALSE(iec104_send_frame(NULL, frame, sizeof(frame)));
}

/*** end of file ***/

