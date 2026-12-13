/*
 * Host tests for the fault_log feeder switch / dual-copy contract.
 *
 * Contract under test:
 *   - a feeder switch whose pending flush FAILS must be rejected: the
 *     unsaved RAM buffer survives, callers get a graceful error and a
 *     later retry persists the data
 *   - primary/backup selection uses the sequence marker: the copy with
 *     the valid CRC AND the higher sequence wins, so a failed primary
 *     write with a successful backup write is not shadowed by the older
 *     primary after a reload
 *   - the basic add/read/count/clear flow keeps working
 */
#include "unity.h"
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "fault_log.h"
#include "fault_log_flash_fake.h"
#include "crc32.h"
TEST_SOURCE_FILE("fault_log.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("xprintf.c")
TEST_SOURCE_FILE("fault_log_flash_fake.c")
TEST_SOURCE_FILE("flash_storage.c")

static char shell_output[8192U];
static size_t shell_output_len;

void shell_putchr(int ch)
{
    TEST_ASSERT_TRUE(sizeof(shell_output) > shell_output_len + 1U);
    shell_output[shell_output_len] = (char)ch;
    shell_output_len++;
    shell_output[shell_output_len] = '\0';
}

#define SLOT_IMAGE_SIZE 4096U

#define check(condition, message) TEST_ASSERT_TRUE_MESSAGE((condition), (message))

static void boot_virgin(void)
{
    mock_reset();
    mock_set_session_level(SHELL_LVL_USER);
    fault_log_init();
}

/**
 * @brief Kullanici oturumu fltlog test ve clear ile kalici gecmisi degistiremez.
 */
void test_fltlog_test_and_clear_require_admin(void)
{
    char *test_args[] = {"fltlog", "test"};
    char *clear_args[] = {"fltlog", "clear"};

    boot_virgin();
    check(fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U), "A1: fault added to feeder 1");
    const uint32_t writes = mock_writes_primary(0U);

    TEST_ASSERT_EQUAL_INT(-1, mock_run_registered_command(2, test_args));
    TEST_ASSERT_EQUAL_INT(-1, mock_run_registered_command(2, clear_args));

    check(fault_log_get_temp_count(0U, 0U) == 1U, "A1: user commands left the log unchanged");
    check(mock_writes_primary(0U) == writes, "A1: user commands wrote no flash");

    mock_set_session_level(SHELL_LVL_SUPER_USER);
    (void)mock_run_registered_command(2, clear_args);
    check(fault_log_get_temp_count(0U, 0U) == 0U, "A1: admin clear removed the record");
}

void test_flush_failure_preserves_ram(void)
{
    fault_log_t log;

    boot_virgin();

    check(fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U), "F1: fault added to feeder 1");
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F1: count 1 in RAM");

    mock_fail_primary(0U, 10);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "F1: switch to feeder 2 rejected while flush fails");
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F1: feeder 1 RAM preserved after the rejected switch");

    mock_fail_primary(0U, 0);
    check(fault_log_get_temp_count(1U, 0U) == 0U, "F1: switch succeeds once the fault clears");
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F1: feeder 1 record survived (retry flushed it)");
}

void test_backup_newer_wins_after_reload(void)
{
    uint8_t old_primary[4096];

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U); /* flush: both copies, 1 fault */
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F2: one fault stored");

    memcpy(old_primary, mock_slot_image_rw(false, 0U), sizeof(old_primary));

    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U); /* flush: both copies, 2 faults */

    /* "Primary older, backup newer": the module itself must never produce
     * this state (primary is always written first); simulate a torn
     * primary write by restoring the older image into the primary slot. */
    memcpy(mock_slot_image_rw(false, 0U), old_primary, sizeof(old_primary));

    fault_log_init(); /* cold reload */
    check(fault_log_get_temp_count(0U, 0U) == 2U, "F2: newer BACKUP wins after reload (the reported bug)");
}

void test_primary_newer_still_wins(void)
{
    uint8_t old_backup[4096];

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U);
    memcpy(old_backup, mock_slot_image_rw(true, 0U), sizeof(old_backup));

    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U);

    /* Mirror state: stale (older) backup. */
    memcpy(mock_slot_image_rw(true, 0U), old_backup, sizeof(old_backup));

    fault_log_init();
    check(fault_log_get_temp_count(0U, 0U) == 2U, "F3: newer PRIMARY wins after reload");
}

