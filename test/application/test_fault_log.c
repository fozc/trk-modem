/*
 * test_fault_log.c
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Fider ariza gecmisi: libnvram bloklari uzerinde ekleme, sorgu, liste
 * sarmasi, yukleme hatalari ve F23/F24 regresyonlari. A/B kopya
 * algoritmasi libnvram testlerinde dogrulanir.
 */

#include "unity.h"

#include "fault_log.h"
#include "crc32.h"
#include "fault_log_platform_fake.h"
#include "libnvram/nvram.h"
#include "nor_flash_model.h"
#include "spi_flash_organization.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

TEST_SOURCE_FILE("fault_log.c")
TEST_SOURCE_FILE("nvram.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("nor_flash_model.c")
TEST_SOURCE_FILE("flash_storage_model.c")
TEST_SOURCE_FILE("fault_log_platform_fake.c")

/* NOR modeli NVRAM_BLOCKS_ADDR'i 0 adresine esler. Fider f'nin A slotu blok
 * (4 + f)'nin basinda, B slotu 4 KB sonradir. libnvram kaydi: 16 B baslik,
 * 1464 B veri, 4 B CRC (baslik + veri), ardindan commit. */
#define BLOCK_ADDR(feeder)      (((uint32_t)NVRAM_INDEX_FAULT_LOG_FIRST + (uint32_t)(feeder)) * NVRAM_BLOCK_SIZE)
#define SLOT_ADDR(feeder, copy) (BLOCK_ADDR(feeder) + ((uint32_t)(copy) * NVRAM_BLOCK_SLOT_SIZE))
#define HEADER_LEN              16U
#define HISTORY_LEN             1464U
#define RECORD_LEN              16U
#define LIST_LEN                (15U * RECORD_LEN)
#define PERMANENT_OFFSET        (3U * LIST_LEN)
#define INFO_OFFSET             15U

static char   shell_output[8192U];
static size_t shell_output_len;

void shell_putchr(int ch)
{
    TEST_ASSERT_TRUE(sizeof(shell_output) > (shell_output_len + 1U));
    shell_output[shell_output_len] = (char)ch;
    shell_output_len++;
    shell_output[shell_output_len] = '\0';
}

/* ELOG yerine cagri kaydi; kayit politikasi gercek elog.c ile ayrica sinanir. */
typedef struct
{
    uint16_t        block_id;
    nvram_result_t  result;
    nvram_health_t  previous_health;
    nvram_health_t  health;
} nvram_report_t;

#define MAX_REPORTS         16U
#define FEEDER_BLOCK_ID(f)  ((uint16_t)(16U + (f)))

static nvram_report_t   reports[MAX_REPORTS];
static size_t           report_count;

void elog_log_nvram_block(uint16_t block_id, nvram_result_t result, nvram_health_t previous_health,
                          nvram_health_t health)
{
    if (report_count < MAX_REPORTS) {
        reports[report_count] = (nvram_report_t){block_id, result, previous_health, health};
    }

    report_count++;
}

static void assert_report(size_t index, uint16_t block_id, nvram_result_t result,
                          nvram_health_t previous_health, nvram_health_t health)
{
    TEST_ASSERT_TRUE(index < report_count);
    TEST_ASSERT_EQUAL_UINT16(block_id, reports[index].block_id);
    TEST_ASSERT_EQUAL_INT(result, reports[index].result);
    TEST_ASSERT_EQUAL_INT(previous_health, reports[index].previous_health);
    TEST_ASSERT_EQUAL_INT(health, reports[index].health);
}

static fault_log_t make_record(uint8_t feeder, uint8_t phase, bool is_permanent, uint32_t duration_ms)
{
    fault_log_t record = {.fault_duration_ms = duration_ms};

    record.info.feeder = (uint8_t)(feeder & 7U);
    record.info.phase  = (uint8_t)(phase & 3U);
    record.info.type   = is_permanent ? 1U : 0U;

    return record;
}

static void add_record(uint8_t feeder, uint8_t phase, bool is_permanent, uint32_t duration_ms)
{
    const fault_log_t record = make_record(feeder, phase, is_permanent, duration_ms);

    TEST_ASSERT_TRUE(fault_log_add(&record));
}

static uint32_t read_duration(uint8_t feeder, uint8_t phase, fault_log_type_t type, uint8_t n)
{
    fault_log_t stored;

    TEST_ASSERT_TRUE(fault_log_read_nth(feeder, phase, type, n, &stored));

    return stored.fault_duration_ms;
}

static void reboot(void)
{
    nor_model_clear_faults();
    fault_log_init();
}

/* Iki kopyada da ayni veri baytini degistirir ve kayit CRC'sini yeniler:
 * Flash'ta CRC'si gecerli ama anlamca yanlis veri olusur. */
static void poke_data_with_valid_crc(uint8_t feeder, uint32_t data_offset, uint8_t value)
{
    for (uint32_t copy = 0U; copy < 2U; copy++)
    {
        const uint32_t base = SLOT_ADDR(feeder, copy);
        uint8_t        image[HEADER_LEN + HISTORY_LEN];
        crc32_t        crc;

        nor_model_poke(base + HEADER_LEN + data_offset, value);
        for (uint32_t i = 0U; i < sizeof(image); i++) {
            image[i] = nor_model_peek(base + i);
        }
        crc = crc32_finalize(crc32_update(crc32_init(), image, sizeof(image)));
        for (uint32_t i = 0U; i < 4U; i++) {
            nor_model_poke(base + HEADER_LEN + HISTORY_LEN + i, (uint8_t)((uint32_t)crc >> (8U * i)));
        }
    }
}

void setUp(void)
{
    nor_model_reset(4096U, 256U, 1U);
    mock_set_session_level(SHELL_LVL_USER);
    shell_output_len = 0U;
    shell_output[0]  = '\0';
    report_count     = 0U;
    fault_log_init();
}

void tearDown(void)
{
}

/* ------------------------------------------------------- temel akis */

void test_blank_flash_starts_empty_without_writing(void)
{
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().erase_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_perm_count(6U, 2U));
}

