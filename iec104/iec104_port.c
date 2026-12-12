/*
 * iec104_port.c
 *
 *  Created on: Dec 09, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Istege bagli portlarin zayif (weak) varsayilan tanimlari. Varsayilan uygulama hicbir komut tipini, IOA'yi ve
 * sorguyu desteklemez, saati ayarlamaz, veri uretmez. Uygulama ayni adla kendi islevini yazdiginda onun tanimi
 * kullanilir. Zorunlu portlarin (iec104_send_frame, iec104_get_uptime_ms) varsayilani yoktur.
 */

#include "iec104_port.h"

/*
 * Baglayici, ayni adla guclu tanim varsa onu secer. Zayif tanim ELF hedefinde (firmware) kullanilir. Windows host
 * derleyicisi (PE/COFF) ayri nesne dosyasindaki zayif tanimi baglamadigi icin host testinde tanimlar normaldir;
 * bu dosya orada yalniz varsayilanlari sinayan testle birlikte derlenir.
 */
#if defined(__ELF__)
#   define IEC104_PORT_DEFAULT    __attribute__((weak))
#else
#   define IEC104_PORT_DEFAULT
#endif

IEC104_PORT_DEFAULT bool iec104_is_type_supported(uint8_t type_id)
{
    (void)type_id;

    return false;
}

IEC104_PORT_DEFAULT bool iec104_is_c_sc_na_1_supported(uint32_t ioa)
{
    (void)ioa;

    return false;
}

IEC104_PORT_DEFAULT bool iec104_execute_c_sc_na_1(uint32_t ioa, bool value)
{
    (void)ioa;
    (void)value;

    return false;
}

IEC104_PORT_DEFAULT iec104_cp56time2a_t iec104_get_clock(void)
{
    iec104_cp56time2a_t time = { .status = IEC104_CP56TIME2A_SOURCE_INVALID };

    return time;
}

IEC104_PORT_DEFAULT bool iec104_set_clock(const iec104_cp56time2a_t *time)
{
    (void)time;

    return false;
}

IEC104_PORT_DEFAULT bool iec104_is_c_rp_na_1_supported(uint32_t ioa)
{
    (void)ioa;

    return false;
}

IEC104_PORT_DEFAULT bool iec104_is_interrogation_supported(uint8_t qoi)
{
    (void)qoi;

    return false;
}

IEC104_PORT_DEFAULT iec104_data_status_t iec104_get_interrogation_data(uint8_t qoi, size_t data_index,
                                                                       iec104_data_set_t *data)
{
    (void)qoi;
    (void)data_index;
    (void)data;

    return IEC104_DATA_END;
}

/* Varsayilan: yayinlanacak veri yok; iec104_publish() hicbir cerceve gondermeden biter. */
IEC104_PORT_DEFAULT iec104_data_status_t iec104_get_publish_data(uint8_t publish_id, size_t data_index,
                                                                 iec104_data_set_t *data)
{
    (void)publish_id;
    (void)data_index;
    (void)data;

    return IEC104_DATA_END;
}

IEC104_PORT_DEFAULT void iec104_handle_event(iec104_port_event_t event)
{
    (void)event;
}

/*** end of file ***/
