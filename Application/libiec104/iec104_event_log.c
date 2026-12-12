/*
 * iec104_event_log.c
 *
 *  Created on: Mar 16, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Persistent IEC104 fault and trip-failure alarm records.
 *
 * Depolama spi_flash_log'a birakilmistir (append-only halka, iki asamali
 * yazim, torn-slot tespiti, ertelenmis erase). Bu modul yalnizca iki sey
 * ekler: kaydin CRC'sini hesaplamak ve "hangi kayitlar SCADA'ya gonderildi"
 * durumunu tutmak.
 *
 * Gonderim durumu bitmap degil, iki seq siniridir. Replay yeniden eskiye
 * gider ve hat acikken gelen yeni kayit aninda gonderilir; bu yuzden
 * gonderilmemis kayitlar her zaman tek parca bir seq araligi olusturur:
 *
 *   add(S)              -> aralik bossa low = S; her durumda high = S
 *   mark_sent(high)     -> high bir geri cekilir (aralik bosalabilir)
 *
 * Aralik NVRAM'de tutulur (iec104_evtlog_state_t). Her kayit eklenirken
 * (yazimdan once) ve SCADA onayiyla tuketilirken senkronlanir; nvram_sync()
 * 8 KB'lik bolgeyi yeniden yazar.
 */

#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_event_log.h"

#include <string.h>
#include <stdlib.h>

#include "nvram.h"
#include "breaker.h"
#include "crc32.h"
#include "cp56time2a.h"
#include "shell.h"
#include "utils.h"
#include "w25qxx.h"
#include "spi.h"
#include "spi_flash_organization.h"
#include "spi_flash_log.h"

/* Kapasite sabitleri (spi_flash_log sabitlerinden turetilmis hali; yalnizca
 * bu modulun ici icin - bkz. basliktaki NOT). */
#define IEC104_EVTLOG_ENTRY_SIZE   (LOG_ENTRY_OVERHEAD + sizeof(iec104_event_record_t))
#define IEC104_EVTLOG_PER_SECTOR   (LOG_SECTOR_SIZE / IEC104_EVTLOG_ENTRY_SIZE)
#define IEC104_EVTLOG_MAX_ENTRIES  ((IEC104_EVTLOG_SECTOR_COUNT - 1U) * IEC104_EVTLOG_PER_SECTOR)

/* ---------------------------------------------------------- derleme kontrolleri */
_Static_assert(sizeof(iec104_event_record_t) == 25U,
               "IEC event layout changed; recheck log capacity");
_Static_assert(IEC104_EVTLOG_SECTOR_COUNT >= LOG_MIN_SECTOR_COUNT,
               "evtlog icin en az LOG_MIN_SECTOR_COUNT sektor gerekir");
_Static_assert(IEC104_EVTLOG_SECTOR_SIZE == LOG_SECTOR_SIZE,
               "evtlog sektor boyutu spi_flash_log ile uyusmuyor");

/* Seq 16-bit ve 0xFFFF "hic yazilmamis slot" icin ayrilmis. */
#define EVTLOG_SEQ_INVALID   0xFFFFU

/* ---------------------------------------------------------- modul durumu */
static log_ctx_t s_log;
static bool      s_initialized;

/* NVRAM'deki replay durumuna kisayol. */
#define s_state (nvram_get_iec104_evtlog_state())

/* log_read_last() imleci: replay tek gecisde ilerlesin diye cagrilar arasinda
 * korunur. Araya bir log_write() girerse imlec gecersizlesir (modul dokumani),
 * bu yuzden yazim sayaci ile karsilastirilir. */
static log_page_ctx_t s_cursor;
static uint32_t       s_cursor_gen;
static uint32_t       s_write_gen;

/* ---------------------------------------------------------- w25qxx adaptoru */

/* w25qxx_read_buff void doner; SPI zaman asiminda tampon 0xFF ile dolar. 0xFF
 * "bos slot" ile ayni gorundugu icin okuma hatasi SPI durumundan anlasilir
 * ve hata olarak dondurulur (runtime_stats.c ile ayni yontem). */