void test_added_records_are_persistent_and_survive_reboot(void)
{
    add_record(2U, 1U, false, 2220U);
    add_record(2U, 1U, true, 2230U);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(2U, 1U));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_perm_count(2U, 1U));
    TEST_ASSERT_EQUAL_UINT32(2220U, read_duration(2U, 1U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    TEST_ASSERT_EQUAL_UINT32(2230U, read_duration(2U, 1U, FAULT_LOG_TYPE_PERMANENT, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(2U, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 1U));
}

void test_source_time_and_maximum_duration_survive_flash_reload(void)
{
    fault_log_t record = make_record(2U, 1U, true, UINT32_MAX);
    fault_log_t saved;

    record.tm.milliseconds = 12345U;
    record.tm.minute       = 12U;
    record.tm.hour         = 3U;
    record.tm.day          = 5U;
    record.tm.month        = 10U;
    record.tm.year         = 26U;
    record.tm.iv_bit       = 1U;
    fault_log_set_current_amps(&record, 12.5F);
    TEST_ASSERT_TRUE(fault_log_add(&record));

    reboot();

    TEST_ASSERT_TRUE(fault_log_read_nth(2U, 1U, FAULT_LOG_TYPE_PERMANENT, 0U, &saved));
    TEST_ASSERT_EQUAL_MEMORY(&record, &saved, sizeof(record));
    TEST_ASSERT_EQUAL_FLOAT(12.5F, fault_log_current_amps(&saved));
    TEST_ASSERT_EQUAL_UINT32(16U, sizeof(saved));
}

void test_invalid_add_and_read_preserve_the_valid_history_and_output(void)
{
    fault_log_t record = make_record(0U, 0U, false, 123456U);
    fault_log_t output;

    TEST_ASSERT_TRUE(fault_log_add(&record));
    record.info.feeder = 7U;
    TEST_ASSERT_FALSE(fault_log_add(&record));
    record.info.feeder = 0U;
    record.info.phase  = 3U;
    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_FALSE(fault_log_add(NULL));

    (void)memset(&output, 0xA5, sizeof(output));
    const fault_log_t previous = output;

    TEST_ASSERT_FALSE(fault_log_read_nth(7U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 3U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 1U, &output));
    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, NULL));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &output, sizeof(output));

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(123456U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
}

/* ------------------------------------------------------- liste sarmasi */

/* Konum toplam sayactan hesaplanir: 14, 15, 16, 29, 30 ve 31. kayitta en
 * yeni ve en eski kayit dogru, sayi 15'te sabit kalir. */
