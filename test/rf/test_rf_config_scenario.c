/*
 * test_rf_config_scenario.c
 *
 *  Created on: Aug 20, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * RF config modulu host testleri: 96B blok codec (default / CRC / RMW,
 * spec R2 Ek-A + R2-ek3/ek4) + RAM store/staging + EUI-64 yardimcilari.
 *
 * Kullanim: ceedling test:test_rf_config_scenario
 */

#include "unity.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stddef.h>   /* offsetof */
#include <stdint.h>
#include "rf_config.h"
#include "rf_types.h"
#include "rf_scp_codec.h"
#include "settings_fake.h"
#include "../fixtures/rf_scp_vectors.h"
#include <math.h>

TEST_SOURCE_FILE("settings_fake.c")
TEST_SOURCE_FILE("rf_scp_codec.c")
TEST_SOURCE_FILE("rf_scp.c")

#define TEST_CHECK(condition, message) \
    TEST_ASSERT_TRUE_MESSAGE((condition), (message))

static bool floats_close(float a, float b)
{
    float d = a - b;
    if (d < 0.0f) { d = -d; }
    return (d < 0.001f) ? true : false;
}

/** Bagimsiz CRC-16/CCITT-FALSE referansi (codec ile ayni olmamali). */
static uint16_t ref_crc16_ccitt_false(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFU;

    for (size_t i = 0U; i < len; i++)
    {
        crc ^= (uint16_t)((uint16_t)data[i] << 8U);
        for (uint8_t b = 0U; b < 8U; b++)
        {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1U) ^ 0x1021U)
                                  : (uint16_t)(crc << 1U);
        }
    }
    return crc;
}

/* CRC-16/CCITT-FALSE check value: "123456789" -> 0x29B1. */
void test_crc16_check_value(void)
{
    TEST_CHECK(ref_crc16_ccitt_false((const uint8_t *)"123456789", 9U) == 0x29B1U,
               "ref CRC-16/CCITT-FALSE check value 0x29B1");
}

static void fill_example_ram(rf_feeder_config_t *ram)
{
    (void)memset(ram, 0, sizeof(*ram));
    ram->zone_id = 2U;
    ram->fider_id = 4U;
    ram->phase_id = RF_CONFIG_PHASE_L2;
    ram->nominal_current = 10.0f;
    ram->ia_threshold = 15.0f;
    ram->is_safety = 0.200f;
    ram->di_dt_threshold = 500.0f;
    ram->line_break_threshold = 3.5f;
    ram->line_frequency = 60U;
    ram->threshold_ms = 90U;
    ram->t_reclaim_sec = 90U;
    ram->t_mem_dead_sec = 300U;
    ram->inrush_timer_ms = 40U;
    ram->inrush_multiplier = 7.5f;
    ram->dead_line_verify_ms = 150U;
    ram->sync_trip_delay_ms = 50U;
    ram->trip_pulse_duration_ms = 60U;
    ram->set_count = 2U;
    ram->operating_mode = 1U;
    ram->trip_mode = 1U;
    ram->inrush_100hz_ratio = 25U;
    ram->clp_enabled = 1U;
    ram->clp_multiplier = 2.5f;
    ram->clp_duration_ms = 4000U;
    ram->vtrip_target = 36.0f;
}

void test_layout(void)
{
    /* 1) Yapi boyutu ve ofsetler (spec R2 Ek-A) - _Static_assert ayrica korur */
    TEST_CHECK(sizeof(rf_feeder_config_t) == 96U, "struct size == 96");
    TEST_CHECK(offsetof(rf_feeder_config_t, zone_id) == 0U, "offset zone_id=0");
    TEST_CHECK(offsetof(rf_feeder_config_t, phase_id) == 2U, "offset phase_id=2");
    TEST_CHECK(offsetof(rf_feeder_config_t, nominal_current) == 3U, "offset nominal_current=3");
    TEST_CHECK(offsetof(rf_feeder_config_t, line_frequency) == 23U, "offset line_frequency=23");
    TEST_CHECK(offsetof(rf_feeder_config_t, vtrip_target) == 53U, "offset vtrip_target=53");
    TEST_CHECK(offsetof(rf_feeder_config_t, rf_channel) == 57U, "offset rf_channel=57");
    TEST_CHECK(offsetof(rf_feeder_config_t, rf_atim) == 58U, "offset rf_atim=58");
    TEST_CHECK(offsetof(rf_feeder_config_t, last_modem_eui) == 59U, "offset last_modem_eui=59");
    TEST_CHECK(offsetof(rf_feeder_config_t, rf_reserved) == 67U, "offset rf_reserved=67");
    TEST_CHECK(offsetof(rf_feeder_config_t, crc16) == 94U, "offset crc16=94");
    TEST_CHECK(sizeof(rf_feeder_t) == 121U, "rf_feeder_t size == 121");
}

