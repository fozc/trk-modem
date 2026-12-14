/*
 * iec104_legacy_fixture.h
 *
 *  Created on: Dec 08, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Uretimdeki libiec104 yiginini Python TCP testine baglayan host fixture'i.
 */

#ifndef IEC104_LEGACY_FIXTURE_H
#define IEC104_LEGACY_FIXTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** Fixture durum degeri: yigin soket kapatma istedi. */
#define IEC104_LEGACY_STATE_CLOSE_REQUESTED    0U
/** Fixture durum degeri: oturum acik. */
#define IEC104_LEGACY_STATE_OPEN               1U

/**
 * @brief Yigini verilen pencere ve zamanlayicilarla bastan baslatir.
 *
 * @param[in] k_max   Onaysiz gonderim penceresi.
 * @param[in] w_max   Alim penceresi.
 * @param[in] t1_s    Onay zaman asimi, saniye.
 * @param[in] t2_s    S-frame gecikmesi, saniye.
 * @param[in] t3_s    Bosta TESTFR suresi, saniye.
 *
 * @return Yapilandirma kabul edilirse true.
 */
bool iec104_legacy_start(uint8_t k_max, uint8_t w_max, uint16_t t1_s,
                         uint16_t t2_s, uint16_t t3_s);

/**
 * @brief Role komut modunu secer (SBO veya dogrudan komut).
 *
 * Uretimdeki gibi yalniz aktif oturum yokken uygulanir.
 *
 * @param[in] is_active  true ise SELECT + EXECUTE, false ise dogrudan EXECUTE.
 *
 * @return Ayar uygulandiysa true.
 */
bool iec104_legacy_set_sbo(bool is_active);

/** @brief TCP'den gelen baytlari uretimdeki RX girisine verir. */
size_t iec104_legacy_feed(const uint8_t *data, size_t length, uint32_t now_ms);

/** @brief Uretimdeki 100 ms dongusunu ve 1 s tick'ini isletir. */
void iec104_legacy_poll(uint32_t now_ms);

/** @brief Gonderim kuyrugundaki siradaki APDU'yu kopyalar; yoksa 0 doner. */
size_t iec104_legacy_pop(uint8_t *data, size_t capacity);

/** @brief TCP kapanisini uretimdeki soket kapanisi gibi bildirir. */
void iec104_legacy_close(void);

/** @brief IEC104_LEGACY_STATE_* degerlerinden birini dondurur. */
uint32_t iec104_legacy_state(void);

/** @brief Son yerel kapanma nedenini dondurur. */
uint32_t iec104_legacy_close_reason(void);

/** @brief Onaylanmis genel reset (reboot) istegi sayisini dondurur. */
uint32_t iec104_legacy_reboot_count(void);

/** @brief Basarili RTC guncellemesi sayisini dondurur. */
uint32_t iec104_legacy_clock_count(void);

/** @brief Role kanalinin son uygulanan durumunu dondurur (0 veya 1). */
uint32_t iec104_legacy_relay_state(uint8_t channel);

/**
 * @brief Izlenen bir DIN olayini spontane gonderime verir.
 *
 * @return Yigin kabul ederse true; onay gelince ack sayaci artar.
 */
bool iec104_legacy_emit_din(uint8_t channel, bool active);

/** @brief Izlenen olaylardan ACK ile tuketilenlerin sayisini dondurur. */
uint32_t iec104_legacy_acked_events(void);

#ifdef __cplusplus
}
#endif

#endif /* IEC104_LEGACY_FIXTURE_H */

/*** end of file ***/
