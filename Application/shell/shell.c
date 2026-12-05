/*
 * shell.c
 *
 *  Created on: Oct 6, 2022
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kept in sync between the modem-application and bootloader repositories
 * by hand.  Contiki integration (shell_task, process_poll, ps/exec/kill/
 * killall) is compiled only when SHELL_USER_CONTIKI_PROCESS is defined;
 * the application provides it as a build define and the bootloader leaves
 * it undefined and polls shell_process() from its main loop.  Everything
 * else in this file is identical in both repositories.
 */
#include "shell.h"
#include "string.h"
#include "bsp.h"

#include <stdatomic.h>

#ifdef SHELL_USER_CONTIKI_PROCESS
#include "contiki.h"
#include "contiki_process.h"
#endif

#ifdef SHELL_TAB_COMPLETION
#include "shell_complete.h"
#endif

enum
{
	UP_ARROW = 1,
	DOWN_ARROW
};

#define SHELL_ENTER_CODE '\r'
#define SHELL_BACKSPACE_CODE '\x08'
#define SHELL_DELETE_CODE '\x7F'
#define SHELL_TAB_CODE '\t'
#define SHELL_DEFAULT_PROMPT "> \r\n"
#define SHELL_DEFAULT_PASSWORD "admin"

/* A 63-character NTP hostname plus its config command must fit. */
#define SHELL_TEXT_MAXLEN 128
#define SHELL_TEXT_MAXARGS 8

#define SHELL_MAX_CMD_LIST_COUNT 32

#ifdef SHELL_HISTORY
typedef struct
{
	uint8_t buff[SHELL_TEXT_MAXLEN];
	uint8_t len;
}shell_historical_cmd_buff_t;

static shell_history_ctx_t *sh_history;

#endif

static char prompt_buff[16] = {0};
static char admin_pass[16] = {0};

static uint8_t session_level = SHELL_LVL_USER;
static uint8_t remote_level = UINT8_MAX;
static uint8_t login_level;
static uint32_t login_revision;
static shell_auth_verify_fn_t auth_verify;
static shell_auth_revision_fn_t auth_revision;
static shell_cmd_t cmd_list[SHELL_MAX_CMD_LIST_COUNT] = {0};
static uint8_t cmd_list_counter = 0;

static uint8_t rx_buff[SHELL_TEXT_MAXLEN + 1]; /* +1: room for the NUL terminator */

/* RX satir tamponunun (rx_buff, rx_idx) sahipligi rx_state ile devredilir.
 * rx_state 1 iken tampon RX ISR'ye, 0 iken shell surecine aittir; her
 * bayragi bir anda yalniz tampon sahibi yazar. ISR tamponu rx_ready = 1 ile
 * yayimlar; surec tamponu en son rx_state = 1 ile geri verir.
 *
 * NOTE: Bu duzen tek cekirdek varsayimina dayanir: ISR surecin ortasinda
 * calisabilir, surec ISR'nin ortasinda calisamaz ve tampona DMA yazmaz.
 * Oku-degistir-yaz islemi olmadigi icin atomic degisken gerekmez; volatile
 * bayraklarin her erisimde bellekten okunmasini, atomic_signal_fence ise
 * surec tarafindaki erisimlerin derleyici tarafindan yeniden siralanmamasini
 * saglar. Fence komut uretmez; bu nedenle Cortex-M0/M0+ dahil calisir. */
static uint32_t rx_idx = 0;
static volatile uint8_t rx_state = 1U;
static bool rx_previous_cr;

static uint8_t special_chr = 0;
static volatile uint8_t rx_ready = 0U;
static volatile uint8_t rx_special_ready = 0U;
static shell_putchar_fn_t shell_putchar_fn = NULL;
/* Both fields are owned by shell_process/main, never by the RX ISR. */
static shell_putchar_fn_t console_putchar_fn = NULL;
static shell_secret_handler_t secret_handler = NULL;

bool shell_read_secret(shell_secret_handler_t handler)
{
    if ((handler == NULL) || (secret_handler != NULL) ||
        (console_putchar_fn == NULL) || (shell_putchar_fn != console_putchar_fn))
    {
        return false;
    }
    secret_handler = handler;
    return true;
}

