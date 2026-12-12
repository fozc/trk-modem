/*
 * iec104_application.h
 *
 *  Created on: Mar 13, 2026
 *      Author: fatih
 */

#ifndef IEC104_APPLICATION_H_
#define IEC104_APPLICATION_H_

#include "types.h"
#include "iec104_station.h"
#include "sys/pt-sem.h"

void iec104_application_event_handler(iec104_station_event_t evt);
void iec104_application_init(void);

/* Replay surecinin tuttugu semafor; iec104_replay.c kullanir. */
extern struct pt_sem iec104_tx_sem;

#endif /* IEC104_APPLICATION_H_ */