void test_defaults(void)
{
    const rf_feeder_config_t *d = rf_config_default_block_get();

    TEST_CHECK(d != NULL, "default block available");
    TEST_CHECK(d->zone_id == 1U && d->fider_id == 0U, "default topology zone=1 fider=0");
    TEST_CHECK(floats_close(d->nominal_current, 6.0f), "default nominal 6.0");
    TEST_CHECK(floats_close(d->ia_threshold, 13.0f), "default ia 13.0");
    TEST_CHECK(floats_close(d->is_safety, 0.300f), "default is_safety 0.300");
    TEST_CHECK(floats_close(d->di_dt_threshold, 1000.0f), "default di_dt 1000");
    TEST_CHECK(floats_close(d->line_break_threshold, 2.0f), "default line_break 2.0");
    TEST_CHECK(d->line_frequency == 50U, "default freq 50");
    TEST_CHECK(d->threshold_ms == 60U, "default threshold_ms 60");
    TEST_CHECK(d->t_reclaim_sec == 30U, "default t_reclaim 30");
    TEST_CHECK(d->t_mem_dead_sec == 180U, "default t_mem_dead 180");
    TEST_CHECK(d->inrush_timer_ms == 60U, "default inrush_timer 60");
    TEST_CHECK(floats_close(d->inrush_multiplier, 5.0f), "default inrush_mult 5");
    TEST_CHECK(d->dead_line_verify_ms == 200U, "default dead_line 200");
    TEST_CHECK(d->sync_trip_delay_ms == 100U, "default sync_trip 100");
    TEST_CHECK(d->trip_pulse_duration_ms == 40U, "default trip_pulse 40");
    TEST_CHECK(d->set_count == 3U, "default set_count 3");
    TEST_CHECK(d->operating_mode == 0U, "default op_mode 0");
    TEST_CHECK(d->trip_mode == 0U, "default trip_mode 0");
    TEST_CHECK(d->inrush_100hz_ratio == 39U, "default inrush_100hz 39");
    TEST_CHECK(d->clp_enabled == 0U, "default clp_enabled 0");
    TEST_CHECK(floats_close(d->clp_multiplier, 2.0f), "default clp_mult 2");
    TEST_CHECK(d->clp_duration_ms == 5000U, "default clp_duration 5000");
    TEST_CHECK(floats_close(d->vtrip_target, 32.0f), "default vtrip 32");

    /* Feeder kaydi default'u */
    {
        rf_feeder_t cfg;
        rf_config_defaults(&cfg);
        TEST_CHECK(cfg.in_use == false, "feeder default in_use=false");
        TEST_CHECK(rf_eui64_is_zero(cfg.r_eui64) &&
                   rf_eui64_is_zero(cfg.s_eui64) &&
                   rf_eui64_is_zero(cfg.t_eui64), "feeder default EUI'ler atanmamis");
        TEST_CHECK(floats_close(cfg.config.nominal_current, 6.0f),
                   "feeder default config = default blok");
    }
}