#ifdef SHELL_USER_CONTIKI_PROCESS
PROCESS(shell_task, "shell_task");
static process_event_t cmd_spcl_rcvd_event; /* A special character received (like up arrow, etc)*/
static process_event_t cmd_rcvd_event;      /* A line received from UART*/
#else
uint8_t shell_process_pool = 0; /* RX -> main-loop hand-off flag (poll-based builds) */
#endif

bool shell_is_remote_session(void)
{
    return remote_level != UINT8_MAX;
}

uint8_t shell_get_session_level(void)
{
    if (remote_level != UINT8_MAX)
    {
        return remote_level;
    }
    if ((session_level != SHELL_LVL_USER) && (auth_revision != NULL) &&
        (login_revision != auth_revision(session_level)))
    {
        session_level = SHELL_LVL_USER;
    }
    return session_level;
}

void shell_set_authenticator(shell_auth_verify_fn_t verify, shell_auth_revision_fn_t revision)
{
    auth_verify = verify;
    auth_revision = revision;
    session_level = SHELL_LVL_USER;
}

void shell_set_putchar(shell_putchar_fn_t fn)
{
	shell_putchar_fn = fn;
}

shell_putchar_fn_t shell_get_putchar(void)
{
	return shell_putchar_fn;
}

void shell_putchr(int chr)
{
	if(shell_putchar_fn) {
		shell_putchar_fn(chr);
	}
}

static inline void shell_puts(const char *buff)
{
	/* Route through the shell writer so redirected consumers also see
	 * core messages; default writer is unchanged. */
	while(*buff){
		shell_putchr(*buff++);
	}
}

int shell_rx_special_ready(void)
{
	const uint8_t ready = rx_special_ready;
	atomic_signal_fence(memory_order_acquire);
	return (int)ready;
}

void shell_clear_rx_special_ready(void)
{
	rx_special_ready = 0U;
}

int shell_rx_ready(void)
{
	/* Tampon okumalari bayrak okumasinin onune alinmaz. */
	const uint8_t ready = rx_ready;
	atomic_signal_fence(memory_order_acquire);
	return (int)ready;
}

void shell_clear_rx_ready(void)
{
	rx_ready = 0U;
}


/**
 * @brief Search the command.
 * @param cmd
 * @return -1   : not found
 *         >= 0 : cmd index
 *
 */
int shell_find_command(const shell_cmd_t *cmd)
{
	if(!cmd || !cmd->cmd){
		return -1;
	}

	for(int i = 0; i < cmd_list_counter; i++)
	{
		if(cmd_list[i].cmd && !strcmp(cmd_list[i].cmd, cmd->cmd))
		{
			return i; /* return index of cmd */
		}
	}

	return -1;
}

int shell_register_command(const shell_cmd_t *cmd)
{
	if(!cmd || (cmd_list_counter >= SHELL_MAX_CMD_LIST_COUNT))
	{
		SHELL_LOG("Shell Command registration failed! (%s)\r\n",
		          ((NULL == cmd) || (NULL == cmd->cmd)) ? "NULL" : cmd->cmd);
		return -1;
	}

	if(shell_find_command(cmd) >= 0) /* Is cmd already in the list? */
	{
		SHELL_LOG("Shell Command [%s] already registered!\r\n", cmd->cmd);
		return -2;
	}

	cmd_list[cmd_list_counter] = *cmd;

	return cmd_list_counter++;
}

int shell_unregister_command(const shell_cmd_t *cmd)
{
	if(!cmd){
		return -1;
	}

	int idx = shell_find_command(cmd);
	if(idx < 0){
		return -2; /* Command not found */
	}

	/* Shift remaining commands to fill the gap */
	for(int i = idx; i < cmd_list_counter - 1; i++){
		cmd_list[i] = cmd_list[i + 1];
	}

	/* Clear the last slot and decrement counter */
	cmd_list[cmd_list_counter - 1] = (shell_cmd_t){0};
	cmd_list_counter--;

	return 0;
}

static inline int is_delimiter(uint8_t c)
{
	return (((c) == '\r') || ((c) == '\n') || ((c) == '\t') || ((c) == '\0') || ((c) == ' '));
}

/**
 * @brief Get the sentence count of the given text string.
 * @param str A text string.
 * @return Count of the given sentence.
 */
static int get_count(const char *str)
{
    int cnt = 0;
    int wc = 0;
    const char *p = str;
    while (*p)
    {
        if (!is_delimiter(*p))
        {
            wc++;
            if (wc == 1)
            {
                cnt++;
            }
        }
        else
        {
            wc = 0;
        }
        p++;
    }
    return cnt;
}

