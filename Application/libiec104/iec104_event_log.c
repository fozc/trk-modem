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
 * Aralik ayri bir spi_flash_log gunlugunde tutulur (iec104_evtlog_state_t,
 * IEC104_REPLAY_LOG). Her kayit eklenirken (yazimdan once) ve SCADA onayiyla
 * tuketilirken dogrulanarak yazilir; bir yazim tek kayit ekler.
 */

#define CSLOG_MODULE LOG_MOD_IEC104
#include "iec104_event_log.h"

#include <string.h>
#include <stdlib.h>

#include "iec104_config.h"
#include "crc32.h"
#include "cp56time2a.h"
#include "shell.h"
#include "utils.h"
#include "flash_storage.h"
#include "spi_flash_organization.h"
#include "spi_flash_log.h"

/* Kapasite sabitleri (spi_flash_log sabitlerinden turetilmis hali; yalnizca
 * bu modulun ici icin - bkz. basliktaki NOT). */
#define IEC104_EVTLOG_ENTRY_SIZE   (LOG_ENTRY_OVERHEAD + sizeof(iec104_event_record_t))
#define IEC104_EVTLOG_PER_SECTOR   (LOG_SECTOR_SIZE / IEC104_EVTLOG_ENTRY_SIZE)
/* Uc ayri kavram:
 * - SLOT_COUNT: halkada ayni anda bulunabilecek en fazla kayit (butun slotlar).
 *   Gonderilmemis aralik yazilmis kayitlar icin bundan genis olamaz; daha
 *   eski seq'lerin uzerine yazilmistir. Replay taramasi da bu kadar iner.
 * - MAX_ENTRIES: garanti edilen en az saklama. Yeni sektore gecerken en eski
 *   sektor silinir; ondan sonra kalan kayit sayisidir. Yalniz bilgi icindir.
 * - Ayrilmis seq: add_durable_record() araligi yazimdan once bir seq genisletir.
 *   Yazim basarisiz olursa bu seq Flash'ta yoktur ama aralikta kalabilir. */
#define IEC104_EVTLOG_MAX_ENTRIES  ((IEC104_EVTLOG_SECTOR_COUNT - 1U) * IEC104_EVTLOG_PER_SECTOR)
#define IEC104_EVTLOG_SLOT_COUNT   (IEC104_EVTLOG_SECTOR_COUNT * IEC104_EVTLOG_PER_SECTOR)

/* ---------------------------------------------------------- derleme kontrolleri */
_Static_assert(sizeof(iec104_event_record_t) == 25U,
               "IEC event layout changed; recheck log capacity");
_Static_assert(IEC104_EVTLOG_SECTOR_COUNT >= LOG_MIN_SECTOR_COUNT,
               "evtlog icin en az LOG_MIN_SECTOR_COUNT sektor gerekir");
_Static_assert(IEC104_EVTLOG_SECTOR_SIZE == LOG_SECTOR_SIZE,
               "evtlog sektor boyutu spi_flash_log ile uyusmuyor");
_Static_assert((IEC104_EVTLOG_SLOT_COUNT + 1U) <= 32767U,
               "seq_diff gonderilmemis araligin 32767 seq'i asmamasini varsayar");

/* Seq 16-bit ve 0xFFFF "hic yazilmamis slot" icin ayrilmis. */
#define EVTLOG_SEQ_INVALID   0xFFFFU

/* ---------------------------------------------------------- modul durumu */
static log_ctx_t event_log;
static bool      is_initialized;

/* Replay araligi ve onun kalici gunlugu. */
static iec104_evtlog_state_t replay_state;
static log_ctx_t             replay_log;


/* log_read_last() imleci: replay tek gecisde ilerlesin diye cagrilar arasinda
 * korunur. Araya bir log_write() girerse imlec gecersizlesir (modul dokumani),
 * bu yuzden yazim sayaci ile karsilastirilir. */
