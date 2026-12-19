/*
 * bist_test.c
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Guc kesintisi BIST'i. Kart her acilista test bolgesindeki iki gunluk
 * (spi_flash_log) ve iki blogu (libnvram) dogrular, sonucu bir sonuc
 * gunlugune yazar, sonra guc kesilene kadar bunlara yazar. Kayit icerikleri
 * sayactan uretilir; boylece her kayit icerigiyle birlikte dogrulanir.
 *
 * Konsol satirlari (PC betigi bunlari okur):
 *   HALT . hatali acilis; yazma durdu, satir saniyede bir tekrarlanir
 *   R ...  acilis sonucu      S ...  R satirinin tekrari (USB gec baglanirsa)
 *   A<n>   A gunlugune n sayacli kayit dogrulandi
 *   B<n>   B gunlugu          G<n> / H<n>  A / B blogu n nesliyle kaydedildi
 *   E ...  yazma hatasi       M ...  sure olcumu sonucu
 *
 * Komutlar: 'm' sure olcumu (karalama alani), 'r' hatali acilislar ve ozet,
 * 'c' test bolgesini sil ve yeniden baslat. Konsol LPUART1 ve Modbus RS-485
 * hattidir.
 */

#include "bist_test.h"

#include "bist_board.h"
#include "bist_flash.h"
#include "nvram.h"
#include "spi_flash_log.h"

#include "stm32u3xx.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* SPI Flash test bolgesi; urun yerlesimi 0x260000'da biter. */
#define AREA_LOG_A          0x300000UL
#define AREA_LOG_B          0x308000UL
#define AREA_NVRAM_A        0x310000UL
#define AREA_NVRAM_B        0x312000UL
#define AREA_RESULT         0x318000UL
#define AREA_TEST_END       0x320000UL
#define AREA_SCRATCH        0x380000UL

#define LOG_A_SECTORS       8U
#define LOG_B_SECTORS       4U
#define RESULT_SECTORS      4U
#define LOG_A_PAYLOAD       28U
#define LOG_B_PAYLOAD       124U
#define NVRAM_A_SIZE        200U
#define NVRAM_B_SIZE        3000U
#define NVRAM_SLOT_SIZE     4096U
#define NVRAM_A_ID          1U
#define NVRAM_B_ID          2U
#define NVRAM_VERSION       1U
#define RECORD_HEADER_SIZE  8U
#define SEQ_MODULO          65536UL
#define STATUS_EVERY_OPS    64U
#define STATS_EVERY_OPS     256U
#define LOG_B_EVERY_OPS     4U
#define NVRAM_A_EVERY_OPS   16U
#define NVRAM_B_EVERY_OPS   64U
#define COMPARE_CHUNK       256U
#define BOOT_SETTLE_MS      1U

/* Acilis hata bitleri. */
#define FAIL_LOG_A_READ     0x001UL
#define FAIL_LOG_A_DATA     0x002UL
#define FAIL_LOG_B_READ     0x004UL
#define FAIL_LOG_B_DATA     0x008UL
#define FAIL_NVRAM_A        0x010UL
#define FAIL_NVRAM_B        0x020UL
#define FAIL_REGRESSION     0x040UL
#define FAIL_UNSTABLE_READ  0x080UL
#define FAIL_READ_PATH      0x100UL
#define FAIL_RESULT_LOG     0x200UL
#define FAIL_CONFIRMED_LOST 0x400UL

/* RTC pilli yedek register'lar: urun DR0-DR8'i kullanir, BIST DR24-DR28'i.
 * Basarili her yazmadan sonra onaylanan deger buraya yazilir; acilista
 * Flash'taki en yeni kayit bundan geride olmamalidir. Konsol gerekmez. */
#define BKP_MAGIC_INDEX     24U
#define BKP_LOG_A_INDEX     25U
#define BKP_LOG_B_INDEX     26U
#define BKP_GEN_A_INDEX     27U
#define BKP_GEN_B_INDEX     28U
#define BKP_MAGIC           0xB157B0B5UL

