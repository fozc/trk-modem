/*
 * test_rf_config_parse.c
 *
 *  Created on: Oct 8, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Exercise the real web parser, RF staging and R1 codec boundaries.
 */
#include "unity.h"
#include "json_config.h"
TEST_SOURCE_FILE("json.c")
#include "rf_config.h"
#include "rf_scp_codec.h"
#include "settings_fake.h"
#include "mock_iec104_config.h"
#include "mock_iec104_process.h"
#include "mock_modbus_config.h"
#include "mock_modbus_process.h"
#include "mock_modem_config.h"
#include "xprintf.h"
#include <string.h>

TEST_SOURCE_FILE("json_config.c")
TEST_SOURCE_FILE("rf_config.c")
TEST_SOURCE_FILE("rf_scp_codec.c")
TEST_SOURCE_FILE("rf_scp.c")
TEST_SOURCE_FILE("settings_fake.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("xprintf.c")

void setUp(void)
{
    settings_fake_reset();
    rf_feeder_t feeder;
    rf_config_defaults(&feeder);
    feeder.in_use = true;
    feeder.config.fider_id = 1U;
    feeder.config.nominal_current = 10.0F;
    feeder.config.ia_threshold = 12.0F;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
}

void tearDown(void)
{
    rf_store_stage_abort();
}

static bool parse_staged(const char *json)
{
    jayirici_rf_config_t config = {0};
    TEST_ASSERT_TRUE(rf_store_stage_begin());
    if (parse_rf_config(json, &config))
    {
        const uint32_t saves_before = settings_fake_save_count();
        TEST_ASSERT_EQUAL_INT(0, rf_store_sync());
        /* RF ayari tek kayitla yalniz RF bloguna yazilir. */
        TEST_ASSERT_EQUAL_UINT32(saves_before + 1U, settings_fake_save_count());
        return true;
    }
    rf_store_stage_abort();
    return false;
}

void test_web_accepts_r1_didt_boundaries(void)
{
    TEST_ASSERT_TRUE(parse_staged("{\"ArtimliAkimEsigi\":[1]}"));
    TEST_ASSERT_EQUAL_FLOAT(1.0F, rf_store_get(0U)->config.di_dt_threshold);
    TEST_ASSERT_TRUE(parse_staged("{\"ArtimliAkimEsigi\":[2200]}"));
    TEST_ASSERT_EQUAL_FLOAT(2200.0F, rf_store_get(0U)->config.di_dt_threshold);
}

void test_web_rejects_working_mode_before_narrowing_and_preserves_store(void)
{
    TEST_ASSERT_TRUE(parse_staged("{\"CalismaModu\":[1]}"));
    const rf_feeder_t before = *rf_store_get(0U);
    TEST_ASSERT_EQUAL_UINT8(1U, before.config.operating_mode);
    TEST_ASSERT_FALSE(parse_staged("{\"CalismaModu\":[256]}"));
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get(0U), sizeof(before));
    TEST_ASSERT_TRUE(parse_staged("{\"CalismaModu\":[0]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.operating_mode);
}

void test_web_rejects_invalid_working_mode_on_inactive_feeder(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.in_use = false;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_FALSE(parse_staged("{\"CalismaModu\":[256],\"inUse\":[true]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
    TEST_ASSERT_TRUE(parse_staged("{\"CalismaModu\":[1]}"));
    TEST_ASSERT_FALSE(rf_store_get(0U)->in_use);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_store_get(0U)->config.operating_mode);
}

void test_web_rejects_invalid_trip_mode_regardless_of_activation_order(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.in_use = false;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_FALSE(parse_staged("{\"inUse\":[true],\"TripMode\":[256]}"));
    TEST_ASSERT_FALSE(parse_staged("{\"TripMode\":[256],\"inUse\":[true]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));

    TEST_ASSERT_TRUE(parse_staged("{\"TripMode\":[1]}"));
    TEST_ASSERT_FALSE(rf_store_get(0U)->in_use);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_store_get(0U)->config.trip_mode);
    TEST_ASSERT_TRUE(parse_staged("{\"inUse\":[true],\"TripMode\":[0]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.trip_mode);
}

void test_web_rejects_invalid_clp_enabled_on_inactive_feeder(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.in_use = false;
    feeder.config.clp_enabled = 1U;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));

    TEST_ASSERT_FALSE(parse_staged("{\"ClpEnabled\":[256]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
    TEST_ASSERT_FALSE(parse_staged("{\"ClpEnabled\":[256],\"inUse\":[true]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));

    TEST_ASSERT_TRUE(parse_staged("{\"ClpEnabled\":[0]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.clp_enabled);
    TEST_ASSERT_TRUE(parse_staged("{\"inUse\":[true],\"ClpEnabled\":[1]}"));
    TEST_ASSERT_TRUE(rf_store_get(0U)->in_use);
    TEST_ASSERT_EQUAL_UINT8(1U, rf_store_get(0U)->config.clp_enabled);
}

void test_web_rejects_values_that_do_not_fit_in_inactive_rf_fields(void)
{
    static const struct
    {
        const char *field;
        uint32_t value;
    } cases[] = {
        {"SetEdilebilirAcmaArizaSayisi", 259U},
        {"OluHatAkimiDogrulamaSuresi", 65636U},
        {"YenilenmeSifirlamaSuresi", 65596U},
        {"HatFrekansi", 306U},
        {"ThresholdMs", 65636U},
        {"TMemDeadSec", 65636U},
        {"InrushTimerMs", 65586U},
        {"SyncTripDelayMs", 65536U},
        {"TripPulseDurationMs", 65586U},
        {"Inrush100HzRatio", 286U},
        {"ClpDurationMs", 70536U},
    };
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.in_use = false;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));

    for (size_t index = 0U; index < sizeof(cases) / sizeof(cases[0]); index++)
    {
        char json[96];
        const char *field = cases[index].field;
        const uint32_t value = cases[index].value;
        (void)xsnprintf(json, sizeof(json), "{\"%s\":[%lu]}", field, (unsigned long)value);
        TEST_ASSERT_FALSE_MESSAGE(parse_staged(json), field);
        TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
        (void)xsnprintf(json, sizeof(json), "{\"%s\":[%lu],\"inUse\":[true]}", field, (unsigned long)value);
        TEST_ASSERT_FALSE_MESSAGE(parse_staged(json), field);
        TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
        (void)xsnprintf(json, sizeof(json), "{\"inUse\":[true],\"%s\":[%lu]}", field, (unsigned long)value);
        TEST_ASSERT_FALSE_MESSAGE(parse_staged(json), field);
        TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
    }
}

void test_web_preserves_inactive_rf_values_that_fit_the_storage_type(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.in_use = false;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_TRUE(parse_staged("{\"HatFrekansi\":[0],\"ThresholdMs\":[0]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.line_frequency);
    TEST_ASSERT_EQUAL_UINT16(0U, rf_store_get(0U)->config.threshold_ms);
    TEST_ASSERT_FALSE(parse_staged("{\"inUse\":[true]}"));
    TEST_ASSERT_FALSE(rf_store_get(0U)->in_use);
    TEST_ASSERT_TRUE(parse_staged("{\"HatFrekansi\":[50],\"ThresholdMs\":[100],\"inUse\":[true]}"));
    TEST_ASSERT_TRUE(rf_store_get(0U)->in_use);
}

void test_web_rejects_didt_outside_r1_and_preserves_store(void)
{
    const rf_feeder_t before = *rf_store_get(0U);
    TEST_ASSERT_FALSE(parse_staged("{\"ArtimliAkimEsigi\":[0.9]}"));
    TEST_ASSERT_FALSE(parse_staged("{\"ArtimliAkimEsigi\":[2200.1]}"));
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get(0U), sizeof(before));
}

void test_web_accepts_minimum_ia_and_maximum_nominal_boundary(void)
{
    TEST_ASSERT_TRUE(parse_staged("{\"SistemNominalAkimi\":[2],"
                                  "\"SetEdilebilirActirmaEsikAkimi\":[5]}"));
    TEST_ASSERT_TRUE(parse_staged("{\"SistemNominalAkimi\":[200],"
                                  "\"SetEdilebilirActirmaEsikAkimi\":[240]}"));
    const rf_feeder_t *feeder = rf_store_get(0U);
    TEST_ASSERT_EQUAL_INT(
        RF_CMD_OK, rf_scp_validate_config((const uint8_t *)&feeder->config,
                                          sizeof(feeder->config)));
}

void test_web_rejects_legacy_minimum_ia(void)
{
    const rf_feeder_t before = *rf_store_get(0U);
    TEST_ASSERT_FALSE(parse_staged("{\"SistemNominalAkimi\":[2],"
                                   "\"SetEdilebilirActirmaEsikAkimi\":[2.4]}"));
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get(0U), sizeof(before));
}

void test_web_and_codec_use_the_same_nominal_dependency(void)
{
    TEST_ASSERT_FALSE(
        parse_staged("{\"SetEdilebilirActirmaEsikAkimi\":[11.9999]}"));
    TEST_ASSERT_TRUE(parse_staged("{\"SetEdilebilirActirmaEsikAkimi\":[12],"
                                  "\"SistemNominalAkimi\":[10]}"));
}

void test_web_rejects_invalid_retained_config_without_changing_store(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.config.trip_mode = 2U;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_FALSE(parse_staged("{}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
}

void test_new_rf_provisioning_rejects_zone_zero_and_preserves_store(void)
{
    const rf_feeder_t before = *rf_store_get(0U);
    TEST_ASSERT_FALSE(parse_staged("{\"ZoneID\":[0]}"));
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get(0U), sizeof(before));
    TEST_ASSERT_TRUE(parse_staged("{\"ZoneID\":[7]}"));
    TEST_ASSERT_EQUAL_UINT8(7U, rf_store_get(0U)->config.zone_id);
}

void test_assigned_rf_zone_cannot_be_changed_even_when_feeder_is_disabled(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.r_eui64[0] = 1U;
    feeder.in_use = false;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_FALSE(parse_staged("{\"ZoneID\":[2]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
    TEST_ASSERT_TRUE(parse_staged("{\"ZoneID\":[1]}"));
}

void test_existing_zone_zero_is_retained_without_automatic_migration(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    feeder.r_eui64[0] = 1U;
    feeder.config.zone_id = 0U;
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));
    TEST_ASSERT_TRUE(parse_staged("{\"ZoneID\":[0]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.zone_id);
    TEST_ASSERT_FALSE(parse_staged("{\"ZoneID\":[1]}"));
    TEST_ASSERT_EQUAL_UINT8(0U, rf_store_get(0U)->config.zone_id);
}

void test_web_empty_eui_removes_only_selected_phase_and_survives_reload(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    TEST_ASSERT_TRUE(rf_eui64_from_hex(feeder.r_eui64, "00124B0038C9F101"));
    TEST_ASSERT_TRUE(rf_eui64_from_hex(feeder.s_eui64, "00124B0038C9F102"));
    TEST_ASSERT_TRUE(rf_eui64_from_hex(feeder.t_eui64, "00124B0038C9F103"));
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));

    TEST_ASSERT_TRUE(parse_staged("{\"R_DEVICEID\":["
                                  "\"\",\"\",\"\",\"\",\"\",\"\",\"\"]}"));

    const rf_feeder_t *saved = rf_store_get(0U);
    TEST_ASSERT_TRUE(saved->in_use);
    TEST_ASSERT_TRUE(rf_eui64_is_zero(saved->r_eui64));
    TEST_ASSERT_EQUAL_MEMORY(feeder.s_eui64, saved->s_eui64, RF_EUI64_LEN);
    TEST_ASSERT_EQUAL_MEMORY(feeder.t_eui64, saved->t_eui64, RF_EUI64_LEN);
}

void test_web_invalid_eui_after_clear_preserves_all_existing_assignments(void)
{
    rf_feeder_t feeder = *rf_store_get(0U);
    TEST_ASSERT_TRUE(rf_eui64_from_hex(feeder.r_eui64, "00124B0038C9F101"));
    TEST_ASSERT_TRUE(rf_eui64_from_hex(feeder.s_eui64, "00124B0038C9F102"));
    TEST_ASSERT_TRUE(settings_fake_set_rf_feeder(0U, &feeder));

    TEST_ASSERT_FALSE(
        parse_staged("{\"R_DEVICEID\":["
                     "\"\",\"\",\"\",\"\",\"\",\"\",\"\"],\"S_DEVICEID\":["
                     "\"invalid\",\"\",\"\",\"\",\"\",\"\",\"\"]}"));
    TEST_ASSERT_EQUAL_MEMORY(&feeder, rf_store_get(0U), sizeof(feeder));
    TEST_ASSERT_EQUAL_INT(0, (int)settings_fake_save_count());
}

void test_web_short_and_empty_arrays_preserve_unmentioned_feeders(void)
{
    rf_feeder_t before[MAX_POWER_LINE_COUNT];
    for (size_t index = 0U; index < MAX_POWER_LINE_COUNT; ++index)
    {
        before[index] = *rf_store_get((feeder_id_t)index);
    }
    TEST_ASSERT_TRUE(parse_staged("{\"ArtimliAkimEsigi\":[1e1]}"));
    TEST_ASSERT_EQUAL_FLOAT(10.0F, rf_store_get(0U)->config.di_dt_threshold);
    for (size_t index = 1U; index < MAX_POWER_LINE_COUNT; ++index)
    {
        TEST_ASSERT_EQUAL_MEMORY(&before[index],
                                 rf_store_get((feeder_id_t)index),
                                 sizeof(before[index]));
    }
    before[0] = *rf_store_get(0U);
    TEST_ASSERT_TRUE(
        parse_staged("{\"R_DEVICEID\":[],\"SistemNominalAkimi\":[]}"));
    TEST_ASSERT_EQUAL_MEMORY(&before[0], rf_store_get(0U), sizeof(before[0]));
}

void test_web_rf_trailing_garbage_discards_staged_changes(void)
{
    rf_feeder_t before = *rf_store_get(0U);
    TEST_ASSERT_FALSE(parse_staged("{\"ArtimliAkimEsigi\":[10]} trailing"));
    TEST_ASSERT_EQUAL_MEMORY(&before, rf_store_get(0U), sizeof(before));
}

/*** end of file ***/
