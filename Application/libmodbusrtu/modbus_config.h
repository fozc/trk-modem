/*
 * modbus_config.h
 *
 *  Created on: Jan 31, 2026
 *      Author: fatih
 */

#ifndef LIBMODBUSRTU_MODBUS_CONFIG_H_
#define LIBMODBUSRTU_MODBUS_CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include "types.h"

#include "libnvram/nvram.h"

/* Register adresleri derleme zamaninda sabittir (modbus_map.h). Kalici olan
 * seri hat ayarlaridir (SYSTEM blogu); son istisna kodu ve zamani RAM'dedir. */

/** @brief Kalici Modbus ayarlari (SYSTEM blogu). */
const modbus_configs_t *modbus_config_get(void);

/**
 * @brief Modbus ayarlarini SYSTEM bloguna kaydeder.
 *
 * Gecersiz stop_bits (1 veya 2 degil) Flash'a erismeden reddedilir. Basarisiz
 * kayitta RAM ve Flash eski degerde kalir.
 */
nvram_result_t modbus_config_save(const modbus_configs_t *config);

uint8_t modbus_config_get_device_addr(void);
uint32_t modbus_config_get_baud_rate(void);
uint8_t modbus_config_get_stop_bits(void);

/* Son Modbus istisnasi; yalniz RAM, kalici degil. */
uint8_t modbus_config_get_last_error_code(void);
void modbus_config_set_last_error_code(uint8_t code);
uint32_t modbus_config_get_last_error_time(void);
void modbus_config_set_last_error_time(uint32_t unix_time);

#endif /* LIBMODBUSRTU_MODBUS_CONFIG_H_ */
