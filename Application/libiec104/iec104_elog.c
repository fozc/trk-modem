/**
 * @file  iec104_elog.c
 * @brief IEC-104 diagnostic event log (connection-level events only).
 *
 * Structural mirror of elog.c (envelope, append-only ring via
 * libs/spi_flash_log, shell dump/clear/info) with its own flash area,
 * event codes and decode table. Kept deliberately small: the event set
 * is connect/disconnect only.
 *
 * Reference layout: spi_flash_organization.h IEC104_LOG_* macros.
 *
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_elog.h"

#include <string.h>
#include "spi_flash_log.h"
#include "spi_flash_organization.h"
#include "w25qxx.h"
#include "rtc.h"
#include "datetime.h"
#include "bsp.h"
#include "shell.h"
#include "xprintf.h"
#include "utils.h"
#include "console_logger.h"

/* ======================================================================
 *  Ring storage context + flash ops
 * ====================================================================== */

static log_ctx_t iec104_elog_ctx;
static bool has_connection_record;
static bool has_disconnection_record;
static uint32_t last_connection_tick;
static uint32_t last_disconnection_tick;
static iec104_elog_disc_reason_t last_disconnection_reason;

#define IEC104_ELOG_FLAP_MIN_INTERVAL_MS 5000U

/* Same driver limitation as elog.c: w25qxx_read_buff is void-typed, so a
 * failed SPI read cannot be told apart here. TODO(w25qxx): int-returning
 * read variant once the SPI/HAL layer can detect transfer errors. */
static int iec104_elog_flash_read(uint32_t addr, void *buf, size_t len)
{
    w25qxx_read_buff(addr, buf, (uint32_t)len);
    return 0;
}

static int iec104_elog_flash_program(uint32_t addr, const void *buf, size_t len)
{
    return w25qxx_page_write(addr, buf, (uint32_t)len);
}

static int iec104_elog_flash_erase_sector(uint32_t sector_addr)
{
    return w25qxx_erase_sector(sector_addr);
}

static void iec104_elog_config_build(log_config_t *cfg)
{
    cfg->base_addr = IEC104_LOGAREA_ADDRESS;
    cfg->sector_count = IEC104_LOG_SECTOR_COUNT;
    cfg->payload_size = (uint32_t)sizeof(iec104_elog_entry_t);
    cfg->ops.read = iec104_elog_flash_read;
    cfg->ops.program = iec104_elog_flash_program;
    cfg->ops.erase_sector = iec104_elog_flash_erase_sector;
}

/* ======================================================================
 *  Internal helpers
 * ====================================================================== */

static uint32_t iec104_elog_timestamp_now(void)
{
    rtc_t dt = rtc_now();
    datetime_t dt2 = {
        .date.day = dt.day,
        .date.month = dt.month,
        .date.year = 2000U + (uint16_t)dt.year,
        .time.hour = dt.hour,
        .time.minute = dt.minute,
        .time.second = dt.second
    };
    return dt_conv_to_unix(&dt2);
}

static bool iec104_elog_write_entry(const iec104_elog_entry_t *entry)
{
    if (!log_is_initialized(&iec104_elog_ctx))
    {
        return false;
    }

    log_status_t st = log_write(&iec104_elog_ctx, entry);
    if (st != LOG_OK)
    {
        CSLOG_ERR("[IEC104ELOG] write failed (%d)\r\n", (int)st);
    }
    return st == LOG_OK;
}

static bool iec104_elog_add(iec104_elog_code_t code, iec104_elog_level_t level,
                            const void *data, size_t data_len)
{
    iec104_elog_entry_t entry = {0};
    uint16_t            entry_id = 0U;

    /* Seq alinamazsa kayit yanlis kimlikle yazilmaz. */
    if (!iec104_elog_get_next_seq(&entry_id))
    {
        return false;
    }
    entry.timestamp = iec104_elog_timestamp_now();
    entry.entry_id = entry_id;
    entry.level = (uint8_t)level;
    entry.code = (uint8_t)code;
    if ((data != NULL) && (data_len > 0U))
    {
        size_t len = (data_len < sizeof(entry.info)) ? data_len : sizeof(entry.info);
        memcpy(entry.info, data, len);
    }

    return iec104_elog_write_entry(&entry);
}