void test_for_write_rmw(void)
{
    rf_feeder_config_t ram_blk;
    rf_feeder_config_t dev_blk;
    rf_feeder_config_t out;

    fill_example_ram(&ram_blk);

    (void)memset(&dev_blk, 0, sizeof(dev_blk));
    dev_blk.zone_id = 4U;
    dev_blk.fider_id = 3U;
    dev_blk.phase_id = RF_CONFIG_PHASE_L3;
    dev_blk.rf_channel = 17U;
    dev_blk.rf_atim = 9U;
    for (size_t k = 0U; k < 8U; k++)
    {
        dev_blk.last_modem_eui[k] = (uint8_t)(0x11U * (uint8_t)(k + 1U));
    }
    dev_blk.vtrip_target = 30.0f;  /* RAM'de 36.0 gelmeli */
    dev_blk.crc16 = rf_config_crc_compute(&dev_blk);

    TEST_CHECK(rf_config_for_write(&ram_blk, &dev_blk, &out) == true, "for_write(dev) OK");
    TEST_CHECK(out.crc16 == 0U, "write block CRC is zero");
    TEST_CHECK(out.zone_id == 4U, "RMW zone from device");
    TEST_CHECK(out.fider_id == 4U, "target feeder from RAM");
    TEST_CHECK(out.phase_id == RF_CONFIG_PHASE_L3, "RMW phase from device");
    TEST_CHECK(out.rf_channel == 17U, "RMW rf_channel from device");
    TEST_CHECK(out.rf_atim == 9U, "RMW rf_atim from device");
    TEST_CHECK(memcmp(out.last_modem_eui, dev_blk.last_modem_eui, 8U) == 0,
               "RMW last_modem_eui from device");
    TEST_CHECK(floats_close(out.vtrip_target, 36.0f), "RMW writable vtrip from RAM");
    TEST_CHECK((out.operating_mode == 1U) && (out.clp_enabled == 1U),
               "RMW writable flags from RAM");
    {
        bool res_zero = true;
        for (size_t i = 0U; i < sizeof(out.rf_reserved); i++)
        {
            if (out.rf_reserved[i] != 0U) { res_zero = false; break; }
        }
        TEST_CHECK(res_zero == true, "for_write rf_reserved zeroed");
    }
    TEST_CHECK(rf_config_crc_compute(&out) ==
               ref_crc16_ccitt_false((const uint8_t *)&out, RF_CONFIG_CRC_RANGE_LEN),
               "codec CRC == bagimsiz referans");

    /* device = NULL yolu: default taban + RAM writable + RAM phase. */
    TEST_CHECK(rf_config_for_write(&ram_blk, NULL, &out) == true, "for_write(default) OK");
    TEST_CHECK(out.zone_id == rf_config_default_block_get()->zone_id,
               "default-taban zone");
    TEST_CHECK(out.phase_id == RF_CONFIG_PHASE_L2, "default-taban phase RAM'den");
    TEST_CHECK(floats_close(out.vtrip_target, 36.0f), "default-taban writable RAM'den");
    TEST_CHECK(out.crc16 == 0U, "default write block CRC is zero");

    /* NULL parametre reddi. */
    TEST_CHECK(rf_config_for_write(NULL, &dev_blk, &out) == false, "for_write NULL ram reddi");
    TEST_CHECK(rf_config_for_write(&ram_blk, &dev_blk, NULL) == false, "for_write NULL out reddi");
}

void test_writable_crc(void)
{
    rf_feeder_config_t blk;
    const rf_feeder_config_t *d = rf_config_default_block_get();

    blk = *d;
    TEST_CHECK(rf_config_writable_crc(&blk) ==
               ref_crc16_ccitt_false(((const uint8_t *)&blk) + RF_CONFIG_WRITABLE_OFFS,
                                     RF_CONFIG_WRITABLE_LEN),
               "writable_crc == referans (@3-56)");

    /* Writable alan degisince cfg_crc degismeli; maskeli alan degisince
     * DEGISMEMELI (cfg_crc yalniz yazilabilir alanlari kapsar - R2-ek3). */
    blk = *d;
    blk.nominal_current = 99.0f;
    TEST_CHECK(rf_config_writable_crc(&blk) != rf_config_writable_crc(d),
               "cfg_crc writable degisimden etkilenir");

    blk = *d;
    blk.rf_channel = 42U;
    blk.rf_atim = 7U;
    blk.zone_id = 5U;
    TEST_CHECK(rf_config_writable_crc(&blk) == rf_config_writable_crc(d),
               "cfg_crc maskeli degisimden etkilenmez");
}

