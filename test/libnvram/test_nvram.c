/*
 * test_nvram.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * NVRAM kutuphanesi: acilis karar tablosu, kayit kilidi, enerji kesintisi,
 * okuma ve yazma hatalari, surum uyusmazligi ve yazma hizalamasi.
 */

#include "unity.h"

#include "nvram.h"
#include "nor_flash_model.h"
#include "crc32.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("nvram.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("nor_flash_model.c")

#define BLOCK_ID           7U
#define BLOCK_ADDR         0x2000U
#define SLOT_SIZE          0x1000U
#define DATA_LEN           8U
#define MAX_DATA_LEN       300U
#define RECORD_MAGIC       UINT32_C(0x4D52564E)
#define RECORD_COMMIT      UINT32_C(0x5AA5C33C)
#define HEADER_LEN         16U
#define RECORD_CRC_LEN     4U
#define OLD_SEED          0x10U
#define NEW_SEED           0x40U
#define DEFAULT_SEED       0xD0U
#define FILL_SEED          0xA5U

static uint8_t ram_image[MAX_DATA_LEN];
static uint8_t default_image[MAX_DATA_LEN];
static uint8_t candidate[MAX_DATA_LEN];
static nvram_t block;

/* ------------------------------------------------------------------ */
/* Yardimcilar                                                        */
/* ------------------------------------------------------------------ */

static void fill_pattern(uint8_t *buffer, uint32_t len, uint8_t seed)
{
    for (uint32_t i = 0U; i < len; i++) {
        buffer[i] = (uint8_t)(seed + (uint8_t)i);
    }
}

static bool has_pattern(const uint8_t *buffer, uint32_t len, uint8_t seed)
{
    for (uint32_t i = 0U; i < len; i++)
    {
        if (buffer[i] != (uint8_t)(seed + (uint8_t)i)) {
            return false;
        }
    }

    return true;
}

static void configure(uint16_t version, uint32_t size, uint32_t slot_size)
{
    TEST_ASSERT_TRUE_MESSAGE(size <= MAX_DATA_LEN, "Test tamponlari bu boyut icin kucuk");

    block = (nvram_t)
    {
        .id         = BLOCK_ID,
        .version    = version,
        .data       = ram_image,
        .defaults   = default_image,
        .size       = size,
        .flash_addr = BLOCK_ADDR,
        .slot_size  = slot_size,
        .port       = nor_model_port(),
    };

    fill_pattern(default_image, MAX_DATA_LEN, DEFAULT_SEED);
    (void)memset(ram_image, FILL_SEED, sizeof(ram_image));
}

/* Acilisi taklit eder: kullanici alanlari ayni, kutuphane alanlari sifir. */
static nvram_result_t reload(void)
{
    configure(block.version, block.size, block.slot_size);

    return nvram_load(&block);
}

static nvram_result_t save_pattern(uint8_t seed)
{
    fill_pattern(candidate, block.size, seed);

    return nvram_save(&block, candidate);
}

static bool ram_has(uint8_t seed)
{
    return has_pattern(ram_image, block.size, seed);
}

static uint32_t total_writes(void)
{
    const nor_model_counters_t counters = nor_model_get_counters();

    return counters.program_calls + counters.erase_calls;
}

static void assert_no_violations(void)
{
    const nor_model_violations_t violations = nor_model_get_violations();

    TEST_ASSERT_EQUAL_UINT32(0U, violations.out_of_range);
    TEST_ASSERT_EQUAL_UINT32(0U, violations.unaligned);
    TEST_ASSERT_EQUAL_UINT32(0U, violations.page_crossed);
    TEST_ASSERT_EQUAL_UINT32(0U, violations.double_program);
}

static void assert_no_flash_write(void)
{
    TEST_ASSERT_EQUAL_UINT32(0U, total_writes());
}

/* Belge bolum 7'deki bicimle (write_align = 1) ham kaydi kurar; uzunlugu doner. */
static uint32_t build_raw_record(uint8_t *record, uint16_t version, uint32_t sequence, uint8_t seed)
{
    const uint32_t len    = block.size;
    const uint32_t fields[] = { RECORD_MAGIC, (uint32_t)BLOCK_ID | ((uint32_t)version << 16U), len, sequence };
    uint32_t       pos    = 0U;

    for (uint32_t field = 0U; field < 4U; field++)
    {
        for (uint32_t i = 0U; i < 4U; i++) {
            record[pos++] = (uint8_t)((fields[field] >> (8U * i)) & 0xFFU);
        }
    }

    fill_pattern(&record[pos], len, seed);
    pos += len;

    /* Guvenli: CRC-32 sonucu 32 bite sigar. */
    const uint32_t crc = (uint32_t)crc32_finalize(crc32_update(crc32_init(), record, pos));

    for (uint32_t i = 0U; i < 4U; i++)
    {
        record[pos + i]      = (uint8_t)((crc >> (8U * i)) & 0xFFU);
        record[pos + 4U + i] = (uint8_t)((RECORD_COMMIT >> (8U * i)) & 0xFFU);
    }

    return pos + 8U;
}

static void write_raw_record(uint32_t addr, uint16_t version, uint32_t sequence, uint8_t seed)
{
    uint8_t        record[HEADER_LEN + MAX_DATA_LEN + 8U];
    const uint32_t len = build_raw_record(record, version, sequence, seed);

    for (uint32_t i = 0U; i < len; i++) {
        nor_model_poke(addr + i, record[i]);
    }
}

void setUp(void)
{
    nor_model_reset(SLOT_SIZE, 256U, 1U);
    configure(1U, DATA_LEN, SLOT_SIZE);
}

