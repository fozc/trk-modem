/*
 * console_logger.c
 *
 *  Created on: Dec 22, 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Konsol loglarinin tek merkezi: on/off durumu, modul seviye tablosu,
 * "cslog" ve "log" shell komutlari. Ayarlar SYSTEM blogunda kalicidir:
 * once kaydedilir, RAM yalniz basarili kayittan sonra degisir. http, gsm ile
 * ayni alani paylasir.
 */
#include "console_logger.h"
#include "shell.h"
#include <string.h>
#include "bsp.h"
#include "settings.h"

bool console_logger_is_enabled_flag = false;

/* Konsol durumunu once kaydeder; RAM yalniz basarili kayittan sonra degisir. */
static bool save_console_enabled(bool enabled)
{
    settings_system_t candidate = *settings_get_system();

    candidate.log.is_console_enabled = enabled ? 1U : 0U;

    if (settings_save_system(&candidate) != NVRAM_OK) {
        return false;
    }

    console_logger_is_enabled_flag = enabled;

    return true;
}

void console_logger_set_enabled(bool enabled, bool persist)
{
    if (persist) {
        (void)save_console_enabled(enabled);
    } else {
        console_logger_is_enabled_flag = enabled;
    }
}

/* ================================================================== */
/* Modul seviye tablosu                                                */
/* ================================================================== */

static uint8_t levels[LOG_MOD_COUNT];

static const char *const module_names[LOG_MOD_COUNT] =
{
	"gsm", "rf", "http", "iec104"
};

static uint8_t clamped(uint8_t stored)
{
	if (stored > (uint8_t)LOG_LVL_VERBOSE)
	{
		return (uint8_t)LOG_LVL_NORMAL;
	}

	return stored;
}

/* Kayitli seviyeleri RAM tablosuna yukler; http, gsm alanini paylasir. */
static void load_levels(const console_log_config_t *log_config)
{
    levels[LOG_MOD_GSM]    = clamped(log_config->gsm_level);
    levels[LOG_MOD_RF]     = clamped(log_config->rf_level);
    levels[LOG_MOD_IEC104] = clamped(log_config->iec104_level);
    levels[LOG_MOD_HTTP]   = levels[LOG_MOD_GSM];
}

/* Aday kopyayi tek SYSTEM kaydiyla yazar; RAM yalniz basarida degisir. */
static bool save_log_config(const settings_system_t *candidate)
{
    if (settings_save_system(candidate) != NVRAM_OK) {
        return false;
    }

    load_levels(&settings_get_system()->log);

    return true;
}

bool console_logger_set_level(log_mod_t module, log_lvl_t level)
{
    if (((uint8_t)module >= (uint8_t)LOG_MOD_COUNT) || ((uint8_t)level > (uint8_t)LOG_LVL_VERBOSE)) {
        return false;
    }

    settings_system_t candidate = *settings_get_system();

    switch (module)
    {
        case LOG_MOD_GSM:
        case LOG_MOD_HTTP:
            /* Ayni kalici alani paylasirlar: birlikte guncellenirler. */
            candidate.log.gsm_level = (uint8_t)level;
        break;

        case LOG_MOD_RF:
            candidate.log.rf_level = (uint8_t)level;
        break;

        case LOG_MOD_IEC104:
            candidate.log.iec104_level = (uint8_t)level;
        break;

        default:
            return false;
    }

    return save_log_config(&candidate);
}

/* Butun modulleri tek kayitla ayarlar; kismi guncelleme olusmaz. */
static bool set_all_levels(log_lvl_t level)
{
    settings_system_t candidate = *settings_get_system();

    candidate.log.gsm_level    = (uint8_t)level;
    candidate.log.rf_level     = (uint8_t)level;
    candidate.log.iec104_level = (uint8_t)level;

    return save_log_config(&candidate);
}

log_lvl_t console_logger_get_level(log_mod_t module)
{
	if ((uint8_t)module >= (uint8_t)LOG_MOD_COUNT)
	{
		return LOG_LVL_NORMAL;
	}

	return (log_lvl_t)levels[module];
}

const char *console_logger_module_name(log_mod_t module)
{
	if ((uint8_t)module >= (uint8_t)LOG_MOD_COUNT)
	{
		return "?";
	}

	return module_names[module];
}

bool console_logger_level_enabled(log_mod_t module, log_lvl_t min_level)
{
	if (!console_logger_is_enabled_flag)
	{
		return false;
	}

	if ((uint8_t)module >= (uint8_t)LOG_MOD_COUNT)
	{
		return (min_level <= LOG_LVL_NORMAL);
	}

	return ((log_lvl_t)levels[module] >= min_level);
}

/* ================================================================== */
/* "cslog" komutu: konsol cikisi on/off                                */
/* ================================================================== */

