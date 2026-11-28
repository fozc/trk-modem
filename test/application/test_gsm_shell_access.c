/*
 * test_gsm_shell_access.c
 *
 *  Created on: Nov 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * "gsm at" ham AT komutunun yalniz admin oturumunda modeme gittigini dogrular.
 */
#include "unity.h"
#include "mock_shell.h"
#include "mock_gsm_engine.h"
#include "mock_at_engine2.h"
#include "mock_gsm_info.h"
#include "mock_gsm_process.h"
#include "mock_gsm_listener_process.h"
#include "mock_gsm_socket.h"
#include "mock_gsm_log.h"
#include "mock_modem_config.h"
#include "mock_bsp.h"
#include "xprintf.h"
TEST_SOURCE_FILE("datetime.c")

/* Gercek Contiki sureci ile sinanir; komut yalniz surec baslarsa gider. */
#include "../../Application/shell/gsm_shell.c"
#include "../../contiki-kernel/sys/process.c"
#include "../../contiki-kernel/sys/etimer.c"
#include "../../contiki-kernel/sys/timer.c"
#include "../../contiki-kernel/sys/clock.c"

#include <string.h>

static char *at_args[] = {"gsm", "at", "+CFUN=0"};
static char sent_command[GSM_SHELL_AT_CMD_MAX_LEN];

static bool capture_at_command(const void *p_cmd, uint16_t cmd_len,
                               const void *p_expected_response,
                               uint8_t expected_response_len,
                               uint8_t retry_count, uint32_t timeout,
                               int call_count)
{
    (void)p_expected_response;
    (void)expected_response_len;
    (void)retry_count;
    (void)timeout;
    TEST_ASSERT_EQUAL_INT(0, call_count);
    TEST_ASSERT_TRUE(cmd_len < sizeof(sent_command));
    memcpy(sent_command, p_cmd, cmd_len);
    sent_command[cmd_len] = '\0';
    return true;
}

void setUp(void)
{
    process_init();
    memset(&s_state, 0, sizeof(s_state));
    memset(sent_command, 0, sizeof(sent_command));
    shell_putchr_Ignore();
}

void tearDown(void)
{
    if (process_is_running(&gsm_shell_send))
    {
        process_exit(&gsm_shell_send);
    }
}

/**
 * @brief Kullanici oturumunda ham AT komutu reddedilir.
 *
 * Beklenen: Gonderim sureci baslamaz, AT motoru ve GSM kilidi kullanilmaz.
 */
void test_raw_at_is_rejected_for_user_session(void)
{
    shell_get_session_level_ExpectAndReturn(SHELL_LVL_USER);

    TEST_ASSERT_EQUAL_INT(0, gsm_shell_cmd_handler(3, at_args));

    TEST_ASSERT_FALSE(process_is_running(&gsm_shell_send));
    TEST_ASSERT_EQUAL_STRING("", s_state.at_cmd);
    TEST_ASSERT_EQUAL_STRING("", sent_command);
}

/**
 * @brief Admin oturumunda ham AT komutu AT motoruna gonderilir.
 */
void test_raw_at_is_sent_for_super_user_session(void)
{
    shell_get_session_level_ExpectAndReturn(SHELL_LVL_SUPER_USER);
    at_engine_is_busy_ExpectAndReturn(false);
    gsm_is_busy_ExpectAndReturn(false);
    gsm_set_busy_Expect();
    at_engine_send_at_command_Stub(capture_at_command);

    TEST_ASSERT_EQUAL_INT(0, gsm_shell_cmd_handler(3, at_args));

    TEST_ASSERT_TRUE(process_is_running(&gsm_shell_send));
    TEST_ASSERT_EQUAL_STRING("at+CFUN=0\r", sent_command);
}

/**
 * @brief Yardim komutu kullanici oturumunda acik kalir.
 */
void test_help_stays_available_for_user_session(void)
{
    char *help_args[] = {"gsm", "help"};

    TEST_ASSERT_EQUAL_INT(0, gsm_shell_cmd_handler(2, help_args));

    TEST_ASSERT_FALSE(process_is_running(&gsm_shell_send));
}

/*** end of file ***/
