/*
 * test_spi_flash_log.c
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * NOR ring CRC, sequence, paging and sector recovery scenarios.
 *
 * spi-flash-logger e43eafc test/test_spi_flash_log_faults.c kopyasi:
 * ertelenmis silme, program/okuma hatasindan sonra Flash'tan yeniden kurma,
 * log_read_newest ve dogrulamali log_write. Simulator, standalone suite'in
 * NOR modeline ek olarak sessiz bozulma (flip_prog_once) ve yalan soyleyen
 * surucu (drop_prog_count) hatalarini da uretir.
 */
#include "unity.h"
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include "spi_flash_log.h"
TEST_SOURCE_FILE("spi_flash_log.c")

/* spi_flash_log.c uzun taramalarda wdt tekmeleme cagirir; host testinde
 * bakilacak bir watchdog yok - bos yutucu stub yeterli. */
void bsp_kick_wdt(void)
{
}

#define check(condition, message) TEST_ASSERT_TRUE_MESSAGE((condition), (message))

/* ------------------------------------------------------------------ */
/* NOR flash simulator                                                */
/* ------------------------------------------------------------------ */

/* Same geometry as the elog context: 24-byte payload, 28-byte entries. */
#define PAYLOAD 24U
#define ENTRY (LOG_ENTRY_OVERHEAD + PAYLOAD) /* 28 */
#define EPS (LOG_SECTOR_SIZE / ENTRY)        /* entries per sector */

#define SIM_SECTORS 4U
#define SIM_AREA_SIZE (SIM_SECTORS * LOG_SECTOR_SIZE)
#define SIM_TOTAL (SIM_AREA_SIZE + 256U) /* + canary */

static uint8_t sim_flash[SIM_TOTAL];

static uint32_t sim_area_end;           /* [0, sim_area_end) is the log area */
static bool sim_out_of_area;            /* a write left the configured area */
static bool sim_page_crossed;           /* a program spanned a 256 B page */
static uint32_t fail_prog_addr;         /* 0 = off; fails at exact addr */
static uint32_t fail_prog_count;        /* consecutive failures at that addr */
static uint32_t fail_prog_silent_count; /* first N of those leave flash untouched */
static bool fail_read_once;             /* next read fails once */
static bool fail_erase_once;            /* next erase fails once */
static bool flip_prog_once;             /* next program reports OK but clears one extra bit */
static uint32_t drop_prog_count;        /* next N programs report OK but write nothing */
static bool is_flip_addr_armed;         /* next program covering flip_addr flips one bit */
static uint32_t flip_addr;

static void sim_reset(void)
{
    memset(sim_flash, 0xFF, sizeof(sim_flash));
    sim_out_of_area = false;
    sim_page_crossed = false;
    fail_prog_addr = 0U;
    fail_prog_count = 0U;
    fail_prog_silent_count = 0U;
    fail_read_once = false;
    fail_erase_once = false;
    flip_prog_once = false;
    drop_prog_count = 0U;
    is_flip_addr_armed = false;
}

static bool canary_intact(void)
{
    for (uint32_t i = sim_area_end; i < SIM_TOTAL; i++)
    {
        if (sim_flash[i] != 0xFFU)
        {
            return false;
        }
    }
    return true;
}

static int sim_read(uint32_t addr, void *buf, size_t len)
{
    if (fail_read_once)
    {
        fail_read_once = false; /* one-shot */
        return -1;
    }
    if (((uint32_t)len > SIM_TOTAL) || (addr > SIM_TOTAL - (uint32_t)len))
    {
        return -1;
    }
    memcpy(buf, &sim_flash[addr], len);
    return 0;
}

static int sim_program(uint32_t addr, const void *buf, size_t len)
{
    const uint8_t *src = buf;

    if (((uint32_t)len > SIM_TOTAL) || (addr > SIM_TOTAL - (uint32_t)len))
    {
        sim_out_of_area = true; /* beyond the modeled chip */
        return -1;
    }
    if (addr + (uint32_t)len > sim_area_end)
    {
        sim_out_of_area = true; /* left the configured log area */
    }
    if (((addr % LOG_FLASH_PAGE_SIZE) + (uint32_t)len) > LOG_FLASH_PAGE_SIZE)
    {
        sim_page_crossed = true; /* real chip would wrap the page */
    }

    if (drop_prog_count > 0U)
    {
        drop_prog_count--; /* driver reports success, array untouched */
        return 0;
    }

    bool injected = (fail_prog_addr != 0U) && (addr == fail_prog_addr) && (fail_prog_count > 0U);
    if (injected)
    {
        fail_prog_count--; /* armed for N consecutive calls */
    }
    if (injected && (fail_prog_silent_count > 0U))
    {
        fail_prog_silent_count--;
        return -1; /* driver failed, flash untouched */
    }

    for (uint32_t i = 0U; i < (uint32_t)len; i++)
    {
        sim_flash[addr + i] &= src[i]; /* NOR: only 1 -> 0 */
    }
    if (is_flip_addr_armed && (flip_addr >= addr) && ((flip_addr - addr) < (uint32_t)len))
    {
        is_flip_addr_armed = false; /* one-shot: corrupts one chosen byte */
        sim_flash[flip_addr] ^= 0x01U;
    }
    if (flip_prog_once && !injected)
    {
        flip_prog_once = false; /* one-shot: silent data corruption */
        sim_flash[addr + (uint32_t)len - 1U] ^= 0x01U;
    }
    return injected ? -1 : 0;
}

