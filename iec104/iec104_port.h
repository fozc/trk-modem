/*
 * iec104_port.h
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin tasima, zaman ve tek komut portunu tanimlar.
 */

#ifndef IEC104_PORT_H
#define IEC104_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Butun bir APDU'yu tasimaya sunar. Bu islevi uygulamanin portu saglar.
 * @param[in,out] tx_context Oturumun porta verdigi tasima baglami.
 * @param[in] frame Gonderilecek APDU'nun ilk bayti. Adres cagri boyunca gecerlidir.
 * @param[in] frame_len APDU'nun toplam bayt sayisi.
 * @return true APDU'nun tamami sirayla gonderime kabul edildi, false sifir bayt kabul edildi.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_send_frame(void *tx_context, const uint8_t *frame, size_t frame_len);

/**
 * @brief Protokol zamanlayicilari icin monoton milisaniye sayacini okur.
 * @return 32 bitlik milisaniye sayaci. UINT32_MAX sonrasinda sifira doner.
 * @note Islevi uygulamanin portu saglar. Saat ayarlari sayaci etkilemez.
 */
uint32_t iec104_get_time_ms(void);

/**
 * @brief IOA'nin bu istasyonda tek komut (C_SC_NA_1) olarak tanimli ve su an izinli olup olmadigini sorar.
 *        Bu islevi uygulamanin portu saglar.
 * @param[in] ioa Komuttaki bilgi nesnesi adresi.
 * @return true komut islenebilir, false komut IOA hatasi (COT=47) ile reddedilir.
 * @note Kontrol katmani bu islevi select ve execute icin her komutta cagirir. Select'ten sonra izin
 *       kalkarsa execute de reddedilir ve iec104_execute_single_command() cagrilmaz.
 * @note IOA'nin role, dijital cikis veya baska bir islem olduguna uygulama karar verir. Uygulama burada
 *       yapilandirilmis IOA'larin cakismadigini da denetler.
 */
bool iec104_is_single_command_supported(uint32_t ioa);

/**
 * @brief Tek komutu uygular. Bu islevi uygulamanin portu saglar.
 * @param[in] ioa iec104_is_single_command_supported() ile kabul edilmis IOA.
 * @param[in] value Komut degeri (SCS): true 1, false 0.
 * @return true uygulama komutu kabul etti; ACT_CON ve ACT_TERM gonderilir. false ise olumsuz ACT_CON gider.
 * @note true, fiziksel islemin tamamlandigini dogrulamaz.
 * @pre Islev beklemeden doner. Cagri icinden ayni IEC 104 oturumuna girilmez.
 */
bool iec104_execute_single_command(uint32_t ioa, bool value);

#endif /* IEC104_PORT_H */

/*** end of file ***/