/* ======================================================================
 *  Semantic API
 * ====================================================================== */

/* Her yon icin basarili son kayit esas alinir. Farkli kopma nedeni
 * beklemeden yazilir; bastirilan tekrarlar pencereyi uzatmaz. */
void iec104_elog_connected(uint32_t peer_ip)
{
    /* info: up=1(1) reason=1 client connected(1) peer_ip(4 BE) */
    const uint32_t now = bsp_get_tick();
    if (has_connection_record &&
        ((now - last_connection_tick) < IEC104_ELOG_FLAP_MIN_INTERVAL_MS))
    {
        return;
    }

    uint8_t info[16] = {0};

    info[0] = 1U;
    info[1] = 1U;
    info[2] = (uint8_t)(peer_ip >> 24);
    info[3] = (uint8_t)(peer_ip >> 16);
    info[4] = (uint8_t)(peer_ip >> 8);
    info[5] = (uint8_t)peer_ip;
    if (iec104_elog_add(IEC104_ELOG_CONN, IEC104_ELOG_LEVEL_INFO, info, sizeof(info)))
    {
        has_connection_record = true;
        last_connection_tick = now;
    }
}

void iec104_elog_disconnected(iec104_elog_disc_reason_t reason)
{
    /* info: up=0(1) disc reason(1) reserved(2) */
    const uint32_t now = bsp_get_tick();
    if (has_disconnection_record && (reason == last_disconnection_reason) &&
        ((now - last_disconnection_tick) < IEC104_ELOG_FLAP_MIN_INTERVAL_MS))
    {
        return;
    }

    uint8_t info[16] = {0};

    info[0] = 0U;
    info[1] = (uint8_t)reason;
    if (iec104_elog_add(IEC104_ELOG_DISC, IEC104_ELOG_LEVEL_WARN, info, sizeof(info)))
    {
        has_disconnection_record = true;
        last_disconnection_tick = now;
        last_disconnection_reason = reason;
    }
}

/* ======================================================================
 *  Read / clear / counters
 * ====================================================================== */

typedef struct
{
    iec104_elog_entry_t *out;
    uint32_t capacity;
    uint32_t copied;
} iec104_elog_collect_ctx_t;

static void iec104_elog_discard_visitor(const void *payload, uint32_t payload_size,
                                        uint32_t seq, void *user_ctx)
{
    (void)payload;
    (void)payload_size;
    (void)seq;
    (void)user_ctx;
}

static void iec104_elog_collect_visitor(const void *payload, uint32_t payload_size,
                                        uint32_t seq, void *user_ctx)
{
    (void)payload_size;
    (void)seq;
    iec104_elog_collect_ctx_t *cc = (iec104_elog_collect_ctx_t *)user_ctx;
    if ((cc != NULL) && (cc->copied < cc->capacity))
    {
        memcpy(&cc->out[cc->copied], payload, sizeof(iec104_elog_entry_t));
        cc->copied++;
    }
}

int iec104_elog_read_recent(uint32_t skip_newest, uint32_t count,
                            iec104_elog_entry_t *entries, uint32_t *out_count)
{
    if (!log_is_initialized(&iec104_elog_ctx) || NULL == entries || NULL == out_count)
    {
        return 1;
    }

    log_page_ctx_t page = {0};

    /* Step 1: skip the newest skip_newest entries (single pass, no copy). */
    if (skip_newest > 0U)
    {
        if (log_read_last(&iec104_elog_ctx, skip_newest, iec104_elog_discard_visitor,
                          NULL, &page) != LOG_OK)
        {
            return 1;
        }
        if (page.page_count < skip_newest)
        {
            /* Fewer entries than requested to skip: window is empty. */
            *out_count = 0U;
            return 0;
        }
    }

    /* Step 2: collect the next count entries, newest -> oldest. */
    iec104_elog_collect_ctx_t cc = {0};
    cc.out = entries;
    cc.capacity = count;

    if (count > 0U)
    {
        if (log_read_last(&iec104_elog_ctx, count, iec104_elog_collect_visitor,
                          &cc, &page) != LOG_OK)
        {
            return 1;
        }
    }

    *out_count = cc.copied;
    return 0;
}