void tearDown(void)
{
}

/* ------------------------------------------------------------------ */
/* Acilis                                                             */
/* ------------------------------------------------------------------ */

void test_load_empty_flash_loads_defaults_without_writing(void)
{
    TEST_ASSERT_EQUAL_INT(NVRAM_DEFAULTS_LOADED, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_NOT_PERSISTED, nvram_get_health(&block));
    TEST_ASSERT_TRUE(nvram_can_save(&block));
    assert_no_flash_write();
}

void test_save_then_reload_returns_saved_data_with_two_copies(void)
{
    (void)nvram_load(&block);

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    assert_no_flash_write();
}

void test_record_format_matches_specification(void)
{
    uint8_t        expected[HEADER_LEN + MAX_DATA_LEN + 8U];
    const uint32_t len = build_raw_record(expected, 1U, 1U, NEW_SEED);

    (void)nvram_load(&block);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));

    for (uint32_t i = 0U; i < len; i++)
    {
        TEST_ASSERT_EQUAL_HEX8(expected[i], nor_model_peek(BLOCK_ADDR + i));
        TEST_ASSERT_EQUAL_HEX8(expected[i], nor_model_peek(BLOCK_ADDR + SLOT_SIZE + i));
    }

    TEST_ASSERT_EQUAL_HEX8(0xFFU, nor_model_peek(BLOCK_ADDR + len));
}

/* Surum uyusmazliginda korunacak kaydi ve slot iceriklerini tanimlar. */
typedef struct
{
    uint16_t    a_version;      /* 0: slot bos. */
    uint32_t    a_sequence;
    uint8_t     a_seed;
    uint16_t    b_version;      /* 0: slot bos. */
    uint32_t    b_sequence;
    uint8_t     b_seed;
    uint16_t    firmware_version;
    uint16_t    kept_version;   /* En yeni commit'li kaydin surumu. */
    uint8_t     kept_seed;
} version_case_t;

static void prepare_version_case(const version_case_t *test_case)
{
    nor_model_reset(SLOT_SIZE, 256U, 1U);
    configure(test_case->firmware_version, DATA_LEN, SLOT_SIZE);

    if (test_case->a_version != 0U) {
        write_raw_record(BLOCK_ADDR, test_case->a_version, test_case->a_sequence, test_case->a_seed);
    }

    if (test_case->b_version != 0U) {
        write_raw_record(BLOCK_ADDR + SLOT_SIZE, test_case->b_version, test_case->b_sequence, test_case->b_seed);
    }

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_VERSION, nvram_load(&block));
    nor_model_clear_faults();
}

/* restore_defaults her yazma adiminda kesilir. Acilista ya varsayilanlar
 * kalici olmalidir ya da en yeni eski kayit kendi surumuyle okunabilmelidir. */
static void run_restore_cut_matrix(const version_case_t *test_case)
{
    prepare_version_case(test_case);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_restore_defaults(&block));
    const uint32_t writes_per_restore = total_writes();
    bool           has_seen_defaults  = false;

    for (uint32_t cut = 0U; cut <= writes_per_restore; cut++)
    {
        prepare_version_case(test_case);
        nor_model_cut_power_after(cut);
        (void)nvram_restore_defaults(&block);
        assert_no_violations();
        nor_model_clear_faults();

        configure(test_case->firmware_version, DATA_LEN, SLOT_SIZE);

        if (nvram_load(&block) == NVRAM_OK)
        {
            TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
            has_seen_defaults = true;
        }
        else
        {
            TEST_ASSERT_FALSE_MESSAGE(has_seen_defaults, "Varsayilanlar goruldukten sonra eski kayit geri geldi");
            configure(test_case->kept_version, DATA_LEN, SLOT_SIZE);
            TEST_ASSERT_EQUAL_INT_MESSAGE(NVRAM_OK, nvram_load(&block), "En yeni eski kayit kayboldu");
            TEST_ASSERT_TRUE(ram_has(test_case->kept_seed));
        }
    }

    TEST_ASSERT_TRUE(has_seen_defaults);
}

void test_restore_power_cut_keeps_only_copy_in_a(void)
{
    const version_case_t test_case = { 1U, 5U, OLD_SEED, 0U, 0U, 0U, 2U, 1U, OLD_SEED };

    run_restore_cut_matrix(&test_case);
}

void test_restore_power_cut_keeps_only_copy_in_b(void)
{
    const version_case_t test_case = { 0U, 0U, 0U, 1U, 5U, OLD_SEED, 2U, 1U, OLD_SEED };

    run_restore_cut_matrix(&test_case);
}

void test_restore_power_cut_keeps_newer_version_in_a(void)
{
    const version_case_t test_case = { 2U, 2U, NEW_SEED, 1U, 1U, OLD_SEED, 1U, 2U, NEW_SEED };

    run_restore_cut_matrix(&test_case);
}