/**
 * @brief Get the sentence of the given text string.
 * @param str A text string.
 * @param n Index number. (0 to ntopt-get_count(str) - 1)
 * @param buf The pointer to a stored buffer.
 * @param siz The size of the stored buffer.
 * @param len The stored string length.
 * @retval !NULL Success. The pointer to the buffer.
 * @retval NULL Failure.
 */
static char *get_text(const char *str, const int n, char *buf, int siz, int *len)
{
    int cnt = 0;
    int wc = 0;
    const char *p = str;
    *len = 0;

    while (*p)
    {
        if (!is_delimiter(*p))
        {
            wc++;
            if (wc == 1)
            {
                if (cnt == n)
                {
                    char *des = buf;
                    int cc = 0;
                    while (!is_delimiter(*p))
                    {
                        cc++;
                        if (siz <= cc)
                        {
                            break;
                        }
                        *des = *p;
                        des++;
                        p++;
                    }
                    *des = '\0';
                    *len = cc;
                    return buf;
                }
                cnt++;
            }
        }
        else
        {
            wc = 0;
        }
        p++;
    }
    return (char *)0;
}

static void shell_print_command_help(const shell_cmd_t *command)
{
    SHELL_LOG("%s\t:%s\r\n", command->cmd, command->desc);
    if (command->extra_help != NULL)
    {
        command->extra_help();
    }
}

int shell_command_executer(int argc, char *argv[])
{
    if (argc == 0)
    {
        return -1;
    }

    const shell_cmd_t *p = &cmd_list[0];
    for (int i = 0; i < cmd_list_counter; i++)
    {
        if (strcmp((const char *)argv[0], p->cmd) == 0)
        {
            if ((argc >= 2) && ((strcmp(argv[1], "help") == 0) ||
                                (strcmp(argv[1], "-h") == 0) ||
                                (strcmp(argv[1], "--help") == 0) ||
                                (strcmp(argv[1], "?") == 0)))
        	{
                shell_print_command_help(p);
        		return 0;
        	}

			if(p->level > shell_get_session_level()){
				SHELL_CLOG(XCOLOR_RED, "Permission denied\r\n");
				return -3;
			}

            return p->func(argc, argv);
        }
        p++;
    }

    return -2;
}

void shell_on_command_received(const char *str)
{
    int argc;
    char argv[SHELL_TEXT_MAXLEN] = {0};
    char *argvp[SHELL_TEXT_MAXARGS] = {0};
    int i;
    int total;
    char *p;

    argc = get_count(str);
    if (SHELL_TEXT_MAXARGS <= argc)
    {
        argc = SHELL_TEXT_MAXARGS;
    }

    total = 0;
    p = &argv[0];
    for (i = 0; i < argc; i++)
    {
        int len;
        argvp[i] = get_text(str, i, p, SHELL_TEXT_MAXLEN - total, &len);
        /* Kelime ve NUL tamponun son baytina kadar sigabilir; "<" tam
         * 127 baytlik komutun son argumanini dusuruyordu. */
        if (total + len + 1 <= SHELL_TEXT_MAXLEN)
        {
            p += len + 1;
            total += len + 1;
        }
        else
        {
            break;
        }
    }

    /* Trim argc when the packing loop broke early: trailing argvp[]
     * entries stay NULL and must not reach a command handler. */
    argc = i;

    int res = shell_command_executer(argc, &argvp[0]);

    if(res == -2)
    {
    	shell_puts("Command not found\r\n");
    }
}

void shell_execute_remote(const char *command, uint8_t level)
{
    if ((command == NULL) || (strlen(command) >= SHELL_TEXT_MAXLEN) ||
        (level > SHELL_LVL_FACTORY) || (remote_level != UINT8_MAX))
    {
        shell_puts("Invalid remote command\r\n");
        return;
    }
    remote_level = level;
    shell_on_command_received(command);
    remote_level = UINT8_MAX;
}

static void shell_reset_rx(void)
{
	/* Tampon ISR'ye en son verilir: rx_state yayimlandiktan sonra surec
	 * rx_ready'ye yazmaz, aksi halde arada gelen Enter'in rx_ready = 1
	 * bildirimi silinir ve konsol kilitlenir. */
	rx_idx = 0;
	rx_ready = 0U;
	atomic_signal_fence(memory_order_release);
	rx_state = 1U;
}


