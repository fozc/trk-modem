/*
 * test_json_parser_edges.c
 *
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Parser-mechanics edge cases for the JSON config ingestion path:
 * unknown-key forward compatibility, array capacity drain, integer and
 * string boundaries, read-only key skipping and malformed input
 * rejection. Field-range validation lives in test_json_config_bounds.c.
 */
#include "unity.h"
#include "json_config.h"
TEST_SOURCE_FILE("json.c")
#include "modem_types.h"
#include "iec104_util.h"
#include "mock_iec104_config.h"
#include "mock_iec104_process.h"
#include "mock_modbus_config.h"
#include "mock_modbus_process.h"
#include "mock_modem_config.h"
#include "mock_settings.h"
#include "mock_rf_config.h"
#include <string.h>
#include <stdio.h>

TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("rf_scp_codec.c")
TEST_SOURCE_FILE("rf_scp.c")

static modem_config_t device;
static jiec_config_t iec;
static jmodbus_configs_t modbus;
static modem_config_t seed;

void setUp(void)
{
    memset(&device, 0, sizeof(device));
    memset(&iec, 0, sizeof(iec));
    memset(&modbus, 0, sizeof(modbus));
    /* Seed values that satisfy the validators when a parse succeeds
     * (IEC validates timeouts, windows and addresses on every parse). */
    iec.scada_port = 2404U;
    iec.periodical_send_interval = 60U;
    iec.t0_timeout = 30U;
    iec.t1_timeout = 15U;
    iec.t2_timeout = 10U;
    iec.t3_timeout = 20U;
    iec.k_max = 12U;
    iec.w_max = 8U;
    iec.common_address = 1U;
    iec.ioa_aku_uyarisi = 10000U;
    iec.ioa_modem_reset = 10001U;
    iec.local_io = (iec104_local_io_config_t)IEC104_LOCAL_IO_DEFAULTS;
    modbus.device_addr = 1U;
    modbus.baud_rate = 9600U;
    modem_config_get_IgnoreAndReturn(NULL);
    iec104_get_line_config_IgnoreAndReturn(NULL);
}

void tearDown(void)
{
}

void test_null_and_empty_documents_are_rejected_and_empty_object_is_valid(void)
{
    TEST_ASSERT_EQUAL_INT(0, parse_device_config(NULL, &device, NULL));
    TEST_ASSERT_EQUAL_INT(0, parse_device_config("", &device, NULL));
    TEST_ASSERT_EQUAL_INT(0, parse_device_config("{}", NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, parse_device_config("{}", &device, NULL));
}

void test_unknown_keys_with_every_json_value_type_are_skipped(void)
{
    /* Forward compatibility: keys added by a newer web UI must not break
     * this parser, whatever JSON value type they carry. */
    static const char json[] =
        "{"
        "\"TimeZone\":3,"
        "\"NewString\":\"a\\\"b[]{}:,\","
        "\"NewInt\":-42,"
        "\"NewFloat\":-1.5,"
        "\"NewTrue\":true,"
        "\"NewFalse\":false,"
        "\"NewNull\":null,"
        "\"NewArray\":[1,-2.5,\"three\",true,null,[4,5],{\"k\":6}],"
        "\"NewObject\":{\"s\":\"}]{[\",\"a\":[7,8],\"o\":{\"x\":9}},"
        "\"WebArayuzuPortu\":8081"
        "}";

    TEST_ASSERT_EQUAL_INT(1, parse_device_config(json, &device, NULL));
    TEST_ASSERT_EQUAL_INT32(3, device.time_zone);
    TEST_ASSERT_EQUAL_UINT16(8081U, device.web_interface_port);
}

void test_surplus_array_elements_are_drained_and_next_key_still_parses(void)
{
    /* Nine entries for a seven-slot array: the surplus must be drained so
     * the cursor re-syncs and the key after the nested object still
     * applies (a mid-array cursor would desync every later key). */
    static const char json[] =
        "{\"Hatlar\":{\"TemporaryFaultBase\":"
        "[100000,100001,100002,100003,100004,100005,100006,100007,100008]},"
        "\"T0\":30}";

    TEST_ASSERT_EQUAL_INT(1, parse_iec_config(json, &iec));
    TEST_ASSERT_EQUAL_UINT32(100006U,
                             iec.line.temporary_fault_base[MAX_ARRAYS - 1U]);
    TEST_ASSERT_EQUAL_UINT8(30U, iec.t0_timeout);
}

void test_uint32_time_field_accepts_maximum_and_rejects_overflow(void)
{
    device_config_options_t options = {0};
    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("{\"Time\":4294967295}", &device, &options));
    TEST_ASSERT_EQUAL_UINT32(4294967295U, options.time);
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"Time\":4294967296}", &device, NULL));
    TEST_ASSERT_EQUAL_INT(0,
                          parse_device_config("{\"Time\":-1}", &device, NULL));
}