void test_failed_restore_after_version_mismatch_keeps_state(void)
{
    const version_case_t test_case = { 1U, 5U, OLD_SEED, 0U, 0U, 0U, 2U, 1U, OLD_SEED };

    prepare_version_case(&test_case);
    nor_model_fail_erase_at(1U);

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, nvram_restore_defaults(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_NOT_PERSISTED, nvram_get_health(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(NEW_SEED));

    configure(1U, DATA_LEN, SLOT_SIZE);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_restore_power_cut_keeps_newer_version_in_b(void)
{
    const version_case_t test_case = { 1U, 1U, OLD_SEED, 2U, 2U, NEW_SEED, 1U, 2U, NEW_SEED };

    run_restore_cut_matrix(&test_case);
}

void test_both_copies_corrupt_returns_corrupt_and_allows_save(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_poke(BLOCK_ADDR + HEADER_LEN, 0x00U);
    nor_model_poke(BLOCK_ADDR + SLOT_SIZE + HEADER_LEN, 0x00U);
    nor_model_clear_faults();

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_CORRUPT, reload());
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_NOT_PERSISTED, nvram_get_health(&block));
    TEST_ASSERT_TRUE(nvram_can_save(&block));
    assert_no_flash_write();

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_one_corrupt_copy_is_repaired_at_load(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_poke(BLOCK_ADDR + HEADER_LEN, 0x00U);
    nor_model_clear_faults();

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    TEST_ASSERT_NOT_EQUAL(0U, total_writes());

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    assert_no_flash_write();
}

void test_record_of_other_block_id_is_not_accepted(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_clear_faults();

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.id = BLOCK_ID + 1U;

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_CORRUPT, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    assert_no_flash_write();
}

/* ------------------------------------------------------------------ */
/* Kayit kilidi                                                       */
/* ------------------------------------------------------------------ */

void test_block_not_loaded_rejects_save_and_restore(void)
{
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_UNKNOWN, nvram_get_health(&block));
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_FALSE(nvram_can_save(NULL));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, nvram_restore_defaults(&block));
    assert_no_flash_write();
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_UNKNOWN, nvram_get_health(NULL));
}

void test_save_rejects_ram_image_as_candidate(void)
{
    (void)nvram_load(&block);
    ram_image[0] = 0x00U;

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_PARAM, nvram_save(&block, ram_image));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_PARAM, nvram_save(&block, NULL));
    assert_no_flash_write();
}

void test_unchanged_candidate_is_not_written(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_clear_faults();

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    assert_no_flash_write();
}

/* ------------------------------------------------------------------ */
/* Enerji kesintisi                                                   */
/* ------------------------------------------------------------------ */

/* Her yazma adimindan sonra keser; acilista ya eski ya yeni veri olmalidir. */
static void save_old_record(bool is_single_copy)
{
    if (is_single_copy) {
        nor_model_fail_erase_at(2U);
    }

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
}

static void run_power_cut_matrix(bool has_old_record, bool is_single_copy)
{
    (void)nvram_load(&block);

    if (has_old_record) {
        save_old_record(is_single_copy);
    }

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    const uint32_t writes_per_save = total_writes();
    bool           has_seen_new    = false;

    for (uint32_t cut = 0U; cut <= writes_per_save; cut++)
    {
        nor_model_reset(block.port->erase_size, block.port->program_size, block.port->write_align);
        configure(block.version, block.size, block.slot_size);
        (void)nvram_load(&block);

        if (has_old_record) {
            save_old_record(is_single_copy);
        }

        nor_model_cut_power_after(cut);
        (void)save_pattern(NEW_SEED);
        nor_model_clear_faults();

        const nvram_result_t result = reload();

        if (ram_has(NEW_SEED))
        {
            TEST_ASSERT_EQUAL_INT(NVRAM_OK, result);
            has_seen_new = true;
        }
        else if (has_old_record)
        {
            TEST_ASSERT_FALSE_MESSAGE(has_seen_new, "Yeni veri goruldukten sonra eski veri geri geldi");
            TEST_ASSERT_TRUE(ram_has(OLD_SEED));
            TEST_ASSERT_EQUAL_INT(NVRAM_OK, result);
        }
        else
        {
            TEST_ASSERT_FALSE(has_seen_new);
            TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
            TEST_ASSERT_TRUE((result == NVRAM_DEFAULTS_LOADED) || (result == NVRAM_ERR_CORRUPT));
        }

        assert_no_violations();

        nor_model_clear_faults();
        (void)reload();
        TEST_ASSERT_TRUE((nvram_get_health(&block) == NVRAM_HEALTH_REDUNDANT) ||
                         (nvram_get_health(&block) == NVRAM_HEALTH_NOT_PERSISTED));
    }

    TEST_ASSERT_TRUE(has_seen_new);
}

void test_power_cut_at_every_write_keeps_old_or_new_data(void)
{
    run_power_cut_matrix(true, false);
}

void test_power_cut_during_first_save_keeps_defaults_or_new_data(void)
{
    run_power_cut_matrix(false, false);
}

void test_power_cut_when_only_one_copy_is_valid(void)
{
    run_power_cut_matrix(true, true);
}

void test_power_cut_at_every_write_with_16_byte_write_unit(void)
{
    nor_model_reset(SLOT_SIZE, 256U, 16U);
    configure(1U, 7U, SLOT_SIZE);
    run_power_cut_matrix(true, false);
}

/* ------------------------------------------------------------------ */
/* Yarida kalan silme ve programlama                                  */
/* ------------------------------------------------------------------ */

#define TEAR_SEED_COUNT    16U
#define TEAR_RELOADS       3U
#define TEAR_SEED_BASE     UINT32_C(0x1234)
#define TEAR_SEED_STEP     UINT32_C(0x9E37)
#define REPAIR_PERMILLE    500U
/* Bir kopyanin yazimindaki silme ve programlama sayisinin ust siniri. */
#define SLOT_WRITES_MAX    8U

/* Dusuk oranlar silmenin basini taklit eder: baslik ve commit cogunlukla
 * saglam kalir, verinin birkac biti degisir; bu durumu yalniz CRC yakalar. */
static const uint32_t tear_permilles[] = { 2U, 5U, 20U, 100U, 500U, 900U };