void shell_on_rx_received(int chr)
{
	static uint32_t esc_seq = 0;

    /* CRLF iki parcada gelse de tek Enter olarak islenir. */
    const bool is_crlf_tail = rx_previous_cr && (chr == '\n');
    rx_previous_cr = (chr == SHELL_ENTER_CODE);
    if (is_crlf_tail)
    {
        return;
    }
    if (chr == '\n')
    {
        chr = SHELL_ENTER_CODE;
    }
    else if (chr == SHELL_DELETE_CODE)
    {
        chr = SHELL_BACKSPACE_CODE;
    }

	if(rx_state != 0U)
	{
		if(chr == 0x03) /* ctrl + c, ^C, ETX*/
		{
			rx_idx = 0;
			return;
		}
		if(chr == 0x1B) /* escape received, we should get an escape sequence. */
		{
			//TODO: start timeouttimer
			esc_seq = 1;
		}

		if(esc_seq)
		{
			switch(esc_seq)
			{
			case 1:
				esc_seq++; /* get '[' chr. */
				break;
			case 2:
				if(chr == '[')
				{
					esc_seq++;
				}
				else
				{
					esc_seq = 0;
				}
				break;
			case 3:
				if(chr == 'A')
				{
					special_chr = UP_ARROW;
				}
				else if(chr == 'B')
				{
					special_chr = DOWN_ARROW;
				}

				rx_buff[rx_idx] = 0;
				rx_special_ready = 1U;

#if defined(SHELL_USER_CONTIKI_PROCESS)
				process_poll(&shell_task);
#else
				shell_process_pool = 1;
#endif
				esc_seq = 0;
				break;
			}
		}
		else
		{
			/* Backspace never enters the line; it only deletes the
			 * previous character.  (Storing it first made a full
			 * buffer delete two characters.) */
			if((chr != SHELL_BACKSPACE_CODE) && (rx_idx < SHELL_TEXT_MAXLEN))
			{
				//TODO: start timeouttimer
				rx_buff[rx_idx++] = (uint8_t)chr;
			}
			if(chr == SHELL_ENTER_CODE) /* enter key, we should receive a full command text. */
			{
				/* Tampon sonlandirildiktan sonra surece devredilir. ISR'de
				 * bariyer gerekmez: surec ISR bitmeden calismaz. */
				rx_buff[rx_idx] = 0;
				rx_state = 0U;
				rx_ready = 1U;

#ifdef SHELL_TAB_COMPLETION
				shell_complete_reset();
#endif
#if defined(SHELL_USER_CONTIKI_PROCESS)
				process_poll(&shell_task);
#else
				shell_process_pool = 1;
#endif
			}
			else if(chr == SHELL_BACKSPACE_CODE)
			{
				if(rx_idx > 0)
				{
					rx_idx--; /* remove the previous character */
				}
#ifdef SHELL_TAB_COMPLETION
				shell_complete_reset();
#endif
			}
#ifdef SHELL_TAB_COMPLETION
			else if(chr == SHELL_TAB_CODE)
			{
				rx_idx--; /* remove the tab character */
				shell_tab_complete(rx_buff, &rx_idx, SHELL_TEXT_MAXLEN);
			}
			else
			{
				/* Any other character resets cycle mode */
				shell_complete_reset();
			}
#endif
		}
	}
}