/* Flash guc isareti: SR3 DRV bitleri (6:5) gecici olarak 01 yapilir.
 * Flash'in guc acilisi bunlari 00'a dondurur (veri sayfasi 11.3). */
#define SR3_DRV_MASK        0x60U
#define SR3_POWER_MARKER    0x20U
#define HALT_REPORT_MS      1000U

typedef struct
{
    uint32_t    boot;
    uint32_t    fail_count;
    uint32_t    fail_bits;
    uint32_t    log_a_newest;
    uint32_t    log_a_count;
    uint32_t    log_b_newest;
    uint32_t    log_b_count;
    uint32_t    gen_a;
    uint32_t    gen_b;
    uint32_t    unstable_bytes;
    uint32_t    verify_ms;
    uint32_t    fail_bits_any;
    uint32_t    first_fail_boot;
    uint32_t    last_fail_boot;
    uint32_t    reset_flags;
    uint8_t     has_backup;
    uint8_t     flash_por;
    uint8_t     flash_marker_ok;
    uint8_t     nvram_a_result;
    uint8_t     nvram_b_result;
    uint8_t     nvram_a_health;
    uint8_t     nvram_b_health;
} boot_record_t;

_Static_assert(sizeof(boot_record_t) <= LOG_MAX_PAYLOAD_SIZE, "boot record size");

/* Bir gunlugun read_all ile dogrulanmasi sirasindaki durum. */
typedef struct
{
    uint32_t    payload_size;
    uint32_t    capacity;
    uint32_t    count;
    uint32_t    newest_counter;
    uint32_t    prev_seq;
    bool        is_valid;
} log_check_t;

static log_ctx_t     log_a;
static log_ctx_t     log_b;
static log_ctx_t     result_log;
static uint8_t       nvram_a_data[NVRAM_A_SIZE];
static uint8_t       nvram_a_defaults[NVRAM_A_SIZE];
static uint8_t       nvram_a_candidate[NVRAM_A_SIZE];
static uint8_t       nvram_b_data[NVRAM_B_SIZE];
static uint8_t       nvram_b_defaults[NVRAM_B_SIZE];
static uint8_t       nvram_b_candidate[NVRAM_B_SIZE];
static nvram_t       nvram_a;
static nvram_t       nvram_b;
static boot_record_t boot_state;
static uint32_t      next_counter_a;
static uint32_t      next_counter_b;
static uint32_t      current_gen_a;
static uint32_t      current_gen_b;
static uint32_t      write_error_count;

void bsp_kick_wdt(void)
{
}

static uint8_t pattern_byte(uint32_t counter, size_t index)
{
    /* Guvenli: sonuc 0xFF ile maskelenir. */
    return (uint8_t)((counter * 31UL + (uint32_t)index * 7UL + 0x5AUL) & 0xFFUL);
}

static void write_u32(uint8_t *bytes, uint32_t value)
{
    (void)memcpy(bytes, &value, sizeof(value));
}

static uint32_t read_u32(const uint8_t *bytes)
{
    uint32_t value = 0U;

    (void)memcpy(&value, bytes, sizeof(value));

    return value;
}

/* Ilk 4 bayt sayac, sonraki 4 bayt acilis numarasi, kalani sayactan uretilir. */
static void build_record(uint8_t *bytes, size_t size, uint32_t counter, uint32_t boot)
{
    write_u32(bytes, counter);
    write_u32(&bytes[4], boot);

    for (size_t i = RECORD_HEADER_SIZE; i < size; i++) {
        bytes[i] = pattern_byte(counter, i);
    }
}

static bool is_record_valid(const uint8_t *bytes, size_t size)
{
    const uint32_t counter = read_u32(bytes);

    for (size_t i = RECORD_HEADER_SIZE; i < size; i++)
    {
        if (bytes[i] != pattern_byte(counter, i)) {
            return false;
        }
    }

    return true;
}

