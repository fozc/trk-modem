/*
 * rf_config.h
 *
 *  Created on: Feb 1, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * RF ayirici konfigurasyonu: 96 baytlik blok codec (default / CRC / RMW)
 * + RAM SSOT store + staging API + EUI-64 yardimcilari.
 */

#ifndef RF_RF_CONFIG_H_
#define RF_RF_CONFIG_H_

#include <stdint.h>
#include <stdbool.h>
#include "rf_types.h"
#include "types.h"

/* RF fider ayar blogunun varsayilanlari - spec R2 section 3. settings.c
 * sabit varsayilan tablosu da bunu kullanir. */
#define RF_FEEDER_CONFIG_DEFAULTS \
{ \
    .zone_id                = 1U,                 \
    .fider_id               = 0U,                 \
    .phase_id               = RF_CONFIG_PHASE_L1, \
    .nominal_current        = 6.0f,               \
    .ia_threshold           = 13.0f,              \
    .is_safety              = 0.300f,             \
    .di_dt_threshold        = 1000.0f,            \
    .line_break_threshold   = 2.0f,               \
    .line_frequency         = 50U,                \
    .threshold_ms           = 60U,                \
    .t_reclaim_sec          = 30U,                \
    .t_mem_dead_sec         = 180U,               \
    .inrush_timer_ms        = 60U,                \
    .inrush_multiplier      = 5.0f,               \
    .dead_line_verify_ms    = 200U,               \
    .sync_trip_delay_ms     = 100U,               \
    .trip_pulse_duration_ms = 40U,                \
    .set_count              = 3U,                 \
    .operating_mode         = 0U,                 \
    .trip_mode              = 0U,                 \
    .inrush_100hz_ratio     = 39U,                \
    .clp_enabled            = 0U,                 \
    .clp_multiplier         = 2.0f,               \
    .clp_duration_ms        = 5000U,              \
    .vtrip_target           = 32.0f,              \
    .rf_channel             = 0U,                 \
    .rf_atim                = 0U,                 \
    .last_modem_eui         = {0U},               \
    .rf_reserved            = {0U},               \
    .crc16                  = 0U                  \
}

/* --- 96 baytlik blok codec (spec R2 Ek-A) ------------------------------ */

/**
 * @brief Spec default blogu (R2 section 3; const). Boot/defaults kaynagi.
 * @return 96 baytlik default bloga const isaretci.
 */
const rf_feeder_config_t *rf_config_default_block_get(void);

/**
 * @brief Feeder kaydi default'u: default blok + atanmamis EUI-64'ler +
 *        in_use = false.
 */
void rf_config_defaults(rf_feeder_t *cfg);

/**
 * @brief Yalniz yazilabilir araligi (@3-56) kopyala.
 */
void rf_config_copy_writable(const rf_feeder_config_t *src,
                             rf_feeder_config_t *dst);

/**
 * Build a validated SCP configuration write block from RAM settings.
 * The target Fider_ID always comes from ram (1..4). Other masked fields
 * may use the optional diagnostic device block; no device GET is sent.
 * Reserved bytes and block CRC are zero. Writable CRC is separate.
 * Failure leaves out untouched, including when out aliases ram/device.
 */
bool rf_config_for_write(const rf_feeder_config_t *ram,
                         const rf_feeder_config_t *device,
                         rf_feeder_config_t *out);

/**
 * @brief Blok CRC-16'sini dogrula (ofset 0-93, CCITT-FALSE).
 *
 * Dikkat: SCP GET cevap yolunda cihaz @94'u 0/farkli gonderebilir
 * (R2-ek4) - bu kontrol yalniz FRAM-boot benzeri baglamda kullanilmalidir.
 */
bool rf_config_crc_ok(const rf_feeder_config_t *blk);

/**
 * @brief Blok CRC-16'sini hesapla (kapsam: ofset 0-93).
 *
 * CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF).
 */
uint16_t rf_config_crc_compute(const rf_feeder_config_t *blk);

/**
 * @brief Yazilabilir-CRC (cfg_crc) - write-verify teyidi (R2-ek3).
 *
 * Yalniz maske-DISI (@3-56) yazilabilir alanlar uzerinden CRC-16/
 * CCITT-FALSE. 96B blogun tam-CRC'si DEGILDIR; maskeli alanlar cihaz-ozel
 * oldugundan karsilastirilamaz. 0x21/0x28 govdesindeki cfg_crc ile
 * esitligi kontrol edilir.
 */
uint16_t rf_config_writable_crc(const rf_feeder_config_t *blk);

/* --- RF blogu: kalici okuma ve tek aday ------------------------------ */

/** @brief Kalici fider kaydina okuma erisimi; gecersiz indekste NULL. */
const rf_feeder_t* rf_store_get(feeder_id_t line_id);

/** @brief Aday fider kaydi; aday acik degilse veya indeks gecersizse NULL. */
rf_feeder_t* rf_store_get_mutable(feeder_id_t line_id);

/** @brief Kalici envanter gunlugu. */
const rf_inventory_journal_t *rf_store_get_journal(void);

/** @brief Adaydaki envanter gunlugu; aday acik degilse NULL. */
rf_inventory_journal_t *rf_store_get_journal_mutable(void);

/**
 * @brief Adayi kalici RF bloguna kaydeder ve adayi kapatir.
 *
 * @return 0 iki kopya dogrulandi, 1 kayit basarili ama yedek eksik,
 *         -1 aday yok veya kayit basarisiz (kalici blok degismedi ya da
 *         belirsiz; aday atildi).
 */
int rf_store_sync(void);

/** @brief Kalici bloktan aday acar; aday zaten aciksa false. */
bool rf_store_stage_begin(void);

/** @brief Adayi atar; kalici blok degismez. */
void rf_store_stage_abort(void);

/* --- EUI-64 yardimcilari ------------------------------------------------ */

/** @brief Ham 8 bayt (MSB-first) -> 16-hex string (+ NUL). */
void rf_eui64_to_hex(const uint8_t eui[RF_EUI64_LEN], char out[RF_EUI64_HEX_LEN]);

/**
 * @brief 16-hex string -> ham 8 bayt. Bos string = atanmamis (tum-sifir).
 * @return true gecerli; false gecersiz karakter/uzunluk.
 */
bool rf_eui64_from_hex(uint8_t eui[RF_EUI64_LEN], const char *hex);

/** @return true tum baytlar sifir (atanmamis). */
bool rf_eui64_is_zero(const uint8_t eui[RF_EUI64_LEN]);

#endif /* RF_RF_CONFIG_H_ */