bool iec104_elog_clear(void)
{
    if (!log_is_initialized(&iec104_elog_ctx))
    {
        return false;
    }

    log_config_t cfg;

    iec104_elog_config_build(&cfg);

    uint32_t erase_failures = 0U;

    for (uint32_t s = 0U; s < iec104_elog_ctx.sector_count; s++)
    {
        if (iec104_elog_flash_erase_sector(
                iec104_elog_ctx.base_addr + (s * LOG_SECTOR_SIZE)) != 0)
        {
            erase_failures++;
            CSLOG_ERR("[IEC104ELOG] sector %u erase failed\r\n",
                      (unsigned int)s);
        }
    }

    /* Re-scan regardless: log_init recovers the true head from whatever
     * the flash holds after the (possibly partial) erase pass. */
    log_status_t st = log_init(&iec104_elog_ctx, &cfg);

    if ((erase_failures > 0U) || (st != LOG_OK))
    {
        SHELL_LOG("IEC104 log clear FAILED: %u sector(s) not erased, "
                  "re-scan %s\r\n",
                  (unsigned int)erase_failures,
                  (st == LOG_OK) ? "recovered the ring" : "failed");
        return false;
    }

    SHELL_LOG("IEC104 log cleared. All entries removed.\r\n");
    return true;
}

bool iec104_elog_get_next_seq(uint16_t *seq)
{
    if (seq == NULL)
    {
        return false;
    }
    const log_status_t st = log_get_next_seq(&iec104_elog_ctx, seq);

    if ((st != LOG_OK) && (st != LOG_ERR_NOT_INITIALIZED))
    {
        CSLOG_ERR("[IEC104ELOG] next seq failed (%d)\r\n", (int)st);
    }
    return st == LOG_OK;
}

static void iec104_elog_count_visitor(const void *payload, uint32_t payload_size,
                                      uint32_t seq, void *user_ctx)
{
    uint32_t *count = (uint32_t *)user_ctx;

    (void)payload;
    (void)payload_size;
    (void)seq;

    (*count)++;
}

uint32_t iec104_elog_get_stored_count(void)
{
    uint32_t count = 0U;

    if (!log_is_initialized(&iec104_elog_ctx))
    {
        return 0U;
    }
    if (log_read_all(&iec104_elog_ctx, iec104_elog_count_visitor, &count) != LOG_OK)
    {
        return 0U;
    }
    return count;
}

uint16_t iec104_elog_get_capacity(void)
{
    if (!log_is_initialized(&iec104_elog_ctx))
    {
        return 0U;
    }
    /* Erase is deferred to the moment a new record needs the space, so a
     * full ring holds every sector's worth of records. */
    return (uint16_t)(iec104_elog_ctx.entries_per_sector
                      * iec104_elog_ctx.sector_count);
}

/* ======================================================================
 *  Decode for display
 * ====================================================================== */

static uint32_t iec104_elog_rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