static void check_visit(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    log_check_t   *check   = (log_check_t *)user_ctx;
    const uint8_t *bytes   = (const uint8_t *)payload;
    const uint32_t counter = read_u32(bytes);

    if ((payload_size != check->payload_size) || !is_record_valid(bytes, payload_size)) {
        check->is_valid = false;
    }

    if (check->count > 0U)
    {
        /* Kayitlar eskiden yeniye gelir: sayac artmali, seq farki halka
         * kapasitesini gecmemelidir (16 bit sarma dahil). */
        const uint32_t seq_step = (seq + SEQ_MODULO - check->prev_seq) % SEQ_MODULO;

        if ((counter <= check->newest_counter) || (seq_step == 0U) || (seq_step > check->capacity)) {
            check->is_valid = false;
        }
    }

    check->newest_counter = counter;
    check->prev_seq       = seq;
    check->count++;
}

static uint32_t verify_log(log_ctx_t *ctx, const log_config_t *config, uint32_t read_bit,
                           uint32_t data_bit, uint32_t *newest, uint32_t *count)
{
    log_check_t check = {0};
    uint32_t    bits  = 0U;

    check.payload_size = config->payload_size;
    check.capacity     = config->sector_count * (LOG_SECTOR_SIZE / (config->payload_size + LOG_ENTRY_OVERHEAD));
    check.is_valid     = true;

    if ((log_init(ctx, config) != LOG_OK) || (log_read_all(ctx, check_visit, &check) != LOG_OK)) {
        bits |= read_bit;
    } else if (!check.is_valid) {
        bits |= data_bit;
    } else {
        /* read_all gecerli; asagida okuma yollari karsilastirilir. */
    }

    uint8_t newest_payload[LOG_MAX_PAYLOAD_SIZE];
    bool    is_found = false;

    if (log_read_newest(ctx, newest_payload, config->payload_size, &is_found) != LOG_OK) {
        bits |= read_bit;
    } else if (is_found != (check.count > 0U)) {
        bits |= FAIL_READ_PATH;
    } else if (is_found && (read_u32(newest_payload) != check.newest_counter)) {
        bits |= FAIL_READ_PATH;
    } else {
        /* Okuma yollari ayni en yeni kaydi veriyor. */
    }

    *newest = check.newest_counter;
    *count  = check.count;

    return bits;
}

/* Ayni bolgeyi iki kez okur; farkli bayt sayisini dondurur. */
static uint32_t compare_two_reads(uint32_t addr, uint32_t len)
{
    static uint8_t first[COMPARE_CHUNK];
    static uint8_t second[COMPARE_CHUNK];
    uint32_t       diff = 0U;

    for (uint32_t offset = 0U; offset < len; offset += COMPARE_CHUNK)
    {
        (void)flash_read(addr + offset, first, COMPARE_CHUNK);
        (void)flash_read(addr + offset, second, COMPARE_CHUNK);

        for (size_t i = 0U; i < COMPARE_CHUNK; i++)
        {
            if (first[i] != second[i]) {
                diff++;
            }
        }
    }

    return diff;
}

/* Kesintinin yarim biraktigi yerler: gunluk bas sektoru ve sonraki sektor,
 * blok kopyalari. */