void test_store_and_staging(void)
{
    const rf_feeder_t *ro = NULL;
    rf_feeder_t *rw = NULL;
    rf_feeder_t probe;

    settings_fake_reset();

    /* Init: NVRAM aynasindan yukleme. */
    ro = rf_store_get(FEEDER_1);
    TEST_CHECK(ro != NULL, "store get OK");
    TEST_CHECK(ro->in_use == false, "init sonrasi in_use=false (mock sifir)");

    /* Aday disinda yazma erisimi ve kayit yoktur. */
    TEST_CHECK(rf_store_get_mutable(FEEDER_1) == NULL, "aday yokken yazma erisimi yok");
    TEST_CHECK(rf_store_sync() == -1, "aday yokken kayit reddedilir");
    TEST_CHECK((int)settings_fake_save_count() == 0, "aday yokken RF blogu yazilmadi");

    /* Aday -> kalici RF blogu. */
    probe = *ro;
    TEST_CHECK(rf_store_stage_begin() == true, "stage_begin OK");
    rw = rf_store_get_mutable(FEEDER_1);
    rw->in_use = true;
    rw->config.fider_id = 2U;
    TEST_CHECK(rf_store_sync() == 0, "store sync OK");
    TEST_CHECK((int)settings_fake_save_count() == 1, "RF blogu bir kez yazildi");
    TEST_CHECK(settings_fake_rf()->feeder[FEEDER_1].config.fider_id == 2U,
               "kalici bloga yazildi");

    /* Staging: yarim kalan POST kirletmemeli. */
    ro = rf_store_get(FEEDER_1);
    TEST_CHECK(ro->config.fider_id == 2U, "re-init NVRAM aynasindan yukler");

    TEST_CHECK(rf_store_stage_begin() == true, "stage_begin OK");
    TEST_CHECK(rf_store_stage_begin() == false, "ic ice staging reddedilir");
    rw = rf_store_get_mutable(FEEDER_1);
    rw->config.fider_id = 7U;   /* parse yarida kaldi simulasyonu */
    rf_store_stage_abort();
    ro = rf_store_get(FEEDER_1);
    TEST_CHECK(ro->config.fider_id == 2U, "abort sonrasi committed deger korunur");

    /* Kayit yolu: aday -> kalici. */
    TEST_CHECK(rf_store_stage_begin() == true, "ikinci stage_begin OK");
    rw = rf_store_get_mutable(FEEDER_1);
    rw->config.fider_id = 4U;
    TEST_CHECK(rf_store_sync() == 0, "ikinci kayit OK");
    ro = rf_store_get(FEEDER_1);
    TEST_CHECK(ro->config.fider_id == 4U, "kayit sonrasi yeni deger gorunur");
    TEST_CHECK(rf_store_get_mutable(FEEDER_1) == NULL, "kayit adayi kapatir");

    /* Sinir kontrolleri. */
    TEST_CHECK(rf_store_get(MAX_POWER_LINE_COUNT) == NULL, "store get sinir disi NULL");
    TEST_CHECK(rf_store_get_mutable(MAX_POWER_LINE_COUNT) == NULL,
               "store get_mutable sinir disi NULL");
    TEST_CHECK(settings_fake_set_rf_feeder(MAX_POWER_LINE_COUNT, &probe) == false,
               "store set sinir disi reddi");
}

/* RF ayari ve envanter gunlugu ayni bloktadir: biri kaydedilirken digeri
 * kalici degeriyle kalir. */
void test_rf_settings_save_keeps_inventory_journal(void)
{
    settings_fake_reset();
    settings_fake_rf()->journal.pending = 1U;
    settings_fake_rf()->journal.count = 2U;
    const rf_inventory_journal_t before = settings_get_rf()->journal;

    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_mutable(FEEDER_1)->config.fider_id = 9U;
    TEST_ASSERT_EQUAL_INT(0, rf_store_sync());

    TEST_ASSERT_EQUAL_UINT8(9U, rf_store_get(FEEDER_1)->config.fider_id);
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get_journal(), sizeof(before));
}

void test_rf_inventory_save_keeps_feeder_settings(void)
{
    settings_fake_reset();
    settings_fake_rf()->feeder[FEEDER_1].config.fider_id = 5U;
    const settings_rf_t before = *settings_get_rf();

    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_journal_mutable()->pending = 1U;
    TEST_ASSERT_EQUAL_INT(0, rf_store_sync());

    TEST_ASSERT_EQUAL_UINT8(1U, rf_store_get_journal()->pending);
    TEST_ASSERT_EQUAL_MEMORY(before.feeder, settings_get_rf()->feeder, sizeof(before.feeder));
}