void test_clear_keeps_deleted_records_gone(void)
{
    /* Last feeder (index 6): the clear loop processes it last, so its
     * primary is written exactly once and never retried within the same
     * clear call - this is the shape of the reported repro. */
    const uint8_t f = (uint8_t)(MAX_POWER_LINE_COUNT - 1U);

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, f, 0U);
    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, f, 0U);
    (void)fault_log_get_temp_count(0U, 0U); /* flush: both copies, 2 faults */
    check(fault_log_get_temp_count(f, 0U) == 2U, "F5: two faults stored");

    /* Backup keeps failing (non-destructively, so the STALE but valid old
     * copy survives): after clear, primary must hold the empty image with
     * the CONTINUED sequence - the stale backup must not resurrect the
     * deleted records on reload. */
    mock_fail_backup(f, 100);
    fault_log_clear();
    mock_fail_backup(f, 0);

    fault_log_init(); /* cold reload */
    check(fault_log_get_temp_count(f, 0U) == 0U, "F5: cleared records stay gone despite the stale backup copy");
}

void test_primary_failure_leaves_backup_untouched(void)
{
    uint8_t backup_before[4096];
    fault_log_t log;

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    memcpy(backup_before, mock_slot_image_rw(true, 0U), sizeof(backup_before));

    uint32_t backup_writes = mock_writes_backup(0U);

    /* Destructive primary failure: the slot ends up erased (the real
     * driver's erase-phase failure). The backup must not even be
     * attempted until the primary write succeeds. */
    mock_fail_primary_destructive(0U, 1);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "F6: switch rejected while the primary write fails");
    check(mock_writes_backup(0U) == backup_writes, "F6: backup write not even attempted");
    check(memcmp(mock_slot_image_rw(true, 0U), backup_before, sizeof(backup_before)) == 0,
          "F6: backup image untouched");
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F6: RAM preserved despite the wiped primary");

    mock_fail_primary_destructive(0U, 0);
    (void)fault_log_get_temp_count(1U, 0U); /* retry flush + switch */
    check(fault_log_get_temp_count(0U, 0U) == 1U, "F6: record survives the retry after the wiped primary");
}

void test_basic_flow_regression(void)
{
    fault_log_t log;

    boot_virgin();

    check(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 2U, 1U), "F4: temporary fault added to feeder 3 phase 2");
    check(fault_log_add(223.0f, 2230U, 1U, 1U, 1U, 2U, 1U), "F4: permanent fault added to feeder 3 phase 2");

    check(fault_log_get_temp_count(2U, 1U) == 1U, "F4: temp count");
    check(fault_log_get_perm_count(2U, 1U) == 1U, "F4: perm count");
    check(fault_log_get_temp_count(3U, 2U) == 0U, "F4: untouched feeder empty");

    check(fault_log_read_nth(2U, 1U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log), "F4: read_nth newest temporary");
    check((uint32_t)log.fault_current == 2220U, "F4: current x10 roundtrip");
    check(log.info.feeder == 2U && log.info.phase == 1U, "F4: feeder/phase tags");

    fault_log_dump(); /* must not crash */

    fault_log_clear();
    check(fault_log_get_temp_count(2U, 1U) == 0U, "F4: cleared");
    check(fault_log_get_perm_count(2U, 1U) == 0U, "F4: cleared (perm)");
}

void test_retry_after_backup_wipe_preserves_history(void)
{
    fault_log_t log;

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U); /* flush: both copies, 2 faults */

    /* Third fault: primary gets the new image, backup is wiped by a
     * destructive failure (the sole valid copy is now primary). */
    (void)fault_log_add(113.0f, 1130U, 0U, 0U, 0U, 0U, 0U);
    mock_fail_backup_destructive(0U, 1);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "F7: switch rejected while the backup write fails");

    /* The retry must NOT start from the surviving primary: with BOTH
     * writes failing, the new code must stop after the backup attempt
     * and leave the primary (sole valid copy) untouched. */
    mock_fail_backup_destructive(0U, 1);
    mock_fail_primary_destructive(0U, 1);
    uint32_t primary_writes = mock_writes_primary(0U);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log), "F7: retry rejected while both writes fail");
    check(mock_writes_primary(0U) == primary_writes, "F7: surviving primary not even attempted");

    mock_fail_backup_destructive(0U, 0);
    mock_fail_primary_destructive(0U, 0);
    (void)fault_log_get_temp_count(1U, 0U); /* retry succeeds */

    fault_log_init(); /* cold reload */
    check(fault_log_get_temp_count(0U, 0U) == 3U, "F7: all three faults survive the backup-wipe + failing retries");
}