void test_timezone_range_boundaries_are_enforced(void)
{
    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("{\"TimeZone\":-12}", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(-12, device.time_zone);
    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("{\"TimeZone\":14}", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(14, device.time_zone);
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":-13}", &device, NULL));
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":15}", &device, NULL));
    /* Positive INT32 overflow is caught by the signed parser itself. */
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":2147483648}", &device, NULL));
}

void test_long_strings_are_rejected_without_silent_truncation(void)
{
    static const char apn41[] =
        "abcdefghijklmnopqrstuvwxyz0147852"; /* 35 chars, MAX_APN_LEN 16 */
    char json[128];

    (void)snprintf(json, sizeof(json), "{\"SimKartAPN\":\"%s\",\"TimeZone\":7}",
                   apn41);
    TEST_ASSERT_EQUAL_INT(0, parse_device_config(json, &device, NULL));
    TEST_ASSERT_EQUAL_UINT(0U, strlen(device.apn.apn));
    /* A later string field still lands whole: NTP limit is wider. */
    TEST_ASSERT_EQUAL_INT(
        1,
        parse_device_config("{\"NtpServer\":\"pool.ntp.org\"}", &device, NULL));
    TEST_ASSERT_EQUAL_STRING("pool.ntp.org", device.ntp_server);
}

void test_readonly_keys_are_skipped_without_failing_the_parse(void)
{
    /* The web UI posts the whole document back; read-only members must
     * be ignored regardless of their value type. */
    static const char json[] = "{"
                               "\"SeriNumarasi\":\"SN-1\","
                               "\"UretimTarihi\":20260101,"
                               "\"LifeTime\":12345,"
                               "\"RunTime\":678,"
                               "\"ModemYazilimVeriyonu\":\"v1\","
                               "\"RFYazilimVeriyonu\":2,"
                               "\"KurulumTarihi\":{\"y\":2026},"
                               "\"CihazKoordinati\":[1.5,2.5],"
                               "\"TimeZone\":5"
                               "}";

    TEST_ASSERT_EQUAL_INT(1, parse_device_config(json, &device, NULL));
    TEST_ASSERT_EQUAL_INT32(5, device.time_zone);
}

void test_duplicate_key_last_write_wins(void)
{
    TEST_ASSERT_EQUAL_INT(
        1,
        parse_device_config("{\"TimeZone\":3,\"TimeZone\":5}", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(5, device.time_zone);
}

void test_whitespace_is_tolerated_everywhere(void)
{
    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("  {  \"TimeZone\"  :  6  }  ", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(6, device.time_zone);
}

void test_content_after_closing_brace_is_rejected(void)
{
    /* The complete document must be consumed before applying settings. */
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":5}XYZ", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(5, device.time_zone);
}

void test_malformed_documents_are_rejected(void)
{
    TEST_ASSERT_EQUAL_INT(
        0,
        parse_device_config("{\"SimKartAPN\":\"unterminated", &device, NULL));
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\" 5}", &device, NULL));
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":5", &device, NULL));
    /* Known key with a value of the wrong type. */
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"TimeZone\":\"5\"}", &device, NULL));
    /* Unterminated array inside a known nested object. */
    TEST_ASSERT_EQUAL_INT(
        0, parse_modbus_config("{\"Hat\":{\"inUse\":[true}}", &modbus));
    /* Unterminated object as an unknown key's value. */
    TEST_ASSERT_EQUAL_INT(
        0, parse_device_config("{\"New\":{\"a\":1,\"TimeZone\":5}", &device,
                               NULL));
}

void test_integer_fields_reject_fraction_and_exponent_notation(void)
{
    /* The hand-rolled numeric parser accepts plain decimal digits only;
     * document that contract (web UI posts integers as plain digits). */
    TEST_ASSERT_EQUAL_INT(0,
                          parse_device_config("{\"Time\":1e3}", &device, NULL));
    TEST_ASSERT_EQUAL_INT(0,
                          parse_device_config("{\"Time\":1.5}", &device, NULL));
}

