/*
 * test_iec104_config_edges.c
 *
 *  Created on: Oct 10, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * IEC104 ayar getter'larinin IEC104 blogundan okunmasi ve ariza IOA sinirlari.
 * T3 araligi kayittan once web dogrulamasinda sinanir (test_http_iec_config_scenario).
 */

#include "unity.h"
#include "iec104_config.h"
#include "iec104_util.h"
#include "settings_fake.h"
#include <string.h>

TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("settings_fake.c")

#define config  (settings_fake_iec104()->global)

void setUp(void)
{
    settings_fake_reset();
}

void tearDown(void)
{
}

void test_config_get_reads_the_settings_block(void)
{
    TEST_ASSERT_EQUAL_PTR(&settings_get_iec104()->global, iec104_config_get());
}

void test_config_scalar_fields_preserve_zero_and_full_width_values(void)
{
    for (uint8_t index = 0U; 2U > index; index++)
    {
        const uint32_t word = (0U == index) ? 0U : UINT32_MAX;
        const uint16_t half = (0U == index) ? 0U : UINT16_MAX;
        const uint8_t byte = (0U == index) ? 0U : UINT8_MAX;
        const ioa_3byte_t ioa = iec104_make_ioa_3byte(word);

        config.scada_ip_address         = word;
        config.scada_port               = half;
        config.periodical_send_interval = word;
        config.t0_max                   = half;
        config.t1_max                   = half;
        config.t2_max                   = half;
        config.t3_max                   = half;
        config.k_max                    = byte;
        config.w_max                    = byte;
        config.sbo_execute_timeout      = half;
        config.is_sbo_active            = byte;
        config.originator_address       = byte;
        config.common_address           = half;
        config.ioa_aku_uyarisi          = ioa;
        config.ioa_modem_reset          = ioa;

        TEST_ASSERT_EQUAL_UINT32(word, iec104_config_get_scada_ip());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_scada_port());
        TEST_ASSERT_EQUAL_UINT32(word, iec104_config_get_periodical_send_interval());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_t0_max());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_t1_max());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_t2_max());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_t3_max());
        TEST_ASSERT_EQUAL_UINT8(byte, iec104_config_get_k_max());
        TEST_ASSERT_EQUAL_UINT8(byte, iec104_config_get_w_max());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_sbo_execute_timeout());
        TEST_ASSERT_EQUAL_UINT8(byte, iec104_config_get_is_sbo_active());
        TEST_ASSERT_EQUAL_UINT8(byte, iec104_config_get_originator_address());
        TEST_ASSERT_EQUAL_UINT16(half, iec104_config_get_common_address());
        TEST_ASSERT_TRUE(iec104_ioa_3byte_equals(ioa, iec104_config_get_ioa_aku_uyarisi()));
        TEST_ASSERT_TRUE(iec104_ioa_3byte_equals(ioa, iec104_config_get_ioa_modem_reset()));
    }
}

void test_line_getters_reject_invalid_index(void)
{
    TEST_ASSERT_NULL(iec104_get_line_config(MAX_POWER_LINE_COUNT));
    TEST_ASSERT_NULL(iec104_get_line_config(UINT32_MAX));
    TEST_ASSERT_FALSE(iec104_is_line_in_use(MAX_POWER_LINE_COUNT));
    TEST_ASSERT_FALSE(iec104_is_line_in_use(UINT32_MAX));
}

void test_each_line_reads_its_own_block_entry_and_zero_disables_use(void)
{
    for (uint32_t feeder = 0U; MAX_POWER_LINE_COUNT > feeder; feeder++)
    {
        settings_fake_iec104()->line[feeder].in_use = 2U;
        settings_fake_iec104()->line[feeder].temporary_fault = iec104_make_ioa_3byte(100000U + feeder);
    }
    for (uint32_t feeder = 0U; MAX_POWER_LINE_COUNT > feeder; feeder++)
    {
        TEST_ASSERT_EQUAL_PTR(&settings_get_iec104()->line[feeder], iec104_get_line_config(feeder));
        TEST_ASSERT_EQUAL_UINT32(100000U + feeder,
            iec104_ioa_3byte_to_uint32(iec104_get_line_config(feeder)->temporary_fault));
        TEST_ASSERT_TRUE(iec104_is_line_in_use(feeder));
    }
    settings_fake_iec104()->line[0].in_use = 0U;
    TEST_ASSERT_FALSE(iec104_is_line_in_use(0U));
    TEST_ASSERT_TRUE(iec104_is_line_in_use(MAX_POWER_LINE_COUNT - 1U));
}

