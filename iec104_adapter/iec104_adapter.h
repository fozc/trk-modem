/*
 * iec104_adapter.h
 *
 *  Created on: Dec 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Yeni iec104 kutuphanesini urune eski libiec104 API'si (iec104.h) uzerinden baglayan adaptor.
 */

#ifndef IEC104_ADAPTER_H
#define IEC104_ADAPTER_H

/*
 * Adaptor yeni bir API tanimlamaz. Urun dosyalarinin kullandigi eski adlar (iec104_init, iec104_data_received,
 * libiec104_poll, iec104_reset, iec104_is_link_active ...) iec104.h bildirimleriyle aynen gerceklenir; urun
 * sureci degismeden yeni kutuphaneye gecer.
 *
 * Bu iskelette gerceklenenler: iec104_init, iec104_apply_config, iec104_apply_local_io, iec104_data_received,
 * libiec104_poll, iec104_tick, iec104_reset, iec104_get_close_reason, iec104_is_link_active,
 * iec104_get_t3_timeout, iec104_get_listen_port. Kendiliginden gonderimler, GI verisi, M_EI_NA_1 ve onaya bagli
 * teslim sonraki adimlardadir.
 *
 * Adaptor eski motor (libiec104/iec104.c) ile ayni sembolleri tanimlar; ikisi ayni derlemede bulunamaz.
 */
#include "iec104.h"

#endif /* IEC104_ADAPTER_H */

/*** end of file ***/