/* ---- nvram interruption-matrix ports -------------------------------- */

/* fault_log.c FAULT_LOG_MAGIC ("TRKF") - kept in sync by hand: the value
 * lives in the module, tests only prove a valid header was written. */
#define IMG_MAGIC_EXPECTED 0x54524B46U
#define IMG_MAGIC_OFF 0U
#define IMG_SEQ_OFF 12U

static uint32_t img_u32(bool backup, uint8_t feeder, uint32_t off)
{
    uint32_t v = 0U;
    memcpy(&v, mock_slot_image_rw(backup, feeder) + off, sizeof(v));
    return v;
}

void test_virgin_boot_writes_defaults(void)
{
    boot_virgin(); /* init on all-0xFF flash writes the empty image */

    check(img_u32(false, 0U, IMG_MAGIC_OFF) == IMG_MAGIC_EXPECTED,
          "V1: virgin boot writes a valid header to the primary");
    check(img_u32(false, 0U, IMG_SEQ_OFF) == 1U, "V1: virgin boot sequence starts at 1");

    uint32_t primary_writes = mock_writes_primary(0U);
    fault_log_init(); /* cold reload of already-valid slots */

    check(mock_writes_primary(0U) == primary_writes, "V1: valid unchanged image is not rewritten on reload");
    check(fault_log_get_temp_count(0U, 0U) == 0U, "V1: empty and valid after reload");
}

void test_retry_reproduces_same_sequence(void)
{
    fault_log_t log;

    boot_virgin();

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U); /* flush: seq 2, both copies */

    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, 0U, 0U); /* 2 faults in RAM */
    mock_fail_backup_destructive(0U, 1);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "V2: first attempt wrote A (seq 3) and lost B");

    /* Retry: the repair copies A -> B, then the retry-completion path
     * adopts A's image WITHOUT rewriting either slot - the sequence
     * must not advance a second time (nvram: retry is idempotent). */
    mock_fail_backup_destructive(0U, 0);
    uint32_t primary_writes = mock_writes_primary(0U);
    uint32_t backup_writes = mock_writes_backup(0U);
    (void)fault_log_get_temp_count(1U, 0U);

    check(mock_writes_primary(0U) == primary_writes, "V2: retry-completion rewrites neither slot via the driver write");
    check(mock_writes_backup(0U) == backup_writes, "V2: repair uses the raw erase/program path, not the driver write");
    check(img_u32(false, 0U, IMG_SEQ_OFF) == 3U, "V2: sequence stays 3 (retry reproduced the same value)");
    check(img_u32(true, 0U, IMG_SEQ_OFF) == 3U, "V2: repaired backup carries the same sequence");

    fault_log_init();
    check(fault_log_get_temp_count(0U, 0U) == 2U, "V2: both faults survive");
}

/* Drive one feeder into the "A holds the new image, B is wiped" state
 * that a mid-save power cut leaves behind. */
static void force_a_new_b_wiped(void)
{
    fault_log_t log;

    (void)fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_add(112.0f, 1120U, 0U, 0U, 0U, 0U, 0U);
    (void)fault_log_get_temp_count(1U, 0U); /* flush: seq 2, both copies */

    (void)fault_log_add(113.0f, 1130U, 0U, 0U, 0U, 0U, 0U); /* 3 faults in RAM */
    mock_fail_backup_destructive(0U, 1);
    (void)!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log);
    mock_fail_backup_destructive(0U, 0);
}

