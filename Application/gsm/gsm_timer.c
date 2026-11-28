/*
 * gsm_timer.c
 *
 *  Created on: Nov 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * GSM zamanlayicisinin implementasyonu.
 */

#include "gsm_timer.h"

#include "gsm_engine.h"

#include <stddef.h>

void gsm_timer_set(gsm_timer_t *timer, uint32_t interval_ms)
{
    if (timer == NULL) {
        return;
    }

    timer->start    = gsm_get_tick();
    timer->interval = interval_ms;
}

void gsm_timer_restart(gsm_timer_t *timer)
{
    if (timer == NULL) {
        return;
    }

    timer->start = gsm_get_tick();
}

bool gsm_timer_expired(const gsm_timer_t *timer)
{
    if (timer == NULL) {
        return false;
    }

    return (gsm_timer_elapsed(timer) >= timer->interval);
}

uint32_t gsm_timer_elapsed(const gsm_timer_t *timer)
{
    if (timer == NULL) {
        return 0U;
    }

    /* Isaretsiz cikarma, sayac tasmis olsa da gercek gecen sureyi verir. */
    return (uint32_t)(gsm_get_tick() - timer->start);
}

/*** end of file ***/