static uint32_t tear_seed(size_t index, uint32_t cut)
{
    return TEAR_SEED_BASE + ((uint32_t)index * TEAR_SEED_STEP) + cut;
}

/* Kesinti oncesi durumu kurar: bos Flash, istenirse eski kayit. */
static void prepare_before_tear(bool has_old_record, bool is_single_copy)
{
    nor_model_reset(block.port->erase_size, block.port->program_size, block.port->write_align);
    configure(block.version, block.size, block.slot_size);
    (void)nvram_load(&block);

    if (has_old_record) {
        save_old_record(is_single_copy);
    }
}

/* Acilistan sonra RAM'deki veriyi siniflar: yeni, eski ya da varsayilan. */
static uint8_t loaded_seed(void)
{
    if (ram_has(NEW_SEED)) {
        return NEW_SEED;
    }

    if (ram_has(OLD_SEED)) {
        return OLD_SEED;
    }

    return ram_has(DEFAULT_SEED) ? DEFAULT_SEED : 0U;
}

/*
 * Kesintiden sonraki acilis. Model kesintiden sonra okuma hatasi birakmaz;
 * sonuc OK ise kayitli veri, digerlerinde varsayilan yuklenmis olmalidir.
 * Okuma hatasinda kaydin kilitlenmesi ayri testlerde sinanir.
 */
static nvram_result_t reload_after_cut(void)
{
    nor_model_clear_faults();
    const nvram_result_t result = reload();

    TEST_ASSERT_TRUE_MESSAGE((result == NVRAM_OK) || (result == NVRAM_DEFAULTS_LOADED) ||
                             (result == NVRAM_ERR_CORRUPT),
                             "Acilista beklenmeyen sonuc");
    if (result == NVRAM_OK) {
        TEST_ASSERT_TRUE_MESSAGE(!ram_has(DEFAULT_SEED), "OK sonucunda varsayilan veri");
    } else {
        TEST_ASSERT_TRUE_MESSAGE(ram_has(DEFAULT_SEED), "Hata sonucunda kayitli veri");
    }

    return result;
}

/*
 * Her yazma adimini yarida keser. Beklenti: acilista veri ya eski (ilk
 * kayitta varsayilan) ya yeni olur; yeni goruldukten sonraki adimlarda eski
 * geri gelmez. Eski gecerli kopya varsa ilk acilistaki sonuc sonraki
 * acilislarda degismez. Ilk kayitta gecerli kopya olmadigindan kararsiz
 * commit bir kez varsayilandan yeniye gecebilir; geri donemez.
 */
static void run_tear_matrix(bool has_old_record, bool is_single_copy, bool is_unstable)
{
    const uint8_t expected_old = has_old_record ? OLD_SEED : DEFAULT_SEED;

    prepare_before_tear(has_old_record, is_single_copy);
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    const uint32_t writes_per_save = total_writes();

    for (size_t p = 0U; p < (sizeof(tear_permilles) / sizeof(tear_permilles[0])); p++)
    {
        for (size_t s = 0U; s < TEAR_SEED_COUNT; s++)
        {
            bool has_seen_new = false;

            for (uint32_t cut = 0U; cut < writes_per_save; cut++)
            {
                prepare_before_tear(has_old_record, is_single_copy);
                nor_model_tear_power_after(cut, tear_permilles[p], tear_seed(s, cut), is_unstable);
                /* Donus degerine bakilmaz: gercek kesintide MCU da durur.
                 * Karar, sonraki acilista okunan veridir. */
                (void)save_pattern(NEW_SEED);
                TEST_ASSERT_TRUE(nor_model_is_power_cut());

                nvram_result_t result = reload_after_cut();
                uint8_t        seen   = loaded_seed();

                if (has_old_record) {
                    TEST_ASSERT_EQUAL_INT_MESSAGE(NVRAM_OK, result, "Gecerli eski kopya varken acilis basarisiz");
                }

                TEST_ASSERT_TRUE_MESSAGE((seen == NEW_SEED) || (seen == expected_old),
                                         "Acilista ne eski ne yeni veri var");
                if (seen == NEW_SEED) {
                    has_seen_new = true;
                } else {
                    TEST_ASSERT_FALSE_MESSAGE(has_seen_new, "Yeni veri goruldukten sonra eski veri geri geldi");
                }

                for (uint32_t boot = 1U; boot < TEAR_RELOADS; boot++)
                {
                    (void)reload_after_cut();
                    const uint8_t next = loaded_seed();
                    const bool    is_first_save_settling = !has_old_record && (seen == DEFAULT_SEED) &&
                                                           (next == NEW_SEED);

                    TEST_ASSERT_TRUE_MESSAGE((next == seen) || is_first_save_settling,
                                             "Sonraki acilista veri degisti");
                    seen = next;
                }

                nor_model_clear_faults();
                TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED + 1U));
                TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
                TEST_ASSERT_TRUE(ram_has(NEW_SEED + 1U));
                TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
            }
        }
    }
}

void test_torn_write_at_every_step_keeps_old_or_new_data(void)
{
    run_tear_matrix(true, false, false);
}

void test_torn_write_during_first_save_keeps_defaults_or_new_data(void)
{
    run_tear_matrix(false, false, false);
}

void test_torn_write_when_only_one_copy_is_valid(void)
{
    run_tear_matrix(true, true, false);
}

void test_torn_write_with_16_byte_write_unit(void)
{
    nor_model_reset(SLOT_SIZE, 256U, 16U);
    configure(1U, 7U, SLOT_SIZE);
    run_tear_matrix(true, false, false);
}

