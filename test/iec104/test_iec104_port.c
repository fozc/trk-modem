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

/**
 * @brief Bos tek komut portu hicbir IOA'yi tanimaz ve komut kabul etmez.
 * On kosul: Tek komut portu sablon uygulamasiyla derlenmis.
 * Yontem:   IOA=100 icin destek sorgula ve deger 1 ile uygulamayi dene.
 * Beklenen: Iki sonuc da false.
 * Kaynak:   iec104_is_single_command_supported ve iec104_execute_single_command sozlesmesi.
 */
void test_unimplemented_single_command_port_rejects_commands(void)
{
    TEST_ASSERT_FALSE(iec104_is_single_command_supported(100U));
    TEST_ASSERT_FALSE(iec104_execute_single_command(100U, true));
}

/**
 * @brief Port edilmemis saat islevi saati ayarlamaz.
 * On kosul: Sablon port derlenir.
 * Yontem:   Gecerli bir zamanla iec104_set_clock() cagir.
 * Beklenen: false doner; kontrol katmani olumsuz ACT_CON gonderir.
 * Kaynak:   iec104_port.h sozlesmesi.
 */
void test_unimplemented_clock_port_rejects_time(void)
{
    const iec104_cp56time2a_t time = { .status = IEC104_CP56TIME2A_VALID, .day = 1U, .month = 1U, .year = 26U };

    TEST_ASSERT_FALSE(iec104_set_clock(&time));
}

/**
 * @brief Port edilmemis RTC okumasi gecersiz kaynak zamani dondurur.
 * On kosul: Sablon port derlenir.
 * Yontem:   iec104_get_clock() cagir.
 * Beklenen: status SOURCE_INVALID; kodlayici bu zamani IV=1 ile yazar.
 * Kaynak:   iec104_port.h sozlesmesi.
 */
void test_unimplemented_clock_read_returns_invalid_source(void)
{
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, iec104_get_clock().status);
}

/*** end of file ***/