static int evtlog_flash_read(uint32_t addr, void *buf, size_t len)
{
    w25qxx_read_buff(addr, buf, (uint32_t)len);
    return (SPI_TRANSFER_OK == spi_get_transfer_status()) ? 0 : -1;
}

/* Erase YAPMAYAN sayfa programlama olmali; w25qxx_write_buff kullanilamaz
 * (o oku-sil-yaz yapar ve log kutuphanesinin torn-slot garantisini bozar). */
static int evtlog_flash_program(uint32_t addr, const void *buf, size_t len)
{
    return w25qxx_page_write(addr, buf, (uint32_t)len);
}

static int evtlog_flash_erase_sector(uint32_t sector_addr)
{
    return w25qxx_erase_sector(sector_addr);
}

/* ---------------------------------------------------------- seq yardimcilari */

/* Moduler karsilastirma: a, b'den yeni ise > 0 (halka kapasitesi < 32768). */
static int16_t seq_diff(uint16_t a, uint16_t b)
{
    return (int16_t)((uint16_t)(a - b));
}

static uint16_t seq_prev(uint16_t seq)
{
    return (uint16_t)((0U == seq) ? (LOG_SEQ_MODULUS - 2U) : (seq - 1U));
}

/* ---------------------------------------------------------- kayit CRC'si */

static uint32_t record_calc_crc(const iec104_event_record_t *r)
{
    crc32_t c = crc32_init();
    c = crc32_update(c, r, sizeof(iec104_event_record_t) - sizeof(r->crc));
    return crc32_finalize(c);
}

/* ---------------------------------------------------------- unsent araligi */

static void unsent_clear(void)
{
    s_state->has_unsent = 0U;
    s_state->unsent_low = 0U;
    s_state->unsent_high = 0U;
}

static void unsent_extend(uint16_t seq)
{
    if (0U == s_state->has_unsent)
    {
        s_state->unsent_low = seq;
        s_state->has_unsent = 1U;
    }
    s_state->unsent_high = seq;
}

/* ---------------------------------------------------------- public API */

typedef struct
{
    const iec104_event_record_t *record;
    uint16_t seq;
    bool matched;
} write_readback_t;

static void verify_write(const void *payload, uint32_t length,
                          uint32_t seq, void *context)
{
    write_readback_t *readback = context;
    readback->matched = (sizeof(*readback->record) == length) &&
        (readback->seq == seq) &&
        (0 == memcmp(payload, readback->record, length));
}

bool iec104_event_log_init(void)
{
    iec104_event_log_shell_init();

    const log_config_t cfg = {
        .base_addr    = IEC104_EVTLOG_ADDR,
        .sector_count = IEC104_EVTLOG_SECTOR_COUNT,
        .payload_size = sizeof(iec104_event_record_t),
        .ops = {
            .read         = evtlog_flash_read,
            .program      = evtlog_flash_program,
            .erase_sector = evtlog_flash_erase_sector,
        },
    };

    const log_status_t rc = log_init(&s_log, &cfg);

    if (LOG_OK != rc)
    {
        CSLOG_ERR("evtlog: log_init basarisiz (%d)\r\n", (int)rc);
        return false;
    }

    s_initialized = true;
    s_write_gen   = 0U;
    s_cursor_gen  = 0U;
    (void)memset(&s_cursor, 0, sizeof(s_cursor));

    CSLOG("evtlog: hazir (kapasite=%u, unsent=%u)\r\n",
          (unsigned)IEC104_EVTLOG_MAX_ENTRIES,
          (unsigned)iec104_event_log_get_unsent_count());

    return true;
}

static bool add_record(iec104_event_record_t *record, uint16_t *seq_out)
{
    if (!s_initialized)
    {
        return false;
    }
    record->crc = record_calc_crc(record);
    if (LOG_OK != log_write(&s_log, record))
    {
        return false;
    }
    s_write_gen++;
    const uint16_t seq = seq_prev((uint16_t)log_get_next_seq(&s_log));
    log_page_ctx_t page = {0};
    write_readback_t readback = {.record = record, .seq = seq};
    if ((LOG_OK != log_read_last(&s_log, 1U, verify_write, &readback, &page)) ||
        !readback.matched)
    {
        return false;
    }
    unsent_extend(seq);
    if (NULL != seq_out)
    {
        *seq_out = seq;
    }
    return true;
}

