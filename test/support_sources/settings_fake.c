/*
 * settings_fake.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * settings.h arayuzunun RAM sahtesi (bkz. settings_fake.h).
 */

#include "settings_fake.h"

#include <string.h>

static settings_system_t system_block;
static settings_iec104_t iec104_block;
static settings_rf_t     rf_block;
static settings_auth_t   auth_block;

static nvram_result_t save_result;
static nvram_health_t rf_health;
static bool           is_auth_trusted;
static bool           relay_save_result;
static bool           factory_reset_result;
static uint8_t        relay_states;
static uint32_t       save_count;
static uint32_t       factory_reset_count;

/* Basarida aday bloga kopyalanir; aksi halde blok degismez. */
static nvram_result_t save_block(void *block, const void *candidate, size_t size)
{
    save_count++;
    if (candidate == NULL) {
        return NVRAM_ERR_PARAM;
    }
    if (save_result == NVRAM_OK) {
        (void)memcpy(block, candidate, size);
    }

    return save_result;
}

void settings_fake_reset(void)
{
    (void)memset(&system_block, 0, sizeof(system_block));
    (void)memset(&iec104_block, 0, sizeof(iec104_block));
    (void)memset(&rf_block, 0, sizeof(rf_block));
    (void)memset(&auth_block, 0, sizeof(auth_block));
    save_result          = NVRAM_OK;
    rf_health            = NVRAM_HEALTH_REDUNDANT;
    is_auth_trusted      = true;
    relay_save_result    = true;
    factory_reset_result = true;
    relay_states         = 0U;
    save_count           = 0U;
    factory_reset_count  = 0U;
}

settings_system_t *settings_fake_system(void)
{
    return &system_block;
}

settings_iec104_t *settings_fake_iec104(void)
{
    return &iec104_block;
}

settings_rf_t *settings_fake_rf(void)
{
    return &rf_block;
}

settings_auth_t *settings_fake_auth(void)
{
    return &auth_block;
}

bool settings_fake_set_rf_feeder(uint32_t line, const rf_feeder_t *feeder)
{
    if ((line >= MAX_POWER_LINE_COUNT) || (feeder == NULL)) {
        return false;
    }
    rf_block.feeder[line] = *feeder;

    return true;
}

void settings_fake_set_save_result(nvram_result_t result)
{
    save_result = result;
}

void settings_fake_set_rf_health(nvram_health_t health)
{
    rf_health = health;
}

void settings_fake_set_auth_trusted(bool is_trusted)
{
    is_auth_trusted = is_trusted;
}

void settings_fake_set_relay_save_result(bool result)
{
    relay_save_result = result;
}

void settings_fake_set_factory_reset_result(bool result)
{
    factory_reset_result = result;
}

uint32_t settings_fake_save_count(void)
{
    return save_count;
}

uint32_t settings_fake_factory_reset_count(void)
{
    return factory_reset_count;
}

/* ------------------------------------------------------- settings.h API */

void settings_init(void)
{
}

const settings_system_t *settings_get_system(void)
{
    return &system_block;
}

nvram_result_t settings_save_system(const settings_system_t *candidate)
{
    return save_block(&system_block, candidate, sizeof(system_block));
}

const settings_iec104_t *settings_get_iec104(void)
{
    return &iec104_block;
}

nvram_result_t settings_save_iec104(const settings_iec104_t *candidate)
{
    return save_block(&iec104_block, candidate, sizeof(iec104_block));
}

const settings_rf_t *settings_get_rf(void)
{
    return &rf_block;
}

nvram_result_t settings_save_rf(const settings_rf_t *candidate)
{
    return save_block(&rf_block, candidate, sizeof(rf_block));
}

nvram_health_t settings_get_rf_health(void)
{
    return rf_health;
}

const settings_auth_t *settings_get_auth(void)
{
    return is_auth_trusted ? &auth_block : NULL;
}

nvram_result_t settings_save_auth(const settings_auth_t *candidate)
{
    return save_block(&auth_block, candidate, sizeof(auth_block));
}

uint8_t settings_get_relay_states(void)
{
    return relay_states;
}

bool settings_save_relay_states(uint8_t states)
{
    if (!relay_save_result) {
        return false;
    }
    relay_states = states;

    return true;
}

bool settings_factory_reset(void)
{
    factory_reset_count++;

    return factory_reset_result;
}

/*** end of file ***/
