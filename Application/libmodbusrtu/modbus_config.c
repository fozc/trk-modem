/*
 * modbus_config.c
 *
 *  Created on: Jan 31, 2026
 *      Author: fatih
 */
#include "modbus_config.h"
#include "app_nvram.h"
#include "bsp.h"

#define modbus_config (app_nvram_get_modbus_config_rw())

int modbus_config_sync(void)
{
	return app_nvram_sync(false);
}

// ============================================
// Global Config Access
// ============================================

const modbus_configs_t* modbus_config_get(void)
{
	return modbus_config;
}

void modbus_config_set(const modbus_configs_t* config)
{
	if(config) {
		*modbus_config = *config;
	}
}

// ============================================
// Global Config Field Getters/Setters
// ============================================

// device_addr
uint8_t modbus_config_get_device_addr(void)
{
	return modbus_config->device_addr;
}

void modbus_config_set_device_addr(uint8_t addr)
{
	modbus_config->device_addr = addr;
}

// last_error_code
uint8_t modbus_config_get_last_error_code(void)
{
	return modbus_config->last_error_code;
}

void modbus_config_set_last_error_code(uint8_t code)
{
	modbus_config->last_error_code = code;
}

// last_error_time (Unix epoch seconds, RAM-only - not persisted in NVRAM)
static uint32_t s_last_error_time = 0U;

uint32_t modbus_config_get_last_error_time(void)
{
	return s_last_error_time;
}

void modbus_config_set_last_error_time(uint32_t unix_time)
{
	s_last_error_time = unix_time;
}

// baud_rate
uint32_t modbus_config_get_baud_rate(void)
{
	return modbus_config->baud_rate;
}

void modbus_config_set_baud_rate(uint32_t baud)
{
	modbus_config->baud_rate = baud;
}

uint8_t modbus_config_get_stop_bits(void)
{
	return modbus_config->stop_bits;
}

bool modbus_config_set_stop_bits(uint8_t bits)
{
	if ((1U != bits) && (2U != bits))
	{
		return false;  /* only 8N1 and 8N2 are supported */
	}
	modbus_config->stop_bits = bits;
	return true;
}
