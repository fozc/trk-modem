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

/* The caller owns storage. A successful return means queued, not sent.
 * The log range is consumed only by the validated IEC104 ACK callback.
 * Rejected/blocked submissions remain durable and request paced replay. */
bool iec104_replay_send_record(const iec104_event_record_t *record,
                               uint16_t seq);
void iec104_report_din_change(uint8_t channel, bool active, cp56time2a_t time);

/* STARTDT bildirimi: 15 s'lik emniyet sayacini baslatir. Sure dolunca
 * IKM hic sorgulama yapmamis olsa bile replay kendiliginden kalkar
 * (sertname 2.2.4.2: donen baglantida veri otomatik gonderilir).
 * Canli olay gonderimleri ayni sureci poll ile de uyandirabilir. */
void iec104_replay_link_established(void);

#endif /* IEC104_REPLAY_H_ */

/*** end of file ***/