static int sim_erase_sector(uint32_t sector_addr)
{
    if (fail_erase_once)
    {
        fail_erase_once = false; /* one-shot */
        return -1;
    }
    if ((sector_addr % LOG_SECTOR_SIZE) != 0U)
    {
        return -1;
    }
    if (sector_addr >= sim_area_end)
    {
        sim_out_of_area = true;
        return -1;
    }
    memset(&sim_flash[sector_addr], 0xFF, LOG_SECTOR_SIZE);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Library context helpers                                            */
/* ------------------------------------------------------------------ */

static log_ctx_t ctx;

/* log_get_next_seq() LOG_OK donmeli; testlerde deger olarak kullanilir. */
static uint32_t next_seq_of(log_ctx_t *c)
{
    uint16_t seq = 0u;
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_get_next_seq(c, &seq));
    return seq;
}

static void ctx_setup(uint32_t sector_count)
{
    log_config_t cfg;

    memset(&ctx, 0, sizeof(ctx));
    memset(&cfg, 0, sizeof(cfg));

    sim_area_end = sector_count * LOG_SECTOR_SIZE;
    cfg.base_addr = 0U;
    cfg.sector_count = sector_count;
    cfg.payload_size = PAYLOAD;
    cfg.ops.read = sim_read;
    cfg.ops.program = sim_program;
    cfg.ops.erase_sector = sim_erase_sector;

    check(log_init(&ctx, &cfg) == LOG_OK, "ctx_setup: log_init OK");
}

/* Boot scan on the same flash contents (power cycle simulation). */
static void reboot_ctx(void)
{
    log_config_t cfg;

    memset(&ctx, 0, sizeof(ctx));
    memset(&cfg, 0, sizeof(cfg));

    cfg.base_addr = 0U;
    cfg.sector_count = sim_area_end / LOG_SECTOR_SIZE;
    cfg.payload_size = PAYLOAD;
    cfg.ops.read = sim_read;
    cfg.ops.program = sim_program;
    cfg.ops.erase_sector = sim_erase_sector;

    check(log_init(&ctx, &cfg) == LOG_OK, "reboot: log_init OK");
}

/* ------------------------------------------------------------------ */
/* Payload helpers and record collector                               */
/* ------------------------------------------------------------------ */

static void make_payload(uint8_t *dst, uint32_t seed)
{
    for (uint32_t i = 0U; i < PAYLOAD; i++)
    {
        dst[i] = (uint8_t)((seed * 13U) + i + 1U);
    }
}

static bool payload_matches(const uint8_t *got, uint32_t seed)
{
    uint8_t want[PAYLOAD];

    make_payload(want, seed);
    return memcmp(got, want, PAYLOAD) == 0;
}

#define MAX_COLLECT 512U

typedef struct
{
    uint32_t seq;
    uint8_t payload[PAYLOAD];
} rec_t;

static rec_t recs[MAX_COLLECT];
static uint32_t rec_n;

static void collect_visit(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    (void)payload_size;
    (void)user_ctx;

    if (rec_n < MAX_COLLECT)
    {
        recs[rec_n].seq = seq;
        memcpy(recs[rec_n].payload, payload, PAYLOAD);
    }
    rec_n++;
}

static log_status_t write_one(uint32_t seed)
{
    uint8_t p[PAYLOAD];

    make_payload(p, seed);
    return log_write(&ctx, p);
}

static uint32_t read_all_collect(void)
{
    rec_n = 0U;
    if (log_read_all(&ctx, collect_visit, NULL) != LOG_OK)
    {
        return 0U;
    }
    return rec_n;
}

static uint32_t head_addr(void)
{
    return log_get_write_sector_index(&ctx) * LOG_SECTOR_SIZE + log_get_write_offset(&ctx);
}

/* Arm consecutive program failures at addr: the first silent_count calls
 * fail without touching the array, the remaining ones land the data and
 * THEN report an error (timeout-after-write model). */
static void arm_prog_fail_mixed(uint32_t addr, uint32_t silent_count, uint32_t count)
{
    fail_prog_addr = addr;
    fail_prog_count = count;
    fail_prog_silent_count = silent_count;
}

/* All armed failures silent. */
static void arm_prog_fail(uint32_t addr, bool silent, uint32_t count)
{
    arm_prog_fail_mixed(addr, silent ? count : 0U, count);
}

/* ------------------------------------------------------------------ */
/* Baseline tests                                                     */
/* ------------------------------------------------------------------ */

void test_init_virgin(void)
{
    sim_reset();
    ctx_setup(2U);

    check(log_is_initialized(&ctx), "T1: initialized");
    check(next_seq_of(&ctx) == 0U, "T1: virgin next_seq is 0");
    check(log_get_write_sector_index(&ctx) == 0U, "T1: head in sector 0");
    check(log_get_write_offset(&ctx) == 0U, "T1: head offset 0");
    check(read_all_collect() == 0U, "T1: no records readable");
}

void test_write_read_all(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < 5U; i++)
    {
        check(write_one(i) == LOG_OK, "T2: write accepted");
    }

    read_all_collect();
    check(rec_n == 5U, "T2: read_all sees 5 records");
    bool seqs_ok = true;
    bool data_ok = true;
    for (uint32_t i = 0U; i < rec_n; i++)
    {
        seqs_ok = seqs_ok && (recs[i].seq == i);
        data_ok = data_ok && payload_matches(recs[i].payload, recs[i].seq);
    }
    check(seqs_ok, "T2: seqs chronological 0..4");
    check(data_ok, "T2: payloads intact");
}

void test_read_last_paging(void)
{
    log_page_ctx_t page;
    uint32_t got;

    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < 10U; i++)
    {
        (void)write_one(i);
    }

    memset(&page, 0, sizeof(page));
    rec_n = 0U;
    got = 0U;
    (void)log_read_last(&ctx, 4U, collect_visit, NULL, &page);
    got = rec_n;
    check((got == 4U) && (page.page_count == 4U) && page.has_more, "T3: first page newest 4, has_more");
    check((recs[0].seq == 9U) && (recs[3].seq == 6U), "T3: first page ordered newest first");

    rec_n = 0U;
    (void)log_read_last(&ctx, 4U, collect_visit, NULL, &page);
    check((rec_n == 4U) && (recs[0].seq == 5U) && (recs[3].seq == 2U), "T3: second page continues older");

    rec_n = 0U;
    (void)log_read_last(&ctx, 4U, collect_visit, NULL, &page);
    check((rec_n == 2U) && (recs[0].seq == 1U) && (recs[1].seq == 0U) && !page.has_more,
          "T3: final page reaches the oldest");
}