void shell_process(void)
{
#ifdef SHELL_HISTORY
	if((secret_handler == NULL) && shell_rx_special_ready())
	{
		shell_clear_rx_special_ready();
		switch(special_chr)
		{
		case UP_ARROW:
			{
				const shell_history_cmd_t *cmd = shell_get_cmd(sh_history, SHELHISTORY_DIR_UP);
				SHELL_LOG( "SH:-> %s\r\n", cmd ? (const char *)cmd->buff : "");
			}

			break;
		case DOWN_ARROW:
			{
				const shell_history_cmd_t *cmd = shell_get_cmd(sh_history, SHELHISTORY_DIR_DOWN);
				SHELL_LOG( "SH:-> %s\r\n", cmd ? (const char *)cmd->buff : "");
			}
			break;
		}
	}
#endif

	if(shell_rx_ready())
	{
        if ((secret_handler != NULL) && (shell_putchar_fn == console_putchar_fn))
        {
            size_t length = rx_idx;
            if ((length > 0U) && (rx_buff[length - 1U] == SHELL_ENTER_CODE))
            {
                length--;
            }
            rx_buff[length] = '\0';
            shell_secret_handler_t handler = secret_handler;
            secret_handler = NULL;
            handler((const char *)rx_buff, length);
            /* Volatile stores prevent dead-store removal of the secret wipe. */
            volatile uint8_t *bytes = rx_buff;
            for (size_t index = 0U; index < sizeof(rx_buff); index++)
            {
                bytes[index] = 0U;
            }
            shell_clear_rx_special_ready();
            shell_reset_rx();
            return;
        }
		if((rx_idx == 1 && rx_buff[0] == SHELL_ENTER_CODE))
		{
			shell_puts(prompt_buff);
			shell_reset_rx();
			return;
		}

        if (rx_idx >= SHELL_TEXT_MAXLEN)
        {
            shell_puts("Command too long; rejected.\r\n");
            shell_reset_rx();
            return;
        }
		shell_on_command_received((const char *)rx_buff);
#ifdef SHELL_HISTOR
		shell_history_add(sh_history, rx_buff, rx_idx);
#endif
		shell_reset_rx();
	}
}

static void shell_login_secret(const char *password, size_t length)
{
    if ((length == strlen(password)) && auth_verify(login_level, password))
    {
        session_level = login_level;
        login_revision = (auth_revision != NULL) ? auth_revision(login_level) : 0U;
        SHELL_LOG("Authentication successful\r\n");
    }
    else
    {
        SHELL_LOG("Authentication failed\r\n");
    }
    shell_puts(prompt_buff);
}

/* Shell callback imzasi. */
/* cppcheck-suppress constParameterCallback */
static int shell_su(int argc, char *argv[])
{
    if (remote_level != UINT8_MAX)
    {
        SHELL_LOG("Use the web login\r\n");
        return -1;
    }

    if (auth_verify != NULL)
    {
        if ((argc != 2) ||
            ((strcmp(argv[1], "admin") != 0) && (strcmp(argv[1], "factory-admin") != 0)))
        {
            SHELL_LOG("Usage: su <admin|factory-admin>\r\n");
            return -1;
        }
        if (!shell_read_secret(shell_login_secret))
        {
            return -1;
        }
        session_level = SHELL_LVL_USER;
        login_level = (strcmp(argv[1], "admin") == 0) ? SHELL_LVL_SUPER_USER : SHELL_LVL_FACTORY;
        SHELL_LOG("Password: ");
        return 0;
    }

	if(argc < 2)
	{
		SHELL_LOG( "Usage: su <password>\r\n");
		return -1;
	}

	if((admin_pass[0] != '\0') && (strcmp(argv[1], admin_pass) == 0))
	{
		//TODO: start session timeout timer
		session_level = SHELL_LVL_SUPER_USER;
	}
	else
	{
		SHELL_LOG( "Authentication failed\r\n");
	}

    return 0;
}

static int shell_whoami(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

    uint8_t level = shell_get_session_level();
    if (level == SHELL_LVL_FACTORY)
    {
        SHELL_LOG("factory-admin\r\n");
    }
    else if (level == SHELL_LVL_SUPER_USER)
    {
        SHELL_LOG("root\r\n");
    }
    else
    {
        SHELL_LOG("user\r\n");
    }
    return 0;
}

static int shell_exit(int argc, char **argv)
{
	(void)argc;
	(void)argv;

    if (remote_level != UINT8_MAX)
    {
        SHELL_LOG("Use the web logout\r\n");
        return -1;
    }
	session_level = SHELL_LVL_USER;
    return 0;
}

static int shell_reset(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	bsp_system_reset();

    return 0;
}

static int shell_help(int argc, char *argv[])
{
    if (argc > 2)
    {
        SHELL_LOG("Usage: help [command]\r\n");
        return -1;
    }

    const shell_cmd_t *p = &cmd_list[0];
    for (int i = 0; i < cmd_list_counter; i++)
    {
        if ((argc == 1) || (strcmp(argv[1], p->cmd) == 0))
        {
            shell_print_command_help(p);
            if (argc == 2)
            {
                return 0;
            }
        }
        p++;
    }
    if (argc == 2)
    {
        SHELL_LOG("Unknown command: %s\r\n", argv[1]);
        return -2;
    }
    return 0;
}
 
