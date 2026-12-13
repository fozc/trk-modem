/*
 * fault_log_platform_fake.c
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * fault_log testleri icin shell, zaman ve watchdog karsiliklari.
 */

#include "fault_log_platform_fake.h"

#include "bsp.h"

#include <stdbool.h>
#include <stddef.h>

/* Son kaydedilen komut ve oturum seviyesi testlerden kontrol edilir. */
static shell_cmd_handler_t registered_handler = NULL;
static uint8_t fake_session_level = SHELL_LVL_USER;

int shell_register_command(const shell_cmd_t *cmd)
{
    registered_handler = (cmd != NULL) ? cmd->func : NULL;
    return 0;
}

uint8_t shell_get_session_level(void)
{
    return fake_session_level;
}

void mock_set_session_level(uint8_t level)
{
    fake_session_level = level;
}

int mock_run_registered_command(int argc, char *argv[])
{
    return (registered_handler != NULL) ? registered_handler(argc, argv) : -1;
}

/* cp56time2a.c reaches the host build without any CSLOG macro visible
 * (the firmware gets it via a different include chain); its implicit
 * calls land on this silenced double. */
#undef CSLOG
void CSLOG(const char *fmt, ...)
{
    (void)fmt;
}

/* Minimal decimal parse for the shell argument path (utils.c double). */
int xstrtoi(const char *str)
{
    int value = 0;
    bool neg = false;

    if (NULL == str)
    {
        return 0;
    }
    if ('-' == *str)
    {
        neg = true;
        str++;
    }
    while ((*str >= '0') && (*str <= '9'))
    {
        value = (value * 10) + (*str - '0');
        str++;
    }
    return neg ? -value : value;
}

/* Fixed wall clock for cp56time2a_now(). */
bsp_rtc_t bsp_get_datetime(void)
{
    static bsp_rtc_t fixed = {.year = 26, .month = 9, .day = 9, .hour = 8, .minute = 33, .second = 50, .millisec = 0};
    return fixed;
}

void bsp_kick_wdt(void)
{
}

/*** end of file ***/