void test_wrap_two_sectors(void)
{
    sim_reset();
    ctx_setup(2U);

    /* 146 entries fill sector 0, the next 100 land in sector 1. */
    for (uint32_t i = 0U; i < (EPS + 100U); i++)
    {
        if (write_one(i) != LOG_OK)
        {
            check(false, "T4: every write accepted");
            return;
        }
    }
    check(true, "T4: every write accepted");

    read_all_collect();
    check(rec_n == (EPS + 100U), "T4: wrapped read_all sees all 246");
    check((recs[0].seq == 0U) && (recs[rec_n - 1U].seq == (EPS + 99U)), "T4: wrap keeps chronological order");

    bool data_ok = true;
    for (uint32_t i = 0U; i < rec_n; i++)
    {
        data_ok = data_ok && payload_matches(recs[i].payload, recs[i].seq);
    }
    check(data_ok, "T4: payloads intact across straddling entries");
    check(!sim_page_crossed, "T4: no program crossed a page boundary");
    check(!sim_out_of_area && canary_intact(), "T4: stayed in area");
}

void test_torn_slot_skipped(void)
{
    sim_reset();
    ctx_setup(2U);

    /* One valid record, then simulate a power cut during the payload
     * phase of the next write: seq + payload land, CRC never does. */
    (void)write_one(0U);

    uint8_t torn[ENTRY];
    uint16_t torn_seq = 1U;
    memset(torn, 0xFF, sizeof(torn));
    memcpy(torn, &torn_seq, LOG_SEQ_SIZE);
    make_payload(&torn[LOG_SEQ_SIZE], 1U);
    (void)sim_program(head_addr(), torn, LOG_SEQ_SIZE + PAYLOAD);

    reboot_ctx();
    check(log_get_write_offset(&ctx) == 2U * ENTRY, "T5: reboot head placed after the torn hole");

    (void)write_one(1U);
    reboot_ctx();

    read_all_collect();
    check(rec_n == 2U, "T5: hole skipped, both records visible");
    check(recs[1].seq == 1U, "T5: torn slot did not consume seq 1");
    check(next_seq_of(&ctx) == 2U, "T5: next_seq continues past hole");
}

/* ------------------------------------------------------------------ */
/* Reproduction tests for the reported findings                       */
/* ------------------------------------------------------------------ */

/*
 * T6 (finding 2, double fault): two consecutive silent program failures
 * armed on the same slot. Historically the second hit the poison byte;
 * poisoning is gone, so the second stays unused. The test still pins the
 * contract: the head must stay on the erased slot so the next write
 * retries it in place - no EMPTY hole may be created behind the head,
 * and the slot is only consumed once a record really lands there.
 */
void test_poison_fail_keeps_head(void)
{
    sim_reset();
    ctx_setup(2U);

    (void)write_one(0U); /* record A */

    /* Two failures armed at the slot; only the payload phase uses one. */
    arm_prog_fail(head_addr(), true, 2U);
    check(write_one(1U) == LOG_ERR_FLASH_PROGRAM, "T6: double program failure reported");
    check(log_get_write_offset(&ctx) == ENTRY, "T6: head stayed on the failed slot");
    fail_prog_addr = 0U;

    check(write_one(2U) == LOG_OK, "T6: retry lands on the same slot");
    check(log_get_write_offset(&ctx) == 2U * ENTRY, "T6: head advanced by exactly one slot");

    reboot_ctx();
    read_all_collect();
    check(rec_n == 2U, "T6: both records visible after reboot");
    check(next_seq_of(&ctx) == 2U, "T6: next_seq did not regress");
    check(!sim_out_of_area && canary_intact(), "T6: stayed in area");
}

/* CRC yazma hatasi: seq + payload yazildi, CRC programi hata verdi. Kaynak:
 * NOR yalniz 1 -> 0 programlar; dolu slota ikinci kayit yazilirsa iki
 * degerin AND'i kalir (spi_flash_log.c O9.6 sozlesmesi, test/README.md
 * "kayip CRC" yolu). Basariyla donen sonraki kayit bu nedenle yeni bir
 * slota yazilmali ve yeniden acilista okunabilmelidir. */
void test_log_write_crc_program_failure_moves_next_record_to_new_slot(void)
{
    sim_reset();
    ctx_setup(2U);

    check(write_one(0U) == LOG_OK, "CRC fail: first record stored");
    arm_prog_fail(head_addr() + LOG_SEQ_SIZE + PAYLOAD, true, 1U);
    check(write_one(1U) == LOG_ERR_FLASH_PROGRAM, "CRC fail: program error reported");
    fail_prog_addr = 0U;

    check(write_one(2U) == LOG_OK, "CRC fail: next record stored");
    check(log_get_write_offset(&ctx) == 3U * ENTRY, "CRC fail: torn slot consumed, next record in a new slot");

    reboot_ctx();
    read_all_collect();
    check(rec_n == 2U, "CRC fail: both stored records visible after reboot");
    check(payload_matches(recs[0].payload, 0U) || payload_matches(recs[1].payload, 0U),
          "CRC fail: first record intact");
    check(payload_matches(recs[0].payload, 2U) || payload_matches(recs[1].payload, 2U),
          "CRC fail: record written after the failure intact");
    check(!sim_out_of_area && canary_intact(), "CRC fail: stayed in area");
}

/*
 * T7 (lazy erase): filling a sector must NOT erase the next one. The
 * oldest records survive until a new record actually needs their space.
 */
