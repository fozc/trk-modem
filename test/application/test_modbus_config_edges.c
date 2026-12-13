/*
 * test_modbus_config_edges.c
 * Author: Fatih Ozcan
 *         fatihozcan@gmail.com
 * Modbus ayar API'sinin SYSTEM blogu sinirindaki davranisi. Register
 * adresleri derleme zamaninda sabittir (modbus_map.h); kalici olan seri hat
 * ayarlaridir, son istisna kodu ve zamani yalniz RAM'dedir.
 */
#include "unity.h"
#include "modbus_config.h"
#include "settings_fake.h"
#include <string.h>

TEST_SOURCE_FILE("settings_fake.c")

void setUp(void)
{
    settings_fake_reset();
    modbus_config_set_last_error_code(0U);
    modbus_config_set_last_error_time(0U);
}

void tearDown(void)
{
}

void test_modbus_config_save_writes_only_the_modbus_part_of_system(void)
{
    const modbus_configs_t input = {.device_addr = 247U, .stop_bits = 2U, .baud_rate = 115200U};

    settings_fake_system()->modem.web_interface_port = 8080U;

    TEST_ASSERT_EQUAL(NVRAM_OK, modbus_config_save(&input));
    TEST_ASSERT_EQUAL_MEMORY(&input, modbus_config_get(), sizeof(input));
    TEST_ASSERT_EQUAL_UINT16(8080U, settings_get_system()->modem.web_interface_port);
    TEST_ASSERT_EQUAL_UINT32(1U, settings_fake_save_count());
}

void test_modbus_config_save_rejects_null_and_invalid_stop_bits_without_storage(void)
{
    const modbus_configs_t invalid = {.device_addr = 1U, .stop_bits = 3U, .baud_rate = 9600U};

    TEST_ASSERT_EQUAL(NVRAM_ERR_PARAM, modbus_config_save(NULL));
    TEST_ASSERT_EQUAL(NVRAM_ERR_PARAM, modbus_config_save(&invalid));
    TEST_ASSERT_EQUAL_UINT32(0U, settings_fake_save_count());
}

void test_modbus_config_failed_save_keeps_previous_values(void)
{
    const modbus_configs_t input = {.device_addr = 9U, .stop_bits = 1U, .baud_rate = 9600U};

    settings_fake_system()->modbus.baud_rate = 115200U;
    settings_fake_set_save_result(NVRAM_ERR_WRITE);

    TEST_ASSERT_EQUAL(NVRAM_ERR_WRITE, modbus_config_save(&input));
    TEST_ASSERT_EQUAL_UINT32(115200U, modbus_config_get_baud_rate());
}

void test_modbus_last_error_is_ram_only_and_keeps_full_width(void)
{
    modbus_config_set_last_error_code(UINT8_MAX);
    modbus_config_set_last_error_time(UINT32_MAX);

    TEST_ASSERT_EQUAL_UINT8(UINT8_MAX, modbus_config_get_last_error_code());
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, modbus_config_get_last_error_time());
    TEST_ASSERT_EQUAL_UINT32(0U, settings_fake_save_count());
}

/*** end of file ***/