static uint32_t check_read_stability(void)
{
    const uint32_t a_head = log_get_write_sector_index(&log_a);
    const uint32_t b_head = log_get_write_sector_index(&log_b);
    uint32_t       diff   = 0U;

    diff += compare_two_reads(AREA_LOG_A + (a_head * LOG_SECTOR_SIZE), LOG_SECTOR_SIZE);
    diff += compare_two_reads(AREA_LOG_A + (((a_head + 1U) % LOG_A_SECTORS) * LOG_SECTOR_SIZE), LOG_SECTOR_SIZE);
    diff += compare_two_reads(AREA_LOG_B + (b_head * LOG_SECTOR_SIZE), LOG_SECTOR_SIZE);
    diff += compare_two_reads(AREA_LOG_B + (((b_head + 1U) % LOG_B_SECTORS) * LOG_SECTOR_SIZE), LOG_SECTOR_SIZE);
    diff += compare_two_reads(AREA_NVRAM_A, 2U * NVRAM_SLOT_SIZE);
    diff += compare_two_reads(AREA_NVRAM_B, 2U * NVRAM_SLOT_SIZE);

    return diff;
}

static void init_nvram_block(nvram_t *block, uint16_t id, uint8_t *data, uint8_t *defaults,
                             uint32_t size, uint32_t addr)
{
    build_record(defaults, size, 0U, 0U);
    (void)memset(block, 0, sizeof(*block));
    block->id         = id;
    block->version    = NVRAM_VERSION;
    block->data       = data;
    block->defaults   = defaults;
    block->size       = size;
    block->flash_addr = addr;
    block->slot_size  = NVRAM_SLOT_SIZE;
    block->port       = flash_get_nvram_port();
}

/* Yukleme yalniz gecerli veya bos olabilir; veri nesliyle uyumlu olmalidir. */
static bool verify_nvram(nvram_t *block, uint8_t *result, uint8_t *health, uint32_t *gen)
{
    const nvram_result_t status = nvram_load(block);
    const uint8_t       *data   = (const uint8_t *)block->data;

    /* Guvenli: enum degerleri 0..8 araligindadir. */
    *result = (uint8_t)status;
    *health = (uint8_t)nvram_get_health(block);
    *gen    = read_u32(data);

    return ((status == NVRAM_OK) || (status == NVRAM_DEFAULTS_LOADED)) && is_record_valid(data, block->size);
}

static log_config_t make_config(uint32_t base, uint32_t sectors, uint32_t payload)
{
    const log_config_t config =
    {
        .base_addr    = base,
        .sector_count = sectors,
        .payload_size = payload,
        .ops          = flash_get_log_ops(),
    };

    return config;
}

/* Onceki acilisin gordugu degerlerden geri gidilmis mi? */
static bool has_regressed(const boot_record_t *prev, const boot_record_t *now)
{
    return ((prev->log_a_count > 0U) && ((now->log_a_count == 0U) || (now->log_a_newest < prev->log_a_newest))) ||
           ((prev->log_b_count > 0U) && ((now->log_b_count == 0U) || (now->log_b_newest < prev->log_b_newest))) ||
           (now->gen_a < prev->gen_a) || (now->gen_b < prev->gen_b);
}

static void print_field(const char *name, uint32_t value)
{
    console_write(name);
    console_write_u32(value);
}

static void print_record(const char *tag, const boot_record_t *record)
{
    console_write(tag);
    print_field(" boot=", record->boot);
    print_field(" bits=", record->fail_bits);
    print_field(" fails=", record->fail_count);
    print_field(" a=", record->log_a_newest);
    print_field("/", record->log_a_count);
    print_field(" b=", record->log_b_newest);
    print_field("/", record->log_b_count);
    print_field(" g=", record->gen_a);
    print_field(" h=", record->gen_b);
    print_field(" na=", record->nvram_a_result);
    print_field("/", record->nvram_a_health);
    print_field(" nb=", record->nvram_b_result);
    print_field("/", record->nvram_b_health);
    print_field(" un=", record->unstable_bytes);
    print_field(" ms=", record->verify_ms);
    print_field(" werr=", write_error_count);
    print_field(" any=", record->fail_bits_any);
    print_field(" first=", record->first_fail_boot);
    print_field(" last=", record->last_fail_boot);
    print_field(" bkp=", record->has_backup);
    print_field(" rst=", record->reset_flags);
    print_field(" fp=", record->flash_por);
    print_field(" fpm=", record->flash_marker_ok);
    console_write("\r\n");
}

