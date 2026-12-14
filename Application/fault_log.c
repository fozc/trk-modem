/*
 * fault_log.c
 *
 *  Created on: Feb 21, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Fider basina son 15 gecici ve son 15 kalici ariza gecmisi. Her fider bir
 * libnvram blogudur; A/B kopya, CRC ve surum kutuphaneye aittir. Butun
 * erisim isbirlikci (cooperative) Contiki baglamindandir.
 */

#include "fault_log.h"

#include "bsp.h"
#include "console_logger.h"
#include "cp56time2a.h"
#include "elog.h"
#include "flash_storage.h"
#include "libnvram/nvram.h"
#include "shell.h"
#include "spi_flash_organization.h"
#include "utils.h"

#include <stddef.h>
#include <string.h>

#define FAULT_LOG_COUNT          15U

/* Blok kimlikleri Flash'ta kayitla birlikte saklanir; ayarlar 1..4 kullanir. */
#define FAULT_LOG_ID_FIRST       16U
#define FAULT_LOG_VERSION        1U
#define FAULT_LOG_SLOT_SIZE      (NVRAM_BLOCK_SIZE / 2U)

/* fltlog test: her fider/faz icin eklenen gecici ve kalici kayit sayisi. */
#define TEST_RECORDS_PER_TYPE    5U

/* Yazma konumu ve kayit sayisi toplam sayactan hesaplanir; ayri indeks
 * saklanmaz. Liste i'nin en yeni kaydi (total - 1) % FAULT_LOG_COUNT'tadir. */
typedef struct
{
    fault_log_t    temporary[PHASE_MAX][FAULT_LOG_COUNT];
    fault_log_t    permanent[PHASE_MAX][FAULT_LOG_COUNT];
    uint32_t       total_temporary[PHASE_MAX];
    uint32_t       total_permanent[PHASE_MAX];
} fault_history_t;

_Static_assert(sizeof(fault_history_t) == 1464U, "fault_history_t duzeni");
_Static_assert(offsetof(fault_history_t, permanent) == 720U, "permanent offset");
_Static_assert(offsetof(fault_history_t, total_temporary) == 1440U, "total_temporary offset");
_Static_assert(offsetof(fault_history_t, total_permanent) == 1452U, "total_permanent offset");
_Static_assert(sizeof(fault_history_t) <= (FAULT_LOG_SLOT_SIZE - NVRAM_MAX_OVERHEAD), "Gecmis slota sigmali");
_Static_assert(MAX_POWER_LINE_COUNT == NVRAM_INDEX_FAULT_LOG_COUNT, "Fider basina bir NVRAM blogu");

static fault_history_t          histories[MAX_POWER_LINE_COUNT];
static nvram_t                  blocks[MAX_POWER_LINE_COUNT];
static const fault_history_t    empty_history;

/* Tek ortak aday: kayit, RAM ancak Flash dogrulandiktan sonra degisir. */
static fault_history_t          candidate;

static fault_log_t *list_entries(fault_history_t *history, uint8_t phase, bool is_permanent)
{
    return is_permanent ? history->permanent[phase] : history->temporary[phase];
}

static uint32_t *list_total(fault_history_t *history, uint8_t phase, bool is_permanent)
{
    return is_permanent ? &history->total_permanent[phase] : &history->total_temporary[phase];
}

static uint8_t list_count(uint32_t total)
{
    return (uint8_t)((total < FAULT_LOG_COUNT) ? total : FAULT_LOG_COUNT);
}

static void append_record(fault_history_t *history, const fault_log_t *record)
{
    const bool is_permanent = (record->info.type != 0U);
    uint32_t  *total        = list_total(history, record->info.phase, is_permanent);

    list_entries(history, record->info.phase, is_permanent)[*total % FAULT_LOG_COUNT] = *record;
    (*total)++;
}