void test_torn_write_with_unstable_bits_gives_same_data_on_every_boot(void)
{
    run_tear_matrix(true, false, true);
}

void test_torn_first_save_with_unstable_bits_never_returns_to_defaults(void)
{
    run_tear_matrix(false, false, true);
}

/*
 * Kesinti olmadan tamamlanan ve NVRAM_OK ile bildirilen tek kopyali kayit,
 * sonraki acilistaki onarim sirasinda yarim kalan silme ile kaybolmamalidir.
 * Onarim yalniz eski kopyayi yeniden yazar; onaylanan kopyaya dokunmaz.
 */
static void run_repair_tear(bool is_unstable)
{
    for (size_t p = 0U; p < (sizeof(tear_permilles) / sizeof(tear_permilles[0])); p++)
    {
        for (size_t s = 0U; s < TEAR_SEED_COUNT; s++)
        {
            /* Her oran ve tohum icin onarim gercekten kesilmis olmali. */
            uint32_t repair_cuts = 0U;

            for (uint32_t cut = 0U; cut < (2U * SLOT_WRITES_MAX); cut++)
            {
                prepare_before_tear(true, false);
                nor_model_clear_faults();
                nor_model_fail_erase_at(2U);
                TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
                TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));

                nor_model_clear_faults();
                nor_model_tear_power_after(cut, tear_permilles[p], tear_seed(s, cut), is_unstable);
                (void)reload();
                if (nor_model_is_power_cut()) {
                    repair_cuts++;
                }

                for (uint32_t boot = 0U; boot < TEAR_RELOADS; boot++)
                {
                    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload_after_cut());
                    TEST_ASSERT_EQUAL_HEX8_MESSAGE(NEW_SEED, loaded_seed(), "Onaylanan tek kopya onarimda kayboldu");
                }
            }

            TEST_ASSERT_TRUE_MESSAGE(repair_cuts > 0U, "Onarim sirasinda kesinti hic gerceklesmedi");
        }
    }
}

void test_torn_repair_keeps_acknowledged_single_copy(void)
{
    run_repair_tear(false);
}

void test_torn_repair_with_unstable_bits_keeps_acknowledged_single_copy(void)
{
    run_repair_tear(true);
}

/*
 * Acik bulgu: commit'i kararsiz kalan kayit bir acilista gecerli okunur,
 * onarim eski kopyayi silerken enerji yeniden kesilir, sonraki acilista
 * commit gecersiz okunur. Iki gecerli kopya da gider ve varsayilanlar
 * yuklenir. Mevcut kayit bicimi "onaylanmis ama yedegi yazilamamis" kaydi
 * "commit'i tesadufen dogru okunmus" kayittan ayiramaz.
 */
void test_double_tear_during_repair_keeps_old_or_new_data(void)
{
    TEST_IGNORE_MESSAGE("Acik bulgu: art arda iki kesintide onarim gecerli kopyayi kaybettirebilir");

    prepare_before_tear(true, false);
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    const uint32_t writes_per_save = total_writes();

    for (size_t s = 0U; s < TEAR_SEED_COUNT; s++)
    {
        /* Her tohum icin onarim gercekten kesilmis olmali. */
        uint32_t repair_cuts = 0U;

        for (uint32_t cut = 0U; cut < writes_per_save; cut++)
        {
            for (uint32_t repair_cut = 0U; repair_cut < SLOT_WRITES_MAX; repair_cut++)
            {
                prepare_before_tear(true, false);
                nor_model_tear_power_after(cut, 900U, tear_seed(s, cut), true);
                (void)save_pattern(NEW_SEED);

                nor_model_clear_faults();
                nor_model_tear_power_after(repair_cut, REPAIR_PERMILLE, tear_seed(s, repair_cut) ^ cut, false);
                (void)reload();
                if (nor_model_is_power_cut()) {
                    repair_cuts++;
                }

                for (uint32_t boot = 0U; boot < TEAR_RELOADS; boot++)
                {
                    (void)reload_after_cut();
                    const uint8_t seen = loaded_seed();

                    TEST_ASSERT_TRUE_MESSAGE((seen == NEW_SEED) || (seen == OLD_SEED),
                                             "Iki kesintiden sonra gecerli veri kayboldu");
                }
            }
        }

        TEST_ASSERT_TRUE_MESSAGE(repair_cuts > 0U, "Onarim sirasinda kesinti hic gerceklesmedi");
    }
}

/*
 * Acik bulgu (ayni kok neden): yedek kopyanin commit'i kesintiyle kararsiz
 * kalir ve acilista gecerli okunur; iki kopya saglam sayilir (REDUNDANT).
 * Sonraki kayit once gercekten saglam olan kopyayi siler; programlama hata
 * verirse geriye yalniz kararsiz kopya kalir ve sonraki acilista
 * varsayilanlar yuklenir. Bir kez gecerli okunan commit kalici guvenilir
 * sayilir; mevcut bicim yarim commit'i ayirt edemez.
 */
void test_torn_backup_then_failed_save_keeps_confirmed_data(void)
{
    TEST_IGNORE_MESSAGE("Acik bulgu: kararsiz yedek commit ve ardindan yazma hatasi dogrulanmis veriyi gizleyebilir");

    prepare_before_tear(true, false);
    nor_model_tear_power_after(5U, 900U, 0x1239U, true);
    (void)save_pattern(NEW_SEED);
    TEST_ASSERT_TRUE(nor_model_is_power_cut());

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload_after_cut());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));

    nor_model_clear_faults();
    nor_model_fail_program_at(1U);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(NEW_SEED + 1U));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    assert_no_violations();

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT_MESSAGE(NVRAM_OK, reload(), "Dogrulanmis veri sonraki acilista yuklenemedi");
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
}