void test_erase_deferred_until_needed(void)
{
    sim_reset();
    ctx_setup(2U);

    /* Fill the whole ring: both sectors hold records, none erased. */
    for (uint32_t i = 0U; i < (2U * EPS); i++)
    {
        if (write_one(i) != LOG_OK)
        {
            check(false, "T7: full ring accepted");
            return;
        }
    }
    check(true, "T7: full ring accepted");
    check(read_all_collect() == (2U * EPS), "T7: idle full ring preserves all records");
    check(log_get_write_sector_index(&ctx) == 1U, "T7: head waits at the full sector");
    check(!sim_out_of_area && canary_intact(), "T7: stayed in area");

    /* The next record reclaims the oldest sector. */
    check(write_one(800U) == LOG_OK, "T7: next write after full ring");
    check(log_get_write_sector_index(&ctx) == 0U, "T7: head moved by the erase-at-need");
    read_all_collect();
    check(rec_n == (EPS + 1U), "T7: oldest sector reclaimed");
    check(recs[0].seq == EPS, "T7: oldest survivor is the second sector");
}

/*
 * T8 (lazy erase, boot): a power cycle with a completely full ring must
 * keep every record and continue the numbering - the boot scan must not
 * eagerly erase the oldest sector either.
 */
/*
 * L-01: Halka sardiktan sonra head dolu S sektorunun sonundayken S+1
 * silinir ve ilk yazma tamamlanmadan guc kesilir. Acilistan sonra yeni
 * kayit yazilmadan log_read_all kalan tum kayitlari birer kez, en eskiden
 * en yeniye dondurmelidir.
 */
void test_power_loss_after_erase_keeps_oldest_sectors(void)
{
    sim_reset();
    ctx_setup(SIM_SECTORS);

    /* 6 sektorluk kayit: s2=292.., s3=438.., s0=584.., s1=730..875. */
    for (uint32_t i = 0U; i < (6U * EPS); i++)
    {
        (void)write_one(i);
    }
    check(log_get_write_sector_index(&ctx) == 1U, "L01: head waits at full s1");
    check(read_all_collect() == (4U * EPS), "L01: full ring before power loss");

    /* head_transition silmeyi yapti, ilk program olmadan guc kesildi. */
    check(sim_erase_sector(2U * LOG_SECTOR_SIZE) == 0, "L01: s2 erased");
    reboot_ctx();

    const uint32_t visited = read_all_collect();
    check(visited == (3U * EPS), "L01: every surviving record is visited");
    for (uint32_t i = 0U; i < visited; i++)
    {
        if (recs[i].seq != ((3U * EPS) + i))
        {
            check(false, "L01: records are ordered oldest to newest, once each");
            return;
        }
    }
    check(payload_matches(recs[0].payload, 3U * EPS), "L01: oldest payload intact");
}

void test_boot_full_ring_preserves_all(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < (2U * EPS); i++)
    {
        (void)write_one(i);
    }

    reboot_ctx();
    check(next_seq_of(&ctx) == (2U * EPS), "T8: numbering survives the reboot");
    check(read_all_collect() == (2U * EPS), "T8: boot keeps every record of the full ring");

    check(write_one(900U) == LOG_OK, "T8: writing continues after boot");
    check(read_all_collect() == (EPS + 1U), "T8: next record reclaims the oldest sector");
}

/*
 * T9 (chronological tail read): log_read_tail returns the newest n
 * entries oldest -> newest, clamps overshoot to the stored count and
 * rejects invalid arguments.
 */
void test_read_tail_window(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < 40U; i++)
    {
        (void)write_one(i);
    }

    rec_n = 0U;
    check(log_read_tail(&ctx, 5U, collect_visit, NULL) == LOG_OK, "T9: tail read OK");
    check(rec_n == 5U, "T9: tail returns exactly the newest 5");
    bool seqs_ok = true;
    for (uint32_t i = 0U; i < rec_n; i++)
    {
        seqs_ok = seqs_ok && (recs[i].seq == (35U + i));
    }
    check(seqs_ok, "T9: tail order is oldest -> newest (35..39)");
    check(payload_matches(recs[0].payload, 35U), "T9: payload matches window");

    rec_n = 0U;
    (void)log_read_tail(&ctx, 1000U, collect_visit, NULL);
    check(rec_n == 40U, "T9: overshoot clamps to stored count");
    check((recs[0].seq == 0U) && (recs[39U].seq == 39U), "T9: overshoot yields the full chronological log");

    check(log_read_tail(&ctx, 0U, collect_visit, NULL) == LOG_ERR_INVALID_PARAM, "T9: count 0 rejected");
    check(log_read_tail(&ctx, 5U, NULL, NULL) == LOG_ERR_INVALID_PARAM, "T9: NULL visitor rejected");

    /* Empty log: OK, nothing visited. */
    sim_reset();
    ctx_setup(2U);
    rec_n = 0U;
    check((log_read_tail(&ctx, 5U, collect_visit, NULL) == LOG_OK) && (rec_n == 0U), "T9: empty log visits nothing");
}

/*
 * T10 (tail across wrap + hole): a full ring with a torn hole; the tail
 * walk must stay chronological across the sector boundary and skip the
 * hole in both the positioning and the visiting pass.
 */
void test_read_tail_hole_and_wrap(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < (2U * EPS); i++)
    {
        (void)write_one(i);
    }

    /* Corrupt slot 1 of sector 0 (payload byte): valid -> torn hole. */
    uint8_t zero = 0x00U;
    (void)sim_program(ENTRY + LOG_SEQ_SIZE, &zero, 1U);

    rec_n = 0U;
    check(log_read_tail(&ctx, 2U * EPS, collect_visit, NULL) == LOG_OK, "T10: tail over full ring OK");
    check(rec_n == (2U * EPS - 1U), "T10: torn hole skipped");
    check((recs[0].seq == 0U) && (recs[rec_n - 1U].seq == (2U * EPS - 1U)), "T10: window spans the whole ring");

    bool ascending = true;
    for (uint32_t i = 1U; i < rec_n; i++)
    {
        ascending = ascending && (recs[i].seq > recs[i - 1U].seq);
    }
    check(ascending, "T10: order strictly ascending across wrap and hole");
}