static bool save_feeder(uint8_t feeder)
{
    const nvram_health_t previous_health = nvram_get_health(&blocks[feeder]);
    const nvram_result_t result          = nvram_save(&blocks[feeder], &candidate);

    elog_log_nvram_block(blocks[feeder].id, result, previous_health, nvram_get_health(&blocks[feeder]));

    if (result != NVRAM_OK) {
        CSLOG_WARN("Feeder %u: ariza gecmisi kaydedilemedi (sonuc %d)\r\n", (unsigned)feeder + 1U, (int)result);
    }

    return result == NVRAM_OK;
}

bool fault_log_add(const fault_log_t *record)
{
    if ((record == NULL) || (record->info.feeder >= MAX_POWER_LINE_COUNT) || (record->info.phase >= PHASE_MAX)) {
        return false;
    }

    const uint8_t feeder = record->info.feeder;

    candidate = histories[feeder];
    append_record(&candidate, record);

    return save_feeder(feeder);
}

uint8_t fault_log_get_temp_count(uint8_t feeder_id, uint8_t phase_id)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX)) {
        return 0U;
    }

    return list_count(histories[feeder_id].total_temporary[phase_id]);
}

uint8_t fault_log_get_perm_count(uint8_t feeder_id, uint8_t phase_id)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX)) {
        return 0U;
    }

    return list_count(histories[feeder_id].total_permanent[phase_id]);
}

bool fault_log_read_nth(uint8_t feeder_id, uint8_t phase_id, fault_log_type_t type, uint8_t n, fault_log_t *log)
{
    if ((feeder_id >= MAX_POWER_LINE_COUNT) || (phase_id >= PHASE_MAX) || (log == NULL) ||
        ((type != FAULT_LOG_TYPE_TEMPORARY) && (type != FAULT_LOG_TYPE_PERMANENT)))
    {
        return false;
    }

    const bool       is_permanent = (type == FAULT_LOG_TYPE_PERMANENT);
    fault_history_t *history      = &histories[feeder_id];
    const uint32_t   total        = *list_total(history, phase_id, is_permanent);

    if (n >= list_count(total)) {
        return false;
    }

    const fault_log_t *entry = &list_entries(history, phase_id, is_permanent)[(total - 1U - n) % FAULT_LOG_COUNT];

    /* Blok CRC'si listeye yanlis yerlestirilmis kaydi yakalamaz (F24). */
    if ((entry->info.feeder != feeder_id) || (entry->info.phase != phase_id) ||
        ((entry->info.type != 0U) != is_permanent))
    {
        CSLOG_WARN("Feeder %u Phase %u: listeyle uyusmayan kayit atlandi\r\n",
                   (unsigned)feeder_id + 1U, (unsigned)phase_id + 1U);
        return false;
    }

    *log = *entry;

    return true;
}

static void print_log(uint32_t entry_num, const fault_log_t *log)
{
    SHELL_CLOG(XCOLOR_CYAN, "  [%2u] %02u-%02u-%04lu %02u:%02u:%02u  I=%.1fA  T=%ums  Load=%s  Power=%s\r\n",
               (unsigned)entry_num,
               log->tm.day, log->tm.month, (uint32_t)(log->tm.year + 2000),
               log->tm.hour, log->tm.minute, cp56time2a_get_second(&log->tm),
               (double)fault_log_current_amps(log),
               log->fault_duration_ms,
               log->info.nominal_current_status ? "1" : "0",
               log->info.power_status ? "On" : "Off");
}

/* Kayitlar fault_log_read_nth() ile okunur: listeye ait olmayan kayit
 * shell dokumunde de gosterilmez (F24). */
