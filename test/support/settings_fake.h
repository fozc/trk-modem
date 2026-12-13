/*
 * settings_fake.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * settings.h arayuzunun RAM sahtesi: kalici depolama sinirini taklit eder.
 * Bloklar sifirla baslar; kayit sonucu testten ayarlanir. Basarisiz kayitta
 * blok degismez (gercek modulun sozlesmesi).
 */

#ifndef TEST_SUPPORT_SETTINGS_FAKE_H_
#define TEST_SUPPORT_SETTINGS_FAKE_H_

#include "settings.h"

#include <stdbool.h>
#include <stdint.h>

/* Butun bloklari sifirlar, sayaclari ve sonuclari varsayilana dondurur. */
void settings_fake_reset(void);

/* Test kurulum icin bloklara dogrudan yazma erisimi. */
settings_system_t *settings_fake_system(void);
settings_iec104_t *settings_fake_iec104(void);
settings_rf_t     *settings_fake_rf(void);
settings_auth_t   *settings_fake_auth(void);

/* RF fider kaydini kalici bloga dogrudan yazar; gecersiz indekste false. */
bool settings_fake_set_rf_feeder(uint32_t line, const rf_feeder_t *feeder);

/* Sonraki butun blok kayitlarinin sonucu (varsayilan NVRAM_OK). */
void settings_fake_set_save_result(nvram_result_t result);

/* RF yedek durumu (varsayilan NVRAM_HEALTH_REDUNDANT). */
void settings_fake_set_rf_health(nvram_health_t health);

/* false ise settings_get_auth() NULL doner (bozuk veya okunamayan AUTH). */
void settings_fake_set_auth_trusted(bool is_trusted);

/* Role durumu kaydinin sonucu (varsayilan true). */
void settings_fake_set_relay_save_result(bool result);

/* Fabrika ayarinin sonucu (varsayilan true). */
void settings_fake_set_factory_reset_result(bool result);

/* Blok kayit cagrisi sayisi (sonuctan bagimsiz). */
uint32_t settings_fake_save_count(void);

/* Fabrika ayari cagrisi sayisi. */
uint32_t settings_fake_factory_reset_count(void);

#endif /* TEST_SUPPORT_SETTINGS_FAKE_H_ */

/*** end of file ***/