static void print_boot_line(const char *tag)
{
    print_record(tag, &boot_state);
}

/* Onaylanan son degerler (yedek register) Flash'ta bulunmali. */
static bool has_lost_confirmed(const boot_record_t *now)
{
    const uint32_t log_a_next = backup_read(BKP_LOG_A_INDEX);
    const uint32_t log_b_next = backup_read(BKP_LOG_B_INDEX);
    const uint32_t gen_a      = backup_read(BKP_GEN_A_INDEX);
    const uint32_t gen_b      = backup_read(BKP_GEN_B_INDEX);
    const uint32_t have_a     = (now->log_a_count > 0U) ? (now->log_a_newest + 1U) : 0U;
    const uint32_t have_b     = (now->log_b_count > 0U) ? (now->log_b_newest + 1U) : 0U;

    /* Onaylanmamis (kesilen) son kayit da kalabilir: nesil en fazla bir ileride. */
    return (have_a < log_a_next) || (have_b < log_b_next) ||
           (now->gen_a < gen_a) || (now->gen_a > (gen_a + 1U)) ||
           (now->gen_b < gen_b) || (now->gen_b > (gen_b + 1U));
}

static void save_backup(void)
{
    backup_write(BKP_LOG_A_INDEX, next_counter_a);
    backup_write(BKP_LOG_B_INDEX, next_counter_b);
    backup_write(BKP_GEN_A_INDEX, boot_state.gen_a);
    backup_write(BKP_GEN_B_INDEX, boot_state.gen_b);
    backup_write(BKP_MAGIC_INDEX, BKP_MAGIC);
}