/* Basarisiz RF kaydi adayi kapatir; sonraki envanter kaydi onu tasimaz. */
void test_failed_rf_save_is_not_persisted_by_next_inventory_save(void)
{
    settings_fake_reset();
    settings_fake_rf()->feeder[FEEDER_1].config.fider_id = 5U;

    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_mutable(FEEDER_1)->config.fider_id = 9U;
    settings_fake_set_save_result(NVRAM_ERR_WRITE);
    TEST_ASSERT_EQUAL_INT(-1, rf_store_sync());
    TEST_ASSERT_NULL(rf_store_get_mutable(FEEDER_1));

    settings_fake_set_save_result(NVRAM_OK);
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_journal_mutable()->pending = 1U;
    TEST_ASSERT_EQUAL_INT(0, rf_store_sync());

    TEST_ASSERT_EQUAL_UINT8(5U, rf_store_get(FEEDER_1)->config.fider_id);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_store_get_journal()->pending);
}

/* Yedek kopya yazilamadiysa kayit basarili, fakat uyari kodu (1) doner. */
void test_rf_save_reports_single_copy_as_warning(void)
{
    settings_fake_reset();
    settings_fake_set_rf_health(NVRAM_HEALTH_SINGLE_COPY);
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    TEST_ASSERT_EQUAL_INT(1, rf_store_sync());
}

void test_eui64(void)
{
    uint8_t eui[RF_EUI64_LEN];
    char hex[RF_EUI64_HEX_LEN];
    const char *sample = "A40567821C3B9F40";

    TEST_CHECK(rf_eui64_from_hex(eui, sample) == true, "from_hex gecerli");
    TEST_CHECK(eui[0] == 0xA4U && eui[7] == 0x40U, "from_hex MSB-first bayt sirasi");
    rf_eui64_to_hex(eui, hex);
    TEST_CHECK(strcmp(hex, sample) == 0, "to_hex/from_hex round-trip");

    TEST_CHECK(rf_eui64_from_hex(eui, "") == true, "bos string = atanmamis");
    TEST_CHECK(rf_eui64_is_zero(eui) == true, "bos string sonrasi tum-sifir");

    TEST_CHECK(rf_eui64_from_hex(eui, "123") == false, "kisa string reddi");
    TEST_CHECK(rf_eui64_from_hex(eui, "A40567821C3B9F4G") == false,
               "gecersiz karakter reddi");
    TEST_CHECK(rf_eui64_from_hex(eui, "A40567821C3B9F4012") == false,
               "fazladan karakter reddi");

    rf_eui64_from_hex(eui, "0000000000000001");
    TEST_CHECK(rf_eui64_is_zero(eui) == false, "tek set bit = atanmis");
}

void setUp(void)
{
    settings_fake_reset();
}

void tearDown(void)
{
}

void test_captured_group_write_settings_prepare_valid_targeted_blocks(void)
{
    const size_t count = sizeof(rf_scp_vectors) /
                         sizeof(rf_scp_vectors[0]);
    size_t checked = 0U;

    for (size_t index = 0U; index < count; index++)
    {
        const uint8_t *frame = rf_scp_vectors[index].logical;

        if ((SCP_TYPE_SET == frame[2]) &&
            (RF_SCP_CMD_CFG_WRITE == frame[3]))
        {
            rf_feeder_config_t ram;
            rf_feeder_config_t block;
            scp_packet_t request =
            {
                .type = SCP_TYPE_SET, .cmd = RF_SCP_CMD_CFG_WRITE,
                .seq = frame[4], .data_len = 104U
            };
            scp_packet_t out;

            (void)memcpy(&ram, &frame[15], sizeof(ram));
            TEST_ASSERT_TRUE(rf_config_for_write(&ram, NULL, &block));
            TEST_ASSERT_EQUAL_UINT8(ram.fider_id, block.fider_id);
            TEST_ASSERT_EQUAL_MEMORY(&frame[18],
                &((const uint8_t *)&block)[3], RF_CONFIG_WRITABLE_LEN);
            TEST_ASSERT_EQUAL_HEX16(0U, block.crc16);
            for (size_t byte = 0U; byte < sizeof(block.rf_reserved); byte++)
            {
                TEST_ASSERT_EQUAL_UINT8(0U, block.rf_reserved[byte]);
            }
            (void)memcpy(request.data, &frame[7], 8U);
            (void)memcpy(&request.data[8], &block, sizeof(block));
            TEST_ASSERT_EQUAL_INT(RF_CMD_OK,
                                  rf_scp_build_packet(&request, &out));
            TEST_ASSERT_EQUAL_HEX8_ARRAY(request.data, out.data, 104U);
            checked++;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(6U, checked);
}

void test_write_validation_preserves_output_for_invalid_target_and_nan(void)
{
    rf_feeder_config_t ram = *rf_config_default_block_get();
    rf_feeder_config_t out;
    rf_feeder_config_t previous;
    static const uint8_t invalid_feeders[] = {0U, 5U, 0xFFU};

    (void)memset(&out, 0xA5, sizeof(out));
    previous = out;
    for (size_t index = 0U; index < sizeof(invalid_feeders); index++)
    {
        ram.fider_id = invalid_feeders[index];
        TEST_ASSERT_FALSE(rf_config_for_write(&ram, NULL, &out));
        TEST_ASSERT_EQUAL_MEMORY(&previous, &out, sizeof(out));
    }
    ram.fider_id = 4U;
    ram.ia_threshold = NAN;
    TEST_ASSERT_FALSE(rf_config_for_write(&ram, NULL, &out));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &out, sizeof(out));
    TEST_ASSERT_FALSE(rf_config_for_write(NULL, NULL, &out));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &out, sizeof(out));
}

