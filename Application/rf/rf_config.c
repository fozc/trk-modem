/*
 * rf_config.c
 *
 *  Created on: Feb 1, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * RF ayirici konfigurasyonu: 96 baytlik blok codec (default / CRC / RMW,
 * spec R2 Ek-A + R2-ek/ek2/ek3/ek4) + RAM SSOT store + staging.
 */

#include "rf_config.h"
#include "rf_scp_codec.h"
#include "types.h"
#include "settings.h"
#include <string.h>


/* ---------------------------------------------------------------------------
 * 96 baytlik blok codec (spec R2 Ek-A).
 * --------------------------------------------------------------------------- */

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) - SCP kutuphanesiyle ayni
 * parametreler. */
#define RF_CRC16_INIT   0xFFFFU
#define RF_CRC16_POLY   0x1021U

static uint16_t rf_config_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = RF_CRC16_INIT;

    for (size_t idx = 0U; idx < length; idx++)
    {
        crc = (uint16_t)(crc ^ (uint16_t)((uint32_t)data[idx] << 8U));
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 0x8000U) != 0U)
            {
                crc = (uint16_t)(((uint32_t)crc << 1U) ^ (uint32_t)RF_CRC16_POLY);
            }
            else
            {
                crc = (uint16_t)((uint32_t)crc << 1U);
            }
        }
    }
    return crc;
}

/* Default tablo - spec R2 section 3. rf_config_for_write, device NULL
 * iken bunu taban olarak kullanir. */
static const rf_feeder_config_t rf_config_default = RF_FEEDER_CONFIG_DEFAULTS;

const rf_feeder_config_t *rf_config_default_block_get(void)
{
    return &rf_config_default;
}

void rf_config_defaults(rf_feeder_t *cfg)
{
    if (cfg == NULL)
    {
        return;
    }

    cfg->config = rf_config_default;
    memset(cfg->r_eui64, 0, RF_EUI64_LEN);
    memset(cfg->s_eui64, 0, RF_EUI64_LEN);
    memset(cfg->t_eui64, 0, RF_EUI64_LEN);
    cfg->in_use = false;
}

void rf_config_copy_writable(const rf_feeder_config_t *src,
                             rf_feeder_config_t *dst)
{
    if ((src == NULL) || (dst == NULL))
    {
        return;
    }

    (void)memcpy(((uint8_t *)dst) + RF_CONFIG_WRITABLE_OFFS,
                 ((const uint8_t *)src) + RF_CONFIG_WRITABLE_OFFS,
                 RF_CONFIG_WRITABLE_LEN);
}

bool rf_config_for_write(const rf_feeder_config_t *ram,
                         const rf_feeder_config_t *device,
                         rf_feeder_config_t *out)
{
    rf_feeder_config_t block;

    if ((NULL == ram) || (NULL == out) ||
        (RF_CMD_OK != rf_scp_validate_config((const uint8_t *)ram,
                                             sizeof(*ram))))
    {
        return false;
    }
    block = (NULL != device) ? *device : rf_config_default;
    if (NULL == device)
    {
        block.phase_id = ram->phase_id;
    }
    rf_config_copy_writable(ram, &block);
    /* The hub uses this masked field to select the destination feeder. */
    block.fider_id = ram->fider_id;
    (void)memset(block.rf_reserved, 0, sizeof(block.rf_reserved));
    /* R1 4.10 requires zero reserved bytes and zero block CRC on writes. */
    block.crc16 = 0U;
    *out = block;
    return true;
}

bool rf_config_crc_ok(const rf_feeder_config_t *blk)
{
    bool is_valid = false;

    if (blk != NULL)
    {
        const uint16_t computed =
            rf_config_crc16((const uint8_t *)blk, RF_CONFIG_CRC_RANGE_LEN);
        is_valid = (computed == blk->crc16) ? true : false;
    }
    return is_valid;
}

uint16_t rf_config_crc_compute(const rf_feeder_config_t *blk)
{
    uint16_t crc = 0U;

    if (blk != NULL)
    {
        crc = rf_config_crc16((const uint8_t *)blk, RF_CONFIG_CRC_RANGE_LEN);
    }
    return crc;
}

uint16_t rf_config_writable_crc(const rf_feeder_config_t *blk)
{
    uint16_t crc = 0U;

    if (blk != NULL)
    {
        crc = rf_config_crc16(((const uint8_t *)blk) + RF_CONFIG_WRITABLE_OFFS,
                              RF_CONFIG_WRITABLE_LEN);
    }
    return crc;
}