void test_torn_repair_interrupted_twice(void)
{
    fault_log_t log;
    uint8_t erased[SLOT_IMAGE_SIZE];
    uint8_t equal_probe[SLOT_IMAGE_SIZE];

    memset(erased, 0xFF, sizeof(erased));
    boot_virgin();
    force_a_new_b_wiped();

    check(memcmp(mock_slot_image_rw(true, 0U), erased, sizeof(erased)) == 0, "V3: precondition - backup wiped");

    /* First interruption: the A -> B repair copy is torn mid-program
     * (first page lands, second page is cut in half). */
    mock_torn_program(0U, true, 1);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log), "V3: torn repair copy fails the retry");
    check(fault_log_get_temp_count(0U, 0U) == 3U, "V3: RAM image survives the torn repair");

    /* Second interruption (nvram matrix: interrupt the repair again). */
    mock_torn_program(0U, true, 0);
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log), "V3: second torn repair also fails");
    check(fault_log_get_temp_count(0U, 0U) == 3U, "V3: RAM image still intact");

    /* Power restored: the repair completes and both slots carry the
     * same verified image. */
    (void)fault_log_get_temp_count(1U, 0U);
    memcpy(equal_probe, mock_slot_image_rw(false, 0U), sizeof(equal_probe));
    check(memcmp(equal_probe, mock_slot_image_rw(true, 0U), sizeof(equal_probe)) == 0,
          "V3: repaired backup is byte-identical to the primary");

    fault_log_init();
    check(fault_log_get_temp_count(0U, 0U) == 3U, "V3: all faults survive the double-interrupted repair");
}

void test_erase_rejection_leaves_slot_untouched(void)
{
    fault_log_t log;
    uint8_t erased[SLOT_IMAGE_SIZE];

    memset(erased, 0xFF, sizeof(erased));
    boot_virgin();
    force_a_new_b_wiped();

    /* Erase command rejected twice: the backup stays erased and the
     * primary (sole valid copy) is never touched by the repair. */
    mock_fail_erase(0U, true, 2);
    uint32_t primary_writes = mock_writes_primary(0U);

    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "V4: repair fails on the first erase rejection");
    check(!fault_log_read_nth(1U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &log),
          "V4: repair fails on the second erase rejection");
    check(memcmp(mock_slot_image_rw(true, 0U), erased, sizeof(erased)) == 0,
          "V4: rejected erase leaves the backup untouched");
    check(mock_writes_primary(0U) == primary_writes, "V4: primary never re-written during the failed repairs");
    check(fault_log_get_temp_count(0U, 0U) == 3U, "V4: RAM image intact");

    (void)fault_log_get_temp_count(1U, 0U); /* third try: repair completes */
    fault_log_init();
    check(fault_log_get_temp_count(0U, 0U) == 3U, "V4: history survives once the erase path recovers");
}

void setUp(void)
{
    shell_output_len = 0U;
    shell_output[0] = '\0';
}

void tearDown(void)
{
}

void test_source_time_and_maximum_duration_survive_flash_reload(void)
{
    fault_log_t record = {0};
    fault_log_t saved;

    boot_virgin();
    record.tm.milliseconds = 12345U;
    record.tm.minute = 12U;
    record.tm.hour = 3U;
    record.tm.day = 5U;
    record.tm.month = 10U;
    record.tm.year = 26U;
    record.tm.iv_bit = 1U;
    record.fault_duration_ms = UINT32_MAX;
    record.info.feeder = 2U;
    record.info.phase = 1U;
    record.info.type = FAULT_LOG_TYPE_PERMANENT;
    fault_log_set_current_amps(&record, 12.5F);
    TEST_ASSERT_TRUE(fault_log_append(&record));
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_init();
    TEST_ASSERT_TRUE(fault_log_read_nth(2U, 1U, FAULT_LOG_TYPE_PERMANENT, 0U, &saved));
    TEST_ASSERT_EQUAL_MEMORY(&record.tm, &saved.tm, sizeof(record.tm));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, saved.fault_duration_ms);
    TEST_ASSERT_EQUAL_FLOAT(12.5F, fault_log_current_amps(&saved));
    TEST_ASSERT_EQUAL_UINT32(20U, sizeof(saved));
    TEST_ASSERT_FALSE(fault_log_append(NULL));
}

void test_old_inverted_load_schema_is_not_interpreted_as_load_present(void)
{
    boot_virgin();
    TEST_ASSERT_TRUE(fault_log_add(12.0F, 100U, 1U, 1U, 0U, 0U, 0U));
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    TEST_ASSERT_EQUAL_UINT32(3U, img_u32(false, 0U, 4U));
    for (uint8_t copy = 0U; 2U > copy; copy++)
    {
        const bool backup = (0U != copy);
        uint8_t *image = mock_slot_image_rw(backup, 0U);
        const uint32_t length = img_u32(backup, 0U, 8U);
        const uint32_t old_version = 2U;
        (void)memcpy(image + 4U, &old_version, sizeof(old_version));
        const uint32_t crc = (uint32_t)crc32_finalize(crc32_update(crc32_init(), image, length - 4U));
        (void)memcpy(image + length - 4U, &crc, sizeof(crc));
    }
    fault_log_init();
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
}