/* ------------------------------------------------------------------ */
/* Yazma hatalari                                                     */
/* ------------------------------------------------------------------ */

static uint32_t program_calls_per_slot(void)
{
    nor_model_clear_faults();
    (void)save_pattern(OLD_SEED);
    (void)save_pattern(NEW_SEED);
    const uint32_t calls = nor_model_get_counters().program_calls / 4U;

    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();

    return calls;
}

void test_first_copy_verify_failure_keeps_old_data(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();
    nor_model_drop_program_at(1U);

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(NEW_SEED));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
}

void test_first_copy_program_and_erase_errors_return_write_error(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);

    nor_model_clear_faults();
    nor_model_fail_program_at(1U);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(NEW_SEED));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));

    nor_model_clear_faults();
    nor_model_fail_erase_at(1U);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(NEW_SEED));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_repeated_write_failure_erases_same_slot_once_per_attempt_and_keeps_other_copy(void)
{
    /* Kesin yazma hatasi blogu kilitlemez: her yeni deneme ayni slotu bir kez
     * daha siler. Bozulan sektor boylece her denemede asinir; gecerli diger
     * kopya hic silinmez. Bu davranis bilinerek kabul edilmistir (A06). */
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);

    for (uint32_t attempt = 0U; attempt < 3U; attempt++)
    {
        nor_model_clear_faults();
        const nor_model_counters_t before = nor_model_get_counters();

        nor_model_drop_program_at(1U);
        TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(NEW_SEED));

        const nor_model_counters_t after = nor_model_get_counters();

        TEST_ASSERT_EQUAL_UINT32(1U, after.erase_calls - before.erase_calls);
        TEST_ASSERT_TRUE(nvram_can_save(&block));
        TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));
        TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    }

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_second_copy_failure_reports_single_copy_and_next_save_repairs(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();
    nor_model_fail_erase_at(2U);

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_NOT_EQUAL(0U, total_writes());
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
}

void test_commit_program_error_with_written_commit_is_success(void)
{
    (void)nvram_load(&block);
    const uint32_t calls = program_calls_per_slot();

    nor_model_fail_after_program_at(calls);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
}

/*
 * Commit programlamasi yazmadan hata doner. Geri okunan silinmis deger
 * commit'in yazilmadigini kanitlamaz (bkz. commit geri okuma testleri);
 * sonuc belirsizdir, kayit kilitlenir ve acilis eski kaydi bulur.
 */
void test_unwritten_commit_returns_uncertain_and_locks(void)
{
    (void)nvram_load(&block);
    const uint32_t calls = program_calls_per_slot();

    nor_model_fail_program_at(calls);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_UNCERTAIN, save_pattern(NEW_SEED));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));

    nor_model_clear_faults();
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, nvram_restore_defaults(&block));
    assert_no_flash_write();

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    TEST_ASSERT_TRUE(nvram_can_save(&block));
}

/* Commit adresine dokunan ilk basarili okumayi bir kez bozar; Flash'taki
 * deger degismez. Basarili donen ama yanlis bayt getiren okumayi taklit eder. */
typedef enum
{
    READ_FAULT_FLIP_BIT,   /* Ilk baytin bir biti cevrilir. */
    READ_FAULT_ERASED      /* Adresten okuma sonuna kadar 0xFF okunur. */
} read_fault_t;

static nvram_port_t faulty_read_port;
static uint32_t     read_fault_addr;
static read_fault_t read_fault;
static bool         has_pending_read_fault;

static bool read_with_fault(uint32_t addr, void *buffer, size_t len)
{
    if (!nor_model_port()->read(addr, buffer, len)) {
        return false;
    }

    if (has_pending_read_fault && (read_fault_addr >= addr) && ((read_fault_addr - addr) < len))
    {
        uint8_t     *bytes = buffer;
        const size_t start = read_fault_addr - addr;

        if (read_fault == READ_FAULT_FLIP_BIT) {
            bytes[start] ^= 0x01U;
        } else {
            (void)memset(&bytes[start], 0xFF, len - start);
        }

        has_pending_read_fault = false;
    }

    return true;
}

/* Okuma bozulmasini kurar. reload() portu yeniden NOR modeline baglar. */
static void use_faulty_read(uint32_t addr, read_fault_t fault)
{
    faulty_read_port       = *nor_model_port();
    faulty_read_port.read  = read_with_fault;
    read_fault_addr        = addr;
    read_fault             = fault;
    has_pending_read_fault = true;
    block.port             = &faulty_read_port;
}

/* write_align = 1 icin slotun commit adresi: baslik + veri + CRC. */
static uint32_t commit_addr(uint32_t slot)
{
    return BLOCK_ADDR + (slot * SLOT_SIZE) + HEADER_LEN + DATA_LEN + RECORD_CRC_LEN;
}

/*
 * Commit Flash'a yazilir ama geri okuma yanlis deger getirir. Yanlis deger
 * commit'in yazilmadigini kanitlamaz: sonuc belirsizdir ve kayit kilitlenir.
 * Kesin hata donseydi kayit acik kalir, sonraki acilis ise yeni kaydi
 * yuklerdi.
 */
static void check_commit_readback_fault(read_fault_t fault)
{
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();

    /* Iki kopya saglam: ilk yazilan A'dir. Dogrulama okumasi commit'e ulasmaz. */
    use_faulty_read(commit_addr(0U), fault);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_UNCERTAIN, save_pattern(NEW_SEED));
    TEST_ASSERT_FALSE_MESSAGE(has_pending_read_fault, "Commit geri okumasi bozulmadi");
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));

    nor_model_clear_faults();
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, nvram_restore_defaults(&block));
    assert_no_flash_write();

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_TRUE(nvram_can_save(&block));
}