void bist_verify_boot(void)
{
    const uint32_t     start_ms     = board_ms();
    const log_config_t a_config     = make_config(AREA_LOG_A, LOG_A_SECTORS, LOG_A_PAYLOAD);
    const log_config_t b_config     = make_config(AREA_LOG_B, LOG_B_SECTORS, LOG_B_PAYLOAD);
    const log_config_t res_config   = make_config(AREA_RESULT, RESULT_SECTORS, (uint32_t)sizeof(boot_record_t));
    boot_record_t      prev         = {0};
    bool               has_prev     = false;
    uint32_t           bits         = 0U;

    /* Veri sayfasi tVSL: VCC'den CS dusuk olana kadar en az 70 us. */
    board_delay_ms(BOOT_SETTLE_MS);

    /* Kesintinin Flash'i da sifirladigi buradan anlasilir: isaret
     * duruyorsa Flash enerjili kalmistir ve kesinti eksiktir. */
    boot_state.reset_flags = board_reset_flags();
    boot_state.flash_por   = ((flash_read_status3() & SR3_DRV_MASK) == 0U) ? 1U : 0U;
    flash_write_volatile_status3(SR3_POWER_MARKER);
    boot_state.flash_marker_ok = ((flash_read_status3() & SR3_DRV_MASK) == SR3_POWER_MARKER) ? 1U : 0U;

    if ((log_init(&result_log, &res_config) != LOG_OK) ||
        (log_read_newest(&result_log, &prev, sizeof(prev), &has_prev) != LOG_OK)) {
        bits |= FAIL_RESULT_LOG;
        has_prev = false;
    }

    bits |= verify_log(&log_a, &a_config, FAIL_LOG_A_READ, FAIL_LOG_A_DATA,
                       &boot_state.log_a_newest, &boot_state.log_a_count);
    bits |= verify_log(&log_b, &b_config, FAIL_LOG_B_READ, FAIL_LOG_B_DATA,
                       &boot_state.log_b_newest, &boot_state.log_b_count);

    init_nvram_block(&nvram_a, NVRAM_A_ID, nvram_a_data, nvram_a_defaults, NVRAM_A_SIZE, AREA_NVRAM_A);
    init_nvram_block(&nvram_b, NVRAM_B_ID, nvram_b_data, nvram_b_defaults, NVRAM_B_SIZE, AREA_NVRAM_B);

    if (!verify_nvram(&nvram_a, &boot_state.nvram_a_result, &boot_state.nvram_a_health, &boot_state.gen_a)) {
        bits |= FAIL_NVRAM_A;
    }

    if (!verify_nvram(&nvram_b, &boot_state.nvram_b_result, &boot_state.nvram_b_health, &boot_state.gen_b)) {
        bits |= FAIL_NVRAM_B;
    }

    if (has_prev && has_regressed(&prev, &boot_state)) {
        bits |= FAIL_REGRESSION;
    }

    boot_state.has_backup = (backup_read(BKP_MAGIC_INDEX) == BKP_MAGIC) ? 1U : 0U;

    if ((boot_state.has_backup != 0U) && has_lost_confirmed(&boot_state)) {
        bits |= FAIL_CONFIRMED_LOST;
    }

    boot_state.unstable_bytes = check_read_stability();

    if (boot_state.unstable_bytes != 0U) {
        bits |= FAIL_UNSTABLE_READ;
    }

    boot_state.boot       = has_prev ? (prev.boot + 1U) : 1U;
    boot_state.fail_count = (has_prev ? prev.fail_count : 0U) + ((bits != 0U) ? 1U : 0U);
    boot_state.fail_bits  = bits;
    boot_state.verify_ms  = board_ms() - start_ms;
    boot_state.fail_bits_any   = (has_prev ? prev.fail_bits_any : 0U) | bits;
    boot_state.first_fail_boot = has_prev ? prev.first_fail_boot : 0U;
    boot_state.last_fail_boot  = has_prev ? prev.last_fail_boot : 0U;

    if (bits != 0U)
    {
        boot_state.last_fail_boot = boot_state.boot;

        if (boot_state.first_fail_boot == 0U) {
            boot_state.first_fail_boot = boot_state.boot;
        }
    }

    next_counter_a = (boot_state.log_a_count > 0U) ? (boot_state.log_a_newest + 1U) : 0U;
    next_counter_b = (boot_state.log_b_count > 0U) ? (boot_state.log_b_newest + 1U) : 0U;
    current_gen_a  = boot_state.gen_a;
    current_gen_b  = boot_state.gen_b;

    /* Hatada yedek guncellenmez: kayip sonraki acilislarda da gorunur. */
    if (bits == 0U) {
        save_backup();
    }

    if (log_write(&result_log, &boot_state) != LOG_OK) {
        boot_state.fail_bits |= FAIL_RESULT_LOG;
    }

    print_boot_line("R");
}

static void print_op_stats(const char *name, flash_op_t op)
{
    const flash_op_stats_t *entry      = flash_get_stats(op);
    const uint32_t          cycles_us  = BOARD_CPU_HZ / 1000000UL;
    const uint32_t          count      = (entry->count == 0U) ? 1U : entry->count;
    const uint64_t          polls      = (entry->polls_sum == 0U) ? 1U : entry->polls_sum;

    console_write(name);
    print_field(" n=", entry->count);
    print_field(" min_us=", entry->cycles_min / cycles_us);
    /* Guvenli: ortalama tek islemin cevrim sayisidir, 32 bite sigar. */
    print_field(" avg_us=", (uint32_t)(entry->cycles_sum / count) / cycles_us);
    print_field(" max_us=", entry->cycles_max / cycles_us);
    print_field(" polls_max=", entry->polls_max);
    /* Guvenli: bir okuma birkac yuz cevrimdir; ns degeri 32 bite sigar. */
    print_field(" poll_ns=", (uint32_t)((entry->cycles_sum * 1000ULL) / polls / cycles_us));
    print_field(" timeouts=", entry->timeout_count);
    console_write("\r\n");
}