/* ---------------------------------------------------------------------------
 * RF fider ayarlari ve envanter gunlugu tek RF blogundadir (settings).
 *
 * Okuma kalici blogu gosterir. Yazma tek aday uzerinden yapilir: aday
 * kalici bloktan kopyalanir, degistirilir ve rf_store_sync() ile kaydedilir.
 * Kayit basarisizsa aday atilir; sonraki kayit onu tasimaz. Grup APPLIED
 * sonucu ayri bir calisma durumudur, bu deposu degistirmez.
 * --------------------------------------------------------------------------- */

static settings_rf_t staged_block;
static bool          is_staging;

int rf_store_sync(void)
{
    if (!is_staging) {
        return -1;
    }

    const nvram_result_t result = settings_save_rf(&staged_block);

    is_staging = false;
    if (result != NVRAM_OK) {
        return -1;
    }

    return (settings_get_rf_health() == NVRAM_HEALTH_REDUNDANT) ? 0 : 1;
}

const rf_feeder_t *rf_store_get(feeder_id_t line_id)
{
    if (line_id >= MAX_POWER_LINE_COUNT) {
        return NULL;
    }

    return &settings_get_rf()->feeder[line_id];
}

rf_feeder_t *rf_store_get_mutable(feeder_id_t line_id)
{
    if ((line_id >= MAX_POWER_LINE_COUNT) || !is_staging) {
        return NULL;
    }

    return &staged_block.feeder[line_id];
}

const rf_inventory_journal_t *rf_store_get_journal(void)
{
    return &settings_get_rf()->journal;
}

rf_inventory_journal_t *rf_store_get_journal_mutable(void)
{
    return is_staging ? &staged_block.journal : NULL;
}

bool rf_store_stage_begin(void)
{
    /* Ic ice aday desteklenmez. */
    if (is_staging) {
        return false;
    }

    staged_block = *settings_get_rf();
    is_staging   = true;

    return true;
}

void rf_store_stage_abort(void)
{
    is_staging = false;
}

/* ---------------------------------------------------------------------------
 * EUI-64 yardimcilari: ham 8 bayt (MSB-first) <-> 16-hex string.
 * --------------------------------------------------------------------------- */

void rf_eui64_to_hex(const uint8_t eui[RF_EUI64_LEN], char out[RF_EUI64_HEX_LEN])
{
    static const char hex_chars[] = "0123456789ABCDEF";

    if ((eui == NULL) || (out == NULL)) {
        return;
    }

    for (unsigned int i = 0U; i < RF_EUI64_LEN; i++)
    {
        out[(i * 2)]     = hex_chars[(eui[i] >> 4) & 0x0FU];
        out[(i * 2) + 1] = hex_chars[eui[i] & 0x0FU];
    }
    out[RF_EUI64_HEX_LEN - 1] = '\0';
}

static int hex_nibble(char c)
{
    if ((c >= '0') && (c <= '9')) { return c - '0'; }
    if ((c >= 'A') && (c <= 'F')) { return c - 'A' + 10; }
    if ((c >= 'a') && (c <= 'f')) { return c - 'a' + 10; }
    return -1;
}

bool rf_eui64_from_hex(uint8_t eui[RF_EUI64_LEN], const char *hex)
{
    if ((NULL == eui) || (NULL == hex))
    {
        return false;
    }

    /* Bos string = atanmamis (tum-sifir). */
    if ('\0' == hex[0])
    {
        (void)memset(eui, 0, RF_EUI64_LEN);
        return true;
    }

    size_t length = 0U;
    while ((RF_EUI64_LEN * 2U > length) && ('\0' != hex[length]))
    {
        length++;
    }
    if ((RF_EUI64_LEN * 2U != length) || ('\0' != hex[length]))
    {
        return false;
    }
    uint8_t decoded[RF_EUI64_LEN];
    for (size_t index = 0U; RF_EUI64_LEN > index; index++)
    {
        const int32_t hi = hex_nibble(hex[index * 2U]);
        const int32_t lo = hex_nibble(hex[index * 2U + 1U]);
        if ((0 > hi) || (0 > lo))
        {
            return false;
        }
        decoded[index] = (uint8_t)((hi << 4) | lo);
    }
    (void)memcpy(eui, decoded, sizeof(decoded));
    return true;
}

bool rf_eui64_is_zero(const uint8_t eui[RF_EUI64_LEN])
{
    bool is_zero = true;

    if (eui != NULL) {
        for (unsigned int i = 0U; i < RF_EUI64_LEN; i++) {
            if (eui[i] != 0U) {
                is_zero = false;
                break;
            }
        }
    }
    return is_zero;
}

/*** end of file ***/