static log_page_ctx_t read_cursor;
static uint32_t       cursor_gen;
static uint32_t       write_gen;

/* ---------------------------------------------------------- seq yardimcilari */

/* spi_flash_log seq'i 0..65534 araliginda sarar; 0xFFFF bos slot icin
 * ayrilmistir. Butun seq hesaplari bu uzayda yapilir. */
#define EVTLOG_SEQ_SPACE    (LOG_SEQ_MODULUS - 1U)

/* from'dan to'ya ileri dogru kac adim oldugu (0..65534). */
static uint16_t seq_distance(uint16_t from, uint16_t to)
{
    return (uint16_t)((((uint32_t)to + EVTLOG_SEQ_SPACE) - (uint32_t)from) % EVTLOG_SEQ_SPACE);
}

/* Moduler karsilastirma: a, b'den yeni ise > 0. Gonderilmemis aralik halka
 * kapasitesiyle sinirli oldugu icin (unsent_extend) fark 32767'yi asmaz. */
static int16_t seq_diff(uint16_t a, uint16_t b)
{
    const uint16_t forward = seq_distance(b, a);

    /* Guvenli: forward en fazla 65534; ikinci dalda sonuc -32767..-1. */
    return (forward <= (uint16_t)INT16_MAX) ? (int16_t)forward
                                            : (int16_t)((int32_t)forward - (int32_t)EVTLOG_SEQ_SPACE);
}

static uint16_t seq_prev(uint16_t seq)
{
    return (uint16_t)((0U == seq) ? (EVTLOG_SEQ_SPACE - 1U) : (seq - 1U));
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
    replay_state.has_unsent = 0U;
    replay_state.unsent_low = 0U;
    replay_state.unsent_high = 0U;
}

static void unsent_extend(uint16_t seq)
{
    if (0U == replay_state.has_unsent)
    {
        replay_state.unsent_low = seq;
        replay_state.has_unsent = 1U;
    }
    replay_state.unsent_high = seq;
}

/* Araligi en yeni seq'ten geriye en fazla max_count seq ile sinirlar; daha
 * eskileri araliktan duser. */
static void unsent_limit(uint16_t newest, uint16_t max_count)
{
    const uint16_t max_distance = (uint16_t)(max_count - 1U);

    if (seq_distance(replay_state.unsent_low, newest) > max_distance)
    {
        replay_state.unsent_low = (uint16_t)((((uint32_t)newest + EVTLOG_SEQ_SPACE) - max_distance) % EVTLOG_SEQ_SPACE);
    }
}

/* ---------------------------------------------------------- public API */