static void print_all_stats(const char *tag)
{
    static const char *const names[FLASH_OP_COUNT] = { " pp", " e4k", " e32k", " e64k" };

    for (size_t op = 0U; op < (size_t)FLASH_OP_COUNT; op++)
    {
        console_write(tag);
        /* Guvenli: op FLASH_OP_COUNT'tan kucuktur. */
        print_op_stats(names[op], (flash_op_t)op);
    }
}

/* Bolgeyi 0x00 ile doldurur; silme suresi dolu hucrelerle olculur.
 * Bos bolgeyi silmek cipte cok daha kisa surer ve gercek sureyi gostermez. */
static void fill_zero(uint32_t addr, uint32_t len)
{
    static uint8_t zeros[SPI_FLASH_PAGE_SIZE];

    (void)memset(zeros, 0, sizeof(zeros));

    for (uint32_t offset = 0U; offset < len; offset += SPI_FLASH_PAGE_SIZE) {
        (void)flash_program(addr + offset, zeros, sizeof(zeros));
    }
}

static void measure_erase(const char *tag, flash_op_t op, uint32_t addr, uint32_t size, uint32_t count)
{
    for (uint32_t i = 0U; i < count; i++)
    {
        const uint32_t block = addr + (i * size);

        fill_zero(block, size);
        flash_reset_stats_for(op);
        (void)flash_erase(op, block);
        console_write(tag);
        print_op_stats(" ", op);
    }
}

/* Urun verisine dokunmayan karalama alaninda her islem turunu olcer.
 * Her silmeden once bolge doldurulur; sonuc her islem icin ayri yazilir. */
static void measure_timing(void)
{
    static const uint32_t block64_count = 4U;
    static const uint32_t block32_count = 4U;
    static const uint32_t sector_count  = 8U;
    static const uint32_t page_count    = 64U;
    static uint8_t        page[SPI_FLASH_PAGE_SIZE];
    const uint32_t        block32_addr  = AREA_SCRATCH + (block64_count * 0x10000UL);
    const uint32_t        sector_addr   = block32_addr + (block32_count * 0x8000UL);

    measure_erase("M e64k", FLASH_OP_ERASE_64K, AREA_SCRATCH, 0x10000UL, block64_count);
    measure_erase("M e32k", FLASH_OP_ERASE_32K, block32_addr, 0x8000UL, block32_count);
    measure_erase("M e4k", FLASH_OP_ERASE_4K, sector_addr, SPI_FLASH_SECTOR_SIZE, sector_count);

    flash_reset_stats_for(FLASH_OP_PROGRAM);

    for (uint32_t i = 0U; i < page_count; i++)
    {
        build_record(page, sizeof(page), i, 0U);
        (void)flash_program(sector_addr + (i * SPI_FLASH_PAGE_SIZE), page, sizeof(page));
    }

    console_write("M pp");
    print_op_stats(" ", FLASH_OP_PROGRAM);
    flash_reset_stats();
}

static void clear_test_area(void)
{
    console_write("X test bolgesi siliniyor\r\n");
    backup_write(BKP_MAGIC_INDEX, 0U);

    for (uint32_t addr = AREA_LOG_A; addr < AREA_TEST_END; addr += SPI_FLASH_SECTOR_SIZE) {
        (void)flash_erase(FLASH_OP_ERASE_4K, addr);
    }

    NVIC_SystemReset();
}

static void dump_visit(const void *payload, uint32_t payload_size, uint32_t seq, void *user_ctx)
{
    boot_record_t record   = {0};
    uint32_t     *shown    = (uint32_t *)user_ctx;

    (void)seq;

    if (payload_size == sizeof(record))
    {
        (void)memcpy(&record, payload, sizeof(record));

        if (record.fail_bits != 0U)
        {
            print_record("F", &record);
            (*shown)++;
        }
    }
}