const char *iec104_elog_info_to_text(const iec104_elog_entry_t *entry)
{
    static char text[64];

    if (NULL == entry)
    {
        return "-";
    }

    const uint8_t *info = entry->info;

    switch ((iec104_elog_code_t)entry->code)
    {
        case IEC104_ELOG_CONN:
        {
            uint32_t ip = iec104_elog_rd_be32(&info[2]);
            xsnprintf(text, sizeof(text), "connected %u.%u.%u.%u",
                      (unsigned)((ip >> 24) & 0xFFU),
                      (unsigned)((ip >> 16) & 0xFFU),
                      (unsigned)((ip >> 8) & 0xFFU),
                      (unsigned)(ip & 0xFFU));
            break;
        }
        case IEC104_ELOG_DISC:
            switch ((iec104_elog_disc_reason_t)info[1])
            {
                case IEC104_ELOG_DISC_CLOSED_BY_REMOTE:
                    xsnprintf(text, sizeof(text), "disconnected (closed by remote)");
                    break;
                case IEC104_ELOG_DISC_NO_CARRIER:
                    xsnprintf(text, sizeof(text), "disconnected (no carrier)");
                    break;
                case IEC104_ELOG_DISC_CONN_TIMEOUT:
                    xsnprintf(text, sizeof(text), "disconnected (connection timeout)");
                    break;
                case IEC104_ELOG_DISC_LOCAL_CLOSE:
                    xsnprintf(text, sizeof(text), "disconnected (local close)");
                    break;
                case IEC104_ELOG_DISC_SOCKET_CLOSED:
                    xsnprintf(text, sizeof(text), "disconnected (socket closed)");
                    break;
                case IEC104_ELOG_DISC_ACK_TIMEOUT:
                    xsnprintf(text, sizeof(text), "disconnected (local: I-frame ACK T1 timeout)");
                    break;
                case IEC104_ELOG_DISC_TESTFR_TIMEOUT:
                    xsnprintf(text, sizeof(text), "disconnected (local: TESTFR_CON T1 timeout)");
                    break;
                case IEC104_ELOG_DISC_REPLY_TIMEOUT:
                    xsnprintf(text, sizeof(text), "disconnected (local: command reply TX timeout)");
                    break;
                case IEC104_ELOG_DISC_INIT_TIMEOUT:
                    xsnprintf(text, sizeof(text), "disconnected (local: initialization TX timeout)");
                    break;
                case IEC104_ELOG_DISC_INVALID_ACK:
                    xsnprintf(text, sizeof(text), "disconnected (local: invalid N(R))");
                    break;
                case IEC104_ELOG_DISC_SEQUENCE_ERROR:
                    xsnprintf(text, sizeof(text), "disconnected (local: unexpected N(S))");
                    break;
                case IEC104_ELOG_DISC_INVALID_FRAME:
                    xsnprintf(text, sizeof(text), "disconnected (local: invalid frame)");
                    break;
                case IEC104_ELOG_DISC_RX_OVERFLOW:
                    xsnprintf(text, sizeof(text), "disconnected (local: RX overflow)");
                    break;
                case IEC104_ELOG_DISC_NOT_STARTED:
                    xsnprintf(text, sizeof(text), "disconnected (local: I/S frame while stopped)");
                    break;
                case IEC104_ELOG_DISC_REPLY_OVERLOAD:
                    xsnprintf(text, sizeof(text), "disconnected (local: command reply overload)");
                    break;
                case IEC104_ELOG_DISC_UNKNOWN:
                default:
                    xsnprintf(text, sizeof(text), "disconnected (unknown)");
                    break;
            }
            break;
        default:
            xsnprintf(text, sizeof(text), "?");
            break;
    }
    return text;
}

const char *iec104_elog_ts_to_text(uint32_t unix_ts)
{
    static char buf[20];
    datetime_t dt;

    dt_conv_from_epoch((time32_t)unix_ts, &dt);
    xsnprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u",
              (unsigned)dt.date.year, (unsigned)dt.date.month,
              (unsigned)dt.date.day, (unsigned)dt.time.hour,
              (unsigned)dt.time.minute, (unsigned)dt.time.second);
    return buf;
}

/* ======================================================================
 *  Shell command: iec104elog dump [N|raw] | clear | info
 * ====================================================================== */

static void iec104_elog_print_entry(uint32_t seq, const iec104_elog_entry_t *e)
{
    const char *lvl = (e->level == (uint8_t)IEC104_ELOG_LEVEL_WARN) ? "WARN" : "INFO";

    SHELL_LOG("#%-6lu %s TS:%s %s\r\n",
              (unsigned long)seq, lvl,
              iec104_elog_ts_to_text(e->timestamp),
              iec104_elog_info_to_text(e));
}


/* Raw hex view, no index. */
static void iec104_elog_raw_visitor(const void *payload, uint32_t payload_size,
                                    uint32_t seq, void *user_ctx)
{
    const iec104_elog_entry_t *e = (const iec104_elog_entry_t *)payload;

    (void)payload_size;
    (void)seq;
    (void)user_ctx;

    SHELL_LOG("LVL:%u CODE:%u INFO:%02X%02X%02X%02X%02X%02X\r\n",
              (unsigned)e->level, (unsigned)e->code,
              e->info[0], e->info[1], e->info[2],
              e->info[3], e->info[4], e->info[5]);
}

