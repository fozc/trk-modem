/*
 * modem_config.c
 *
 *  Created on: Feb 1, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Modem ayarlarina okuma erisimi ve SYSTEM bloguna kayit.
 */
#include "modem_config.h"

#include "periodic_reset.h"
#include "runtime_stats.h"
#include "settings.h"

#include <string.h>

#define modem_config (&settings_get_system()->modem)

/* src metnini hedef boyutunda, her zaman sonlandirarak kopyalar. */
_Static_assert(sizeof(((apn_t *)0)->apn) >= MAX_APN_LEN, "apn alani MAX_APN_LEN'den kucuk");
_Static_assert(sizeof(((apn_t *)0)->user_name) >= MAX_APN_USER_NAME_LEN, "user_name alani kucuk");
_Static_assert(sizeof(((apn_t *)0)->user_pass) >= MAX_APN_PASSWORD_LEN, "user_pass alani kucuk");

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    (void)strncpy(dst, src, dst_size - 1U);
    dst[dst_size - 1U] = '\0';
}

void modem_config_copy_writable(const modem_config_t *src, modem_config_t *dst)
{
    if ((src == NULL) || (dst == NULL)) {
        return;
    }

    dst->web_first_data_timeout_sec    = src->web_first_data_timeout_sec;
    dst->web_idle_timeout_sec          = src->web_idle_timeout_sec;
    dst->iec104_first_data_timeout_sec = src->iec104_first_data_timeout_sec;
    dst->iec104_idle_timeout_sec       = src->iec104_idle_timeout_sec;
    dst->web_interface_port            = src->web_interface_port;
    dst->sim_card_pin                  = src->sim_card_pin;
    dst->ntp_server_port               = src->ntp_server_port;
    dst->time_zone                     = src->time_zone;
    /* Sinir eski setter'larla aynidir: alan 17 bayt olsa da en fazla
     * MAX_*_LEN - 1 karakter saklanir (web ve konsol da bu siniri uygular). */
    copy_text(dst->apn.apn, MAX_APN_LEN, src->apn.apn);
    copy_text(dst->apn.user_name, MAX_APN_USER_NAME_LEN, src->apn.user_name);
    copy_text(dst->apn.user_pass, MAX_APN_PASSWORD_LEN, src->apn.user_pass);
    copy_text(dst->ntp_server, MAX_NTP_SERVER_LEN, src->ntp_server);

    /* Y3.13: ust sinir period * CLOCK_SECOND tasmasini onler. */
    dst->periodic_modem_reset_period = (src->periodic_modem_reset_period > PERIODIC_RESET_PERIOD_MAX_S)
                                       ? PERIODIC_RESET_PERIOD_MAX_S
                                       : src->periodic_modem_reset_period;
}

nvram_result_t modem_config_save(const modem_config_t *config)
{
    if (config == NULL) {
        return NVRAM_ERR_PARAM;
    }

    settings_system_t candidate = *settings_get_system();
    modem_config_copy_writable(config, &candidate.modem);

    return settings_save_system(&candidate);
}

nvram_result_t modem_config_save_phone_number(const phone_number_t *phone_number)
{
    if (phone_number == NULL) {
        return NVRAM_ERR_PARAM;
    }

    settings_system_t candidate = *settings_get_system();
    const size_t      copy_len  = (sizeof(candidate.modem.phone_num) < sizeof(phone_number->number))
                                  ? (sizeof(candidate.modem.phone_num) - 1U)
                                  : (sizeof(phone_number->number) - 1U);

    (void)memset(candidate.modem.phone_num, 0, sizeof(candidate.modem.phone_num));
    (void)memcpy(candidate.modem.phone_num, phone_number->number, copy_len);

    return settings_save_system(&candidate);
}

const modem_config_t* modem_config_get(void)
{
    return modem_config;
}


