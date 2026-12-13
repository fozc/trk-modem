/*
 * test_modem_config.c
 *
 *  Created on: Sep 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Modem ayarlarinin SYSTEM blogu uzerinden okunmasi ve kaydedilmesi:
 * yazilabilir alan kumesi, metin sinirlari, reset periyodu siniri ve
 * basarisiz kayitta eski degerin korunmasi.
 */

#include "unity.h"
#include "mock_runtime_stats.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "mock_periodic_reset.h"
#include "modem_config.h"
#include "settings_fake.h"

TEST_SOURCE_FILE("settings_fake.c")

static uint32_t runtime_counts[RUNTIME_COUNTER_COUNT];

#define stored_config (settings_fake_system()->modem)

static uint32_t get_runtime_lifetime(runtime_counter_t counter, int call)
{
    (void)call;
    TEST_ASSERT_LESS_THAN_UINT32(RUNTIME_COUNTER_COUNT, counter);
    return runtime_counts[counter];
}

static void set_runtime_lifetime(runtime_counter_t counter,
                                  uint32_t seconds, int call)
{
    (void)call;
    runtime_counts[counter] = seconds;
}

void setUp(void)
{
    (void)memset(runtime_counts, 0, sizeof(runtime_counts));
    runtime_stats_get_StubWithCallback(get_runtime_lifetime);
    runtime_stats_set_StubWithCallback(set_runtime_lifetime);
    settings_fake_reset();
}

void tearDown(void)
{
}

void test_modem_config_get_reads_the_system_block(void)
{
    TEST_ASSERT_EQUAL_PTR(&stored_config, modem_config_get());
}

void test_modem_config_getters_return_stored_values(void)
{
    stored_config.serial_number = 12345678UL;
    stored_config.web_interface_port = 8080U;
    stored_config.sim_card_pin = 4321U;
    stored_config.ntp_server_port = 123U;
    stored_config.time_zone = -3;
    stored_config.web_first_data_timeout_sec = 11U;
    stored_config.web_idle_timeout_sec = 22U;
    stored_config.iec104_first_data_timeout_sec = 33U;
    stored_config.iec104_idle_timeout_sec = 44U;

    TEST_ASSERT_EQUAL_UINT32(12345678UL, modem_config_get_serial_number());
    TEST_ASSERT_EQUAL_UINT16(8080U, modem_config_get_web_port());
    TEST_ASSERT_EQUAL_UINT16(4321U, modem_config_get_sim_pin());
    TEST_ASSERT_EQUAL_UINT16(123U, modem_config_get_ntp_port());
    TEST_ASSERT_EQUAL_INT32(-3, modem_config_get_timezone());
    TEST_ASSERT_EQUAL_UINT16(11U, modem_config_get_web_first_data_timeout_sec());
    TEST_ASSERT_EQUAL_UINT16(22U, modem_config_get_web_idle_timeout_sec());
    TEST_ASSERT_EQUAL_UINT16(33U, modem_config_get_iec104_first_data_timeout_sec());
    TEST_ASSERT_EQUAL_UINT16(44U, modem_config_get_iec104_idle_timeout_sec());
}

void test_modem_config_save_copies_writable_fields_and_clamps_period(void)
{
    modem_config_t input = {0};

    stored_config.serial_number = 777U;
    stored_config.commissioning_time = 1700000000U;
    input.serial_number = 999U;
    input.commissioning_time = 1800000000U;
    input.web_interface_port = 8088U;
    input.web_first_data_timeout_sec = 50U;
    input.web_idle_timeout_sec = 5U;
    input.iec104_first_data_timeout_sec = 55U;
    input.iec104_idle_timeout_sec = 10U;
    input.sim_card_pin = 9876U;
    strcpy(input.apn.apn, "internet");
    strcpy(input.apn.user_name, "alice");
    strcpy(input.apn.user_pass, "secret");
    strcpy(input.ntp_server, "pool.ntp.org");
    input.ntp_server_port = 123U;
    input.time_zone = 3;
    input.periodic_modem_reset_period = PERIODIC_RESET_PERIOD_MAX_S + 1U;

    TEST_ASSERT_EQUAL(NVRAM_OK, modem_config_save(&input));

    TEST_ASSERT_EQUAL_UINT32(1U, settings_fake_save_count());
    TEST_ASSERT_EQUAL_UINT32(777U, stored_config.serial_number);
    TEST_ASSERT_EQUAL_UINT32(1700000000U, stored_config.commissioning_time);
    TEST_ASSERT_EQUAL_UINT16(8088U, stored_config.web_interface_port);
    TEST_ASSERT_EQUAL_UINT16(50U, stored_config.web_first_data_timeout_sec);
    TEST_ASSERT_EQUAL_UINT16(5U, stored_config.web_idle_timeout_sec);
    TEST_ASSERT_EQUAL_UINT16(55U, stored_config.iec104_first_data_timeout_sec);
    TEST_ASSERT_EQUAL_UINT16(10U, stored_config.iec104_idle_timeout_sec);
    TEST_ASSERT_EQUAL_UINT16(9876U, stored_config.sim_card_pin);
    TEST_ASSERT_EQUAL_STRING("internet", stored_config.apn.apn);
    TEST_ASSERT_EQUAL_STRING("alice", stored_config.apn.user_name);
    TEST_ASSERT_EQUAL_STRING("secret", stored_config.apn.user_pass);
    TEST_ASSERT_EQUAL_STRING("pool.ntp.org", stored_config.ntp_server);
    TEST_ASSERT_EQUAL_UINT16(123U, stored_config.ntp_server_port);
    TEST_ASSERT_EQUAL_INT32(3, stored_config.time_zone);
    TEST_ASSERT_EQUAL_UINT32(PERIODIC_RESET_PERIOD_MAX_S, stored_config.periodic_modem_reset_period);
}

