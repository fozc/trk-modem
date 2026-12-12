/*
 * iec104_replay.h
 *
 *  Created on: Sep 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef IEC104_REPLAY_H_
#define IEC104_REPLAY_H_

#include <stdint.h>
#include <stdbool.h>
#include "iec104_event_log.h"

/**
 * @brief Olay gunlugune yeni kalici kayit eklendigini replay surecine bildirir.
 *
 * Ariza, alarm ve alarm onayi kayitlarini IEC104'e yalniz replay sureci
 * gonderir (DIN degisimi ayriktir, bkz. iec104_report_din_change). Uretici kaydi
 * iec104_event_log_add*() ile ekler ve bu islevi cagirir; baglanti durumunu,
 * gonderim uygunlugunu ve SCADA onayini bilmez. Baglanti aciksa ve replay
 * calismiyorsa surec 15 s'lik bekleme atlanarak uyandirilir. Baglanti
 * kapaliysa bir sey yapmaz; kayit sonraki STARTDT'den sonra gonderilir.
 */
void iec104_replay_notify(void);
void iec104_report_din_change(uint8_t channel, bool active, cp56time2a_t time);

/* STARTDT bildirimi: 15 s'lik emniyet sayacini baslatir. Sure dolunca
 * IKM hic sorgulama yapmamis olsa bile replay kendiliginden kalkar
 * (sertname 2.2.4.2: donen baglantida veri otomatik gonderilir).
 * Canli olay gonderimleri ayni sureci poll ile de uyandirabilir. */
void iec104_replay_link_established(void);

/* RF uretici giris noktasi (TRIP_NOTIFY isleyicisi icin): bir ariza
 * olayini 15+15 listelerine ve 3 aylik olay gunlugune yazar ve replay
 * surecini uyandirir; kaydi replay gonderir.
 * Parametre anlami fault_log_add() ile aynidir. */
void iec104_report_fault_event(float fault_current, uint32_t fault_duration_ms,
                               uint8_t nominal_current_status, uint8_t power_status,
                               uint8_t type, uint8_t feeder_id, uint8_t phase_id);

#endif /* IEC104_REPLAY_H_ */

/*** end of file ***/
