/*
 * test_iec104_event_log_shell.c
 *
 *  Created on: Oct 6, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Verify stored event bits through the public shell dump entry point.
 */
#include "unity.h"
#include "iec104_event_log.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"
#include "mock_w25qxx.h"
#include "mock_spi.h"
#include "mock_nvram.h"
#include "mock_shell.h"
#include "mock_bsp.h"
#include "mock_breaker.h"
#include <string.h>

TEST_SOURCE_FILE("spi_flash_log.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("utils.c")

#include "../support/iec104_event_log_fixture.h"

void setUp(void)
{
    reset_fixture();
    shell_get_session_level_IgnoreAndReturn(SHELL_LVL_SUPER_USER);
}

void tearDown(void)
{
}

void test_public_dump_preserves_stored_load_present_and_absent_bits(void)
{
    fault_log_t record = {0};
    record.info.nominal_current_status = 1U;
    record.info.power_status = 0U;
    record.info.type = FAULT_LOG_TYPE_PERMANENT;
    fault_log_set_current_amps(&record, 12.5F);
    TEST_ASSERT_TRUE(iec104_event_log_add(&record, NULL));
    record.info.nominal_current_status = 0U;
    record.info.power_status = 1U;
    TEST_ASSERT_TRUE(iec104_event_log_add(&record, NULL));
    iec104_event_log_dump();
    TEST_ASSERT_NOT_NULL(strstr(output, "P=0 Load=1"));
    TEST_ASSERT_NOT_NULL(strstr(output, "P=1 Load=0"));
    TEST_ASSERT_NULL(strstr(output, " N="));
}

static shell_cmd_t test_command;

static int capture_command(const shell_cmd_t *command, int call_count)
{
    (void)call_count;
    test_command = *command;
    return 0;
}

static void register_test_command(void)
{
    shell_register_command_StubWithCallback(capture_command);
    iec104_event_log_shell_init();
    TEST_ASSERT_NOT_NULL(test_command.func);
}

void test_test_command_rejects_invalid_counts_without_flash_writes(void)
{
    const char *invalid[] = {"-1", "99999999999", "65536", "abc", ""};
    register_test_command();
    for (size_t index = 0U; index < sizeof(invalid) / sizeof(invalid[0]);
         index++)
    {
        char *args[] = {"iec104evtlog", "test", (char *)invalid[index]};
        TEST_ASSERT_EQUAL_INT(0, test_command.func(3, args));
        TEST_ASSERT_EQUAL_UINT32(0U, program_calls);
        TEST_ASSERT_EQUAL_UINT32(0U, sync_calls);
    }
    TEST_ASSERT_NOT_NULL(strstr(output, "Kullanim:"));
}

/**
 * @brief Kullanici oturumu test kaydi ekleyemez ve gunlugu silemez.
 */
void test_test_and_clear_require_admin(void)
{
    fault_log_t record = {0};
    TEST_ASSERT_TRUE(iec104_event_log_add(&record, NULL));
    const uint32_t before = program_calls;
    register_test_command();
    shell_get_session_level_StopIgnore();
    shell_get_session_level_IgnoreAndReturn(SHELL_LVL_USER);
    char *test_args[] = {"iec104evtlog", "test", "5"};
    char *clear_args[] = {"iec104evtlog", "clear"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(3, test_args));
    TEST_ASSERT_EQUAL_INT(0, test_command.func(2, clear_args));
    TEST_ASSERT_EQUAL_UINT32(before, program_calls);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

void test_test_command_zero_keeps_existing_records(void)
{
    fault_log_t record = {0};
    TEST_ASSERT_TRUE(iec104_event_log_add(&record, NULL));
    const uint32_t before = program_calls;
    register_test_command();
    char *args[] = {"iec104evtlog", "test", "0"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(3, args));
    TEST_ASSERT_EQUAL_UINT32(before, program_calls);
    TEST_ASSERT_EQUAL_UINT16(1U, iec104_event_log_get_unsent_count());
}

void test_test_command_valid_count_adds_requested_records(void)
{
    register_test_command();
    breaker_get_power_line_by_idx_IgnoreAndReturn(NULL);
    const bsp_rtc_t datetime = {.day = 1U, .month = 1U};
    bsp_get_datetime_IgnoreAndReturn(datetime);
    char *args[] = {"iec104evtlog", "test", "2"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(3, args));
    TEST_ASSERT_EQUAL_UINT16(2U, iec104_event_log_get_unsent_count());
}

/* Toplu test kaydi araligi kayit basina degil, sonda bir kez NVRAM'e yazar; kayitlar yeniden baslatmada bulunur. */
void test_test_command_syncs_nvram_once_for_the_whole_batch(void)
{
    register_test_command();
    breaker_get_power_line_by_idx_IgnoreAndReturn(NULL);
    const bsp_rtc_t datetime = {.day = 1U, .month = 1U};
    bsp_get_datetime_IgnoreAndReturn(datetime);
    const uint32_t syncs = sync_calls;
    char *args[] = {"iec104evtlog", "test", "5"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(3, args));
    TEST_ASSERT_EQUAL_UINT32(syncs + 1U, sync_calls);
    reboot_fixture();
    TEST_ASSERT_EQUAL_UINT16(5U, iec104_event_log_get_unsent_count());
}

void test_read_pages_are_bounded_newest_first_and_do_not_consume_events(void)
{
    register_test_command();
    fault_log_t record = {0};
    for (uint16_t index = 0U; index < 5U; index++)
    {
        TEST_ASSERT_TRUE(iec104_event_log_add(&record, NULL));
    }
    const uint32_t written = program_calls;
    char *first[] = {"iec104evtlog", "read", "2"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(3, first));
    const char *newest = strstr(output, "seq=    4");
    const char *older = strstr(output, "seq=    3");
    TEST_ASSERT_NOT_NULL(newest);
    TEST_ASSERT_NOT_NULL(older);
    TEST_ASSERT_TRUE(newest < older);
    TEST_ASSERT_NULL(strstr(output, "seq=    2"));
    TEST_ASSERT_NOT_NULL(strstr(output, "shown=2 next_offset=2 more=1"));
    output_len = 0U;
    output[0] = '\0';
    char *next[] = {"iec104evtlog", "read", "2", "2"};
    TEST_ASSERT_EQUAL_INT(0, test_command.func(4, next));
    TEST_ASSERT_NOT_NULL(strstr(output, "seq=    2"));
    TEST_ASSERT_NOT_NULL(strstr(output, "seq=    1"));
    TEST_ASSERT_NULL(strstr(output, "seq=    4"));
    TEST_ASSERT_EQUAL_UINT32(written, program_calls);
    TEST_ASSERT_EQUAL_UINT16(5U, iec104_event_log_get_unsent_count());
}

void test_read_rejects_invalid_count_and_offset_without_changing_log(void)
{
    register_test_command();
    const char *invalid[] = {"-1", "0", "1x", "65536", ""};
    for (size_t index = 0U; index < sizeof(invalid) / sizeof(invalid[0]); index++)
    {
        char *args[] = {"iec104evtlog", "read", (char *)invalid[index]};
        (void)test_command.func(3, args);
    }
    char *args[] = {"iec104evtlog", "read", "2", "-1"};
    (void)test_command.func(4, args);
    TEST_ASSERT_NOT_NULL(strstr(output, "Kullanim:"));
    TEST_ASSERT_EQUAL_UINT32(0U, program_calls);
}

/*** end of file ***/