/* Shell callback imzasi. */
/* cppcheck-suppress constParameterCallback */
static int console_logger_shell_cmd_handler(int argc, char *argv[])
{
	if (argc != 2)
	{
		SHELL_LOG("Usage: cslog <on/1|off/0>\r\n");
	    return -1;
	}

	if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "1") == 0)
	{
        if (!save_console_enabled(true)) {
            SHELL_LOG("Console logger setting could not be saved; current state kept.\r\n");
            return -1;
        }

		SHELL_LOG("Console logger started!\r\n");
	    return 0;
	}

	if (strcmp(argv[1], "off") == 0 || strcmp(argv[1], "0") == 0)
	{
        if (!save_console_enabled(false)) {
            SHELL_LOG("Console logger setting could not be saved; current state kept.\r\n");
            return -1;
        }

		SHELL_LOG("Console logger stopped!\r\n");
	    return 0;
	}

	SHELL_LOG("Unknown argument!\r\n");

	return -1;
}

/* ================================================================== */
/* "log" komutu: modul seviyeleri                                      */
/* ================================================================== */

static const char *log_level_name(log_lvl_t lvl)
{
	switch (lvl)
	{
		case LOG_LVL_OFF:     return "OFF";
		case LOG_LVL_NORMAL:  return "NORMAL (hata/uyari)";
		case LOG_LVL_VERBOSE: return "VERBOSE (tum iz)";
		default:              return "?";
	}
}

static int log_parse_level(const char *text)
{
	if (0 == strcmp(text, "off"))
	{
		return (int)LOG_LVL_OFF;
	}

	if (0 == strcmp(text, "on"))
	{
		return (int)LOG_LVL_NORMAL;
	}

	if (0 == strcmp(text, "verbose"))
	{
		return (int)LOG_LVL_VERBOSE;
	}

	return -1;
}

static int log_parse_module(const char *text)
{
	for (int module = 0; module < (int)LOG_MOD_COUNT; module++)
	{
		if (0 == strcmp(text, module_names[module]))
		{
			return module;
		}
	}

	return -1;
}

static int console_log_shell_handler(int argc, char *argv[])
{
	/* log -> durum listesi */
	if (argc < 2)
	{
		for (int module = 0; module < (int)LOG_MOD_COUNT; module++)
		{
			SHELL_LOG("%-7s: %s%s\r\n",
			          module_names[module],
			          log_level_name(console_logger_get_level((log_mod_t)module)),
			          (module == (int)LOG_MOD_HTTP) ? "  [gsm'yi takip eder]" : "");
		}

		SHELL_LOG("Usage: log <gsm|rf|http|iec104|all> <off|on|verbose>\r\n");
		return 0;
	}

	int level = log_parse_level(argv[argc - 1]);

	if (level < 0)
	{
		SHELL_LOG("Bilinmeyen seviye '%s'. Usage: off | on | verbose\r\n",
		          argv[argc - 1]);
		return -1;
	}

	/* log all <seviye> */
	if (0 == strcmp(argv[1], "all"))
	{
        if (!set_all_levels((log_lvl_t)level)) {
            SHELL_LOG("Log seviyeleri kaydedilemedi; gecerli seviyeler korunuyor\r\n");
            return -1;
		}

		SHELL_LOG("Tum moduller: %s\r\n", log_level_name((log_lvl_t)level));
		return 0;
	}

	/* log <modul> <seviye> */
	int module = log_parse_module(argv[1]);

	if (module < 0)
	{
		SHELL_LOG("Bilinmeyen modul '%s'. Usage: gsm | rf | http | iec104 | all\r\n",
		          argv[1]);
		return -1;
	}

	if (module == (int)LOG_MOD_HTTP)
	{
		SHELL_LOG("http, gsm seviyesini takip eder - gsm ayarlaniyor\r\n");
	}

    if (!console_logger_set_level((log_mod_t)module, (log_lvl_t)level)) {
        SHELL_LOG("Log seviyesi kaydedilemedi; gecerli seviye korunuyor\r\n");
        return -1;
    }

	SHELL_LOG("%s: %s\r\n", module_names[module],
	          log_level_name((log_lvl_t)level));
	return 0;
}

void console_logger_init(void)
{
    const console_log_config_t *log_config = &settings_get_system()->log;

    console_logger_is_enabled_flag = (log_config->is_console_enabled != 0U);
    load_levels(log_config);

	shell_register_command(&(shell_cmd_t){.cmd = "cslog",
		.desc = "Console logger control\r\n"
		        "\tcslog <on|1|off|0>  - enable/disable console log output",
		.func = console_logger_shell_cmd_handler});

	shell_register_command(&(shell_cmd_t){.cmd = "log",
		.desc = "Log seviyeleri (modul: gsm|rf|http|iec104)\r\n"
		        "\tlog                          - gecerli seviyeleri goster\r\n"
		        "\tlog <modul> <off|on|verbose> - tek modulun seviyesini ayarla\r\n"
		        "\tlog all <off|on|verbose>     - tum modullerin seviyesini ayarla",
		.level = SHELL_LVL_USER,
		.func = console_log_shell_handler});
}

/*** end of file ***/
