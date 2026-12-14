/*
 * rf_events.h
 *
 *  Created on: Oct 5, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Retrieve and persist the MH event queue before consumption.
 */

#ifndef RF_EVENTS_H
#define RF_EVENTS_H

#include <stdbool.h>
#include "rf_scp_codec.h"

void rf_events_init(void);
void rf_events_notify(const rf_scp_message_t *message);
void rf_events_process(uint32_t now_ms);

/** BOLATeX BQ-03: run the pre-inventory ring protection (0x40 then a
 * no-op 0x48 at the current tail ordinal) after an MH restart; the inventory
 * upload starts after successful protection, or the explicit degraded-FRAM
 * exception in SCP 1.1. Other failures retain the existing poll interval. */
bool rf_events_boot_protect(void);
bool rf_events_inventory_allowed(void);
bool rf_events_storage_degraded(void);
/**
 * @brief Yerel kalici kayit basarisiz oldugu icin STORE'un yeniden denemeyi
 *        bekleyip beklemedigini dondurur.
 *
 * Normal STORE islemi bekleme sayilmaz. MH olay deposu arizasi
 * rf_events_storage_degraded() ile ayrica bildirilir.
 *
 * @return Kayit hatasi nedeniyle bekleniyorsa true.
 */
bool rf_events_store_waiting(void);

void rf_events_request_drain(void);
bool rf_events_drain_complete(uint32_t *total);
void rf_events_finish_drain(void);
/* Current local work blocking the inventory drain, not a new retry policy. */
const char *rf_events_drain_reason(void);


#endif /* RF_EVENTS_H */

/*** end of file ***/
