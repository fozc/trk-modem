/*
 * config_manager.h
 *
 *  Created on: Feb 1, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef MODEM_CONFIG_H_
#define MODEM_CONFIG_H_

#include "libnvram/nvram.h"
#include "types.h"

// Basic Functions
const modem_config_t* modem_config_get(void);

/* Kullanicinin degistirebildigi alanlari (port, PIN, APN, NTP, saat dilimi,
 * reset periyodu, zaman asimlari) src'den dst'ye kopyalar; salt okunur
 * alanlara dokunmaz. Metinler her zaman sonlandirilir. */
void modem_config_copy_writable(const modem_config_t *src, modem_config_t *dst);

/* Yazilabilir alanlari SYSTEM bloguna kaydeder. */
nvram_result_t modem_config_save(const modem_config_t *config);

/* SIM telefon numarasini SYSTEM bloguna kaydeder. */
nvram_result_t modem_config_save_phone_number(const phone_number_t *phone_number);
bool modem_config_is_ntp_active(void);


// serial_number  
uint32_t modem_config_get_serial_number(void);

// web_interface_port (Read-Write)
uint16_t modem_config_get_web_port(void);

// Listener timeout settings (seconds, 0 = disabled)
uint16_t modem_config_get_web_first_data_timeout_sec(void);
uint16_t modem_config_get_web_idle_timeout_sec(void);
uint16_t modem_config_get_iec104_first_data_timeout_sec(void);
uint16_t modem_config_get_iec104_idle_timeout_sec(void);

// sim_card_pin (Read-Write)
uint16_t modem_config_get_sim_pin(void);

// sim_card_apn (Read-Write)
const char* modem_config_get_sim_apn(void);

// sim_card_apn_username (Read-Write)
const char* modem_config_get_sim_apn_username(void);

// sim_card_apn_password (Read-Write)
const char* modem_config_get_sim_apn_password(void);

// ntp_server (Read-Write)
const char* modem_config_get_ntp_server(void);

// ntp_server_port (Read-Write)
uint16_t modem_config_get_ntp_port(void);

// time_zone (Read-Write)
int32_t modem_config_get_timezone(void);

// production_date
uint32_t modem_config_get_production_date(void);

// lifetime
uint32_t modem_config_get_lifetime(void);
void modem_config_set_lifetime(uint32_t lifetime);

// periodic_modem_reset_period (Read-Write)
uint32_t modem_config_get_reset_period(void);

// commissioning_time
uint32_t modem_config_get_commissioning_time(void);


// web_session_counter
uint32_t modem_config_get_web_session_counter(void);
void modem_config_set_web_session_counter(uint32_t counter);

// iec_session_counter
uint32_t modem_config_get_iec_session_counter(void);
void modem_config_set_iec_session_counter(uint32_t counter);
void modem_config_get_simcard_phone_number(phone_number_t* phone_number);



#endif /* MODEM_CONFIG_H_ */

/*** end of file ***/
