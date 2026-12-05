/*
 * shell.h
 *
 *  Created on: Oct 6, 2022
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 * Shell module for receiving and executing text-based commands.
 * It supports user and super-user levels, command registration, and basic line editing.
 * The shell runs as a Contiki process and interacts with the UART via a user-provided putchar function.
 *
 * NOTE: this file is kept in sync with the bootloader repository's
 * shell.h/shell.c by hand.  Application builds define
 * SHELL_USER_CONTIKI_PROCESS as a build symbol; the bootloader leaves it
 * undefined and polls shell_process() from its main loop instead.
 */

#ifndef LIBS_SHELL_H_
#define LIBS_SHELL_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "xprintf.h"

#define SHELL_LVL_USER       0
#define SHELL_LVL_SUPER_USER 1
#define SHELL_LVL_FACTORY    2

/* Build-mode switch: defined builds integrate with Contiki (process_poll /
 * shell_task); undefined builds are poll-based (bootloader main loop).
 * The application provides it via the build system (-D) so this header can
 * stay byte-identical across the two repositories. */
//#define SHELL_USER_CONTIKI_PROCESS

/* Default built-in command enable/disable switches.
 * Comment out any line to exclude that command from the build. */
#define SHELL_CMD_RESET_ENABLED
#define SHELL_CMD_HELP_ENABLED
#define SHELL_CMD_SU_ENABLED
#define SHELL_CMD_WHOAMI_ENABLED
#define SHELL_CMD_EXIT_ENABLED
#define SHELL_CMD_INFO_ENABLED
#define SHELL_CMD_TERM_ENABLED


typedef int (*shell_cmd_handler_t)(int argc, char *argv[]);
typedef void (*shell_putchar_fn_t)(int ch);

typedef struct
{
    char *cmd;
    char *desc;
    uint8_t level;
    shell_cmd_handler_t func;
    void (*extra_help)(void);
}shell_cmd_t;

#ifdef NO_SHELL_LOG
	#define  DISABLE_SHELL_LOG
#endif


#ifndef   DISABLE_SHELL_LOG
	#define SHELL_LOG(...) \
		do{ \
			xfprintf(shell_putchr, __VA_ARGS__); \
		}while(0)
    #define SHELL_CLOG(color, ...) \
        do \
        { \
            const char *shell_log_color = (color); \
            if (NULL != shell_log_color) \
            { \
                xfprintf(shell_putchr, "%s", shell_log_color); \
            } \
            xfprintf(shell_putchr, __VA_ARGS__); \
            if (NULL != shell_log_color) \
            { \
                xfprintf(shell_putchr, "%s", XCOLOR_RESET); \
            } \
        } while (0)
#else
	#define SHELL_LOG(...)
	#define SHELL_CLOG(color, ...)
#endif

void shell_init(const char *prompt, const char *password, shell_putchar_fn_t putchar_fn);
void shell_set_putchar(shell_putchar_fn_t fn);
shell_putchar_fn_t shell_get_putchar(void);
void shell_putchr(int ch);
int shell_register_command(const shell_cmd_t *cmd);
int shell_unregister_command(const shell_cmd_t *cmd);
void shell_on_rx_received(int chr);
void shell_process(void);
uint8_t shell_get_session_level(void);
typedef bool (*shell_auth_verify_fn_t)(uint8_t level, const char *password);
typedef uint32_t (*shell_auth_revision_fn_t)(uint8_t level);
void shell_set_authenticator(shell_auth_verify_fn_t verify, shell_auth_revision_fn_t revision);
void shell_execute_remote(const char *command, uint8_t level);
/* Komut shell_execute_remote() ile (web terminali) calisiyorsa true doner. */
bool shell_is_remote_session(void);

/* Main context only. The next local console line bypasses commands/history.
 * No characters are echoed by the shell. Redirected/web writers are rejected.
 * The handler borrows the line only until it returns; the buffer is then wiped. */
typedef void (*shell_secret_handler_t)(const char *value, size_t length);
bool shell_read_secret(shell_secret_handler_t handler);

#endif /* LIBS_SHELL_H_ */