void test_commit_readback_bit_error_returns_uncertain_and_locks(void)
{
    check_commit_readback_fault(READ_FAULT_FLIP_BIT);
}

void test_erased_commit_readback_returns_uncertain_and_locks(void)
{
    check_commit_readback_fault(READ_FAULT_ERASED);
}

void test_unreadable_first_commit_returns_uncertain_and_locks(void)
{
    (void)nvram_load(&block);
    (void)program_calls_per_slot();
    nor_model_clear_faults();
    (void)save_pattern(NEW_SEED);
    const uint32_t reads_per_slot = nor_model_get_counters().read_calls / 2U;

    nor_model_clear_faults();
    nor_model_fail_read_at(reads_per_slot);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_UNCERTAIN, save_pattern(OLD_SEED));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));

    nor_model_clear_faults();
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, nvram_restore_defaults(&block));
    assert_no_flash_write();

    /* Commit gercekte yazildi; acilis bunu kesinlestirir. */
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(nvram_can_save(&block));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
}

void test_unreadable_second_commit_reports_single_copy(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();
    (void)save_pattern(NEW_SEED);
    const uint32_t reads_per_slot = nor_model_get_counters().read_calls / 2U;

    nor_model_clear_faults();
    nor_model_fail_read_at(reads_per_slot * 2U);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));
}

/* ------------------------------------------------------------------ */
/* Okuma hatalari                                                     */
/* ------------------------------------------------------------------ */

void test_unreadable_copy_loads_other_copy_and_locks(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_clear_faults();
    nor_model_fail_reads_in(BLOCK_ADDR + SLOT_SIZE, BLOCK_ADDR + (2U * SLOT_SIZE));

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_READ, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, nvram_restore_defaults(&block));
    assert_no_flash_write();

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
}

void test_unreadable_slot_without_valid_copy_loads_defaults(void)
{
    nor_model_fail_reads_in(BLOCK_ADDR, BLOCK_ADDR + SLOT_SIZE);

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_READ, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_NOT_PERSISTED, nvram_get_health(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(NEW_SEED));
    assert_no_flash_write();
}

void test_read_error_while_loading_newest_copy_falls_back_and_locks(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_clear_faults();

    /* Siniflandirma okumalari gecer; A'nin veriyi RAM'e okuma cagrisi bozulur. */
    nor_model_fail_read_at(9U);
    const nvram_result_t result = reload();

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_READ, result);
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    assert_no_flash_write();
}

void test_data_changed_after_classification_is_not_accepted(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);
    nor_model_clear_faults();

    /* Siniflandirma her slotta 4 okuma yapar; 9. okuma A'nin veriyi RAM'e alisidir. */
    nor_model_flip_read_at(9U);

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_READ, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(OLD_SEED));
    assert_no_flash_write();
}

/*
 * Acik bulgu: A'da onaylanan yeni kayit, B'de eski kayit vardir (ikinci
 * kopya yazilamadi veya kesinti oldu). Acilista A'nin commit'i bir kez
 * yanlis okunur; B secilir ve onarim A'yi eski kayitla yeniden yazar.
 * Hatasiz sonraki acilista yeni veri artik yoktur. Yeniden okuma gecici
 * okuma hatasini yarim kalan islemin kararsiz hucrelerinden ayiramaz;
 * farkli okumada kilitlemek onarimi engeller ve blok bircok acilis boyunca
 * yazilamaz kalabilir. Ayni kok neden: bir kez okunan commit karar verir.
 */
void test_transient_commit_read_error_at_load_keeps_newer_copy(void)
{
    TEST_IGNORE_MESSAGE("Acik bulgu: acilistaki gecici okuma hatasi onarimla yeni kopyayi sildirebilir");

    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);
    nor_model_clear_faults();
    nor_model_fail_erase_at(2U);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));

    nor_model_clear_faults();
    configure(block.version, block.size, block.slot_size);
    use_faulty_read(commit_addr(0U), READ_FAULT_FLIP_BIT);
    (void)nvram_load(&block);
    TEST_ASSERT_FALSE_MESSAGE(has_pending_read_fault, "A'nin commit okumasi bozulmadi");

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE_MESSAGE(ram_has(NEW_SEED), "Onaylanan yeni veri onarimda kayboldu");
}

/* ------------------------------------------------------------------ */
/* Surum                                                              */
/* ------------------------------------------------------------------ */

void test_newer_record_of_other_version_is_preserved(void)
{
    configure(2U, DATA_LEN, SLOT_SIZE);
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);

    configure(1U, DATA_LEN, SLOT_SIZE);
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_VERSION, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_NOT_PERSISTED, nvram_get_health(&block));
    TEST_ASSERT_FALSE(nvram_can_save(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(OLD_SEED));
    assert_no_flash_write();

    configure(2U, DATA_LEN, SLOT_SIZE);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));

    configure(1U, DATA_LEN, SLOT_SIZE);
    (void)nvram_load(&block);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_restore_defaults(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_half_upgraded_block_follows_newest_record(void)
{
    configure(1U, DATA_LEN, SLOT_SIZE);
    (void)nvram_load(&block);
    (void)save_pattern(OLD_SEED);

    /* v2 varsayilanlari yalniz A'ya yazilir; B'de daha eski v1 kaydi kalir. */
    configure(2U, DATA_LEN, SLOT_SIZE);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_VERSION, nvram_load(&block));
    nor_model_clear_faults();
    nor_model_fail_erase_at(2U);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_restore_defaults(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_SINGLE_COPY, nvram_get_health(&block));

    configure(1U, DATA_LEN, SLOT_SIZE);
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_VERSION, nvram_load(&block));
    assert_no_flash_write();

    configure(2U, DATA_LEN, SLOT_SIZE);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
}

