/*
 * iec104_port.h
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC 104 kutuphanesinin tasima ve zaman portunu tanimlar.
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

#endif /* IEC104_PORT_H */

/*** end of file ***/