static bool add_durable_record(iec104_event_record_t *record, uint16_t *seq_out)
{
    if (!s_initialized)
    {
        return false;
    }
    /* Butun kalici kayit turleri bu sirayi kullanir: once replay araligi
     * NVRAM'de ayrilir, sonra kayit Flash'a yazilir. Ters sirada, yazim ile
     * senkronizasyon arasinda enerji kesilirse kayit Flash'ta kalir ama
     * replay araligina girmezdi. Guc kesintisinde eksik kalan (ayrilmis ama
     * yazilmamis) kayit tarama sirasinda atlanir. */
    const iec104_evtlog_state_t previous = *s_state;
    unsent_extend((uint16_t)log_get_next_seq(&s_log));
    if (iec104_event_log_sync() != 0)
    {
        *s_state = previous;
        return false;
    }
    if (!add_record(record, seq_out))
    {
        *s_state = previous;
        return false;
    }
    return true;
}

bool iec104_event_log_add(const fault_log_t *entry, uint16_t *seq_out)
{
    if (NULL == entry)
    {
        return false;
    }
    iec104_event_record_t record = {.kind = IEC104_EVENT_FAULT};
    record.payload.fault = *entry;
    return add_durable_record(&record, seq_out);
}

bool iec104_event_log_add_alarm(const iec104_alarm_record_t *entry,
                               uint16_t *seq_out)
{
    if ((NULL == entry) || (MAX_POWER_LINE_COUNT <= entry->feeder) ||
        (PHASE_MAX <= entry->phase) || (1U < entry->active))
    {
        return false;
    }
    iec104_event_record_t record = {.kind = IEC104_EVENT_TRIP_FAILURE};
    record.payload.alarm = *entry;
    return add_durable_record(&record, seq_out);
}

uint16_t iec104_event_log_get_unsent_count(void)
{
    if (!s_initialized || (0U == s_state->has_unsent))
    {
        return 0U;
    }

    uint16_t count = (uint16_t)((uint16_t)(s_state->unsent_high - s_state->unsent_low) + 1U);

    /* Bozuk NVRAM araligi 65535 uretebilir; replay dongusunun bosuna
     * donmesini engellemek icin fiziksel kapasiteyle sinirla. */
    if (count > IEC104_EVTLOG_MAX_ENTRIES)
    {
        count = (uint16_t)IEC104_EVTLOG_MAX_ENTRIES;
    }

    return count;
}

bool iec104_event_log_add_alarm_ack(const iec104_alarm_ack_record_t *entry, uint16_t *seq_out)
{
    if ((entry == NULL) || (entry->feeder >= MAX_POWER_LINE_COUNT) || (entry->phase >= PHASE_MAX) ||
        (entry->source != IEC104_ALARM_ACK_SOURCE_WEB) || (entry->user != IEC104_ALARM_ACK_USER_ADMIN))
    {
        return false;
    }
    iec104_event_record_t record = {.kind = IEC104_EVENT_TRIP_FAILURE_ACK, .payload.alarm_ack = *entry};
    return add_durable_record(&record, seq_out);
}

bool iec104_event_log_add_din(const iec104_din_record_t *entry, uint16_t *seq_out)
{
    if ((entry == NULL) || (entry->channel >= IEC104_DIN_COUNT) || (entry->active > 1U))
    {
        return false;
    }
    iec104_event_record_t record = {.kind = IEC104_EVENT_DIN_CHANGE, .payload.din = *entry};
    return add_durable_record(&record, seq_out);
}

/* log_read_last() ziyaretcisi: bir kaydi disari tasir. */
typedef struct
{
    iec104_event_record_t *out;
    uint16_t     seq;
    bool         valid;
} evtlog_visit_t;