void test_dump_displays_load_present_bit_without_old_nominal_meaning(void)
{
    boot_virgin();
    TEST_ASSERT_TRUE(fault_log_add(12.0F, 100U, 1U, 0U, 0U, 0U, 0U));
    TEST_ASSERT_TRUE(fault_log_add(13.0F, 200U, 0U, 1U, 1U, 0U, 0U));
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_dump();
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Load=1  Power=Off"));
    TEST_ASSERT_NOT_NULL(strstr(shell_output, "Load=0  Power=On"));
    TEST_ASSERT_NULL(strstr(shell_output, "Nominal="));
    TEST_ASSERT_NULL(strstr(shell_output, "Below"));
}

static uint32_t record_id(uint8_t feeder, uint8_t phase, size_t type, uint32_t ordinal)
{
    return ((uint32_t)feeder * 100000U) + ((uint32_t)phase * 1000U) + ((uint32_t)type * 100U) + ordinal;
}

void test_all_feeder_phase_lists_keep_newest_fifteen_after_reload(void)
{
    boot_virgin();
    const fault_log_type_t types[2] = {FAULT_LOG_TYPE_TEMPORARY, FAULT_LOG_TYPE_PERMANENT};
    for (uint8_t feeder = 0U; MAX_POWER_LINE_COUNT > feeder; feeder++)
    {
        for (uint8_t phase = 0U; PHASE_MAX > phase; phase++)
        {
            for (size_t type = 0U; 2U > type; type++)
            {
                for (uint32_t ordinal = 0U; 19U > ordinal; ordinal++)
                {
                    fault_log_t record = {0};
                    record.info.feeder = (uint8_t)(feeder & 7U);
                    record.info.phase = (uint8_t)(phase & 3U);
                    record.info.type = (FAULT_LOG_TYPE_PERMANENT == types[type]);
                    record.fault_duration_ms = record_id(feeder, phase, type, ordinal);
                    TEST_ASSERT_TRUE(fault_log_append(&record));
                }
            }
        }
    }
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_init();
    for (uint8_t feeder = 0U; MAX_POWER_LINE_COUNT > feeder; feeder++)
    {
        for (uint8_t phase = 0U; PHASE_MAX > phase; phase++)
        {
            TEST_ASSERT_EQUAL_UINT8(15U, fault_log_get_temp_count(feeder, phase));
            TEST_ASSERT_EQUAL_UINT8(15U, fault_log_get_perm_count(feeder, phase));
            for (size_t type = 0U; 2U > type; type++)
            {
                for (uint8_t newest = 0U; 15U > newest; newest++)
                {
                    fault_log_t stored;
                    TEST_ASSERT_TRUE(fault_log_read_nth(feeder, phase, types[type], newest, &stored));
                    TEST_ASSERT_EQUAL_UINT32(record_id(feeder, phase, type, 18U - newest), stored.fault_duration_ms);
                }
            }
        }
    }
}