static void dump_list(uint8_t feeder, uint8_t phase, fault_log_type_t type)
{
    const bool     is_permanent = (type == FAULT_LOG_TYPE_PERMANENT);
    const uint32_t total        = *list_total(&histories[feeder], phase, is_permanent);
    const uint8_t  count        = list_count(total);

    SHELL_LOG("  Phase %u - %s FAULTS (total: %lu, showing: %u, newest first):\r\n",
              (unsigned)phase + 1U, is_permanent ? "PERMANENT" : "TEMPORARY", total, (unsigned)count);

    if (count == 0U) {
        SHELL_LOG("  (none)\r\n");
    }

    for (uint8_t n = 0U; n < count; n++)
    {
        fault_log_t record;

        if (fault_log_read_nth(feeder, phase, type, n, &record)) {
            print_log((uint32_t)n + 1U, &record);
        } else {
            SHELL_LOG("  [%2u] (invalid record skipped)\r\n", (unsigned)n + 1U);
        }
    }
}

static void dump_feeder(uint8_t feeder)
{
    SHELL_LOG("\r\n=== Feeder %u ===\r\n", (unsigned)feeder + 1U);

    for (uint8_t phase = 0U; phase < PHASE_MAX; phase++)
    {
        dump_list(feeder, phase, FAULT_LOG_TYPE_TEMPORARY);
        dump_list(feeder, phase, FAULT_LOG_TYPE_PERMANENT);
    }

    SHELL_LOG("\r\n");
}

void fault_log_dump(void)
{
    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        bsp_kick_wdt();
        dump_feeder(feeder);
    }
}

void fault_log_clear(void)
{
    bool is_ok = true;

    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        bsp_kick_wdt();

        const nvram_health_t previous_health = nvram_get_health(&blocks[feeder]);
        const nvram_result_t result          = nvram_restore_defaults(&blocks[feeder]);

        elog_log_nvram_block(blocks[feeder].id, result, previous_health, nvram_get_health(&blocks[feeder]));

        if (result != NVRAM_OK) {
            is_ok = false;
        }
    }

    SHELL_LOG(is_ok ? "Fault log cleared.\r\n" : "Fault log clear PARTIALLY FAILED (flash write error).\r\n");
}

/* Okununca kendini tanitan deger: akim = fider*100 + faz*10 + sira (A),
 * sure = fider*1000 + faz*100 + sira*10 (ms); hepsi 1 tabanli. */
static fault_log_t make_test_record(uint8_t feeder, uint8_t phase, uint32_t index, bool is_permanent)
{
    fault_log_t record =
    {
        .tm                = cp56time2a_now(),
        .fault_duration_ms = ((uint32_t)feeder + 1U) * 1000U + ((uint32_t)phase + 1U) * 100U + (index + 1U) * 10U,
        .info              =
        {
            .feeder                 = (uint8_t)(feeder & 0x07U),
            .phase                  = (uint8_t)(phase & 0x03U),
            .nominal_current_status = is_permanent ? 1U : 0U,
            .power_status           = is_permanent ? 1U : 0U,
            .type                   = is_permanent ? 1U : 0U,
        },
    };

    fault_log_set_current_amps(&record, ((float)feeder + 1.0f) * 100.0f + ((float)phase + 1.0f) * 10.0f +
                                        ((float)index + 1.0f));

    return record;
}

/* Fider basina tek kayit: 30 kaydi tek tek yazmak 60 sektor silerdi. */
static void add_test_records(void)
{
    bool is_ok = true;

    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        bsp_kick_wdt();
        candidate = histories[feeder];

        for (uint8_t phase = 0U; phase < PHASE_MAX; phase++)
        {
            for (uint32_t i = 0U; i < TEST_RECORDS_PER_TYPE; i++)
            {
                const fault_log_t temporary = make_test_record(feeder, phase, i, false);
                const fault_log_t permanent = make_test_record(feeder, phase, i, true);

                append_record(&candidate, &temporary);
                append_record(&candidate, &permanent);
            }
        }

        if (!save_feeder(feeder)) {
            is_ok = false;
        }
    }

    SHELL_LOG(is_ok ? "Test logs added: %u feeders x %u phases x 5 temp + 5 perm.\r\n"
                    : "Test logs PARTIALLY FAILED: %u feeders x %u phases.\r\n",
              (unsigned)MAX_POWER_LINE_COUNT, (unsigned)PHASE_MAX);
}