/* Sonuc gunlugundeki hatali acilislari ve son ozeti yazar. Halka yalniz
 * son acilislari tutar; toplam sayilar her kayitta birikir. */
static void dump_results(void)
{
    uint32_t shown = 0U;

    (void)log_read_all(&result_log, dump_visit, &shown);
    print_field("D hatali_kayit=", shown);
    console_write("\r\n");
    print_record("D", &boot_state);
}

static void handle_command(void)
{
    char command = '\0';

    if (!console_read_char(&command)) {
        return;
    }

    switch (command)
    {
        case 'm':
            measure_timing();
        break;

        case 'c':
            clear_test_area();
        break;

        case 'r':
            dump_results();
        break;

        default:
            /* Bilinmeyen karakterler yok sayilir. */
        break;
    }
}

static void report_write(const char *tag, uint32_t value, bool is_ok)
{
    if (is_ok) {
        console_write(tag);
    } else {
        write_error_count++;
        console_write("E ");
        console_write(tag);
    }

    console_write_u32(value);
    console_write("\r\n");
}

static void write_log(log_ctx_t *ctx, const char *tag, uint32_t *counter, size_t payload_size,
                      uint32_t backup_index)
{
    uint8_t payload[LOG_MAX_PAYLOAD_SIZE];

    build_record(payload, payload_size, *counter, boot_state.boot);

    const bool is_ok = (log_write(ctx, payload) == LOG_OK);

    if (is_ok) {
        backup_write(backup_index, *counter + 1U);
    }

    report_write(tag, *counter, is_ok);
    /* Hata olsa da sayac ilerler: yarim kalan kayit ayni sayacla tekrar yazilmaz. */
    (*counter)++;
}

static void save_block(nvram_t *block, uint8_t *candidate, const char *tag, uint32_t *gen,
                       uint32_t backup_index)
{
    const uint32_t next_gen = *gen + 1U;

    build_record(candidate, block->size, next_gen, boot_state.boot);

    const bool is_ok = (nvram_save(block, candidate) == NVRAM_OK);

    if (is_ok)
    {
        *gen = next_gen;
        backup_write(backup_index, next_gen);
    }

    report_write(tag, next_gen, is_ok);
}

/* Hatali acilista test bolgesine yazilmaz; Flash icerigi incelenebilir
 * kalir. Komutlar ('r', 'm', 'c') calismaya devam eder. */
static _Noreturn void halt_on_failure(void)
{
    uint32_t last_ms = board_ms();

    for (;;)
    {
        if ((board_ms() - last_ms) >= HALT_REPORT_MS)
        {
            last_ms = board_ms();
            print_boot_line("HALT");
        }

        handle_command();
    }
}

_Noreturn void bist_run_workload(void)
{
    uint32_t op = 0U;

    if (boot_state.fail_bits != 0U) {
        halt_on_failure();
    }

    for (;;)
    {
        op++;
        write_log(&log_a, "A", &next_counter_a, LOG_A_PAYLOAD, BKP_LOG_A_INDEX);

        if ((op % LOG_B_EVERY_OPS) == 0U) {
            write_log(&log_b, "B", &next_counter_b, LOG_B_PAYLOAD, BKP_LOG_B_INDEX);
        }

        if ((op % NVRAM_A_EVERY_OPS) == 0U) {
            save_block(&nvram_a, nvram_a_candidate, "G", &current_gen_a, BKP_GEN_A_INDEX);
        }

        if ((op % NVRAM_B_EVERY_OPS) == 0U) {
            save_block(&nvram_b, nvram_b_candidate, "H", &current_gen_b, BKP_GEN_B_INDEX);
        }

        if ((op % STATUS_EVERY_OPS) == 0U) {
            print_boot_line("S");
        }

        if ((op % STATS_EVERY_OPS) == 0U) {
            print_all_stats("T");
        }

        handle_command();
    }
}

/*** end of file ***/