/*
 * T11: ilk programlama hicbir bayt yazmadan hata verir. Slot tamamen silinmis
 * kalir; yeniden tarama head'i ayni slota koyar ve sonraki kayit oraya
 * yazilir. Delik olusmaz, acilista iki kayit da okunur.
 */
void test_silent_program_failure_reuses_erased_slot(void)
{
    sim_reset();
    ctx_setup(2U);

    (void)write_one(0U); /* record A */

    arm_prog_fail(head_addr(), true, 1U);
    check(write_one(1U) == LOG_ERR_FLASH_PROGRAM, "T11: program failure reported");
    fail_prog_addr = 0U;

    check(write_one(2U) == LOG_OK, "T11: retry accepted");
    check(log_get_write_offset(&ctx) == 2U * ENTRY, "T11: erased slot reused, no hole");

    reboot_ctx();
    read_all_collect();
    check(rec_n == 2U, "T11: both records readable after reboot");
    check(next_seq_of(&ctx) == 2U, "T11: next_seq did not regress");
}

/*
 * T12: yarim kalan programlamadan sonra yeniden tarama okuma hatasi verir.
 * Slotun durumu bilinmedigi icin o cagri hicbir sey yazmadan hata doner;
 * okuma duzelince yarim slot atlanir, uzerine yazilmaz (NOR AND bozulmasi).
 */
void test_rescan_read_error_writes_nothing(void)
{
    sim_reset();
    ctx_setup(2U);

    (void)write_one(0U); /* record A */

    arm_prog_fail_mixed(head_addr(), 0U, 1U); /* torn: seq+payload landed */
    check(write_one(1U) == LOG_ERR_FLASH_PROGRAM, "T12: torn program failure reported");
    fail_prog_addr = 0U;

    fail_read_once = true;
    check(write_one(2U) == LOG_ERR_FLASH_READ, "T12: unknown head state, nothing written");
    check(write_one(2U) == LOG_OK, "T12: retry accepted after read recovers");
    check(log_get_write_offset(&ctx) == 3U * ENTRY, "T12: torn slot skipped");

    reboot_ctx();
    read_all_collect();
    check(rec_n == 2U, "T12: both records readable after reboot");
}

/*
 * T13 (P2): paged reads over a COMPLETELY full ring (possible since the
 * deferred-erase policy) must terminate after exactly one lap - each
 * record returned exactly once, has_more false at the end.
 */
void test_paging_full_ring_terminates(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < (2U * EPS); i++)
    {
        (void)write_one(i);
    }

    log_page_ctx_t page;
    memset(&page, 0, sizeof(page));

    uint32_t total_visited = 0U;
    uint32_t pages = 0U;
    bool order_ok = true;
    uint32_t prev_seq = UINT32_MAX;

    for (;;)
    {
        rec_n = 0U;
        if (log_read_last(&ctx, 8U, collect_visit, NULL, &page) != LOG_OK)
        {
            break;
        }
        total_visited += rec_n;
        pages++;

        for (uint32_t i = 0U; i < rec_n; i++)
        {
            /* Pages continue one contiguous newest -> oldest walk. */
            if (prev_seq != UINT32_MAX)
            {
                order_ok = order_ok && (recs[i].seq == (prev_seq - 1U));
            }
            prev_seq = recs[i].seq;
        }

        if (!page.has_more || (page.page_count == 0U) || (pages > 100U))
        {
            break;
        }
    }

    check(total_visited == (2U * EPS), "T13: full-ring paging returns each record exactly once");
    check(!page.has_more, "T13: iteration ends with has_more false");
    check(order_ok, "T13: pages continue the newest -> oldest walk");
}

/*
 * R1 (finding 1): program failure at the LAST slot of the last sector.
 * The head must never let a later write leave the log area, regardless
 * of which error path left it there.
 */
void test_repro_last_slot_program_fail(void)
{
    sim_reset();
    ctx_setup(2U);

    /* Position the head exactly at the last slot of sector 1. */
    for (uint32_t i = 0U; i < (EPS + (EPS - 1U)); i++)
    {
        (void)write_one(i);
    }
    check((log_get_write_sector_index(&ctx) == 1U) && (log_get_write_offset(&ctx) == (EPS - 1U) * ENTRY),
          "R1: head parked at last slot of last sector");

    /* Yarim kalan yazma: slot bozuk kalir, sektor dolu sayilir ve sonraki
     * yazma sektor gecisine (silme hatasina) gider. */
    arm_prog_fail(head_addr(), false, 1U);
    fail_erase_once = true;
    check(write_one(900U) == LOG_ERR_FLASH_PROGRAM, "R1: program failure reported");

    fail_prog_addr = 0U;   /* keep fail_erase_once armed */
    check(write_one(901U) == LOG_ERR_FLASH_ERASE, "R1: erase failure reported");
    check(!sim_out_of_area, "R1: no write left the log area");
    check(canary_intact(), "R1: canary region untouched");

    fail_erase_once = false;
    log_status_t st = LOG_ERR_FLASH_PROGRAM;
    for (uint32_t attempt = 0U; attempt < 3U; attempt++)
    {
        st = write_one(902U + attempt);
        if (st == LOG_OK)
        {
            break;
        }
    }
    check(st == LOG_OK, "R1: ring accepts writes again once faults clear");
    /* Sector 1 holds 145 valid records (the failed slot stays a hole),
     * the recovery record lands in the freshly erased sector 0. */
    check(read_all_collect() == EPS, "R1: one sector minus the hole plus the recovery record readable");
}