static void visit_one(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    evtlog_visit_t *v = (evtlog_visit_t *)user_ctx;

    if (payload_size != sizeof(iec104_event_record_t))
    {
        return;
    }

    (void)memcpy(v->out, payload, sizeof(iec104_event_record_t));
    v->seq = (uint16_t)seq;
    v->valid = (IEC104_EVENT_DIN_CHANGE >= v->out->kind) &&
               (v->out->crc == record_calc_crc(v->out));
}

bool iec104_event_log_read_newest_unsent(iec104_event_record_t *out, uint16_t *seq_out)
{
    if (!s_initialized || (NULL == out) || (0U == s_state->has_unsent))
    {
        return false;
    }

    /* Araya yazim girdiyse imlec gecersiz: bastan tara. */
    if (s_cursor_gen != s_write_gen)
    {
        (void)memset(&s_cursor, 0, sizeof(s_cursor));
        s_cursor_gen = s_write_gen;
    }

    /* Tarama tavani: NVRAM'deki aralik bozuksa (has_unsent=1 ama sinirlar
     * sacmaysa) log_read_last'in sonunda has_more=false demesine guvenmek
     * yerine fiziksel kapasite kadar taranip aralik temizlenir. */
    uint16_t scanned = 0U;

    while (scanned < (uint16_t)IEC104_EVTLOG_MAX_ENTRIES)
    {
        scanned++;

        evtlog_visit_t v = { .out = out, .seq = EVTLOG_SEQ_INVALID, .valid = false };
        const log_page_ctx_t record_cursor = s_cursor;

        if (LOG_OK != log_read_last(&s_log, 1U, visit_one, &v, &s_cursor))
        {
            /* Okuma hatasi kaydin durumunu degistirmez: imlec geri alinir,
             * aralik korunur; sonraki cagri ayni kaydi yeniden okur. */
            s_cursor = record_cursor;
            return false;
        }

        if (!v.valid)
        {
            /* Parca bos gelebilir; daha eski kayit yoksa aralik tukendi. */
            if (!s_cursor.has_more)
            {
                unsent_clear();
                return false;
            }
            continue;
        }

        if (seq_diff(v.seq, s_state->unsent_high) > 0)
        {
            continue;   /* araligin ustunde: zaten gonderilmis */
        }

        if (seq_diff(v.seq, s_state->unsent_low) < 0)
        {
            /* Aralik halkadan dusmus: kalan gonderilmemis kayit yok. */
            unsent_clear();
            return false;
        }

        if (NULL != seq_out)
        {
            *seq_out = v.seq;
        }
        /* Reads do not acknowledge delivery. Retry this record until the
         * caller marks it sent. Unreadable newer slots were already skipped.
         */
        s_cursor = record_cursor;
        s_state->unsent_high = v.seq;
        return true;
    }

    /* Tavan asildi: aralik guvenilmez. */
    unsent_clear();
    return false;
}

void iec104_event_log_mark_sent(uint16_t seq)
{
    if (!s_initialized || (0U == s_state->has_unsent))
    {
        return;
    }

    /* Yalnizca araligin ust ucu isaretlenebilir; replay hep oradan gonderir. */
    if (0 != seq_diff(seq, s_state->unsent_high))
    {
        return;
    }

    if (0 == seq_diff(s_state->unsent_high, s_state->unsent_low))
    {
        unsent_clear();
    }
    else
    {
        s_state->unsent_high = seq_prev(s_state->unsent_high);
    }
}

int iec104_event_log_sync(void)
{
    if (!s_initialized)
    {
        return -1;
    }

    return nvram_sync(false);
}

void iec104_event_log_clear(void)
{
    if (!s_initialized)
    {
        return;
    }

    for (uint32_t sector = 0U; sector < IEC104_EVTLOG_SECTOR_COUNT; sector++)
    {
        (void)evtlog_flash_erase_sector(IEC104_EVTLOG_ADDR + (sector * LOG_SECTOR_SIZE));
    }

    unsent_clear();
    (void)nvram_sync(false);

    s_initialized = false;
    (void)iec104_event_log_init();

    CSLOG("evtlog: temizlendi\r\n");
}

