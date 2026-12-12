/*
 * test_iec104_port.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Istege bagli portlarin varsayilan tanimlarini sinar: uygulama hicbir port yazmadiginda kutuphanenin gordugu
 * davranis.
 */

#include "unity.h"
#include "iec104_port.h"

/**
 * @brief Varsayilan uygulama hicbir komut tipini desteklemez.
 * On kosul: Uygulama iec104_is_type_supported() yazmamis; zayif varsayilan derlenir.
 * Yontem:   Kutuphanenin isleyebildigi bes komut tipini sor.
 * Beklenen: Hepsi false; kutuphane bu tipleri COT=44 ile reddeder.
 * Kaynak:   iec104_port.h: varsayilan hicbir tipi desteklemez.
 */
void test_default_application_supports_no_command_type(void)
{
    static const uint8_t type_ids[] = {45U, 100U, 103U, 105U, 107U};

    for (size_t i = 0U; i < (sizeof(type_ids) / sizeof(type_ids[0])); i++) {
        TEST_ASSERT_FALSE(iec104_is_type_supported(type_ids[i]));
    }
}

/**
 * @brief Varsayilan uygulama reset istegini kabul etmez.
 * On kosul: Uygulama iec104_is_c_rp_na_1_supported() yazmamis.
 * Yontem:   IOA=0 ve IOA=300 icin sor.
 * Beklenen: Ikisi de false; kutuphane olumsuz ACT_CON gonderir ve reset olayi uretmez.
 * Kaynak:   iec104_port.h: varsayilan hicbir reset istegini kabul etmez.
 */
void test_default_application_rejects_reset_request(void)
{
    TEST_ASSERT_FALSE(iec104_is_c_rp_na_1_supported(0U));
    TEST_ASSERT_FALSE(iec104_is_c_rp_na_1_supported(300U));
}

/**
 * @brief Varsayilan olay portu hicbir sey yapmadan doner.
 * On kosul: Uygulama iec104_handle_event() yazmamis.
 * Yontem:   Uc olayi sirayla bildir.
 * Beklenen: Cagri sorunsuz doner.
 * Kaynak:   iec104_port.h: varsayilan olay portu islem yapmaz.
 */
void test_default_event_port_does_nothing(void)
{
    iec104_handle_event(IEC104_PORT_EVENT_LINK_STARTED);
    iec104_handle_event(IEC104_PORT_EVENT_RESET_CONFIRMED);
    iec104_handle_event(IEC104_PORT_EVENT_CLOSED);
    TEST_PASS();
}

/**
 * @brief Varsayilan tek komut portu hicbir IOA'yi tanimaz ve komut kabul etmez.
 * On kosul: Tek komut portu zayif varsayilanla derlenmis.
 * Yontem:   IOA=100 icin destek sorgula ve deger 1 ile uygulamayi dene.
 * Beklenen: Iki sonuc da false.
 * Kaynak:   iec104_is_c_sc_na_1_supported ve iec104_execute_c_sc_na_1 sozlesmesi.
 */
void test_unimplemented_single_command_port_rejects_commands(void)
{
    TEST_ASSERT_FALSE(iec104_is_c_sc_na_1_supported(100U));
    TEST_ASSERT_FALSE(iec104_execute_c_sc_na_1(100U, true));
}

/**
 * @brief Varsayilan saat islevi saati ayarlamaz.
 * On kosul: Zayif varsayilan derlenir.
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
 * @brief Varsayilan RTC okumasi gecersiz kaynak zamani dondurur.
 * On kosul: Zayif varsayilan derlenir.
 * Yontem:   iec104_get_clock() cagir.
 * Beklenen: status SOURCE_INVALID; kodlayici bu zamani IV=1 ile yazar.
 * Kaynak:   iec104_port.h sozlesmesi.
 */
void test_unimplemented_clock_read_returns_invalid_source(void)
{
    TEST_ASSERT_EQUAL(IEC104_CP56TIME2A_SOURCE_INVALID, iec104_get_clock().status);
}

/**
 * @brief Varsayilan sorgu portlari hicbir grubu desteklemez ve veri uretmez.
 * On kosul: Zayif varsayilan derlenir.
 * Yontem:   QOI=20 icin destek sor, index=0 icin veri iste.
 * Beklenen: Destek false; veri END.
 * Kaynak:   iec104_port.h sozlesmesi; kutuphane on tanimli grup listesi tutmaz.
 */
void test_unimplemented_interrogation_ports_support_nothing(void)
{
    iec104_data_set_t data = {0};

    TEST_ASSERT_FALSE(iec104_is_interrogation_supported(20U));
    TEST_ASSERT_EQUAL(IEC104_DATA_END, iec104_get_interrogation_data(20U, 0U, &data));
}

/**
 * @brief Varsayilan yayin portu veri uretmez.
 * On kosul: Zayif varsayilan derlenir.
 * Yontem:   Herhangi bir yayin kimligi ve index=0 icin veri iste.
 * Beklenen: END; iec104_publish() bu durumda cerceve gondermeden DONE doner.
 * Kaynak:   iec104_port.h sozlesmesi; yayin kimliklerini uygulama tanimlar.
 */
void test_unimplemented_publish_port_has_no_data(void)
{
    iec104_data_set_t data = {0};

    TEST_ASSERT_EQUAL(IEC104_DATA_END, iec104_get_publish_data(0U, 0U, &data));
}

/*** end of file ***/