void test_invalid_append_and_read_preserve_the_valid_history_and_output(void)
{
    boot_virgin();
    fault_log_t record = {.fault_duration_ms = 123456U};
    TEST_ASSERT_TRUE(fault_log_append(&record));
    record.info.feeder = 7U;
    TEST_ASSERT_FALSE(fault_log_append(&record));
    record.info.feeder = 0U;
    record.info.phase = 3U;
    TEST_ASSERT_FALSE(fault_log_append(&record));
    TEST_ASSERT_FALSE(fault_log_append(NULL));
    fault_log_t output;
    (void)memset(&output, 0xA5, sizeof(output));
    const fault_log_t previous = output;
    TEST_ASSERT_FALSE(fault_log_read_nth(7U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 3U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_FALSE(fault_log_read_nth(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 1U, &output));
    TEST_ASSERT_EQUAL_MEMORY(&previous, &output, sizeof(output));
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_init();
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_TRUE(fault_log_read_nth(0U, 0U, FAULT_LOG_TYPE_TEMPORARY, 0U, &output));
    TEST_ASSERT_EQUAL_UINT32(123456U, output.fault_duration_ms);
}

/* ------------------------------------------------------------- F23 */

/* Fider goruntusunun Flash duzeni (fault_log.c): 16 B baslik, 2 x 900 B
 * kayit, 3 + 3 B indeks, 2 B dolgu, 2 x 12 B toplam, 4 B CRC. */
#define IMAGE_LEN               1852U
#define IMAGE_CRC_OFFSET        1848U
#define TEMP_INDEX_OFFSET       1816U

static uint8_t primary_before[IMAGE_LEN];
static uint8_t backup_before[IMAGE_LEN];

static void add_temp_fault(uint8_t feeder, uint8_t phase)
{
    TEST_ASSERT_TRUE(fault_log_add(111.0f, 1110U, 0U, 0U, 0U, feeder, phase));
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
}

static void save_images(uint8_t feeder)
{
    memcpy(primary_before, mock_slot_image_rw(false, feeder), IMAGE_LEN);
    memcpy(backup_before, mock_slot_image_rw(true, feeder), IMAGE_LEN);
}

static void assert_images_unchanged(uint8_t feeder)
{
    TEST_ASSERT_EQUAL_MEMORY(primary_before, mock_slot_image_rw(false, feeder), IMAGE_LEN);
    TEST_ASSERT_EQUAL_MEMORY(backup_before, mock_slot_image_rw(true, feeder), IMAGE_LEN);
}

/* Acilistaki w25qxx_reset() sonrasi yeniden yukleme. */
static void reboot_after_spi_recovery(void)
{
    mock_spi_recover();
    fault_log_init();
}

static void set_temp_index_with_valid_crc(uint8_t feeder, uint8_t index)
{
    for (uint32_t copy = 0U; copy < 2U; copy++)
    {
        uint8_t *image = mock_slot_image_rw(copy == 1U, feeder);
        crc32_t crc;

        image[TEMP_INDEX_OFFSET] = index;
        crc = crc32_finalize(crc32_update(crc32_init(), image, IMAGE_CRC_OFFSET));
        memcpy(&image[IMAGE_CRC_OFFSET], &crc, sizeof(crc));
    }
}

/* Son tam goruntu okumasi zaman asimina ugrar: bozuk goruntu etkin olmaz. */
void test_image_read_timeout_does_not_activate_corrupt_history(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    save_images(0U);

    mock_spi_timeout_on_image_read();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_FALSE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 0U, 0U));
    assert_images_unchanged(0U);

    reboot_after_spi_recovery();
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
}

/* Basarisiz fider gecisi tek RAM goruntusunu yarim birakir; eski fider de
 * bu goruntuden okunmamali. */
void test_failed_switch_does_not_leave_old_feeder_on_corrupt_ram(void)
{
    boot_virgin();
    add_temp_fault(1U, 0U);
    add_temp_fault(0U, 0U);
    add_temp_fault(0U, 0U);
    save_images(0U);

    mock_spi_timeout_on_image_read();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_FALSE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 0U, 0U));
    assert_images_unchanged(0U);

    reboot_after_spi_recovery();
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(1U, 0U));
}

/* Okuma hatasiz donup veri bozulursa (bit cevrimi) goruntu CRC ile elenir. */
void test_image_read_with_flipped_bit_is_not_activated(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));

    mock_flip_image_read();

    TEST_ASSERT_FALSE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 0U, 0U));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
}

/* Iki slot okunamiyor: bos Flash gibi varsayilan gecmis etkinlesmez. */
void test_unreadable_slots_are_not_treated_as_blank_flash(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    save_images(0U);

    mock_spi_timeout_at_read(1U);

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_FALSE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 0U, 0U));
    assert_images_unchanged(0U);

    reboot_after_spi_recovery();
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
}

/* CRC'si gecerli ama yazma indeksi sinir disi olan kopyalar bozuk sayilir:
 * gecmis bos baslar ve ekleme baska fazin kaydini ya da diziyi asmaz. */
static void check_out_of_range_index_is_corrupt(uint8_t index)
{
    boot_virgin();
    add_temp_fault(0U, 1U);
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    set_temp_index_with_valid_crc(0U, index);
    fault_log_init();

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 1U));
    add_temp_fault(0U, 0U);
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 1U));
}