/* ---------------------------------------------------------- shell */

typedef struct
{
    uint16_t first_seq;
    uint16_t last_seq;
    uint32_t printed_count;
} evtlog_dump_range_t;

static bool evtlog_parse_value(const char *text, uint16_t maximum,
                              uint16_t *value_out)
{
    if ((NULL == text) || (NULL == value_out) ||
        (5U < strlen(text)) || (0 == is_numeric(text)))
    {
        return false;
    }

    const int32_t value = xstrtoi(text);

    if ((0 > value) || ((int32_t)maximum < value))
    {
        return false;
    }

    *value_out = (uint16_t)value;
    return true;
}

static void visit_dump(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    /* The dump caller supplies the range and output count. */
    evtlog_dump_range_t *range = (evtlog_dump_range_t *)user_ctx;

    if ((payload_size != sizeof(iec104_event_record_t)) ||
        (seq < range->first_seq) || (seq > range->last_seq))
    {
        return;
    }

    range->printed_count++;

    iec104_event_record_t event;
    (void)memcpy(&event, payload, sizeof(event));
    if (IEC104_EVENT_DIN_CHANGE == event.kind)
    {
        SHELL_LOG("  seq=%u DIN%u active=%u %02u-%02u-%04u %02u:%02u:%02u IV=%u\r\n",
                  (unsigned)seq, (unsigned)(event.payload.din.channel + 1U),
                  (unsigned)event.payload.din.active, (unsigned)event.payload.din.time.day,
                  (unsigned)event.payload.din.time.month, (unsigned)(event.payload.din.time.year + 2000U),
                  (unsigned)event.payload.din.time.hour, (unsigned)event.payload.din.time.minute,
                  (unsigned)cp56time2a_get_second(&event.payload.din.time), (unsigned)event.payload.din.time.iv_bit);
        return;
    }
    if (IEC104_EVENT_TRIP_FAILURE_ACK == event.kind)
    {
        const iec104_alarm_ack_record_t *ack = &event.payload.alarm_ack;
        (void)ack;
        SHELL_LOG("  seq=%u alarm-ack F%u Ph%u source=web user=admin event=%u boot=%u uptime=%lu\r\n",
                  (unsigned)seq, (unsigned)(ack->feeder + 1U), (unsigned)(ack->phase + 1U),
                  (unsigned)ack->event, (unsigned)ack->boot, (unsigned long)ack->uptime);
        return;
    }
    if (IEC104_EVENT_TRIP_FAILURE == event.kind)
    {
        SHELL_LOG("  seq=%u alarm F%u Ph%u active=%u\r\n",
                  (unsigned)seq,
                  (unsigned)(event.payload.alarm.feeder + 1U),
                  (unsigned)(event.payload.alarm.phase + 1U),
                  (unsigned)event.payload.alarm.active);
        return;
    }
    const fault_log_t e = event.payload.fault;
    (void)e;

    SHELL_LOG("  seq=%5u sent=%u  F%u Ph%u %s  I=%.1fA  T=%ums  P=%s Load=%s  %02u-%02u-%04u %02u:%02u:%02u\r\n",
              (unsigned)seq,
              ((0U == s_state->has_unsent) ||
               (0 < seq_diff((uint16_t)seq, s_state->unsent_high)) ||
               (0 > seq_diff((uint16_t)seq, s_state->unsent_low))) ? 1U : 0U,
              (unsigned)(e.info.feeder + 1U),
              (unsigned)(e.info.phase + 1U),
              e.info.type ? "P" : "T",
              (double)fault_log_current_amps(&e),
              (unsigned)e.fault_duration_ms,
              e.info.power_status ? "1" : "0",
              e.info.nominal_current_status ? "1" : "0",
              (unsigned)e.tm.day,
              (unsigned)e.tm.month,
              (unsigned)(e.tm.year + 2000U),
              (unsigned)e.tm.hour,
              (unsigned)e.tm.minute,
              (unsigned)cp56time2a_get_second(&e.tm));
}
static void evtlog_dump(uint16_t first_seq, uint16_t last_seq)
{
    if (!s_initialized)
    {
        SHELL_LOG("evtlog: hazir degil (init edilmemis)\r\n");
        return;
    }

    evtlog_dump_range_t range = {first_seq, last_seq, 0U};
    SHELL_LOG("\r\n=== iec104_event_log ==============================================\r\n");
    SHELL_LOG("  kayit boyutu : %u bayt (entry %u)\r\n",
              (unsigned)sizeof(iec104_event_record_t), (unsigned)IEC104_EVTLOG_ENTRY_SIZE);
    SHELL_LOG("  kapasite     : %u  (%u sektor x %u)\r\n",
              (unsigned)IEC104_EVTLOG_MAX_ENTRIES,
              (unsigned)IEC104_EVTLOG_SECTOR_COUNT,
              (unsigned)IEC104_EVTLOG_PER_SECTOR);
    SHELL_LOG("  next_seq     : %lu\r\n", (unsigned long)log_get_next_seq(&s_log));
    SHELL_LOG("  unsent       : %u", (unsigned)iec104_event_log_get_unsent_count());

    if (0U != s_state->has_unsent)
    {
        SHELL_LOG("  [%u..%u]", (unsigned)s_state->unsent_low, (unsigned)s_state->unsent_high);
    }
    SHELL_LOG("\r\n  (yeniden eskiye)\r\n");
    SHELL_LOG("-------------------------------------------------------------------\r\n");

    SHELL_LOG("  seq araligi  : %u..%u (dahil)\r\n",
              (unsigned)first_seq, (unsigned)last_seq);

    log_page_ctx_t page = {0};

    do
    {
        if (LOG_OK != log_read_last(&s_log, 16U, visit_dump, &range, &page))
        {
            SHELL_LOG("evtlog: okuma basarisiz\r\n");
            return;
        }
    }
    while (page.has_more && (page.page_count > 0U));

    SHELL_LOG("  gosterilen   : %lu\r\n",
              (unsigned long)range.printed_count);
    SHELL_LOG("===================================================================\r\n");
}