void test_modem_config_save_truncates_and_terminates_strings(void)
{
    modem_config_t input = {0};

    memset(input.apn.apn, 'x', sizeof(input.apn.apn));
    memset(input.apn.user_name, 'x', sizeof(input.apn.user_name));
    memset(input.apn.user_pass, 'x', sizeof(input.apn.user_pass));
    memset(input.ntp_server, 'x', sizeof(input.ntp_server));

    TEST_ASSERT_EQUAL(NVRAM_OK, modem_config_save(&input));

    TEST_ASSERT_EQUAL_UINT(MAX_APN_LEN - 1U, strlen(modem_config_get_sim_apn()));
    TEST_ASSERT_EQUAL_UINT(MAX_APN_USER_NAME_LEN - 1U, strlen(modem_config_get_sim_apn_username()));
    TEST_ASSERT_EQUAL_UINT(MAX_APN_PASSWORD_LEN - 1U, strlen(modem_config_get_sim_apn_password()));
    TEST_ASSERT_EQUAL_UINT(MAX_NTP_SERVER_LEN - 1U, strlen(modem_config_get_ntp_server()));
}

void test_modem_config_save_rejects_null_without_storage(void)
{
    TEST_ASSERT_EQUAL(NVRAM_ERR_PARAM, modem_config_save(NULL));
    TEST_ASSERT_EQUAL(NVRAM_ERR_PARAM, modem_config_save_phone_number(NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, settings_fake_save_count());
}

void test_modem_config_failed_save_keeps_previous_values(void)
{
    modem_config_t input = {0};

    stored_config.web_interface_port = 80U;
    input.web_interface_port = 8088U;
    settings_fake_set_save_result(NVRAM_ERR_WRITE);

    TEST_ASSERT_EQUAL(NVRAM_ERR_WRITE, modem_config_save(&input));
    TEST_ASSERT_EQUAL_UINT16(80U, modem_config_get_web_port());
}

void test_modem_config_ntp_active_requires_terminated_nonempty_server(void)
{
    TEST_ASSERT_FALSE(modem_config_is_ntp_active());
    strcpy(stored_config.ntp_server, "a");
    TEST_ASSERT_TRUE(modem_config_is_ntp_active());

    memset(stored_config.ntp_server, 'x', sizeof(stored_config.ntp_server));
    TEST_ASSERT_FALSE(modem_config_is_ntp_active());
}

void test_modem_config_phone_number_is_bounded_and_terminated(void)
{
    phone_number_t input = {{'1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '\0'}};
    phone_number_t output;

    memset(stored_config.phone_num, 'x', sizeof(stored_config.phone_num));
    memset(&output, 0xA5, sizeof(output));

    TEST_ASSERT_EQUAL(NVRAM_OK, modem_config_save_phone_number(&input));

    TEST_ASSERT_EQUAL_STRING("1234567890", stored_config.phone_num);
    modem_config_get_simcard_phone_number(&output);
    TEST_ASSERT_EQUAL_STRING("1234567890", output.number);
    modem_config_get_simcard_phone_number(NULL);
}

void test_modem_config_failed_phone_number_save_keeps_previous_number(void)
{
    phone_number_t input = {{'5', '5', '5', '\0'}};

    strcpy(stored_config.phone_num, "1234567890");
    settings_fake_set_save_result(NVRAM_ERR_UNCERTAIN);

    TEST_ASSERT_EQUAL(NVRAM_ERR_UNCERTAIN, modem_config_save_phone_number(&input));
    TEST_ASSERT_EQUAL_STRING("1234567890", stored_config.phone_num);
}

void test_session_and_lifetime_accessors_do_not_write_settings(void)
{
    runtime_counts[RUNTIME_LIFETIME] = 150U;

    modem_config_set_web_session_counter(UINT32_MAX);
    modem_config_set_iec_session_counter(10U);
    modem_config_set_lifetime(modem_config_get_lifetime() + 1U);

    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, modem_config_get_web_session_counter());
    TEST_ASSERT_EQUAL_UINT32(10U, modem_config_get_iec_session_counter());
    TEST_ASSERT_EQUAL_UINT32(151U, runtime_counts[RUNTIME_LIFETIME]);
    TEST_ASSERT_EQUAL_UINT32(0U, settings_fake_save_count());
}

/*** end of file ***/