bool iec104_event_log_init(void)
{
    iec104_event_log_shell_init();

    const log_config_t cfg = {
        .base_addr    = IEC104_EVTLOG_ADDR,
        .sector_count = IEC104_EVTLOG_SECTOR_COUNT,
        .payload_size = sizeof(iec104_event_record_t),
        .ops          = *flash_storage_get_log_ops(),
    };

    const log_status_t rc = log_init(&event_log, &cfg);

    if (LOG_OK != rc)
    {
        CSLOG_ERR("evtlog: log_init basarisiz (%d)\r\n", (int)rc);
        return false;
    }

    const log_config_t replay_cfg = {
        .base_addr    = IEC104_REPLAY_LOG_ADDR,
        .sector_count = IEC104_REPLAY_LOG_SIZE / IEC104_EVTLOG_SECTOR_SIZE,
        .payload_size = sizeof(iec104_evtlog_state_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    bool is_replay_found = false;

    if (LOG_OK != log_init(&replay_log, &replay_cfg))
    {
        CSLOG_ERR("evtlog: replay gunlugu acilamadi\r\n");
        return false;
    }

    is_initialized = true;
    write_gen   = 0U;
    cursor_gen  = 0U;
    (void)memset(&read_cursor, 0, sizeof(read_cursor));
    unsent_clear();

    if (LOG_OK != log_read_newest(&replay_log, &replay_state, sizeof(replay_state), &is_replay_found))
    {
        /* Aralik bilinmiyor: halkadaki butun kayitlar gonderilmemis sayilir.
         * Yeniden gonderim, kayit kaybindan iyidir. */
        uint16_t next_seq = 0U;

        unsent_clear();
        if (LOG_OK == log_get_next_seq(&event_log, &next_seq))
        {
            const uint16_t last_seq = seq_prev(next_seq);

            replay_state.has_unsent  = 1U;
            replay_state.unsent_high = last_seq;
            replay_state.unsent_low  = (uint16_t)(((uint32_t)last_seq + 1U) % EVTLOG_SEQ_SPACE);
            unsent_limit(last_seq, (uint16_t)IEC104_EVTLOG_SLOT_COUNT);
        }
        CSLOG_ERR("evtlog: replay durumu okunamadi, halka yeniden gonderilecek\r\n");
    }
    else if (!is_replay_found)
    {
        unsent_clear();
    }
    else
    {
        /* Kayit okundu; asagidaki denetim gunlukle tutarliligini saglar. */
    }

    /* Kalici aralik Flash'taki gunlukten ayri saklanir ve onunla celisebilir:
     * temizleme Flash'i silip bos araligi kaydedemezse ya da yalniz bazi
     * sektorleri silebilirse. Aralik son yazilmis kayitla karsilastirilir.
     * "Sonraki seq" tek basina yetmez: 0 hem bos hem sarmis gunlukte gorulur.
     * - Okuma hatasi: aralik oldugu gibi kalir (bos gunluk sayilmaz).
     * - Gunluk bos: aralik var olmayan kayitlari gosterir, bosaltilir.
     * - Ust sinir son kaydin ilerisinde (yazimdan once ayrilip yazilamamis
     *   kayit dahil): son kayda cekilir. Alt sinir da ilerideyse bosaltilir. */
    if (0U != replay_state.has_unsent)
    {
        iec104_event_record_t newest;
        bool                  is_found = false;
        uint16_t              next_seq = 0U;

        if ((LOG_OK == log_read_newest(&event_log, &newest, sizeof(newest), &is_found)) &&
            (LOG_OK == log_get_next_seq(&event_log, &next_seq)))
        {
            const uint16_t low      = replay_state.unsent_low;
            const uint16_t high     = replay_state.unsent_high;
            const uint16_t last_seq = seq_prev(next_seq);

            if (!is_found)
            {
                unsent_clear();
            }
            else
            {
                /* Aralik en fazla SLOT_COUNT + 1 seq genisliginde yazilir; bu yuzden
                 * son kaydin daha gerisinde kalan ust sinir onun ilerisi demektir. */
                if (seq_distance(high, last_seq) > (uint16_t)IEC104_EVTLOG_SLOT_COUNT)
                {
                    replay_state.unsent_high = last_seq;
                }

                if (seq_diff(low, replay_state.unsent_high) > 0)
                {
                    unsent_clear();
                }
                else
                {
                    unsent_limit(replay_state.unsent_high, (uint16_t)IEC104_EVTLOG_SLOT_COUNT);
                }
            }

            if ((low != replay_state.unsent_low) || (high != replay_state.unsent_high) || (0U == replay_state.has_unsent))
            {
                CSLOG_ERR("evtlog: aralik %u..%u gunlukle uyumsuzdu (son seq %u), duzeltildi\r\n",
                          (unsigned)low, (unsigned)high, (unsigned)last_seq);
            }
        }
    }

    CSLOG("evtlog: hazir (kapasite=%u, unsent=%u)\r\n",
          (unsigned)IEC104_EVTLOG_MAX_ENTRIES,
          (unsigned)iec104_event_log_get_unsent_count());

    return true;
}

static bool add_durable_record(iec104_event_record_t *record, uint16_t *seq_out)
{
    if (!is_initialized)
    {
        return false;
    }
    /* Butun kalici kayit turleri bu sirayi kullanir: once kaydin seq'i alinir
     * ve replay araligi NVRAM'de ayrilir, sonra kayit Flash'a yazilir. Ters
     * sirada, yazim ile senkronizasyon arasinda enerji kesilirse kayit Flash'ta
     * kalir ama replay araligina girmezdi. Ayrilmis ama yazilmamis kayit
     * tarama sirasinda atlanir. seq yazmadan hemen once alindigi icin
     * log_write_verified() kaydi ayni seq ile yazar. */
    uint16_t seq = 0U;

    if (LOG_OK != log_get_next_seq(&event_log, &seq))
    {
        return false;
    }
    const iec104_evtlog_state_t previous = replay_state;
    unsent_extend(seq);
    /* Yazim basarisiz olursa halkadaki butun kayitlar durur: ayrilmis seq ile
     * birlikte SLOT_COUNT + 1 seq kalir. */
    unsent_limit(seq, (uint16_t)(IEC104_EVTLOG_SLOT_COUNT + 1U));
    if (iec104_event_log_sync() != 0)
    {
        replay_state = previous;
        return false;
    }
    record->crc = record_calc_crc(record);
    const log_status_t status = log_write_verified(&event_log, record);

    /* Hata donse de kayit Flash'a inmis olabilir: imlec gecersizlesir. */
    write_gen++;
    if (LOG_OK != status)
    {
        replay_state = previous;
        return false;
    }
    /* Yazim tamam: halkada en fazla SLOT_COUNT kayit olabilir. */
    unsent_limit(seq, (uint16_t)IEC104_EVTLOG_SLOT_COUNT);
    if (NULL != seq_out)
    {
        *seq_out = seq;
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
    if (!is_initialized || (0U == replay_state.has_unsent))
    {
        return 0U;
    }

    /* Aralik genisligi acilista ve her kayitta SLOT_COUNT ile sinirlanir.
     * Halka sardiktan sonra en eski sektorun silinmis seq'lerini de sayar. */
    return (uint16_t)(seq_distance(replay_state.unsent_low, replay_state.unsent_high) + 1U);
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
    if (!is_initialized || (NULL == out) || (0U == replay_state.has_unsent))
    {
        return false;
    }

    /* Araya yazim girdiyse imlec gecersiz: bastan tara. */
    if (cursor_gen != write_gen)
    {
        (void)memset(&read_cursor, 0, sizeof(read_cursor));
        cursor_gen = write_gen;
    }

    /* Tarama tavani: NVRAM'deki aralik bozuksa (has_unsent=1 ama sinirlar
     * sacmaysa) log_read_last'in sonunda has_more=false demesine guvenmek
     * yerine fiziksel kapasite kadar taranip aralik temizlenir. */
    uint16_t scanned = 0U;

    while (scanned < (uint16_t)IEC104_EVTLOG_SLOT_COUNT)
    {
        scanned++;

        evtlog_visit_t v = { .out = out, .seq = EVTLOG_SEQ_INVALID, .valid = false };
        const log_page_ctx_t record_cursor = read_cursor;

        if (LOG_OK != log_read_last(&event_log, 1U, visit_one, &v, &read_cursor))
        {
            /* Okuma hatasi kaydin durumunu degistirmez: imlec geri alinir,
             * aralik korunur; sonraki cagri ayni kaydi yeniden okur. */
            read_cursor = record_cursor;
            return false;
        }

        if (!v.valid)
        {
            /* Parca bos gelebilir; daha eski kayit yoksa aralik tukendi. */
            if (!read_cursor.has_more)
            {
                unsent_clear();
                return false;
            }
            continue;
        }

        if (seq_diff(v.seq, replay_state.unsent_high) > 0)
        {
            continue;   /* araligin ustunde: zaten gonderilmis */
        }

        if (seq_diff(v.seq, replay_state.unsent_low) < 0)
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
        read_cursor = record_cursor;
        replay_state.unsent_high = v.seq;
        return true;
    }

    /* Tavan asildi: aralik guvenilmez. */
    unsent_clear();
    return false;
}

void iec104_event_log_mark_sent(uint16_t seq)
{
    if (!is_initialized || (0U == replay_state.has_unsent))
    {
        return;
    }

    /* Yalnizca araligin ust ucu isaretlenebilir; replay hep oradan gonderir. */
    if (0 != seq_diff(seq, replay_state.unsent_high))
    {
        return;
    }

    if (0 == seq_diff(replay_state.unsent_high, replay_state.unsent_low))
    {
        unsent_clear();
    }
    else
    {
        replay_state.unsent_high = seq_prev(replay_state.unsent_high);
    }
}

int iec104_event_log_sync(void)
{
    if (!is_initialized)
    {
        return -1;
    }

    return (LOG_OK == log_write_verified(&replay_log, &replay_state)) ? 0 : -1;
}

bool iec104_event_log_clear(void)
{
    if (!is_initialized)
    {
        return false;
    }

    /* Silme en eski sektorden en yeniye ilerler ve ilk hatada durur. Yarida
     * kalirsa (hata veya enerji kesintisi) kalan kayitlar halkanin en yeni
     * bitisik sektorlerindedir; geriye tarama ilk bos sektorde durdugu icin
     * araya bosluk girmesi kalan kayitlari gorunmez yapardi. Onceki yazim
     * belirsiz kaldiysa konum once Flash'tan yeniden kurulur; kurulamazsa en
     * eski sektor bilinmez ve hicbir sey silinmez. */
    uint16_t next_seq       = 0U;
    uint32_t erased_count   = 0U;
    const bool is_head_known = (LOG_OK == log_get_next_seq(&event_log, &next_seq));

    if (is_head_known)
    {
        const uint32_t oldest_sector = (log_get_write_sector_index(&event_log) + 1U) % IEC104_EVTLOG_SECTOR_COUNT;

        while (erased_count < IEC104_EVTLOG_SECTOR_COUNT)
        {
            const uint32_t sector = (oldest_sector + erased_count) % IEC104_EVTLOG_SECTOR_COUNT;

            if (0 != flash_storage_get_log_ops()->erase_sector(IEC104_EVTLOG_ADDR + (sector * LOG_SECTOR_SIZE)))
            {
                break;
            }

            erased_count++;
        }
    }

    /* Silinmeyen sektorde kayitlar kalir: aralik yalniz butun silme
     * basariliysa bosaltilir. Aksi halde kalan kayitlar gonderilmeye devam eder,
     * silinenler tarama sirasinda atlanir. */
    const bool is_erased = (IEC104_EVTLOG_SECTOR_COUNT == erased_count);
    bool       is_synced = true;

    if (is_erased)
    {
        unsent_clear();
        is_synced = (0 == iec104_event_log_sync());
    }

    /* Kismi silmeden sonra yazma konumu Flash'tan yeniden kurulur. */
    is_initialized = false;
    const bool is_ready = iec104_event_log_init();

    if (!is_erased || !is_synced || !is_ready)
    {
        CSLOG_ERR("evtlog: temizlenemedi (silinen sektor %u/%u, aralik %s, tarama %s)\r\n",
                  (unsigned int)erased_count, (unsigned int)IEC104_EVTLOG_SECTOR_COUNT,
                  is_synced ? "tamam" : "yazilamadi", is_ready ? "tamam" : "basarisiz");
        return false;
    }

    CSLOG("evtlog: temizlendi\r\n");

    return true;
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
              ((0U == replay_state.has_unsent) ||
               (0 < seq_diff((uint16_t)seq, replay_state.unsent_high)) ||
               (0 > seq_diff((uint16_t)seq, replay_state.unsent_low))) ? 1U : 0U,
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
static void print_next_seq(void)
{
    uint16_t next_seq = 0U;

    if (LOG_OK == log_get_next_seq(&event_log, &next_seq))
    {
        SHELL_LOG("  next_seq     : %u\r\n", (unsigned)next_seq);
    }
    else
    {
        SHELL_LOG("  next_seq     : okunamadi\r\n");
    }
}

static void evtlog_dump(uint16_t first_seq, uint16_t last_seq)
{
    if (!is_initialized)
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
    print_next_seq();
    SHELL_LOG("  unsent       : %u", (unsigned)iec104_event_log_get_unsent_count());

    if (0U != replay_state.has_unsent)
    {
        SHELL_LOG("  [%u..%u]", (unsigned)replay_state.unsent_low, (unsigned)replay_state.unsent_high);
    }
    SHELL_LOG("\r\n  (yeniden eskiye)\r\n");
    SHELL_LOG("-------------------------------------------------------------------\r\n");

    SHELL_LOG("  seq araligi  : %u..%u (dahil)\r\n",
              (unsigned)first_seq, (unsigned)last_seq);

    log_page_ctx_t page = {0};

    do
    {
        if (LOG_OK != log_read_last(&event_log, 16U, visit_dump, &range, &page))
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
    if (!is_initialized || (0U == count))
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
        const iec104_line_config_t *line = iec104_get_line_config(f);

        if ((NULL != line) && (0U != line->in_use))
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
        /* Test verisini cesitlendirmek icin; seq okunamazsa dongu sayaci. */
        uint16_t idx = i;

        (void)log_get_next_seq(&event_log, &idx);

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

        if (!iec104_event_log_add(&e, NULL))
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
    if (!is_initialized)
    {
        SHELL_LOG("evtlog: hazir degil (init edilmemis)\r\n");
        return;
    }

    uint32_t stored = 0U;
    log_page_ctx_t page = {0};

    do
    {
        (void)log_read_last(&event_log, 64U, visit_count, &stored, &page);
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
    print_next_seq();
    SHELL_LOG("  kayitli      : %lu\r\n", (unsigned long)stored);
    SHELL_LOG("  unsent       : %u",
              (unsigned)iec104_event_log_get_unsent_count());

    if (0U != replay_state.has_unsent)
    {
        SHELL_LOG("  [%u..%u]",
                  (unsigned)replay_state.unsent_low, (unsigned)replay_state.unsent_high);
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
    if (!is_initialized)
    {
        SHELL_LOG("evtlog: hazir degil (init edilmemis)\r\n");
        return;
    }
    log_page_ctx_t page = {0};
    evtlog_dump_range_t range = {0U, EVTLOG_SEQ_INVALID - 1U, 0U};
    if ((skip != 0U) &&
        ((log_read_last(&event_log, skip, evtlog_skip, NULL, &page) != LOG_OK) || (page.page_count < skip)))
    {
        SHELL_LOG("evtlog: sayfa yok veya okuma basarisiz\r\n");
        return;
    }
    SHELL_LOG("offset=%u count=%u (newest first)\r\n", (unsigned)skip, (unsigned)count);
    if (log_read_last(&event_log, count, visit_dump, &range, &page) != LOG_OK)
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
        SHELL_LOG("%s\r\n", iec104_event_log_clear() ? "Temizlendi." : "Temizlenemedi; ayrinti icin loga bakin.");
    }
    else
    {
        SHELL_LOG("Bilinmeyen alt komut: %s\r\n", argv[1]);
        SHELL_LOG("Kullanim: iec104evtlog [status|dump [ilk_seq son_seq]|test <N>|clear]\r\n");
    }

    return 0;
}

#if defined(UNIT_TEST)
/* Host testleri RAM'deki aralik durumunu bu erisimle okur ve kurar. */
iec104_evtlog_state_t *iec104_event_log_test_replay_state(void)
{
    return &replay_state;
}
#endif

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
