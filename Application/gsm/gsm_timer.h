/*
 * gsm_timer.h
 *
 *  Created on: Nov 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * GSM modulunun yoklama tabanli, tick tasmasina dayanikli zamanlayicisi.
 */

#ifndef GSM_TIMER_H
#define GSM_TIMER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief Baslangic ani ve bekleme suresiyle tanimlanan zamanlayici.
 *
 * Gecen sure gsm_get_tick() - start olarak isaretsiz hesaplanir; bu yuzden
 * 32 bit ms sayacinin tasmasinin iki tarafinda da dogrudur. Sifirla
 * doldurulmus bir zamanlayici (start = 0, interval = 0) dolmus sayilir.
 */
typedef struct
{
    uint32_t start;     /* Kurulma ani (ms). */
    uint32_t interval;  /* Bekleme suresi (ms). */
} gsm_timer_t;

/**
 * @brief Zamanlayiciyi simdiki tick'ten baslayarak yeni bir sureyle kurar.
 *
 * @param[out] timer        Kurulacak zamanlayici.
 * @param[in]  interval_ms  Bekleme suresi (ms); 2^32 ms'den kucuk olmalidir.
 */
void gsm_timer_set(gsm_timer_t *timer, uint32_t interval_ms);

/**
 * @brief Zamanlayiciyi ayni sureyle simdiki tick'ten yeniden baslatir.
 *
 * @param[in,out] timer  Yeniden baslatilacak zamanlayici.
 */
void gsm_timer_restart(gsm_timer_t *timer);

/**
 * @brief Bekleme suresinin doldugunu bildirir.
 *
 * @param[in] timer  Kontrol edilecek zamanlayici.
 *
 * @return Gecen sure bekleme suresine esit veya buyukse true; timer NULL ise false.
 */
bool gsm_timer_expired(const gsm_timer_t *timer);

/**
 * @brief Zamanlayicinin kuruldugu andan bu yana gecen sureyi verir.
 *
 * @param[in] timer  Kontrol edilecek zamanlayici.
 *
 * @return Gecen sure (ms); timer NULL ise 0.
 */
uint32_t gsm_timer_elapsed(const gsm_timer_t *timer);

#ifdef __cplusplus
}
#endif

#endif /* GSM_TIMER_H */

/*** end of file ***/
