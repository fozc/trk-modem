/*
 * test_console_logger.c
 *
 *  Created on: Dec 14, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * console_logger kalici log ayarlari: acilista yukleme, gercek shell
 * komutlari, once kaydet sonra uygula sozlesmesi, tek kayitli "log all"
 * ve gecici (persist=false) konsol kontrolu.
 */

#include "unity.h"
#undef NO_SHELL_LOG
#undef DISABLE_SHELL_LOG
#include "mock_settings.h"
#include "mock_shell.h"
#include "xprintf.h"
#include "../../Application/cslog/console_logger.c"

#include <string.h>

#define MAX_COMMANDS    4U

static settings_system_t    stored;
static nvram_result_t       save_result;
static uint32_t             save_count;
static shell_cmd_t          commands[MAX_COMMANDS];
static size_t               command_count;
static char                 output[256];
static size_t               output_len;

/* Shell cevabini yakalar; hata yolunda basari metni basilmamalidir. */
static void capture_output(int chr, int calls)
{
    (void)calls;

    if (output_len + 1U < sizeof(output))
    {
        output[output_len] = (char)chr;
        output_len++;
        output[output_len] = '\0';
    }
}

static const settings_system_t *fake_get_system(int calls)
{
    (void)calls;

    return &stored;
}

/* SYSTEM kaydini taklit eder: yalniz basarili kayit saklanan kopyayi degistirir. */
static nvram_result_t fake_save_system(const settings_system_t *candidate, int calls)
{
    (void)calls;
    save_count++;

    if (save_result == NVRAM_OK) {
        stored = *candidate;
    }

    return save_result;
}

static int fake_register_command(const shell_cmd_t *cmd, int calls)
{
    (void)calls;
    TEST_ASSERT_TRUE(command_count < MAX_COMMANDS);
    commands[command_count] = *cmd;
    command_count++;

    return (int)command_count;
}

static const shell_cmd_t *find_command(const char *name)
{
    for (size_t i = 0U; i < command_count; i++)
    {
        if (strcmp(commands[i].cmd, name) == 0) {
            return &commands[i];
        }
    }

    TEST_FAIL_MESSAGE("Komut kaydedilmemis");

    return NULL;
}

/* Gercek shell girisini kayitli komut isleyicisine verir. */
static int run_command(const char *line)
{
    char buffer[48];
    char *argv[4];
    int argc = 0;

    TEST_ASSERT_TRUE(strlen(line) < sizeof(buffer));
    output_len = 0U;
    output[0]  = '\0';
    (void)strcpy(buffer, line);

    for (char *token = strtok(buffer, " "); token != NULL; token = strtok(NULL, " "))
    {
        TEST_ASSERT_TRUE(argc < 4);
        argv[argc] = token;
        argc++;
    }

    return find_command(argv[0])->func(argc, argv);
}

static void assert_levels(log_lvl_t gsm, log_lvl_t rf, log_lvl_t iec104)
{
    TEST_ASSERT_EQUAL_INT(gsm, console_logger_get_level(LOG_MOD_GSM));
    TEST_ASSERT_EQUAL_INT(gsm, console_logger_get_level(LOG_MOD_HTTP));
    TEST_ASSERT_EQUAL_INT(rf, console_logger_get_level(LOG_MOD_RF));
    TEST_ASSERT_EQUAL_INT(iec104, console_logger_get_level(LOG_MOD_IEC104));
}

void setUp(void)
{
    (void)memset(&stored, 0, sizeof(stored));
    stored.log.is_console_enabled = 1U;
    stored.log.gsm_level          = (uint8_t)LOG_LVL_VERBOSE;
    stored.log.rf_level           = (uint8_t)LOG_LVL_NORMAL;
    stored.log.iec104_level       = (uint8_t)LOG_LVL_NORMAL;
    save_result   = NVRAM_OK;
    save_count    = 0U;
    command_count = 0U;

    settings_get_system_StubWithCallback(fake_get_system);
    settings_save_system_StubWithCallback(fake_save_system);
    shell_register_command_StubWithCallback(fake_register_command);
    shell_putchr_StubWithCallback(capture_output);

    console_logger_init();
}

void tearDown(void)
{
}

void test_init_loads_saved_settings_and_registers_commands(void)
{
    TEST_ASSERT_TRUE(console_logger_is_enabled());
    assert_levels(LOG_LVL_VERBOSE, LOG_LVL_NORMAL, LOG_LVL_NORMAL);
    TEST_ASSERT_NOT_NULL(find_command("cslog"));
    TEST_ASSERT_NOT_NULL(find_command("log"));
    TEST_ASSERT_EQUAL_UINT32(0U, save_count);
}

void test_init_clamps_out_of_range_saved_level(void)
{
    stored.log.rf_level = 9U;
    console_logger_init();

    TEST_ASSERT_EQUAL_INT(LOG_LVL_NORMAL, console_logger_get_level(LOG_MOD_RF));
}