/*
 * R2 (finding 2): a program command that fails without touching flash
 * leaves an EMPTY slot behind the head. The boot scan stops at EMPTY,
 * so later records vanish and next_seq regresses.
 */
void test_repro_silent_program_fail(void)
{
    sim_reset();
    ctx_setup(2U);

    (void)write_one(0U); /* record A */

    arm_prog_fail(head_addr(), true, 1U);
    check(write_one(1U) == LOG_ERR_FLASH_PROGRAM, "R2: silent program failure reported");
    fail_prog_addr = 0U;

    (void)write_one(2U); /* record C, after the failed slot */
    check(read_all_collect() == 2U, "R2: runtime sees both records");

    reboot_ctx(); /* power cycle */
    read_all_collect();
    check(rec_n == 2U, "R2: boot scan still sees both records");
    check(next_seq_of(&ctx) == 2U, "R2: next_seq did not regress");
}

/*
 * R3 (finding 1, erase variant): with the deferred-erase policy the lazy
 * sector erase runs when the FIRST write after a full sector needs the
 * space. That erase may fail: the error must surface, no write may leave
 * the area, and the transition must be retried on the next call.
 */
void test_repro_erase_fail_on_transition(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t i = 0U; i < (EPS + (EPS - 1U)); i++)
    {
        (void)write_one(i);
    }

    check(write_one(700U) == LOG_OK, "R3: filling the last slot does not erase yet");

    fail_erase_once = true;
    check(write_one(701U) == LOG_ERR_FLASH_ERASE, "R3: deferred erase failure reported at the next write");
    check(!sim_out_of_area && canary_intact(), "R3: nothing written out of area");

    fail_erase_once = false;
    check(write_one(702U) == LOG_OK, "R3: transition retried, write accepted");
    check(log_get_write_sector_index(&ctx) == 0U, "R3: head moved to the erased sector");
    check(!sim_out_of_area, "R3: no write left the log area");
    check(canary_intact(), "R3: canary region untouched");
    check(read_all_collect() == (EPS + 1U), "R3: one full sector plus the retried record readable");
}

/* Exercise a complete sequence cycle through real writes, not ctx edits. */
static bool prepare_sequence_wrap(void)
{
    sim_reset();
    ctx_setup(2U);

    for (uint32_t seq = 0U; seq <= 65534U; seq++)
    {
        if (LOG_OK != write_one(seq))
        {
            check(false, "SEQ: every write through 65534 succeeds");
            return false;
        }
    }
    check(0U == next_seq_of(&ctx), "SEQ: 65534 advances next_seq to 0");
    check(!sim_out_of_area && canary_intact(), "SEQ: full sequence cycle preserves flash bounds");
    return true;
}

static void check_wrap_last_page(uint32_t newest, uint32_t second, uint32_t third)
{
    log_page_ctx_t page = {0};

    rec_n = 0U;
    check(LOG_OK == log_read_last(&ctx, 3U, collect_visit, NULL, &page),
          "SEQ: read_last succeeds around sequence wrap");
    check((3U == rec_n) && (3U == page.page_count), "SEQ: read_last returns three records, not empty");
    check((newest == recs[0].seq) && (second == recs[1].seq) && (third == recs[2].seq),
          "SEQ: newest-first order crosses wrap");
    check(payload_matches(recs[0].payload, newest) && payload_matches(recs[1].payload, second) &&
              payload_matches(recs[2].payload, third),
          "SEQ: payloads remain intact around wrap");
    check(page.has_more, "SEQ: older records remain available");
}

void test_sequence_wrap_read_last(void)
{
    if (!prepare_sequence_wrap())
    {
        return;
    }
    check_wrap_last_page(65534U, 65533U, 65532U);
    check(LOG_OK == write_one(0U), "SEQ: sequence 0 write accepted");
    check(LOG_OK == write_one(1U), "SEQ: sequence 1 write accepted");
    check_wrap_last_page(1U, 0U, 65534U);

    log_page_ctx_t page = {0};
    rec_n = 0U;
    check(LOG_OK == log_read_last(&ctx, 2U, collect_visit, NULL, &page), "SEQ: first page succeeds after wrap");
    check((2U == rec_n) && (1U == recs[0].seq) && (0U == recs[1].seq), "SEQ: first page contains 1 and 0");
    rec_n = 0U;
    check(LOG_OK == log_read_last(&ctx, 2U, collect_visit, NULL, &page), "SEQ: continuation page succeeds after wrap");
    check((2U == rec_n) && (65534U == recs[0].seq) && (65533U == recs[1].seq),
          "SEQ: continuation page crosses 0 to 65534");
}

void test_sequence_wrap_boot_scan(void)
{
    if (!prepare_sequence_wrap())
    {
        return;
    }
    reboot_ctx();
    check(0U == next_seq_of(&ctx), "SEQ: reboot at wrap restores next_seq 0");
    check_wrap_last_page(65534U, 65533U, 65532U);
    check(LOG_OK == write_one(0U), "SEQ: post-reboot sequence 0 accepted");
    check(LOG_OK == write_one(1U), "SEQ: post-reboot sequence 1 accepted");
    reboot_ctx();
    check(2U == next_seq_of(&ctx), "SEQ: reboot after wrap restores next_seq 2");
    check_wrap_last_page(1U, 0U, 65534U);
    check(read_all_collect() >= 3U, "SEQ: chronological scan is not empty");
    check((65534U == recs[rec_n - 3U].seq) && (0U == recs[rec_n - 2U].seq) && (1U == recs[rec_n - 1U].seq),
          "SEQ: chronological scan ends with 65534, 0, 1");
    check(!sim_out_of_area && canary_intact(), "SEQ: reboot and wrap preserve flash bounds");
}