typedef ioa_3byte_t (*fault_ioa_fn_t)(uint32_t, uint8_t, uint8_t);

static const fault_ioa_fn_t fault_fields[2][4] =
{
    {iec104_get_feeder_temporary_fault_ariza_akimi_ioa,
     iec104_get_feeder_temporary_fault_ariza_suresi_ioa,
     iec104_get_feeder_temporary_fault_enerji_varyok_ioa,
     iec104_get_feeder_temporary_fault_yuk_akimi_varyok_ioa},
    {iec104_get_feeder_permanent_fault_ariza_akimi_ioa,
     iec104_get_feeder_permanent_fault_ariza_suresi_ioa,
     iec104_get_feeder_permanent_fault_enerji_varyok_ioa,
     iec104_get_feeder_permanent_fault_yuk_akimi_varyok_ioa}
};

static void check_fault_record(uint32_t feeder, uint8_t phase,
                               uint8_t record, uint8_t kind)
{
    for (uint8_t field = 0U; 4U > field; field++)
    {
        const uint32_t expected = ((0U == kind) ? 100000U : 200000U) +
            feeder * 180U + (uint32_t)phase * 60U +
            (uint32_t)record * 4U + field;
        TEST_ASSERT_EQUAL_UINT32(expected, iec104_ioa_3byte_to_uint32(
            fault_fields[kind][field](feeder, phase, record)));
    }
}

static void check_fault_phase(uint32_t feeder, uint8_t phase)
{
    TEST_ASSERT_EQUAL_UINT32(100000U + (uint32_t)phase * 60U,
        iec104_ioa_3byte_to_uint32(
            iec104_get_feeder_temporary_fault_base_ioa(feeder, phase)));
    TEST_ASSERT_EQUAL_UINT32(200000U + (uint32_t)phase * 60U,
        iec104_ioa_3byte_to_uint32(
            iec104_get_feeder_permanent_fault_base_ioa(feeder, phase)));
    for (uint8_t record = 0U; 15U > record; record++)
    {
        check_fault_record(feeder, phase, record, 0U);
        check_fault_record(feeder, phase, record, 1U);
    }
}

void test_fault_ioas_cover_every_feeder_phase_record_and_field(void)
{
    for (uint32_t feeder = 0U; MAX_POWER_LINE_COUNT > feeder; feeder++)
    {
        settings_fake_iec104()->line[feeder].temporary_fault = iec104_make_ioa_3byte(100000U);
        settings_fake_iec104()->line[feeder].permanent_fault = iec104_make_ioa_3byte(200000U);
        for (uint8_t phase = 0U; PHASE_MAX > phase; phase++)
        {
            check_fault_phase(feeder, phase);
        }
    }
}

void test_fault_ioas_reject_each_out_of_range_dimension(void)
{
    for (uint8_t kind = 0U; 2U > kind; kind++)
    {
        for (uint8_t field = 0U; 4U > field; field++)
        {
            const fault_ioa_fn_t get_ioa = fault_fields[kind][field];
            TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
                get_ioa(MAX_POWER_LINE_COUNT, 0U, 0U)));
            TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
                get_ioa(0U, PHASE_MAX, 0U)));
            TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
                get_ioa(0U, 0U, 15U)));
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
        iec104_get_feeder_temporary_fault_base_ioa(UINT32_MAX, 0U)));
    TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
        iec104_get_feeder_temporary_fault_base_ioa(0U, UINT8_MAX)));
    TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
        iec104_get_feeder_permanent_fault_base_ioa(UINT32_MAX, 0U)));
    TEST_ASSERT_EQUAL_UINT32(0U, iec104_ioa_3byte_to_uint32(
        iec104_get_feeder_permanent_fault_base_ioa(0U, UINT8_MAX)));
}


/*** end of file ***/