void test_list_wrap_boundaries_keep_order(void)
{
    const uint32_t checkpoints[] = {1U, 14U, 15U, 16U, 29U, 30U, 31U};
    uint32_t       added         = 0U;

    for (size_t i = 0U; i < (sizeof(checkpoints) / sizeof(checkpoints[0])); i++)
    {
        while (added < checkpoints[i])
        {
            added++;
            add_record(1U, 2U, false, added);
        }

        const uint8_t count = (uint8_t)((added < 15U) ? added : 15U);

        TEST_ASSERT_EQUAL_UINT8(count, fault_log_get_temp_count(1U, 2U));
        TEST_ASSERT_EQUAL_UINT32(added, read_duration(1U, 2U, FAULT_LOG_TYPE_TEMPORARY, 0U));
        TEST_ASSERT_EQUAL_UINT32(added - count + 1U,
                                 read_duration(1U, 2U, FAULT_LOG_TYPE_TEMPORARY, (uint8_t)(count - 1U)));
    }

    reboot();

    for (uint8_t n = 0U; n < 15U; n++) {
        TEST_ASSERT_EQUAL_UINT32(31U - n, read_duration(1U, 2U, FAULT_LOG_TYPE_TEMPORARY, n));
    }
}

static uint32_t record_id(uint8_t feeder, uint8_t phase, uint32_t type, uint32_t ordinal)
{
    return ((uint32_t)feeder * 100000U) + ((uint32_t)phase * 1000U) + (type * 100U) + ordinal;
}

void test_all_feeder_phase_lists_keep_newest_fifteen_after_reload(void)
{
    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        for (uint8_t phase = 0U; phase < PHASE_MAX; phase++)
        {
            for (uint32_t type = 0U; type < 2U; type++)
            {
                for (uint32_t ordinal = 0U; ordinal < 19U; ordinal++) {
                    add_record(feeder, phase, type == 1U, record_id(feeder, phase, type, ordinal));
                }
            }
        }
    }

    reboot();

    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        for (uint8_t phase = 0U; phase < PHASE_MAX; phase++)
        {
            TEST_ASSERT_EQUAL_UINT8(15U, fault_log_get_temp_count(feeder, phase));
            TEST_ASSERT_EQUAL_UINT8(15U, fault_log_get_perm_count(feeder, phase));
            for (uint32_t type = 0U; type < 2U; type++)
            {
                const fault_log_type_t list = (type == 1U) ? FAULT_LOG_TYPE_PERMANENT : FAULT_LOG_TYPE_TEMPORARY;

                for (uint8_t newest = 0U; newest < 15U; newest++) {
                    TEST_ASSERT_EQUAL_UINT32(record_id(feeder, phase, type, 18U - newest),
                                             read_duration(feeder, phase, list, newest));
                }
            }
        }
    }
}

/* ------------------------------------------------------- shell */

void test_fltlog_test_and_clear_require_admin(void)
{
    char *test_args[]  = {"fltlog", "test"};
    char *clear_args[] = {"fltlog", "clear"};

    add_record(0U, 0U, false, 1110U);
    const nor_model_counters_t before = nor_model_get_counters();

    TEST_ASSERT_EQUAL_INT(-1, mock_run_registered_command(2, test_args));
    TEST_ASSERT_EQUAL_INT(-1, mock_run_registered_command(2, clear_args));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(before.program_calls, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(before.erase_calls, nor_model_get_counters().erase_calls);

    mock_set_session_level(SHELL_LVL_SUPER_USER);
    TEST_ASSERT_EQUAL_INT(0, mock_run_registered_command(2, clear_args));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
}

void test_clear_keeps_deleted_records_gone_after_reboot(void)
{
    add_record(3U, 0U, false, 1U);
    add_record(3U, 0U, true, 2U);

    fault_log_clear();
    reboot();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(3U, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_perm_count(3U, 0U));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Fault log cleared."));
}

/* fltlog test 210 kaydi fider basina tek kayitla yazar: 7 x 2 sektor silme. */
void test_fltlog_test_saves_each_feeder_once(void)
{
    char *test_args[] = {"fltlog", "test"};

    mock_set_session_level(SHELL_LVL_SUPER_USER);
    const uint32_t erases = nor_model_get_counters().erase_calls;

    TEST_ASSERT_EQUAL_INT(0, mock_run_registered_command(2, test_args));
    TEST_ASSERT_EQUAL_UINT32(erases + (2U * MAX_POWER_LINE_COUNT), nor_model_get_counters().erase_calls);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(5U, fault_log_get_temp_count(6U, 2U));
    TEST_ASSERT_EQUAL_UINT8(5U, fault_log_get_perm_count(6U, 2U));
    TEST_ASSERT_EQUAL_UINT32(7350U, read_duration(6U, 2U, FAULT_LOG_TYPE_PERMANENT, 0U));
}

void test_dump_displays_load_present_bit_without_old_nominal_meaning(void)
{
    fault_log_t record = make_record(0U, 0U, false, 100U);

    record.info.nominal_current_status = 1U;
    TEST_ASSERT_TRUE(fault_log_add(&record));
    record = make_record(0U, 0U, true, 200U);
    record.info.power_status = 1U;
    TEST_ASSERT_TRUE(fault_log_add(&record));

    fault_log_dump();

    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Load=1  Power=Off"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Load=0  Power=On"));
    TEST_ASSERT_NULL(strstr(shell_output, "Nominal="));
}