static const modem_config_t *seeded_base(int call_count)
{
    (void)call_count;
    return &seed;
}

void test_partial_update_starts_from_current_persistent_config(void)
{
    memset(&seed, 0, sizeof(seed));
    seed.web_interface_port = 8080U;
    (void)strcpy(seed.apn.apn, "base");
    modem_config_get_StopIgnore();
    modem_config_get_Stub(seeded_base);

    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("{\"TimeZone\":5}", &device, NULL));
    TEST_ASSERT_EQUAL_INT32(5, device.time_zone);
    TEST_ASSERT_EQUAL_UINT16(8080U, device.web_interface_port);
    TEST_ASSERT_EQUAL_STRING("base", device.apn.apn);
}

void test_unknown_value_number_grammar_is_complete(void)
{
    jmodbus_configs_t config = {0};
    config.device_addr = 1U;
    config.baud_rate = 9600U;

    /* Gecerli JSON sayilari atlanmalidir. */
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[1e3]}", &config));
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[1E-2]}", &config));
    TEST_ASSERT_EQUAL_INT(1,
                          parse_modbus_config("{\"New\":[-7.5e+2]}", &config));
    /* Bastan sifir yalnizca tek basina gecerlidir. */
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[0]}", &config));
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[-0]}", &config));
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[0.5]}", &config));
    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config("{\"New\":[0e3]}", &config));
    /* Bicim bozuk sayilar reddedilmelidir. */
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[01]}", &config));
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[-01]}", &config));
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[1.]}", &config));
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[1e]}", &config));
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[.5]}", &config));
    TEST_ASSERT_EQUAL_INT(0, parse_modbus_config("{\"New\":[1.2.3]}", &config));
}

void test_unknown_value_depth_is_limited(void)
{
    jmodbus_configs_t config = {0};
    config.device_addr = 1U;
    config.baud_rate = 9600U;
    char json[3U * JSON_SKIP_MAX_DEPTH + 32U];

    /* The root object also counts toward the shared nesting limit. */
    for (uint32_t depth = 31U; depth <= 33U; depth++)
    {
        size_t pos = 0U;
        json[pos++] = '{';
        json[pos++] = '"';
        json[pos++] = 'N';
        json[pos++] = '"';
        json[pos++] = ':';
        (void)memset(&json[pos], '[', depth);
        pos += depth;
        (void)memset(&json[pos], ']', depth);
        pos += depth;
        json[pos++] = '}';
        json[pos] = 0;
        const int expected = (depth <= JSON_SKIP_MAX_DEPTH) ? 1 : 0;
        TEST_ASSERT_EQUAL_INT_MESSAGE(expected,
                                      parse_modbus_config(json, &config), json);
    }
}

void test_modbus_legacy_hat_block_and_bool_literals_are_tolerated(void)
{
    /* Legacy Hat blocks (with nested unknown objects and bool arrays) are
     * skipped as unknown keys; the parse must still succeed. */
    static const char json[] = "{\"Hat\":{\"YeniAlan\":{\"nested\":[1,2]},"
                               "\"inUse\":[true,false]}}";

    TEST_ASSERT_EQUAL_INT(1, parse_modbus_config(json, &modbus));
}

void test_device_json_decodes_escaped_keys_and_values(void)
{
    TEST_ASSERT_EQUAL_INT(
        1, parse_device_config("{\"SimKartA\\u0050N\":\"\\u0069nternet\","
                               "\"NtpServer\":\"a\\\\b\"}",
                               &device, NULL));
    TEST_ASSERT_EQUAL_STRING("internet", device.apn.apn);
    TEST_ASSERT_EQUAL_STRING("a\\b", device.ntp_server);
}

void test_device_json_rejects_invalid_escapes_utf8_nul_and_missing_commas(void)
{
    static const char *const invalid[] = {"{\"SimKartAPN\":\"a\\q\"}",
                                          "{\"SimKartAPN\":\"a\\u0000b\"}",
                                          "{\"SimKartAPN\":\"\\uD800\"}",
                                          "{\"SimKartAPN\":\"\xC0\xAF\"}",
                                          "{\"Time\":1 \"TimeZone\":2}",
                                          "{\"Time\":01}",
                                          "{\"Time\":1,}"};
    for (size_t index = 0U; index < sizeof(invalid) / sizeof(invalid[0]);
         ++index)
    {
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            0, parse_device_config(invalid[index], &device, NULL),
            invalid[index]);
    }
}

/*** end of file ***/