void iec104_event_log_dump(void)
{
    evtlog_dump(0U, EVTLOG_SEQ_INVALID - 1U);
}

void iec104_event_log_test(uint16_t count)
{
    if (!s_initialized || (0U == count))
    {
        return;
    }

    /* Test kayitlari once kullanimda olan fiderlere yazilir (IKM tarafinda
     * tanimli IOA'lara densin); hicbiri yoksa tum fidere yayilir - replay
     * in_use olmayan fidere de gonderir, varsayilan IOA'lar uzerinden. */
    uint8_t feeders[MAX_POWER_LINE_COUNT];
    uint8_t feeder_count = 0U;

    for (uint8_t f = 0U; f < MAX_POWER_LINE_COUNT; f++)
    {
        const power_line_t *line = breaker_get_power_line_by_idx(f);

        if ((NULL != line) && (0U != line->iec104.in_use))
        {
            feeders[feeder_count] = f;
            feeder_count++;
        }
    }

    if (0U == feeder_count)
    {
        for (uint8_t f = 0U; f < MAX_POWER_LINE_COUNT; f++)
        {
            feeders[feeder_count] = f;
            feeder_count++;
        }

        SHELL_LOG("evtlog test: hicbir fider kullanimda degil - kayitlar "
                  "varsayilan IOA'lar uzerinden gidecek\r\n");
    }

    for (uint16_t i = 0U; i < count; i++)
    {
        const uint32_t idx = log_get_next_seq(&s_log);

        fault_log_t e;
        (void)memset(&e, 0, sizeof(e));

        e.tm                          = cp56time2a_now();
        fault_log_set_current_amps(&e, 100.0f + (float)(idx % 900U) / 10.0f);
        e.fault_duration_ms           = (uint16_t)(100U + (idx % 50U) * 20U);
        e.info.feeder                 = feeders[idx % feeder_count] & 0x07U;
        e.info.phase                  = (idx % 3U) & 0x03U;
        e.info.type                   = (uint8_t)(idx % 2U);
        e.info.nominal_current_status = (uint8_t)(((idx % 3U) == 0U) ? 1U : 0U);
        e.info.power_status           = (uint8_t)(idx % 2U);

        /* Toplu test kaydi uretim yolundaki kayit basina NVRAM ayirmasini
         * kullanmaz: N kayit N kez NVRAM silip yazardi. Kayitlar yazilir,
         * aralik dongu sonunda bir kez kalicilastirilir. Arada enerji
         * kesilirse yalniz test kayitlari replay araligina girmez. */
        iec104_event_record_t record = {.kind = IEC104_EVENT_FAULT};
        record.payload.fault = e;

        if (!add_record(&record, NULL))
        {
            SHELL_LOG("evtlog test: add basarisiz (i=%u)\r\n", (unsigned)i);
            break;
        }
    }

    (void)iec104_event_log_sync();

    SHELL_LOG("evtlog test: %u kayit eklendi (%u fider kullaniliyor) - unsent=%u\r\n",
              (unsigned)count, (unsigned)feeder_count,
              (unsigned)iec104_event_log_get_unsent_count());
}

