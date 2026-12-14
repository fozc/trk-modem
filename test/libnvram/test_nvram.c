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
#define OLD_SEED           0x10U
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

    nor_model_clear_faults();
    nor_model_fail_program_at(calls);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_WRITE, save_pattern(OLD_SEED));
    TEST_ASSERT_TRUE(ram_has(NEW_SEED));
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