void test_write_preparation_supports_alias_without_changing_source_on_failure(void)
{
    rf_feeder_config_t ram = *rf_config_default_block_get();
    rf_feeder_config_t previous;

    ram.fider_id = 4U;
    ram.crc16 = 0x1234U;
    TEST_ASSERT_TRUE(rf_config_for_write(&ram, NULL, &ram));
    TEST_ASSERT_EQUAL_UINT8(4U, ram.fider_id);
    TEST_ASSERT_EQUAL_UINT16(0U, ram.crc16);
    ram.nominal_current = INFINITY;
    previous = ram;
    TEST_ASSERT_FALSE(rf_config_for_write(&ram, NULL, &ram));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &ram, sizeof(ram));
}

void test_failed_staged_save_preserves_store_and_nvram_mirror(void)
{
    const rf_feeder_t previous = *rf_store_get(FEEDER_1);

    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_mutable(FEEDER_1)->config.ia_threshold = 27.0f;
    settings_fake_set_save_result(NVRAM_ERR_WRITE);
    TEST_ASSERT_EQUAL_INT(-1, rf_store_sync());
    TEST_ASSERT_EQUAL_MEMORY(&previous, rf_store_get(FEEDER_1),
                             sizeof(previous));
    TEST_ASSERT_EQUAL_MEMORY(&previous,
                             &settings_fake_rf()->feeder[0],
                             sizeof(previous));
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_stage_abort();
}

void test_primary_only_staged_save_publishes_the_persistent_candidate(void)
{
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    rf_store_get_mutable(FEEDER_1)->config.ia_threshold = 27.0f;
    settings_fake_set_rf_health(NVRAM_HEALTH_SINGLE_COPY);
    TEST_ASSERT_EQUAL_INT(1, rf_store_sync());
    TEST_ASSERT_EQUAL_FLOAT(27.0f,
                            rf_store_get(FEEDER_1)->config.ia_threshold);
    TEST_ASSERT_EQUAL_MEMORY(rf_store_get(FEEDER_1),
                             &settings_fake_rf()->feeder[0],
                             sizeof(rf_feeder_t));
    settings_fake_set_rf_health(NVRAM_HEALTH_REDUNDANT);
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    TEST_ASSERT_EQUAL_INT(0, rf_store_sync());
}

void test_eui_invalid_hex_at_every_position_preserves_existing_identity(void)
{
    const char valid[] = "00124B0038C9F1C3";
    uint8_t previous[8];
    (void)memset(previous, 0xA5, sizeof(previous));
    for (size_t position = 0U; 16U > position; position++)
    {
        char input[17];
        (void)memcpy(input, valid, sizeof(input));
        input[position] = 'Z';
        uint8_t output[8];
        (void)memcpy(output, previous, sizeof(output));
        TEST_ASSERT_FALSE(rf_eui64_from_hex(output, input));
        TEST_ASSERT_EQUAL_HEX8_ARRAY(previous, output, sizeof(output));
    }
}

