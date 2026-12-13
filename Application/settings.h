/*
 * settings.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Urune ozgu kalici ayar bloklari (SYSTEM, IEC104, RF, AUTH) ve cihaz durumu
 * gunlugu (role durumu, bekleyen fabrika sifirlamasi).
 */

#ifndef SETTINGS_H
#define SETTINGS_H

#include "libnvram/nvram.h"
#include "types.h"

#include <stdbool.h>
#include <stdint.h>

/* Konsol log ayarlari; seviye degerleri log_lvl_t ile ayni. */
typedef struct
{
    uint8_t     is_console_enabled;
    uint8_t     gsm_level;
    uint8_t     rf_level;
    uint8_t     iec104_level;
} console_log_config_t;

typedef struct
{
    modem_config_t          modem;
    modbus_configs_t        modbus;
    console_log_config_t    log;
    uint8_t                 retain_output_states;
} settings_system_t;

typedef struct
{
    iec104_config_t             global;
    iec104_local_io_config_t    local_io;
    iec104_line_config_t        line[MAX_POWER_LINE_COUNT];
} settings_iec104_t;

typedef struct
{
    rf_feeder_t             feeder[MAX_POWER_LINE_COUNT];
    uint8_t                 reserved;   /* Ortuk dolguyu onler; her zaman 0. */
    rf_inventory_journal_t  journal;
} settings_rf_t;

typedef struct
{
    auth_record_t   record[AUTH_ACCOUNT_COUNT];
} settings_auth_t;

/**
 * @brief Dort blogu ve cihaz durumu gunlugunu Flash'tan yukler.
 *
 * Yukleme hatasi acilisi durdurmaz; sonuclar loglanir. Bekleyen bir fabrika
 * sifirlamasi varsa burada tamamlanir.
 */
void settings_init(void);

const settings_system_t *settings_get_system(void);

/**
 * @brief SYSTEM blogunu kaydeder.
 *
 * Cikis koruma tercihi degisirse role durumu gunlugu de guncellenir: acilirken
 * once guncel durum, kapanirken sonra 0 yazilir. SYSTEM kaydedildiyse sonuc
 * NVRAM_OK'tir; sonraki gunluk yazimi hatasi yalniz loglanir. Koruma acilirken
 * sonuc NVRAM_ERR_UNCERTAIN ise role kayitlari (OFF dahil) reboot'a kadar
 * reddedilir.
 */
nvram_result_t settings_save_system(const settings_system_t *candidate);

const settings_iec104_t *settings_get_iec104(void);
nvram_result_t settings_save_iec104(const settings_iec104_t *candidate);

const settings_rf_t *settings_get_rf(void);
nvram_result_t settings_save_rf(const settings_rf_t *candidate);

/* RF blogunun yedek durumu; RF kaydi yedek eksikse uyari verir. */
nvram_health_t settings_get_rf_health(void);

/**
 * @brief AUTH verisini dondurur.
 *
 * @return Bos Flash'ta fabrika kayitlari; blok bozuk, okunamaz veya baska
 *         surumdeyse NULL (giris kapali).
 */
const settings_auth_t *settings_get_auth(void);
nvram_result_t settings_save_auth(const settings_auth_t *candidate);

/** @brief Guncel role durumu; bit 0 ve 1 kanal 1 ve 2'dir. */
uint8_t settings_get_relay_states(void);

/**
 * @brief Guncel role durumunu kaydeder; cikis koruma aciksa Flash'a yazar.
 *
 * Yazim hata donerse gunluk bir kez okunur: istenen kayit okunursa sonuc
 * basarilidir, onceki kayit okunursa basarisizdir. Durum belirlenemezse
 * gunluk kilitlenir ve yeniden baslatmaya kadar yeni kayit kabul edilmez.
 *
 * @return Bekleyen fabrika sifirlamasi varsa, gunluk kilitliyse, deger
 *         gecersizse veya kayit yazilamadiysa false; bu durumda guncel durum
 *         degismez.
 */
bool settings_save_relay_states(uint8_t states);

/**
 * @brief Fabrika ayarina doner.
 *
 * Sira: bekleyen sifirlama isareti (role durumu 0), dort blogun
 * varsayilanlari, isaretin temizlenmesi. Isaret yazimi role kaydiyla ayni
 * geri okuma sozlesmesine uyar. Guncel role durumu en basta 0 olur;
 * rolelerin fiziksel olarak kapatilmasi cagirana aittir (relay_all_off()).
 *
 * @return Butun adimlar basariliysa true; cagiran yeniden baslatir. false
 *         donerse ve isaret yazildiysa sifirlama sonraki acilista tamamlanir.
 */
bool settings_factory_reset(void);

#endif /* SETTINGS_H */

/*** end of file ***/