void test_valid_crc_with_index_15_is_treated_as_corrupt(void)
{
    check_out_of_range_index_is_corrupt(15U);
}

void test_valid_crc_with_index_255_is_treated_as_corrupt(void)
{
    check_out_of_range_index_is_corrupt(255U);
}

/* Bekleyen kayit varken flush sirasinda okuma zaman asimi: gecis reddedilir,
 * kaydedilmemis RAM korunur ve SPI duzelince kalicilasir. */
void test_flush_read_timeout_keeps_unsaved_record(void)
{
    boot_virgin();
    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_TRUE(fault_log_add(111.0f, 1110U, 0U, 0U, 0U, 0U, 0U));

    mock_spi_timeout_at_read(1U);

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_NOT_EQUAL(0, fault_log_sync());

    mock_spi_recover();
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_init();
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
}

/* Sync sirasinda slotlar okunamiyor: yazma girisimi yapilmaz, RAM'deki
 * kaydedilmemis kayit ve sequence degismez. */
void test_sync_read_timeout_makes_no_write_attempt(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    TEST_ASSERT_TRUE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 0U, 0U));
    const uint32_t primary_writes = mock_writes_primary(0U);
    const uint32_t backup_writes  = mock_writes_backup(0U);

    mock_spi_timeout_at_read(1U);

    TEST_ASSERT_NOT_EQUAL(0, fault_log_sync());
    TEST_ASSERT_EQUAL_UINT32(primary_writes, mock_writes_primary(0U));
    TEST_ASSERT_EQUAL_UINT32(backup_writes, mock_writes_backup(0U));
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));

    mock_spi_recover();
    TEST_ASSERT_EQUAL_INT(0, fault_log_sync());
    fault_log_init();
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
}

/* A okunur, B'nin basligi okunurken zaman asimi: RAM'e dokunulmaz, onceki
 * fider RAM'den hizmet vermeye devam eder. A dogrulamasi 10 okumadir
 * (baslik + 8 parca + CRC). */
void test_backup_read_timeout_keeps_previous_feeder_active(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    add_temp_fault(0U, 0U);

    mock_spi_timeout_at_read(11U);

    TEST_ASSERT_EQUAL_UINT8(0U, fault_log_get_temp_count(1U, 0U));
    TEST_ASSERT_EQUAL_UINT8(2U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_FALSE(fault_log_add(222.0f, 2220U, 0U, 0U, 0U, 1U, 0U));
}

/* Yedek onarilirken hedef dogrulamasi zaman asimina ugrar: sync hata doner. */
void test_repair_target_verify_timeout_fails_sync(void)
{
    boot_virgin();
    add_temp_fault(0U, 0U);
    memset(mock_slot_image_rw(true, 0U), 0xFF, IMAGE_LEN);

    /* A: 10 okuma, B basligi: 1, A'dan kopya: 8 parca; 20. okuma hedef baslik. */
    mock_spi_timeout_at_read(20U);

    TEST_ASSERT_NOT_EQUAL(0, fault_log_sync());

    reboot_after_spi_recovery();
    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_MEMORY(mock_slot_image_rw(false, 0U), mock_slot_image_rw(true, 0U), IMAGE_LEN);
}

/* Yalniz yedekte CRC'si gecerli sinir disi kalici indeks: ana kopya yuklenir,
 * yedek ondan onarilir. */
void test_single_copy_with_bad_index_is_repaired_from_good_copy(void)
{
    uint8_t *backup;
    crc32_t  crc;

    boot_virgin();
    add_temp_fault(0U, 0U);
    backup = mock_slot_image_rw(true, 0U);
    backup[TEMP_INDEX_OFFSET + PHASE_MAX] = 255U;
    crc = crc32_finalize(crc32_update(crc32_init(), backup, IMAGE_CRC_OFFSET));
    memcpy(&backup[IMAGE_CRC_OFFSET], &crc, sizeof(crc));

    fault_log_init();

    TEST_ASSERT_EQUAL_UINT8(1U, fault_log_get_temp_count(0U, 0U));
    TEST_ASSERT_EQUAL_MEMORY(mock_slot_image_rw(false, 0U), mock_slot_image_rw(true, 0U), IMAGE_LEN);
}

/*** end of file ***/