void test_log_module_level_is_saved_then_applied_and_survives_restart(void)
{
    TEST_ASSERT_EQUAL_INT(0, run_command("log rf verbose"));

    TEST_ASSERT_EQUAL_UINT32(1U, save_count);
    TEST_ASSERT_EQUAL_UINT8(LOG_LVL_VERBOSE, stored.log.rf_level);
    assert_levels(LOG_LVL_VERBOSE, LOG_LVL_VERBOSE, LOG_LVL_NORMAL);

    console_logger_init();
    assert_levels(LOG_LVL_VERBOSE, LOG_LVL_VERBOSE, LOG_LVL_NORMAL);
}

void test_http_level_updates_shared_gsm_field(void)
{
    TEST_ASSERT_EQUAL_INT(0, run_command("log http off"));

    TEST_ASSERT_EQUAL_UINT8(LOG_LVL_OFF, stored.log.gsm_level);
    assert_levels(LOG_LVL_OFF, LOG_LVL_NORMAL, LOG_LVL_NORMAL);
}

void test_failed_or_uncertain_level_save_keeps_previous_level(void)
{
    const nvram_result_t failures[] = {NVRAM_ERR_WRITE, NVRAM_ERR_UNCERTAIN, NVRAM_ERR_LOCKED};

    for (size_t i = 0U; i < (sizeof(failures) / sizeof(failures[0])); i++)
    {
        save_result = failures[i];
        TEST_ASSERT_EQUAL_INT(-1, run_command("log iec104 off"));
        TEST_ASSERT_NOT_NULL(strstr(output, "kaydedilemedi"));
        TEST_ASSERT_NULL(strstr(output, "iec104: OFF"));
        assert_levels(LOG_LVL_VERBOSE, LOG_LVL_NORMAL, LOG_LVL_NORMAL);
    }

    TEST_ASSERT_FALSE(console_logger_set_level(LOG_MOD_RF, LOG_LVL_OFF));
    assert_levels(LOG_LVL_VERBOSE, LOG_LVL_NORMAL, LOG_LVL_NORMAL);
}

void test_log_all_uses_one_save(void)
{
    TEST_ASSERT_EQUAL_INT(0, run_command("log all off"));

    TEST_ASSERT_EQUAL_UINT32(1U, save_count);
    TEST_ASSERT_EQUAL_UINT8(LOG_LVL_OFF, stored.log.gsm_level);
    TEST_ASSERT_EQUAL_UINT8(LOG_LVL_OFF, stored.log.rf_level);
    TEST_ASSERT_EQUAL_UINT8(LOG_LVL_OFF, stored.log.iec104_level);
    assert_levels(LOG_LVL_OFF, LOG_LVL_OFF, LOG_LVL_OFF);
}

void test_log_all_failure_changes_no_module(void)
{
    save_result = NVRAM_ERR_WRITE;

    TEST_ASSERT_EQUAL_INT(-1, run_command("log all off"));

    TEST_ASSERT_NULL(strstr(output, "Tum moduller"));
    TEST_ASSERT_EQUAL_UINT32(1U, save_count);
    assert_levels(LOG_LVL_VERBOSE, LOG_LVL_NORMAL, LOG_LVL_NORMAL);
}

void test_invalid_level_or_module_is_rejected_without_save(void)
{
    TEST_ASSERT_EQUAL_INT(-1, run_command("log rf loud"));
    TEST_ASSERT_EQUAL_INT(-1, run_command("log modem off"));
    TEST_ASSERT_FALSE(console_logger_set_level(LOG_MOD_COUNT, LOG_LVL_OFF));
    TEST_ASSERT_FALSE(console_logger_set_level(LOG_MOD_RF, (log_lvl_t)3));

    TEST_ASSERT_EQUAL_UINT32(0U, save_count);
}

void test_cslog_is_saved_then_applied(void)
{
    TEST_ASSERT_EQUAL_INT(0, run_command("cslog off"));

    TEST_ASSERT_EQUAL_UINT32(1U, save_count);
    TEST_ASSERT_EQUAL_UINT8(0U, stored.log.is_console_enabled);
    TEST_ASSERT_FALSE(console_logger_is_enabled());
}

void test_cslog_save_failure_keeps_console_state(void)
{
    save_result = NVRAM_ERR_UNCERTAIN;

    TEST_ASSERT_EQUAL_INT(-1, run_command("cslog off"));

    TEST_ASSERT_NULL(strstr(output, "stopped"));
    TEST_ASSERT_TRUE(console_logger_is_enabled());
}

void test_transient_console_control_does_not_save(void)
{
    console_logger_set_enabled(false, false);
    TEST_ASSERT_FALSE(console_logger_is_enabled());

    console_logger_set_enabled(true, false);
    TEST_ASSERT_TRUE(console_logger_is_enabled());

    TEST_ASSERT_EQUAL_UINT32(0U, save_count);
    TEST_ASSERT_EQUAL_UINT8(1U, stored.log.is_console_enabled);
}

void test_persistent_console_control_failure_keeps_state(void)
{
    save_result = NVRAM_ERR_WRITE;

    console_logger_set_enabled(false, true);

    TEST_ASSERT_TRUE(console_logger_is_enabled());
    TEST_ASSERT_EQUAL_UINT32(1U, save_count);
}

/*** end of file ***/