/* log_read_last ziyaretcisi: gecerli kayitlari sayar (status icin). */
static void visit_count(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    (void)payload;
    (void)seq;

    if (payload_size == sizeof(iec104_event_record_t))
    {
        (*(uint32_t *)user_ctx)++;
    }
}

/* Ozet durum: kayit dokmeden saglik gorunumu (elog 'info' duzeni). */
static void evtlog_status(void)
{
    if (!s_initialized)
    {
        SHELL_LOG("evtlog: hazir degil (init edilmemis)\r\n");
        return;
    }

    uint32_t stored = 0U;
    log_page_ctx_t page = {0};

    do
    {
        (void)log_read_last(&s_log, 64U, visit_count, &stored, &page);
    }
    while (page.has_more && (page.page_count > 0U));

    SHELL_LOG("\r\n=== iec104evtlog status ==================================\r\n");
    SHELL_LOG("  durum        : hazir\r\n");
    SHELL_LOG("  kayit boyutu : %u bayt (entry %u)\r\n",
              (unsigned)sizeof(iec104_event_record_t), (unsigned)IEC104_EVTLOG_ENTRY_SIZE);
    SHELL_LOG("  kapasite     : %u  (%u sektor x %u)\r\n",
              (unsigned)IEC104_EVTLOG_MAX_ENTRIES,
              (unsigned)IEC104_EVTLOG_SECTOR_COUNT,
              (unsigned)IEC104_EVTLOG_PER_SECTOR);
    SHELL_LOG("  next_seq     : %lu\r\n", (unsigned long)log_get_next_seq(&s_log));
    SHELL_LOG("  kayitli      : %lu\r\n", (unsigned long)stored);
    SHELL_LOG("  unsent       : %u",
              (unsigned)iec104_event_log_get_unsent_count());

    if (0U != s_state->has_unsent)
    {
        SHELL_LOG("  [%u..%u]",
                  (unsigned)s_state->unsent_low, (unsigned)s_state->unsent_high);
    }

    SHELL_LOG("\r\nKullanim: iec104evtlog [status|dump [ilk_seq son_seq]|test <N>|clear]\r\n");
}

/** Discard the newest records while keeping the same backward cursor. */
static void evtlog_skip(const void *payload, uint32_t length, uint32_t sequence, void *context)
{
    (void)payload;
    (void)length;
    (void)sequence;
    (void)context;
}