void test_size_change_is_treated_as_version_mismatch(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);

    configure(1U, DATA_LEN + 4U, SLOT_SIZE);
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_VERSION, nvram_load(&block));
    assert_no_flash_write();
}

void test_sequence_wrap_selects_newest_record(void)
{
    write_raw_record(BLOCK_ADDR, 1U, UINT32_C(0xFFFFFFFF), NEW_SEED);
    write_raw_record(BLOCK_ADDR + SLOT_SIZE, 1U, UINT32_C(0xFFFFFFFE), OLD_SEED);

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_load(&block));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));

    /* Yeni kayit sequence 1 alir (0 atlanir); yalniz ilk kopya yazilir. */
    nor_model_clear_faults();
    nor_model_fail_erase_at(2U);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_HEX8(0x01U, nor_model_peek(BLOCK_ADDR + 12U));

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(OLD_SEED));
}

void test_restore_defaults_saves_defaults(void)
{
    (void)nvram_load(&block);
    (void)save_pattern(NEW_SEED);

    TEST_ASSERT_EQUAL_INT(NVRAM_OK, nvram_restore_defaults(&block));
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(DEFAULT_SEED));
}

/* ------------------------------------------------------------------ */
/* Parametreler ve olcu                                               */
/* ------------------------------------------------------------------ */

static void assert_load_rejected(void)
{
    nor_model_clear_faults();
    (void)memset(ram_image, FILL_SEED, sizeof(ram_image));

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_PARAM, nvram_load(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_UNKNOWN, nvram_get_health(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_LOCKED, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().read_calls);
    TEST_ASSERT_EQUAL_HEX8(FILL_SEED, ram_image[0]);
    assert_no_flash_write();
}

void test_invalid_configuration_is_rejected_without_flash_access(void)
{
    static const nvram_port_t null_read_port = { 0 };

    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_PARAM, nvram_load(NULL));

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.id = 0U;
    assert_load_rejected();

    configure(1U, 0U, SLOT_SIZE);
    assert_load_rejected();

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.defaults = ram_image;
    assert_load_rejected();

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.flash_addr = BLOCK_ADDR + 1U;
    assert_load_rejected();

    configure(1U, DATA_LEN, SLOT_SIZE + 1U);
    assert_load_rejected();

    /* Kayit 51 bayt ek alan ister; 206 bayt 256 baytlik slota sigmaz. */
    nor_model_reset(256U, 64U, 1U);
    configure(1U, 256U - 50U, 256U);
    assert_load_rejected();
    nor_model_reset(SLOT_SIZE, 256U, 1U);

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.flash_addr = 0xFFFFF000U;
    assert_load_rejected();

    configure(1U, DATA_LEN, SLOT_SIZE);
    block.port = &null_read_port;
    assert_load_rejected();

    nor_model_reset(SLOT_SIZE, 256U, 3U);
    configure(1U, DATA_LEN, SLOT_SIZE);
    assert_load_rejected();

    /* Yazma birimi 0 veya 16'dan buyuk ikinin kuvveti olamaz. */
    static const uint32_t bad_aligns[] = { 0U, 32U };
    static nvram_port_t   bad_align_port;

    for (size_t i = 0U; i < (sizeof(bad_aligns) / sizeof(bad_aligns[0])); i++)
    {
        nor_model_reset(SLOT_SIZE, 256U, 1U);
        configure(1U, DATA_LEN, SLOT_SIZE);
        bad_align_port             = *nor_model_port();
        bad_align_port.write_align = bad_aligns[i];
        block.port                 = &bad_align_port;
        assert_load_rejected();
    }

    nor_model_reset(SLOT_SIZE, 100U, 8U);
    configure(1U, DATA_LEN, SLOT_SIZE);
    assert_load_rejected();
}

void test_largest_data_that_fits_slot_is_accepted(void)
{
    nor_model_reset(256U, 64U, 1U);
    configure(1U, 256U - 51U, 256U);

    TEST_ASSERT_EQUAL_INT(NVRAM_DEFAULTS_LOADED, nvram_load(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    assert_no_violations();
}

static void check_write_unit(uint32_t write_align)
{
    nor_model_reset(SLOT_SIZE, 256U, write_align);
    configure(1U, 7U, SLOT_SIZE);

    TEST_ASSERT_EQUAL_INT(NVRAM_DEFAULTS_LOADED, nvram_load(&block));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(OLD_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    assert_no_violations();

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_REDUNDANT, nvram_get_health(&block));
    assert_no_flash_write();
}

void test_seven_byte_data_with_8_byte_write_unit(void)
{
    check_write_unit(8U);
}

void test_seven_byte_data_with_16_byte_write_unit(void)
{
    check_write_unit(16U);
}

void test_small_erase_unit_and_page_split(void)
{
    nor_model_reset(256U, 16U, 1U);
    configure(1U, 300U, 512U);

    (void)nvram_load(&block);
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, save_pattern(NEW_SEED));
    TEST_ASSERT_EQUAL_UINT32(4U, nor_model_get_counters().erase_calls);
    assert_no_violations();

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL_INT(NVRAM_OK, reload());
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
}

/*** end of file ***/