static int shell_usrcmd_info(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	SHELL_LOG( "[---- ----]\r\n");
	SHELL_LOG( " ***\r\n");
	SHELL_LOG( " ***\r\n");
	SHELL_LOG( "Run Time: %lu sec\r\n", bsp_get_run_time() / 1000);

    return 0;
}

/* Shell callback imzasi. */
/* cppcheck-suppress constParameterCallback */
static int shell_terminal_char_set_test(int argc, char *argv[])
{
	(void)argc;

	if(argc < 2)
	{
		SHELL_LOG("Usage: term test\r\n");
		return -1;
	}

	if(strcmp(argv[1], "test") == 0)
	{
		for(int i = 127; i < 255; i++)
		{
			shell_putchr('0' + i / 100);
			shell_putchr('0' + (i / 100) / 10);
			shell_putchr('0' + i % 10);
			shell_putchr('-');
			shell_putchr(i);
			shell_puts("\r\n");
		}
	}

	return 0;
}

#if defined(SHELL_USER_CONTIKI_PROCESS)

static int shell_ps(int argc, char *argv[])
{
	(void)argv;
	(void)argc;

	extern struct process *process_list;
    struct process *q;
    int i = 0;

    SHELL_LOG("%-10s %-16s\n", "No", "Name");
    SHELL_LOG("----------------------------------------\n");

	for(q = process_list; q != NULL; q = q->next)
	{
		if(q->state && q->thread != NULL)
		{
			SHELL_LOG("%02d        %-24.24s\n", ++i, q->name);
		}
	}

	return 0;
}

/* Shell callback imzasi. */
/* cppcheck-suppress constParameterCallback */
static int shell_exec(int argc, char *argv[])
{
	(void)argc;

	extern struct process *process_list;
	struct process *q;

	if(argc < 2)
	{
		SHELL_LOG("exec: Name can not be empty!\r\n");
		return -1;
	}

	for(q = process_list; q != NULL; q = q->next)
	{
		 if(strcmp(argv[1], q->name) == 0 && q->thread != NULL)
		{
			 if(!q->state)
			 {
				 process_start(q, NULL);
				 SHELL_LOG("Process started [%s]", q->name);
			 }
			 else
			 {
				 process_start(q, NULL);
				 SHELL_LOG("Process restarted [%s]", q->name);
			 }

			 return 0;
		}
	}

	SHELL_LOG("exec: Process not found\r\n");

	return -1;
}

static int shell_killall(int argc, char *argv[])
{
	(void)argc;
	(void)argv;

	extern struct process *process_list;
	struct process *q;

	for(q = process_list; q != NULL; q = q->next)
	{
		 if(q->state && q->thread != NULL &&
			strcmp(q->name, "wdt") != 0 &&
			strcmp(q->name, "Event timer") != 0)
		{
			 SHELL_LOG("Process killing [%s]\n", q->name);
			 process_exit(q);
		}
	}

	return 0;
}

/* Shell callback imzasi. */
/* cppcheck-suppress constParameterCallback */
static int shell_kill(int argc, char *argv[])
{
	(void) argc;

	extern struct process *process_list;
	struct process *q;

	if (argc < 2)
	{
		SHELL_LOG("kill: Name can not be empty!\r\n");
		return -1;
	}

	for (q = process_list; q != NULL; q = q->next)
	{
		if (q->state && q->thread != NULL
			&& strcmp(argv[1], q->name) == 0)
		{
			SHELL_LOG("Process killing [%s]\n", q->name);
			process_exit(q);
			return 0;
		}
	}

	SHELL_LOG("kill: No such process\r\n");
	return -1;
}

PROCESS_THREAD(shell_task, ev, data)
{
	(void)ev;
	(void)data;

	PROCESS_BEGIN();

	while(1)
	{
		PROCESS_WAIT_EVENT_UNTIL((shell_rx_ready() != 0) || (shell_rx_special_ready() != 0));
		shell_process();
	}
	PROCESS_END();
}

#endif /* SHELL_USER_CONTIKI_PROCESS */