/* Decoded view with a 1-based display index counted from the newest. */
typedef struct
{
    uint32_t idx;
} iec104_elog_index_t;

static void iec104_elog_indexed_visitor(const void *payload, uint32_t payload_size,
                                        uint32_t seq, void *user_ctx)
{
    iec104_elog_index_t *ic = (iec104_elog_index_t *)user_ctx;

    (void)payload_size;
    (void)seq;

    ic->idx++;
    iec104_elog_print_entry(ic->idx, (const iec104_elog_entry_t *)payload);
}

static void iec104_elog_shell_dump(int argc, char **argv)
{
    bool raw = false;
    uint32_t count = 0U;

    for (int i = 2; i < argc; i++)
    {
        if (strcmp(argv[i], "raw") == 0)
        {
            raw = true;
        }
        else
        {
            int parsed = xstrtoi(argv[i]);
            if (parsed > 0)
            {
                count = (uint32_t)parsed;
            }
        }
    }

    SHELL_LOG("\r\n");
    SHELL_LOG("========================================\r\n");
    SHELL_LOG("        IEC104 ELOG DUMP\r\n");
    SHELL_LOG("========================================\r\n\r\n");

    if (count == 0U)
    {
        count = UINT32_MAX;
    }
    /* Newest count entries (newest -> oldest) with ONE backward
     * cursor: every page call continues where the previous stopped,
     * so the ring is read once instead of re-scanned per chunk. */
    log_page_ctx_t page;
    iec104_elog_index_t index;

    memset(&page, 0, sizeof(page));
    memset(&index, 0, sizeof(index));

    uint32_t visited_total = 0U;

    while (visited_total < count)
    {
        uint32_t want = count - visited_total;

        if (want > 8U)
        {
            want = 8U;
        }

        log_visit_fn visitor = raw ? iec104_elog_raw_visitor
                                   : iec104_elog_indexed_visitor;
        void *visitor_ctx = raw ? NULL : &index;

        if ((log_read_last(&iec104_elog_ctx, want, visitor,
                           visitor_ctx, &page) != LOG_OK)
            || (page.page_count == 0U))
        {
            break;
        }

        visited_total += page.page_count;

        if (!page.has_more)
        {
            break;
        }
    }

    SHELL_LOG("\r\n");
}

/** @brief Read a bounded newest-first page without buffering the whole log. */
/* Shell arguman dizisi donusturulmeden kullanilir. */
/* cppcheck-suppress constParameter */
static void iec104_elog_shell_read(int argc, char *const argv[])
{
    uint32_t values[2] = {20U, 0U};
    if (argc > 4)
    {
        SHELL_LOG("Usage: iec104log read [count [skip]]\r\n");
        return;
    }
    for (size_t index = 2U; index < (size_t)argc; index++)
    {
        const char *text = argv[index];
        if ((*text == '\0') || (strlen(text) > 5U) || !is_numeric(text))
        {
            SHELL_LOG("Usage: iec104log read [count [skip]]\r\n");
            return;
        }
        const int32_t parsed = xstrtoi(text);
        if ((parsed < 0) || (parsed > UINT16_MAX))
        {
            SHELL_LOG("Invalid count/skip (0..65535)\r\n");
            return;
        }
        values[index - 2U] = (uint32_t)parsed;
    }
    if (values[0] == 0U)
    {
        SHELL_LOG("Count must be positive\r\n");
        return;
    }
    log_page_ctx_t page = {0};
    iec104_elog_index_t index = {.idx = values[1]};
    if ((values[1] != 0U) &&
        ((log_read_last(&iec104_elog_ctx, values[1], iec104_elog_discard_visitor, NULL, &page) != LOG_OK) ||
         (page.page_count < values[1])))
    {
        SHELL_LOG("No page or flash read failed\r\n");
        return;
    }
    SHELL_LOG("offset=%lu count=%lu (newest first)\r\n", (unsigned long)values[1], (unsigned long)values[0]);
    if (log_read_last(&iec104_elog_ctx, values[0], iec104_elog_indexed_visitor, &index, &page) != LOG_OK)
    {
        SHELL_LOG("Flash read failed\r\n");
        return;
    }
    SHELL_LOG("shown=%lu next_offset=%lu more=%u\r\n", (unsigned long)page.page_count,
              (unsigned long)index.idx, (unsigned)page.has_more);
}