static int shell_fltlog_dump(int argc, char *argv[])
{
    const bool is_test  = (argc > 1) && (strcmp(argv[1], "test") == 0);
    const bool is_clear = (argc > 1) && (strcmp(argv[1], "clear") == 0);

    /* test ve clear kalici ariza gecmisini degistirir; yalniz admin. */
    if ((is_test || is_clear) && (shell_get_session_level() < SHELL_LVL_SUPER_USER)) {
        SHELL_LOG("Permission denied.\r\n");
        return -1;
    }

    if (is_test) {
        add_test_records();
    } else if (is_clear) {
        fault_log_clear();
    } else if ((argc > 2) && (strcmp(argv[1], "dump") == 0)) {
        const int feeder = xstrtoi(argv[2]);

        if ((feeder < 1) || (feeder > (int)MAX_POWER_LINE_COUNT)) {
            SHELL_LOG("Usage: fltlog dump [feeder 1..%u]\r\n", (unsigned)MAX_POWER_LINE_COUNT);
            return -1;
        }

        dump_feeder((uint8_t)(feeder - 1));
    } else if ((argc > 1) && (strcmp(argv[1], "dump") == 0)) {
        fault_log_dump();
    } else {
        SHELL_LOG("Usage: fltlog <command>\r\n"
                  "  dump [1..%u] - dump all feeders or feeder n\r\n"
                  "  test         - add random test logs\r\n"
                  "  clear        - clear all logs\r\n",
                  (unsigned)MAX_POWER_LINE_COUNT);
        return -1;
    }

    return 0;
}

static void log_load_result(uint8_t feeder, nvram_result_t result)
{
    switch (result)
    {
        case NVRAM_OK:
            CSLOG("Feeder %u: fault log loaded OK.\r\n", (unsigned)feeder + 1U);
        break;

        case NVRAM_DEFAULTS_LOADED:
            CSLOG("Feeder %u: fault log empty.\r\n", (unsigned)feeder + 1U);
        break;

        case NVRAM_ERR_CORRUPT:
            CSLOG_WARN("Feeder %u: gecerli gecmis yok - bos gecmisle baslandi\r\n", (unsigned)feeder + 1U);
        break;

        default:
            CSLOG_ERR("Feeder %u: gecmis yuklenemedi (sonuc %d) - kayit kilitli\r\n",
                      (unsigned)feeder + 1U, (int)result);
        break;
    }
}

void fault_log_init(void)
{
    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        blocks[feeder] = (nvram_t)
        {
            .id         = (uint16_t)(FAULT_LOG_ID_FIRST + feeder),
            .version    = FAULT_LOG_VERSION,
            .data       = &histories[feeder],
            .defaults   = &empty_history,
            .size       = sizeof(fault_history_t),
            .flash_addr = NVRAM_BLOCK_ADDR(NVRAM_INDEX_FAULT_LOG_FIRST + feeder),
            .slot_size  = FAULT_LOG_SLOT_SIZE,
            .port       = flash_storage_get_nvram_port(),
        };
        const nvram_result_t result = nvram_load(&blocks[feeder]);

        elog_log_nvram_block(blocks[feeder].id, result, NVRAM_HEALTH_UNKNOWN, nvram_get_health(&blocks[feeder]));
        log_load_result(feeder, result);
    }

    shell_register_command(&(shell_cmd_t){
        .cmd  = "fltlog",
        .desc = "Fault log management\r\n"
                "\tfltlog dump [n]  - dump all feeders or a single feeder\r\n"
                "\tfltlog test      - add random test logs\r\n"
                "\tfltlog clear     - clear all logs",
        .func = shell_fltlog_dump});
}

/*** end of file ***/