bool modem_config_is_ntp_active(void)
{
	bool ntp_server_valid = false;

	for(int i = 0; i < MAX_NTP_SERVER_LEN - 1; i++) 
	{
		if(modem_config->ntp_server[i] != '\0' &&
		   modem_config->ntp_server[i + 1] == '\0') {
			ntp_server_valid = true;
			break;
		}
	}

	return ntp_server_valid;
}

// serial_number (Read-Only)
uint32_t modem_config_get_serial_number(void)
{
	return modem_config->serial_number;
}


// web_interface_port (Read-Write)
uint16_t modem_config_get_web_port(void)
{
	return modem_config->web_interface_port;
}

uint16_t modem_config_get_web_first_data_timeout_sec(void)
{
	return modem_config->web_first_data_timeout_sec;
}

uint16_t modem_config_get_web_idle_timeout_sec(void)
{
	return modem_config->web_idle_timeout_sec;
}

uint16_t modem_config_get_iec104_first_data_timeout_sec(void)
{
	return modem_config->iec104_first_data_timeout_sec;
}

uint16_t modem_config_get_iec104_idle_timeout_sec(void)
{
	return modem_config->iec104_idle_timeout_sec;
}


// sim_card_pin (Read-Write)
uint16_t modem_config_get_sim_pin(void)
{
	return modem_config->sim_card_pin;
}


// sim_card_apn (Read-Write)
const char* modem_config_get_sim_apn(void)
{
	return modem_config->apn.apn;
}


const char* modem_config_get_sim_apn_username(void)
{
	return modem_config->apn.user_name;
}


// sim_card_apn_password (Read-Write)
const char* modem_config_get_sim_apn_password(void)
{
	return modem_config->apn.user_pass;
}


// ntp_server (Read-Write)
const char* modem_config_get_ntp_server(void)
{
	return modem_config->ntp_server;
}


// ntp_server_port (Read-Write)
uint16_t modem_config_get_ntp_port(void)
{
	return modem_config->ntp_server_port;
}


// time_zone (Read-Write)
int32_t modem_config_get_timezone(void)
{
	return modem_config->time_zone;
}


// production_date
uint32_t modem_config_get_production_date(void)
{
	return modem_config->production_date;
}


// lifetime
uint32_t modem_config_get_lifetime(void)
{
	return runtime_stats_get(RUNTIME_LIFETIME);
}

void modem_config_set_lifetime(uint32_t lifetime)
{
	runtime_stats_set(RUNTIME_LIFETIME, lifetime);
}

// periodic_modem_reset_period (Read-Write)
uint32_t modem_config_get_reset_period(void)
{
	return modem_config->periodic_modem_reset_period;
}


// commissioning_time
uint32_t modem_config_get_commissioning_time(void)
{
	return modem_config->commissioning_time;
}


// web session_counter
uint32_t modem_config_get_web_session_counter(void)
{
	return runtime_stats_get(RUNTIME_WEB_SESSIONS);
}

void modem_config_set_web_session_counter(uint32_t counter)
{
	runtime_stats_set(RUNTIME_WEB_SESSIONS, counter);
}

// iec session_counter
uint32_t modem_config_get_iec_session_counter(void)
{
	return runtime_stats_get(RUNTIME_IEC_SERVER_SESSIONS);
}	

void modem_config_set_iec_session_counter(uint32_t counter)
{
	runtime_stats_set(RUNTIME_IEC_SERVER_SESSIONS, counter);
}

void modem_config_get_simcard_phone_number(phone_number_t* phone_number)
{
	if(phone_number) {
		size_t copy_len = sizeof(phone_number->number) - 1U;

		if (copy_len > (sizeof(modem_config->phone_num) - 1U)) {
			copy_len = sizeof(modem_config->phone_num) - 1U;
		}

		memcpy(phone_number->number, modem_config->phone_num, copy_len);
		phone_number->number[sizeof(phone_number->number) - 1U] = '\0';
	}
}




/*** end of file ***/
