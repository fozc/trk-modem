/*
 * iec104_station.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kontrollu istasyonun (RTU) IEC 104 tarafi: eski libiec104 API'sini (iec104.h) yeni kutuphane uzerinde
 * gercekler; urunun verisini ve komutlarini kutuphaneye baglar.
 */

#ifndef IEC104_STATION_H
#define IEC104_STATION_H

/*
 * Istasyon modulu yeni bir API tanimlamaz. Urun dosyalarinin kullandigi eski adlar (iec104_init,
 * iec104_data_received, libiec104_poll, iec104_reset, iec104_is_link_active ...) iec104.h bildirimleriyle aynen
 * gerceklenir; urun sureci degismeden yeni kutuphaneye gecer.
 *
 * Gerceklenenler: iec104_init, iec104_set_config, iec104_set_io_map, iec104_data_received,
 * libiec104_poll, iec104_tick, iec104_reset, iec104_get_close_reason, iec104_is_link_active,
 * iec104_get_t3_timeout, iec104_get_listen_port, iec104_send_din_states, iec104_send_rf_communication_states,
 * iec104_emit_event_record_tracked, iec104_event_ack_pending, iec104_alarm_ack_range_available, batarya uyarisi,
 * periyodik yayin ve sorgu verisi (QOI 20-24). Protokol akisi (cagri sirasi, M_EI_NA_1, gonderim kapisi, reset
 * onayi) kutuphanededir (iec104_1.c). Gerceklenmeyenler: iec104_emit_feeder_*_faults,
 * iec104_send_general_interrogation_con/term (ariza sorgusunu artik kutuphane yurutur), iec104_emit_event_record,
 * iec104_emit_evtlog_record ve M_DP_TB_1 gonderimi.
 *
 * Istasyon modulu eski motor (libiec104/iec104.c) ile ayni sembolleri tanimlar; ikisi ayni derlemede bulunamaz.
 * Firmware derlemesinde (.cproject) eski motor dislanmistir. iec104_port.c istege bagli portlarin zayif (weak)
 * varsayilanlarini verir; bu modulun ayni adli islevleri baglamada onlarin yerini alir.
 */
#include "iec104.h"

#endif /* IEC104_STATION_H */

/*** end of file ***/