/* ------------------------------------------------------------------ */
/* log_read_newest / dogrulamali log_write                           */
/* ------------------------------------------------------------------ */

void test_read_newest_empty_log_reports_not_found(void)
{
    uint8_t got[PAYLOAD];
    bool is_found = true;

    sim_reset();
    ctx_setup(2U);

    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_FALSE(is_found);
}

void test_read_newest_returns_latest_record_after_reboot(void)
{
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    for (uint32_t seed = 1U; seed <= 3U; seed++)
    {
        TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(seed));
    }
    reboot_ctx();

    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 3U));
}

void test_read_newest_rejects_wrong_payload_size(void)
{
    uint8_t got[PAYLOAD + 1U];
    bool is_found = true;

    sim_reset();
    ctx_setup(2U);

    TEST_ASSERT_EQUAL_INT(LOG_ERR_INVALID_PARAM, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_FALSE(is_found);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_INVALID_PARAM, log_read_newest(&ctx, got, PAYLOAD, NULL));
}

void test_read_newest_requires_init(void)
{
    log_ctx_t blank;
    uint8_t got[PAYLOAD];
    bool is_found = true;

    memset(&blank, 0, sizeof(blank));

    TEST_ASSERT_EQUAL_INT(LOG_ERR_NOT_INITIALIZED, log_read_newest(&blank, got, sizeof(got), &is_found));
    TEST_ASSERT_FALSE(is_found);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_NOT_INITIALIZED, log_write(&blank, got));
}

void test_write_persists_newest_record(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    make_payload(payload, 2U);

    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));
    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 2U));
}

void test_write_across_sector_boundary(void)
{
    uint8_t payload[PAYLOAD];

    sim_reset();
    ctx_setup(2U);
    for (uint32_t seed = 1U; seed <= (EPS + 2U); seed++)
    {
        make_payload(payload, seed);
        TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));
    }
    TEST_ASSERT_TRUE(canary_intact());
}

void test_write_detects_silent_corruption(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    make_payload(payload, 2U);
    flip_prog_once = true;

    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, log_write(&ctx, payload));

    /* Bozuk kayit en yeni kayit olarak okunmaz; onceki durum gorulur. */
    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 1U));
}

/* Yalniz seq veya yalniz CRC alani bozulur; geri okuma her alani karsilastirir.
 * Bozuk kayit CRC'yi gecemez, acilista onceki kayit en yeni kalir. */
static void check_corrupted_field(uint32_t field_offset)
{
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    flip_addr          = head_addr() + field_offset;
    is_flip_addr_armed = true;

    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, write_one(2U));
    TEST_ASSERT_FALSE(is_flip_addr_armed);

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 1U));
}

void test_write_detects_corrupted_seq(void)
{
    check_corrupted_field(0U);
}

void test_write_detects_corrupted_crc(void)
{
    check_corrupted_field(LOG_SEQ_SIZE + PAYLOAD);
}

void test_write_rejects_older_record_with_same_payload(void)
{
    uint8_t payload[PAYLOAD];

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(7U));
    make_payload(payload, 7U);
    flip_prog_once = true;

    /* Onceki kayit ayni icerikte; yalniz seq bu kaydin yazilmadigini gosterir. */
    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, log_write(&ctx, payload));
}

void test_write_first_record_corruption_reports_verify(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = true;

    sim_reset();
    ctx_setup(2U);
    make_payload(payload, 1U);
    flip_prog_once = true;

    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, log_write(&ctx, payload));
    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_FALSE(is_found);
}

/* Ilk programlama cagrisi veri yazmadan basari doner (seq 0xFFFF kalir,
 * CRC yazilir). Sonraki dogrulanmis kayit acilistan sonra da okunmalidir. */
void test_write_after_silent_first_phase_keeps_next_record(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    make_payload(payload, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));
    make_payload(payload, 2U);
    drop_prog_count = 1U;
    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, log_write(&ctx, payload));
    make_payload(payload, 3U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 3U));
    TEST_ASSERT_EQUAL_UINT32(2U, read_all_collect());
}

/* Butun programlama cagrilari sessizce atlanir; slot tamamen bos kalir. */
void test_write_after_silent_whole_write_keeps_next_record(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    make_payload(payload, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));
    make_payload(payload, 2U);
    drop_prog_count = 2U;
    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, log_write(&ctx, payload));
    make_payload(payload, 3U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 3U));
    TEST_ASSERT_EQUAL_UINT32(2U, read_all_collect());
}

/* Surucu ilk programlamayi yazmadan basari doner: seq bos, CRC yazili.
 * log_write bunu geri okumada yakalar; slot acilis taramasini durdurmaz. */
void test_slot_with_programmed_crc_and_empty_seq_is_skipped_at_boot(void)
{
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    drop_prog_count = 1U;
    TEST_ASSERT_EQUAL_INT(LOG_ERR_VERIFY, write_one(2U)); /* surucu yalan soyler */
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(3U));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 3U));
    TEST_ASSERT_EQUAL_UINT32(2U, read_all_collect());
}

/* F02: Sektorun son slotunda CRC fiziksel olarak yazilir ama surucu hata
 * doner. Sonraki sektorun ilk kaydi ayni seq'i almamali; acilista en son
 * basarili kayit okunmali. */
void test_crc_program_error_after_landing_does_not_reuse_seq(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    for (uint32_t seed = 1U; seed < EPS; seed++)
    {
        TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(seed));
    }
    /* Son slot: CRC landi, surucu hata dondu (timeout-after-write modeli). */
    arm_prog_fail_mixed(head_addr() + LOG_SEQ_SIZE + PAYLOAD, 0U, 1U);
    TEST_ASSERT_NOT_EQUAL(LOG_OK, write_one(201U));
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(202U));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 202U));

    /* Gecerli kayitlarin seq'leri tekrarsiz olmali. */
    const uint32_t count = read_all_collect();
    for (uint32_t i = 1U; i < count; i++)
    {
        TEST_ASSERT_NOT_EQUAL(recs[i - 1U].seq, recs[i].seq);
    }
    (void)payload;
}