static int iec104_elog_shell_handler(int argc, char *argv[])
{
    if (argc > 1 && strcmp(argv[1], "clear") == 0)
    {
        if (shell_get_session_level() < SHELL_LVL_SUPER_USER)
        {
            SHELL_LOG("Permission denied.\r\n");
            return 0;
        }
        iec104_elog_clear();
    }
    else if (argc > 1 && strcmp(argv[1], "info") == 0)
    {
        SHELL_LOG("\r\n");
        SHELL_LOG("========================================\r\n");
        SHELL_LOG("        IEC104 ELOG STATUS\r\n");
        SHELL_LOG("========================================\r\n");
        SHELL_LOG("Status           : INITIALIZED (append-only ring)\r\n");
        uint16_t next_seq = 0U;

        if (iec104_elog_get_next_seq(&next_seq))
        {
            SHELL_LOG("Next Seq         : %u (wraps at 65535)\r\n", next_seq);
        }
        else
        {
            SHELL_LOG("Next Seq         : unknown (flash read failed)\r\n");
        }
        SHELL_LOG("Stored Entries   : %lu / %u\r\n",
                  iec104_elog_get_stored_count(), iec104_elog_get_capacity());
        SHELL_LOG("========================================\r\n\r\n");
    }
    else if (argc > 1 && strcmp(argv[1], "read") == 0)
    {
        iec104_elog_shell_read(argc, argv);
    }
    else if (argc > 1 && strcmp(argv[1], "dump") == 0)
    {
        iec104_elog_shell_dump(argc, argv);
    }
    else
    {
        SHELL_LOG("Usage: iec104elog <command>\r\n"
                  "  read [N [skip]] - newest-first page\r\n"
                  "  dump [N|raw] - dump newest N entries (all if absent)\r\n"
                  "  clear        - remove all entries\r\n"
                  "  info         - ring status\r\n");
        return -1;
    }

    return 0;
}

/* ======================================================================
 *  Init
 * ====================================================================== */

void iec104_elog_init(void)
{
    has_connection_record = false;
    has_disconnection_record = false;
    log_config_t cfg;

    iec104_elog_config_build(&cfg);

    log_status_t st = log_init(&iec104_elog_ctx, &cfg);
    if (st != LOG_OK)
    {
        CSLOG_ERR("[IEC104ELOG] init failed (%d)\r\n", (int)st);
        return;
    }

    uint16_t next_seq = 0U;

    (void)iec104_elog_get_next_seq(&next_seq);
    CSLOG("IEC104 elog system initialized.\r\n");
    CSLOG("Capacity: %u entries, next seq: %u\r\n",
          iec104_elog_get_capacity(), next_seq);
}

void iec104_elog_shell_init(void)
{
    shell_register_command(&(shell_cmd_t){
        .cmd = "iec104elog",
        .desc = "IEC104 diagnostic log\r\n"
                "\tiec104elog read [N [skip]] - newest-first page\r\n"
                "\tiec104elog dump [N|raw]  - dump entries\r\n"
                "\tiec104elog clear         - remove all entries\r\n"
                "\tiec104elog info          - ring status",
        .func = iec104_elog_shell_handler});
    (void)shell_register_command(&(shell_cmd_t){
        .cmd = "iec104log",
        .desc = "IEC104 tani gunlugu; iec104elog ile ayni komut\r\n"
                "\tiec104log read [N [skip]] - yeni kayittan baslayarak sayfa oku\r\n"
                "\tiec104log dump [N|raw]   - kayitlari veya ham hex dokumu goster\r\n"
                "\tiec104log clear          - tum kayitlari sil\r\n"
                "\tiec104log info           - halka durumunu goster",
        .func = iec104_elog_shell_handler
    });
}

/*** end of file ***/