/** @brief Print a bounded page, starting skip records behind the newest entry. */
static void evtlog_read_page(uint16_t count, uint16_t skip)
{
    if (!s_initialized)
    {
        SHELL_LOG("evtlog: hazir degil (init edilmemis)\r\n");
        return;
    }
    log_page_ctx_t page = {0};
    evtlog_dump_range_t range = {0U, EVTLOG_SEQ_INVALID - 1U, 0U};
    if ((skip != 0U) &&
        ((log_read_last(&s_log, skip, evtlog_skip, NULL, &page) != LOG_OK) || (page.page_count < skip)))
    {
        SHELL_LOG("evtlog: sayfa yok veya okuma basarisiz\r\n");
        return;
    }
    SHELL_LOG("offset=%u count=%u (newest first)\r\n", (unsigned)skip, (unsigned)count);
    if (log_read_last(&s_log, count, visit_dump, &range, &page) != LOG_OK)
    {
        SHELL_LOG("evtlog: okuma basarisiz\r\n");
        return;
    }
    SHELL_LOG("shown=%lu next_offset=%lu more=%u\r\n", (unsigned long)range.printed_count,
              (unsigned long)((uint32_t)skip + range.printed_count), (unsigned)page.has_more);
}

static int shell_iec104evtlog(int argc, char *argv[])
{
    if ((argc <= 1) || (0 == strcmp(argv[1], "status")))
    {
        evtlog_status();
    }
    else if (0 == strcmp(argv[1], "read"))
    {
        uint16_t count = 20U;
        uint16_t skip = 0U;
        if ((argc > 4) || ((argc >= 3) && !evtlog_parse_value(argv[2], UINT16_MAX, &count)) ||
            ((argc == 4) && !evtlog_parse_value(argv[3], UINT16_MAX, &skip)) || (count == 0U))
        {
            SHELL_LOG("Kullanim: iec104evtlog read [adet [atla]]; adet=1..65535\r\n");
            return 0;
        }
        evtlog_read_page(count, skip);
    }
    else if (0 == strcmp(argv[1], "dump"))
    {
        uint16_t first_seq = 0U;
        uint16_t last_seq = EVTLOG_SEQ_INVALID - 1U;

        if ((2 != argc) &&
            ((4 != argc) ||
             !evtlog_parse_value(argv[2], 65534U, &first_seq) ||
             !evtlog_parse_value(argv[3], 65534U, &last_seq) ||
             (first_seq > last_seq)))
        {
            SHELL_LOG("Kullanim: iec104evtlog dump [ilk_seq son_seq]\r\n");
            SHELL_LOG("0 <= ilk_seq <= son_seq <= 65534; sinirlar dahil\r\n");
            return 0;
        }

        evtlog_dump(first_seq, last_seq);
    }
    else if (0 == strcmp(argv[1], "test"))
    {
        if (shell_get_session_level() < SHELL_LVL_SUPER_USER)
        {
            SHELL_LOG("Permission denied.\r\n");
            return 0;
        }
        uint16_t count = 10U;
        if ((2 != argc) &&
            ((3 != argc) ||
             !evtlog_parse_value(argv[2], UINT16_MAX, &count)))
        {
            SHELL_LOG("Kullanim: iec104evtlog test [0..65535]\r\n");
            return 0;
        }
        iec104_event_log_test(count);
    }
    else if (0 == strcmp(argv[1], "clear"))
    {
        if (shell_get_session_level() < SHELL_LVL_SUPER_USER)
        {
            SHELL_LOG("Permission denied.\r\n");
            return 0;
        }
        iec104_event_log_clear();
    }
    else
    {
        SHELL_LOG("Bilinmeyen alt komut: %s\r\n", argv[1]);
        SHELL_LOG("Kullanim: iec104evtlog [status|dump [ilk_seq son_seq]|test <N>|clear]\r\n");
    }

    return 0;
}

void iec104_event_log_shell_init(void)
{
    shell_register_command(&(shell_cmd_t){
        .cmd  = "iec104evtlog",
        .desc = "IEC104 olay gunlugu\r\n"
                "\tiec104evtlog                - durum ozeti (status)\r\n"
                "\tiec104evtlog read [N [skip]] - yeni kayittan baslayarak sayfa oku\r\n"
                "\tiec104evtlog dump [ilk son] - kayit araligi dokumu\r\n"
                "\tiec104evtlog test <N>       - N adet test kaydi ekle\r\n"
                "\tiec104evtlog clear          - tum kayitlari sil",
        .func = shell_iec104evtlog
    });
}

/*** end of file ***/