void shell_init(const char *prompt, const char *password, shell_putchar_fn_t putchar_fn)
{
	shell_putchar_fn = putchar_fn;
    console_putchar_fn = putchar_fn;
    secret_handler = NULL;
    rx_previous_cr = false;
    shell_set_authenticator(NULL, NULL);
    admin_pass[0] = '\0';

	if(!prompt){
		strncpy(prompt_buff, SHELL_DEFAULT_PROMPT, sizeof(prompt_buff) - 1);
	}else{
		strncpy(prompt_buff, prompt, sizeof(prompt_buff) - 1);
	}

	if(password != NULL){
		strncpy(admin_pass, password, sizeof(admin_pass) - 1);
	}
#ifndef SHELL_USER_CONTIKI_PROCESS
    else
    {
        strncpy(admin_pass, SHELL_DEFAULT_PASSWORD, sizeof(admin_pass) - 1);
    }
#endif

#ifdef SHELL_CMD_RESET_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "reset",
										   .desc = "Software reset the MCU\r\n"
												   "\treset            - restart the MCU immediately",
										   .level = SHELL_LVL_SUPER_USER,
									       .func = shell_reset
	});
#endif
#ifdef SHELL_CMD_HELP_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "help",
										   .desc = "List all registered commands\r\n"
                                                   "\thelp [command]   - tum komutlar veya secilen komutun kullanimi\r\n"
                                                   "\t<cmd> help       - komut yardimi (ayrica -h, --help, ?)",
										   .level = SHELL_LVL_USER,
										   .func = shell_help
	});
#endif
#ifdef SHELL_CMD_SU_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "su",
										   .desc = "Become super user\r\n"
												   "\tsu <admin|factory-admin> - prompt for the account password",
										   .level = SHELL_LVL_USER,
										   .func = shell_su
	});
#endif
#ifdef SHELL_CMD_WHOAMI_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "whoami",
										   .desc = "Show active user level\r\n"
												   "\twhoami           - print the session level (user/root)",
										   .level = SHELL_LVL_USER,
										   .func = shell_whoami
	});
#endif
#ifdef SHELL_CMD_EXIT_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "exit",
										   .desc = "Logout from root\r\n"
												   "\texit             - drop the session back to user level",
										   .level = SHELL_LVL_USER,
										   .func = shell_exit
	});
#endif
#ifdef SHELL_CMD_INFO_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "info",
										   .desc = "Show device info\r\n"
												   "\tinfo             - print the device run time",
										   .level = SHELL_LVL_USER,
										   .func = shell_usrcmd_info
	});
#endif
#ifdef SHELL_CMD_TERM_ENABLED
	shell_register_command(&(shell_cmd_t){.cmd = "term",
										   .desc = "Terminal extended ASCII test [127-255]\r\n"
												   "\tterm test        - print characters 127-255",
										   .level = SHELL_LVL_SUPER_USER,
									       .func = shell_terminal_char_set_test
	});
#endif
#if defined(SHELL_USER_CONTIKI_PROCESS)
	shell_register_command(&(shell_cmd_t){.cmd = "ps",
										   .desc = "View active process list\r\n"
												   "\tps               - list running processes",
										   .level = SHELL_LVL_SUPER_USER,
										   .func = shell_ps
	});
	shell_register_command(&(shell_cmd_t){.cmd = "exec",
										   .desc = "Start a process\r\n"
												   "\texec <name>      - start or restart a process by name",
										   .level = SHELL_LVL_SUPER_USER,
										   .func = shell_exec
	});
	shell_register_command(&(shell_cmd_t){.cmd = "kill",
										   .desc = "Kill a running process\r\n"
												   "\tkill <name>      - stop a process by name",
										   .level = SHELL_LVL_SUPER_USER,
										   .func = shell_kill
	});
	shell_register_command(&(shell_cmd_t){.cmd = "killall",
										   .desc = "Kill all running processes\r\n"
												   "\tkillall          - stop all except wdt and event timer",
										   .level = SHELL_LVL_SUPER_USER,
										   .func = shell_killall
	});
#endif

#if defined(SHELL_USER_CONTIKI_PROCESS)
	cmd_spcl_rcvd_event = process_alloc_event();
	cmd_rcvd_event = process_alloc_event();

	process_start(&shell_task, NULL);
#endif

#ifdef SHELL_HISTORY
	shell_history_new(&sh_history);
#endif

#ifdef SHELL_TAB_COMPLETION
	shell_complete_init(cmd_list, &cmd_list_counter, shell_putchr);
#endif
}
