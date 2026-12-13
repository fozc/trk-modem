/*
 * modbus_config.c
 *
 *  Created on: Jan 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Modbus seri hat ayarlari (SYSTEM blogu) ve RAM'deki son istisna bilgisi.
 */

#include "modbus_config.h"

#include "settings.h"

/* Son istisna: yalniz RAM (kalici degil). */
static uint8_t  last_error_code;
static uint32_t last_error_time;

const modbus_configs_t *modbus_config_get(void)
{
    return &settings_get_system()->modbus;
}

nvram_result_t modbus_config_save(const modbus_configs_t *config)
{
    if ((config == NULL) || ((config->stop_bits != 1U) && (config->stop_bits != 2U))) {
        return NVRAM_ERR_PARAM;
    }

    settings_system_t candidate = *settings_get_system();
    candidate.modbus = *config;

    return settings_save_system(&candidate);
}

uint8_t modbus_config_get_device_addr(void)
{
    return modbus_config_get()->device_addr;
}

uint32_t modbus_config_get_baud_rate(void)
{
    return modbus_config_get()->baud_rate;
}

uint8_t modbus_config_get_stop_bits(void)
{
    return modbus_config_get()->stop_bits;
}

uint8_t modbus_config_get_last_error_code(void)
{
    return last_error_code;
}

void modbus_config_set_last_error_code(uint8_t code)
{
    last_error_code = code;
}

uint32_t modbus_config_get_last_error_time(void)
{
    return last_error_time;
}

void modbus_config_set_last_error_time(uint32_t unix_time)
{
    last_error_time = unix_time;
}

/*** end of file ***/