/* F03: Kayit fiziksel olarak yazilir, dogrulama okumasi bir kez hata verir.
 * Yeni yazma yapilmadan okunan en yeni kayit, ayni Flash icerigiyle acilistan
 * sonra okunanla ayni olmali. */
void test_readback_error_does_not_hide_landed_record(void)
{
    uint8_t payload[PAYLOAD];
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    make_payload(payload, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_write(&ctx, payload));
    make_payload(payload, 2U);
    fail_read_once = true;
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_READ, log_write(&ctx, payload));

    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 2U));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 2U));
}

/* Kayit Flash'a iner ama surucu hata doner. Yeni yazma yapilmadan yapilan
 * okumalar, ayni Flash icerigiyle acilistan sonra okunanla ayni olmali. */
void test_read_after_landed_program_error_matches_reboot(void)
{
    uint8_t got[PAYLOAD];
    bool is_found = false;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    arm_prog_fail_mixed(head_addr() + LOG_SEQ_SIZE + PAYLOAD, 0U, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_PROGRAM, write_one(2U));
    fail_prog_addr = 0U;

    /* Iki okuma yolu da ayri ayri sinanir: ilk cagri konumu kurdugu icin
     * once log_read_all, sonra yeni bir hatadan sonra log_read_newest. */
    TEST_ASSERT_EQUAL_UINT32(2U, read_all_collect());
    arm_prog_fail_mixed(head_addr() + LOG_SEQ_SIZE + PAYLOAD, 0U, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_PROGRAM, write_one(3U));
    fail_prog_addr = 0U;
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(is_found);
    TEST_ASSERT_TRUE(payload_matches(got, 3U));

    reboot_ctx();
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_read_newest(&ctx, got, sizeof(got), &is_found));
    TEST_ASSERT_TRUE(payload_matches(got, 3U));
    TEST_ASSERT_EQUAL_UINT32(3U, read_all_collect());
}

void test_write_reports_program_failure(void)
{
    uint8_t payload[PAYLOAD];

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U));
    make_payload(payload, 2U);
    arm_prog_fail(head_addr(), true, 1U);

    TEST_ASSERT_NOT_EQUAL(LOG_OK, log_write(&ctx, payload));
}

/* F04: Sektorun son slotunda CRC fiziksel olarak yazilir ama surucu hata
 * doner. next_seq_of() sonraki yazmanin kullanacagi seq'i vermeli;
 * RAM'deki eski degeri (145) donerse cagiran (or. olay araligini next_seq'e
 * genisleten kullanici) kayit 146 ile yazildiginda araligi yanlis kurar. */
void test_next_seq_after_landed_crc_error_matches_written_seq(void)
{
    sim_reset();
    ctx_setup(2U);
    for (uint32_t seed = 1U; seed < EPS; seed++)
    {
        TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(seed));
    }
    /* Son slot (seq EPS-1): CRC landi, surucu hata dondu. */
    arm_prog_fail_mixed(head_addr() + LOG_SEQ_SIZE + PAYLOAD, 0U, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_PROGRAM, write_one(201U));
    fail_prog_addr = 0U;

    uint16_t reported = 0U;
    TEST_ASSERT_EQUAL_INT(LOG_OK, log_get_next_seq(&ctx, &reported));

    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(202U));
    read_all_collect();
    TEST_ASSERT_TRUE(rec_n > 0U);
    TEST_ASSERT_TRUE(payload_matches(recs[rec_n - 1U].payload, 202U));
    TEST_ASSERT_EQUAL_UINT32(EPS, reported);
    TEST_ASSERT_EQUAL_UINT32(reported, recs[rec_n - 1U].seq);
}

/* F04 hata yolu: belirsiz yazmadan sonra tarama okuma hatasi verirse
 * log_get_next_seq hata doner ve ciktiyi degistirmez; okuma duzelince
 * deger sonraki yazmanin seq'i olur. */
void test_next_seq_rescan_read_error_leaves_output_untouched(void)
{
    uint16_t seq = 0x1234U;

    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(1U)); /* seq 0 */
    arm_prog_fail_mixed(head_addr() + LOG_SEQ_SIZE + PAYLOAD, 0U, 1U);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_PROGRAM, write_one(2U)); /* seq 1 indi */
    fail_prog_addr = 0U;

    fail_read_once = true;
    TEST_ASSERT_EQUAL_INT(LOG_ERR_FLASH_READ, log_get_next_seq(&ctx, &seq));
    TEST_ASSERT_EQUAL_HEX16(0x1234U, seq);

    TEST_ASSERT_EQUAL_INT(LOG_OK, log_get_next_seq(&ctx, &seq));
    TEST_ASSERT_EQUAL_UINT16(2U, seq);
    TEST_ASSERT_EQUAL_INT(LOG_OK, write_one(3U));
    TEST_ASSERT_EQUAL_UINT32(3U, read_all_collect());
    TEST_ASSERT_EQUAL_UINT32(2U, recs[2].seq);
}

void test_next_seq_invalid_params(void)
{
    uint16_t seq = 0U;
    log_ctx_t blank;

    memset(&blank, 0, sizeof(blank));
    TEST_ASSERT_EQUAL_INT(LOG_ERR_INVALID_PARAM, log_get_next_seq(NULL, &seq));
    sim_reset();
    ctx_setup(2U);
    TEST_ASSERT_EQUAL_INT(LOG_ERR_INVALID_PARAM, log_get_next_seq(&ctx, NULL));
    TEST_ASSERT_EQUAL_INT(LOG_ERR_NOT_INITIALIZED, log_get_next_seq(&blank, &seq));
}

void setUp(void)
{
}

void tearDown(void)
{
}

/*** end of file ***/