void test_eui_short_and_overlong_hex_preserve_existing_identity(void)
{
    const char valid[] = "00124B0038C9F1C3";
    for (size_t length = 1U; 16U > length; length++)
    {
        char input[17];
        (void)memcpy(input, valid, sizeof(input));
        input[length] = '\0';
        uint8_t output[8];
        (void)memset(output, 0xA5, sizeof(output));
        TEST_ASSERT_FALSE(rf_eui64_from_hex(output, input));
        TEST_ASSERT_EACH_EQUAL_HEX8(0xA5U, output, sizeof(output));
    }
    uint8_t output[8];
    (void)memset(output, 0xA5, sizeof(output));
    TEST_ASSERT_FALSE(rf_eui64_from_hex(output, "00124B0038C9F1C30"));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xA5U, output, sizeof(output));
}

void test_eui_round_trip_covers_every_byte_and_mixed_case_input(void)
{
    for (uint16_t value = 0U; 256U > value; value++)
    {
        uint8_t original[8];
        (void)memset(original, (uint8_t)value, sizeof(original));
        char text[RF_EUI64_HEX_LEN];
        rf_eui64_to_hex(original, text);
        TEST_ASSERT_EQUAL_UINT8(0U, (uint8_t)text[16]);
        uint8_t output[8];
        TEST_ASSERT_TRUE(rf_eui64_from_hex(output, text));
        TEST_ASSERT_EQUAL_HEX8_ARRAY(original, output, sizeof(output));
    }
    const uint8_t expected[8] = {0U, 0x12U, 0x4BU, 0U, 0x38U,
                                 0xC9U, 0xF1U, 0xC3U};
    uint8_t output[8];
    TEST_ASSERT_TRUE(rf_eui64_from_hex(output, "00124b0038C9f1C3"));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, output, sizeof(output));
}

void test_empty_eui_clears_assignment_and_null_inputs_preserve_output(void)
{
    uint8_t output[8];
    (void)memset(output, 0xA5, sizeof(output));
    TEST_ASSERT_FALSE(rf_eui64_from_hex(output, NULL));
    TEST_ASSERT_FALSE(rf_eui64_from_hex(NULL, "00124B0038C9F1C3"));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xA5U, output, sizeof(output));
    TEST_ASSERT_TRUE(rf_eui64_from_hex(output, ""));
    TEST_ASSERT_TRUE(rf_eui64_is_zero(output));
    char text[RF_EUI64_HEX_LEN];
    (void)memset(text, 'X', sizeof(text));
    rf_eui64_to_hex(NULL, text);
    rf_eui64_to_hex(output, NULL);
    TEST_ASSERT_EACH_EQUAL_UINT8('X', text, sizeof(text));
}

void test_null_arguments_keep_their_contract_without_touching_output(void)
{
    rf_feeder_config_t blk = *rf_config_default_block_get();
    rf_feeder_config_t previous = blk;

    rf_config_defaults(NULL);
    rf_config_copy_writable(NULL, &blk);
    rf_config_copy_writable(&blk, NULL);
    TEST_CHECK(rf_config_crc_ok(NULL) == false, "crc_ok NULL reddi");
    TEST_CHECK(rf_config_crc_compute(NULL) == 0U, "crc_compute NULL -> 0");
    TEST_CHECK(rf_config_writable_crc(NULL) == 0U, "writable_crc NULL -> 0");
    TEST_CHECK(rf_eui64_is_zero(NULL) == true, "is_zero NULL -> true");
    TEST_CHECK(0 == memcmp(&previous, &blk, sizeof(blk)),
               "NULL girdiler blogu degistirmez");
}

void test_block_crc_ok_accepts_computed_and_rejects_stale_crc(void)
{
    rf_feeder_config_t blk = *rf_config_default_block_get();

    blk.crc16 = rf_config_crc_compute(&blk);
    TEST_CHECK(rf_config_crc_ok(&blk) == true, "hesaplanan CRC gecerli");
    blk.nominal_current = 99.0f;
    TEST_CHECK(rf_config_crc_ok(&blk) == false, "bayt degisince CRC gecersiz");
    blk = *rf_config_default_block_get();
    TEST_CHECK(rf_config_crc_ok(&blk) == false, "sifir CRC gecersiz");
}

/*** end of file ***/