/* ------------------------------------------------------- kayit hatalari */

void test_failed_save_keeps_ram_and_retry_adds_once(void)
{
    const fault_log_t record = make_record(0U, 0U, false, 1110U);

    add_record(0U, 0U, false, 1000U);
    nor_model_fail_program_at(1U);

    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));

    nor_model_clear_faults();
    TEST_ASSERT_TRUE(fault_log_add(&record));
    reboot();

    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(1110U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    TEST_ASSERT_EQUAL_UINT32(1000U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 1U));
}

/* Commit Flash'a ulasir ama geri okunamaz: RAM degismez, blok yeniden
 * yuklenene kadar kilitlidir ve kilitliyken Flash'a dokunulmaz. Iki kopya da
 * gecerliyken kutuphane once A'yi yazar. */
void test_uncertain_save_locks_feeder_until_reboot(void)
{
    const fault_log_t record = make_record(0U, 0U, false, 2U);
    const uint32_t    commit = SLOT_ADDR(0U, 0U) + HEADER_LEN + HISTORY_LEN + 4U;

    add_record(0U, 0U, false, 1U);
    nor_model_fail_reads_in(commit, commit + 4U);

    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));

    nor_model_clear_faults();
    const nor_model_counters_t before = nor_model_get_counters();

    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_EQUAL_UINT32(before.program_calls, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(before.erase_calls, nor_model_get_counters().erase_calls);
    add_record(1U, 0U, false, 3U);

    reboot();

    /* Belirsiz kayit Flash'a inmisti: yeniden yuklemede okunur. */
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(2U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    add_record(0U, 0U, false, 4U);
}

/* ------------------------------------------------------- F23: okuma hatasi */

/* Yalniz bir fiderin adres araligi okunamaz (model ozelligi): sorgu bozuk
 * veri dondurmez, ekleme Flash'a dokunmadan reddedilir, diger fiderler
 * calisir ve erisim duzelince gecmis geri gelir. Gercek surucudeki SPI
 * hatasi ise butun erisimleri etkiler; o durum asagidaki testtedir. */
void test_unreadable_feeder_is_locked_without_writes(void)
{
    const fault_log_t record = make_record(0U, 0U, false, 2U);

    add_record(0U, 0U, false, 1U);
    nor_model_fail_reads_in(BLOCK_ADDR(0U), BLOCK_ADDR(1U));
    fault_log_init();
    const nor_model_counters_t before = nor_model_get_counters();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_EQUAL_UINT32(before.program_calls, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(before.erase_calls, nor_model_get_counters().erase_calls);
    add_record(1U, 0U, false, 7U);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(1U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    TEST_ASSERT_EQUAL_UINT32(7U, read_duration(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
}

/* A kopyasindaki kaydin sure alaninda bir bit cevrilir: saglam B kopyasi
 * yuklenir ve nvram_load() A'yi ayni acilista onarir (commit dahil). */
void test_corrupt_copy_is_replaced_by_good_copy(void)
{
    const uint32_t duration = SLOT_ADDR(4U, 0U) + HEADER_LEN + PERMANENT_OFFSET + (2U * LIST_LEN) + 11U;
    const uint32_t record_len = HEADER_LEN + HISTORY_LEN + 4U + 4U;

    add_record(4U, 2U, true, 42U);
    nor_model_poke(duration, (uint8_t)(nor_model_peek(duration) ^ 0x01U));
    TEST_ASSERT_NOT_EQUAL(nor_model_peek(duration), nor_model_peek(duration + NVRAM_BLOCK_SLOT_SIZE));

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_perm_count(4U, 2U));
    TEST_ASSERT_EQUAL_UINT32(42U, read_duration(4U, 2U, FAULT_LOG_TYPE_PERMANENT, 0U));
    for (uint32_t i = 0U; i < record_len; i++) {
        TEST_ASSERT_EQUAL_HEX8(nor_model_peek(SLOT_ADDR(4U, 1U) + i), nor_model_peek(SLOT_ADDR(4U, 0U) + i));
    }
}

/* Yalniz A kopyasi okunamaz: B'deki gecmis sunulur ama kopyanin durumu
 * bilinmedigi icin yeniden yuklenene kadar kayit kilitlidir. */
void test_history_from_single_readable_copy_is_served_but_locked(void)
{
    const fault_log_t record = make_record(0U, 0U, false, 2U);

    add_record(0U, 0U, false, 1U);
    nor_model_fail_reads_in(SLOT_ADDR(0U, 0U), SLOT_ADDR(0U, 1U));
    fault_log_init();
    const nor_model_counters_t before = nor_model_get_counters();

    TEST_ASSERT_EQUAL_UINT32(1U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    TEST_ASSERT_FALSE(fault_log_add(&record));
    TEST_ASSERT_EQUAL_UINT32(before.program_calls, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(before.erase_calls, nor_model_get_counters().erase_calls);

    reboot();

    add_record(0U, 0U, false, 2U);
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
}

/* Kilitli fider temizlenemez: diger fiderler temizlenir, kilitli fiderin
 * saglam gecmisi korunur ve sonuc kismi hata olarak bildirilir. */
void test_partial_clear_keeps_locked_feeder_history(void)
{
    add_record(0U, 0U, false, 10U);
    add_record(3U, 1U, true, 30U);
    nor_model_fail_reads_in(BLOCK_ADDR(3U), BLOCK_ADDR(4U));
    fault_log_init();

    fault_log_clear();

    TEST_ASSERT_NOT_NULL(strstr(shell_output, "PARTIALLY FAILED"));
    reboot();
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(30U, read_duration(3U, 1U, FAULT_LOG_TYPE_PERMANENT, 0U));
}

/* Gercek surucude SPI zaman asimi w25qxx_reset()'e kadar kalicidir ve
 * butun okumalari etkiler: hicbir fider yuklenmez, hicbiri Flash'a yazmaz. */
void test_sticky_spi_failure_locks_every_feeder_without_writes(void)
{
    add_record(5U, 0U, false, 50U);
    nor_model_fail_reads_in(0U, NOR_MODEL_SIZE);
    fault_log_init();
    const nor_model_counters_t before = nor_model_get_counters();

    for (uint8_t feeder = 0U; feeder < MAX_POWER_LINE_COUNT; feeder++)
    {
        const fault_log_t record = make_record(feeder, 0U, false, 1U);

        TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(feeder, 0U));
        TEST_ASSERT_FALSE(fault_log_add(&record));
    }
    TEST_ASSERT_EQUAL_UINT32(before.program_calls, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(before.erase_calls, nor_model_get_counters().erase_calls);

    reboot();

    TEST_ASSERT_EQUAL_UINT32(50U, read_duration(5U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
}

/* ------------------------------------------------------- F24 */

/* Baska fiderin gecerli blogu bu fiderin adresinde: blok kimligi uyusmaz. */
void test_other_feeder_image_is_rejected(void)
{
    add_record(1U, 0U, false, 2222U);
    for (uint32_t i = 0U; i < NVRAM_BLOCK_SIZE; i++) {
        nor_model_poke(BLOCK_ADDR(0U) + i, nor_model_peek(BLOCK_ADDR(1U) + i));
    }

    reboot();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT32(2222U, read_duration(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
}

/* A kopyasinda iki gecerli kayit yer degistirir: kayit ici CRC olmadigindan
 * blok CRC'si bunu yakalar ve dogru sirali B kopyasi yuklenir. */
void test_swapped_records_are_detected(void)
{
    add_record(0U, 0U, false, 1U);
    add_record(0U, 0U, false, 2U);
    for (uint32_t i = 0U; i < RECORD_LEN; i++)
    {
        const uint32_t first  = SLOT_ADDR(0U, 0U) + HEADER_LEN + i;
        const uint8_t  value  = nor_model_peek(first);

        nor_model_poke(first, nor_model_peek(first + RECORD_LEN));
        nor_model_poke(first + RECORD_LEN, value);
    }

    reboot();

    TEST_ASSERT_EQUAL_UINT32(2U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U));
    TEST_ASSERT_EQUAL_UINT32(1U, read_duration(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 1U));
}

/* Fider 1 faz R gecici listesindeki kaydin bilgi baytini, CRC'si gecerli
 * kalacak bicimde degistirir. Bit duzeni: fider 0-2, faz 3-4, tur 7. */
static void check_misplaced_record_is_not_returned(uint8_t wrong_info)
{
    fault_log_t output;

    add_record(0U, 0U, false, 5U);
    poke_data_with_valid_crc(0U, INFO_OFFSET, wrong_info);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    (void)memset(&output, 0xA5, sizeof(output));
    const fault_log_t previous = output;

    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &output, sizeof(output));
}

void test_record_of_other_feeder_is_not_returned(void)
{
    check_misplaced_record_is_not_returned(1U);
}

void test_record_of_other_phase_is_not_returned(void)
{
    check_misplaced_record_is_not_returned((uint8_t)(1U << 3));
}

void test_record_of_other_type_is_not_returned(void)
{
    check_misplaced_record_is_not_returned((uint8_t)(1U << 7));
}

/* Shell dokumu de ayni denetimden gecer: kayit yazdirilmaz. */
void test_dump_skips_misplaced_record(void)
{
    add_record(0U, 0U, false, 5U);
    poke_data_with_valid_crc(0U, INFO_OFFSET, 1U);
    reboot();

    fault_log_dump();

    TEST_ASSERT_NOT_NULL(strstr(shell_output, "(invalid record skipped)"));
    TEST_ASSERT_NULL(strstr(shell_output, "T=5ms"));
}

void test_invalid_type_is_rejected_without_touching_output(void)
{
    fault_log_t output;

    add_record(0U, 0U, false, 5U);
    (void)memset(&output, 0xA5, sizeof(output));
    const fault_log_t previous = output;

    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 0U, (fault_log_type_t)2, 0U, &output));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &output, sizeof(output));
}

/* ------------------------------------------- NVRAM teshis kaydi (ELOG) */

void test_boot_reports_every_feeder_block_load(void)
{
    TEST_ASSERT_EQUAL_UINT32(7U, report_count);

    for (uint8_t feeder = 0U; feeder < 7U; feeder++) {
        assert_report(feeder, FEEDER_BLOCK_ID(feeder), NVRAM_DEFAULTS_LOADED, NVRAM_HEALTH_UNKNOWN,
                      NVRAM_HEALTH_NOT_PERSISTED);
    }
}

void test_unreadable_feeder_load_is_reported(void)
{
    add_record(2U, 0U, false, 1U);
    nor_model_fail_reads_in(BLOCK_ADDR(2U), BLOCK_ADDR(3U));
    report_count = 0U;

    fault_log_init();

    TEST_ASSERT_EQUAL_UINT32(7U, report_count);
    TEST_ASSERT_EQUAL_UINT16(FEEDER_BLOCK_ID(2U), reports[2].block_id);
    TEST_ASSERT_EQUAL_INT(NVRAM_ERR_READ, reports[2].result);
    TEST_ASSERT_EQUAL_INT(NVRAM_HEALTH_UNKNOWN, reports[2].previous_health);
}

void test_add_reports_health_before_and_after_save(void)
{
    report_count = 0U;
    nor_model_fail_erase_at(2U);

    add_record(4U, 1U, true, 5U);

    TEST_ASSERT_EQUAL_UINT32(1U, report_count);
    assert_report(0U, FEEDER_BLOCK_ID(4U), NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_SINGLE_COPY);
}

void test_clear_reports_each_restored_feeder(void)
{
    add_record(1U, 0U, false, 1U);
    report_count = 0U;

    fault_log_clear();

    TEST_ASSERT_EQUAL_UINT32(7U, report_count);
    assert_report(1U, FEEDER_BLOCK_ID(1U), NVRAM_OK, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_REDUNDANT);
    assert_report(0U, FEEDER_BLOCK_ID(0U), NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_REDUNDANT);
}

/*** end of file ***/
