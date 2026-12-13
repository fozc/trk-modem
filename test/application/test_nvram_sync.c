/*
 * test_nvram_sync.c
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Two-slot NVRAM: verified peer before erase, newest-image selection and torn-write recovery.
 */
#include "unity.h"
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "app_nvram.h"
#include "rf_config.h"
#include "crc32.h"
#include "iec104_util.h"
#include "iec104_config.h"
#include "nvram_flash_fake.h"
#include "auth_defaults_fixture.h"

TEST_SOURCE_FILE("app_nvram.c")
TEST_SOURCE_FILE("nvram_flash_fake.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("iec104_util.c")
TEST_SOURCE_FILE("gsm_utils_real.c")
TEST_SOURCE_FILE("rf_config.c")
TEST_SOURCE_FILE("rf_scp_codec.c")
TEST_SOURCE_FILE("rf_scp.c")

#define check(condition, message) TEST_ASSERT_TRUE_MESSAGE((condition), (message))

/* ---- helpers --------------------------------------------------------- */

static void boot_virgin(void)
{
    mock_reset();
    check(app_nvram_init() == 0, "boot: virgin init OK");
}

/* Power-cycle simulation: module state restarts, flash images stay. */
static void reboot(void)
{
    check(app_nvram_init() == 0, "reboot: init OK");
}

static app_nvram_t *img(uint32_t slot)
{
    return (app_nvram_t *)mock_slot_image_rw(slot);
}

static bool images_equal(void)
{
    return memcmp(mock_slot_image_rw(MOCK_SLOT_A), mock_slot_image_rw(MOCK_SLOT_B), sizeof(app_nvram_t)) == 0;
}

/* Patch an image's sequence field and mend the stored CRC so the image
 * stays valid (used for the wrap test). */
static void craft_sequence(uint32_t slot, uint32_t seq)
{
    app_nvram_t *image = img(slot);
    crc32_t crc;

    image->sequence = seq;
    image->length = (uint32_t)sizeof(app_nvram_t);
    crc = crc32_init();
    crc = crc32_update(crc, image, sizeof(app_nvram_t) - sizeof(image->crc));
    image->crc = crc32_finalize(crc);
}

/* ---- 1. Normal kullanim ---------------------------------------------- */

void test_normal_flow(void)
{
    boot_virgin();

    check(images_equal(), "T1: virgin defaults written to both slots");
    check(img(MOCK_SLOT_A)->sequence == 1U, "T1: provisioning starts at seq 1");
    check(app_nvram_get_gsm_log_level() == 2U, "T1: defaults readable");

    app_nvram_set_gsm_log_level(5U);
    check(app_nvram_sync(false) == 0, "T2: save succeeds");
    check(images_equal(), "T2: both slots carry the new image");
    check(img(MOCK_SLOT_A)->sequence == 2U, "T2: sequence advanced");
    check(img(MOCK_SLOT_A)->gsm_log_level == 5U, "T2: value stored");

    uint32_t wa = mock_write_buff_calls(MOCK_SLOT_A);
    uint32_t wb = mock_write_buff_calls(MOCK_SLOT_B);
    uint32_t ea = mock_erase_calls(MOCK_SLOT_A);

    check(app_nvram_sync(false) == 0, "T3: unchanged sync returns 0");
    check((mock_write_buff_calls(MOCK_SLOT_A) == wa) && (mock_write_buff_calls(MOCK_SLOT_B) == wb) &&
              (mock_erase_calls(MOCK_SLOT_A) == ea),
          "T3: unchanged data performs no writes");
}

/* ---- 2. Kurtarma ------------------------------------------------------ */

void test_recovery_only_a(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(5U);
    (void)app_nvram_sync(false);

    uint32_t seq_before = img(MOCK_SLOT_A)->sequence;
    memset(mock_slot_image_rw(MOCK_SLOT_B), 0xFF, 4096U);

    uint32_t wa = mock_write_buff_calls(MOCK_SLOT_A);
    uint32_t ea = mock_erase_calls(MOCK_SLOT_A);

    reboot();
    check(app_nvram_get_gsm_log_level() == 5U, "T4: values loaded from A");
    check(images_equal(), "T4: boot repaired B from A");
    check((mock_write_buff_calls(MOCK_SLOT_A) == wa) && (mock_erase_calls(MOCK_SLOT_A) == ea),
          "T4: repair did not touch A");
    check(mock_page_writes(MOCK_SLOT_B) > 0U, "T4: B rebuilt page by page");
    check(img(MOCK_SLOT_A)->sequence == seq_before, "T4: repair kept the sequence");
}

void test_recovery_only_b(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(6U);
    (void)app_nvram_sync(false);

    uint32_t seq_before = img(MOCK_SLOT_B)->sequence;
    memset(mock_slot_image_rw(MOCK_SLOT_A), 0xFF, 4096U);

    uint32_t wb = mock_write_buff_calls(MOCK_SLOT_B);

    reboot();
    check(app_nvram_get_gsm_log_level() == 6U, "T5: values loaded from B");
    check(images_equal(), "T5: boot repaired A from B");
    check(mock_write_buff_calls(MOCK_SLOT_B) == wb, "T5: repair did not touch B");
    check(img(MOCK_SLOT_A)->sequence == seq_before, "T5: repair kept the sequence");
}

void test_recovery_none(void)
{
    mock_reset();
    reboot();
    check(app_nvram_get_gsm_log_level() == 2U, "T6: defaults on empty flash");
    check(images_equal(), "T6: defaults written to both slots");
    check(img(MOCK_SLOT_A)->sequence == 1U, "T6: fresh sequence");
}

/* ---- 3. Yedek hazirlama ----------------------------------------------- */

void test_backup_prepared_before_a(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(5U);
    (void)app_nvram_sync(false);

    app_nvram_t old_image;
    memcpy(&old_image, mock_slot_image_rw(MOCK_SLOT_A), sizeof(app_nvram_t));

    /* B is stale/wiped and the A write will fail: the core must repair B
     * from A FIRST - so the good copy is never left without a twin. */
    memset(mock_slot_image_rw(MOCK_SLOT_B), 0xFF, 4096U);
    app_nvram_set_gsm_log_level(7U);
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_BEFORE_ERASE);

    check(app_nvram_sync(false) == -1, "T7: save rejected when A write fails");
    check(memcmp(mock_slot_image_rw(MOCK_SLOT_B), &old_image, sizeof(app_nvram_t)) == 0,
          "T7: B repaired to the old verified image before A was touched");
    check(memcmp(mock_slot_image_rw(MOCK_SLOT_A), &old_image, sizeof(app_nvram_t)) == 0,
          "T7: A untouched by the rejected save");
    check(app_nvram_get_gsm_log_level() == 7U, "T7: RAM value preserved");

    check(app_nvram_sync(false) == 0, "T7: retry succeeds");
    check(images_equal() && (img(MOCK_SLOT_A)->gsm_log_level == 7U), "T7: retry persisted the new value to both slots");
}

/* ---- 4. Hata ve retry -------------------------------------------------- */

void test_retry_after_a_failure(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(5U);

    uint32_t eb = mock_erase_calls(MOCK_SLOT_B);

    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_sync(false) == -1, "T8: A failure reports -1");
    check(!app_nvram_is_busy(), "T8: lock released on failure");
    check(mock_erase_calls(MOCK_SLOT_B) == eb, "T8: B never erased while A failed");
    check(app_nvram_get_gsm_log_level() == 5U, "T8: RAM value preserved");

    check(app_nvram_sync(false) == 0, "T8: retry succeeds");
    check(images_equal(), "T8: both slots consistent after retry");
    check(!app_nvram_is_busy(), "T8: lock released on success");
}

void test_retry_after_b_failure(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(9U);

    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_sync(false) == -1, "T9: B failure reports -1");
    check(img(MOCK_SLOT_A)->gsm_log_level == 9U, "T9: A holds the new verified image");
    check(!app_nvram_is_busy(), "T9: lock released on failure");

    uint32_t wa = mock_write_buff_calls(MOCK_SLOT_A);
    uint32_t wb = mock_write_buff_calls(MOCK_SLOT_B);

    check(app_nvram_sync(false) == 0, "T9: retry completes");
    check((mock_write_buff_calls(MOCK_SLOT_A) == wa) && (mock_write_buff_calls(MOCK_SLOT_B) == wb),
          "T9: retry rewrote NEITHER slot (repair + completion)");
    check(mock_page_writes(MOCK_SLOT_B) > 0U, "T9: missing twin rebuilt page by page from A");
    check(images_equal(), "T9: slots consistent");
}

/* ---- 5. RAM korunmasi (onarim flash->flash) ---------------------------- */

void test_ram_preserved_during_repair(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(4U);
    (void)app_nvram_sync(false);

    app_nvram_set_gsm_log_level(8U); /* unsaved change */
    memset(mock_slot_image_rw(MOCK_SLOT_B), 0xFF, 4096U);

    uint32_t wa = mock_write_buff_calls(MOCK_SLOT_A);

    mock_fail_erase(MOCK_SLOT_B);
    check(app_nvram_sync(false) == -1, "T11: repair failure reports -1");
    check(app_nvram_get_gsm_log_level() == 8U, "T11: unsaved RAM settings survived the failed repair");
    check(mock_write_buff_calls(MOCK_SLOT_A) == wa, "T11: A not written while its twin was broken");

    check(app_nvram_sync(false) == 0, "T11: retry repairs then saves");
    check(images_equal() && (img(MOCK_SLOT_A)->gsm_log_level == 8U), "T11: unsaved change persisted after repair");
}

/* ---- 6. Sequence ------------------------------------------------------- */

void test_sequence_behaviour(void)
{
    boot_virgin();

    app_nvram_set_gsm_log_level(3U);
    (void)app_nvram_sync(false);
    app_nvram_set_rf_log_level(3U);
    (void)app_nvram_sync(false);

    check(img(MOCK_SLOT_A)->sequence == 3U, "T12: sequence advances per save");

    /* Repair-only: corrupt B, save unchanged data - sequence must stay. */
    uint32_t seq_before = img(MOCK_SLOT_A)->sequence;
    memset(mock_slot_image_rw(MOCK_SLOT_B), 0xFF, 4096U);
    check(app_nvram_sync(false) == 0, "T13: repair-only sync succeeds");
    check(images_equal(), "T13: twin rebuilt");
    check(img(MOCK_SLOT_A)->sequence == seq_before, "T13: repair-only does not advance the sequence");
}

void test_factory_reset_keeps_sequence(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(7U);
    check(app_nvram_sync(false) == 0, "T14: custom settings stored");
    uint32_t seq_before = img(MOCK_SLOT_A)->sequence;

    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    app_nvram_set_defaults();
    check(app_nvram_sync(true) == -1, "T14: partial factory-reset write fails");

    reboot();
    check(app_nvram_get_gsm_log_level() == 2U, "T14: defaults loaded, not the stale settings");
    check(img(MOCK_SLOT_A)->sequence == (seq_before + 1U), "T14: defaults continue the sequence");
}

void test_sequence_wrap(void)
{
    boot_virgin();

    craft_sequence(MOCK_SLOT_A, 0xFFFFFFFEU);
    craft_sequence(MOCK_SLOT_B, 0xFFFFFFFEU);
    reboot();

    app_nvram_set_gsm_log_level(3U);
    check(app_nvram_sync(false) == 0, "T15: save at seq max-1");
    check(img(MOCK_SLOT_A)->sequence == 0xFFFFFFFFU, "T15: seq reaches max");

    app_nvram_set_rf_log_level(3U);
    check(app_nvram_sync(false) == 0, "T15: save wrapping past max");
    check(img(MOCK_SLOT_A)->sequence == 0U, "T15: sequence wrapped to 0");

    reboot();
    check(app_nvram_get_gsm_log_level() == 3U, "T15: wrapped image reloads correctly");
}

/* Iki gecerli slot hazirlar: eski goruntu (seviye 5, sequence 2) ve yeni
 * goruntu (seviye 6, sequence 3). Eski goruntu old_slot'a geri yazilir;
 * diger slot yeni goruntuyu tasir. */
static void prepare_old_and_new_slots(uint32_t old_slot)
{
    app_nvram_t old_image;

    boot_virgin();
    app_nvram_set_gsm_log_level(5U);
    check(app_nvram_sync(false) == 0, "seq: old image stored");
    memcpy(&old_image, mock_slot_image_rw(old_slot), sizeof(app_nvram_t));

    app_nvram_set_gsm_log_level(6U);
    check(app_nvram_sync(false) == 0, "seq: new image stored");
    memcpy(mock_slot_image_rw(old_slot), &old_image, sizeof(app_nvram_t));
}

void test_nvram_init_selects_newer_backup_sequence(void)
{
    /* Kaynak: project-overview "Persistent-data layout" - cift kopya
     * sequence ile secilir; yedek (B) daha yeniyse B yuklenir. */
    prepare_old_and_new_slots(MOCK_SLOT_A);
    check(img(MOCK_SLOT_A)->sequence == 2U, "seq: A holds the older image");
    check(img(MOCK_SLOT_B)->sequence == 3U, "seq: B holds the newer image");

    reboot();
    check(app_nvram_get_gsm_log_level() == 6U, "seq: newer backup B is loaded");
    check(images_equal(), "seq: A repaired from the newer B");
    check(img(MOCK_SLOT_A)->sequence == 3U, "seq: repaired A keeps sequence 3");
}

void test_nvram_init_selects_newer_primary_sequence(void)
{
    /* Kaynak: project-overview "Persistent-data layout" - ana (A) daha
     * yeniyse A yuklenir ve eski B, A'dan tazelenir. */
    prepare_old_and_new_slots(MOCK_SLOT_B);
    check(img(MOCK_SLOT_A)->sequence == 3U, "seq: A holds the newer image");
    check(img(MOCK_SLOT_B)->sequence == 2U, "seq: B holds the older image");

    reboot();
    check(app_nvram_get_gsm_log_level() == 6U, "seq: newer primary A is loaded");
    check(images_equal(), "seq: B refreshed from the newer A");
    check(img(MOCK_SLOT_B)->sequence == 3U, "seq: refreshed B carries sequence 3");
}

void test_nvram_init_selects_wrapped_sequence_as_newer(void)
{
    /* Kaynak: doc/nvram.md bolum 6 "Sequence: tasma" - uint32 sarmasinda
     * 0, 0xFFFFFFFF'ten sonra gelir ve daha yeni sayilir. */
    prepare_old_and_new_slots(MOCK_SLOT_A);
    craft_sequence(MOCK_SLOT_A, 0xFFFFFFFFU);
    craft_sequence(MOCK_SLOT_B, 0U);

    reboot();
    check(app_nvram_get_gsm_log_level() == 6U, "seq wrap: B with sequence 0 is newer than 0xFFFFFFFF");
    check(images_equal(), "seq wrap: A repaired from B");

    /* Yeni kayit en yeni sequence'in (0) devami olmalidir. */
    app_nvram_set_rf_log_level(3U);
    check(app_nvram_sync(false) == 0, "seq wrap: save after wrap");
    check(img(MOCK_SLOT_A)->sequence == 1U, "seq wrap: next sequence continues from 0");
}

/* ---- 7. Kesinti matrisi ------------------------------------------------ */

void test_torn_copy_rejected_and_repaired(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(5U);
    (void)app_nvram_sync(false);

    /* Torn B: boot repair interrupted mid-copy (page 4 of 10). */
    memset(mock_slot_image_rw(MOCK_SLOT_B), 0xFF, 4096U);
    mock_fail_page(MOCK_SLOT_B, 4);

    reboot();
    check(app_nvram_get_gsm_log_level() == 5U, "T10: settings readable while the twin is torn");
    check(!images_equal(), "T10: torn twin not trusted");

    /* Second interruption during the next repair attempt. */
    mock_fail_page(MOCK_SLOT_B, 7);
    reboot();
    check(app_nvram_get_gsm_log_level() == 5U, "T10: settings still readable after the second interruption");

    reboot();
    check(images_equal(), "T10: repair finally completes");
    check(app_nvram_get_gsm_log_level() == 5U, "T10: values intact");
}

void test_mixed_image_rejected(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(5U);
    (void)app_nvram_sync(false);

    /* Single-byte corruption in the middle of B: CRC must reject it. */
    uint8_t *b = mock_slot_image_rw(MOCK_SLOT_B);
    b[sizeof(app_nvram_t) / 2U] ^= 0x01U;

    reboot();
    check(app_nvram_get_gsm_log_level() == 5U, "T16: mixed image rejected, good copy loaded");
    check(images_equal(), "T16: corrupt twin rebuilt");
}

void test_retry_reuses_sequence(void)
{
    boot_virgin();

    uint32_t last_good = img(MOCK_SLOT_A)->sequence; /* 1 */

    app_nvram_set_gsm_log_level(4U);
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_sync(false) == -1, "T17: A failure reports -1");

    check(app_nvram_sync(false) == 0, "T17: retry succeeds");
    check(img(MOCK_SLOT_A)->sequence == (last_good + 1U), "T17: retry reused the same next sequence (no double bump)");
    check(images_equal(), "T17: slots consistent");
}

void test_iec_default_address_regions(void)
{
    boot_virgin();
    const breaker_t *breaker = app_nvram_get_breaker();
    for (uint32_t i = 0U; i < MAX_POWER_LINE_COUNT; i++)
    {
        const iec104_line_config_t *line = &breaker->line[i].iec104;
        uint32_t temp = iec104_ioa_3byte_to_uint32(line->temporary_fault);
        uint32_t perm = iec104_ioa_3byte_to_uint32(line->permanent_fault);
        check(temp == (100000U + (i * 1000U)), "IEC default: temporary base has its own region");
        check(perm == (200000U + (i * 1000U)), "IEC default: permanent base has its own region");
        check(0U == line->in_use, "IEC default: line remains disabled");
        check((temp + (i * 180U) + 179U) < 200000U, "IEC default: temporary window does not reach permanent region");
        if ((i + 1U) < MAX_POWER_LINE_COUNT)
        {
            check((temp + (i * 180U) + 179U) < (100000U + ((i + 1U) * 1180U)),
                  "IEC default: adjacent temporary windows do not overlap");
        }
    }
}

void test_periodic_default_is_off_and_saved_interval_survives_reboot(void)
{
    boot_virgin();
    check(0U == app_nvram_get_iec104_config()->periodical_send_interval, "IEC periodic: factory default is disabled");
    app_nvram_get_iec104_config_rw()->periodical_send_interval = 900U;
    check(0 == app_nvram_sync(false), "IEC periodic: custom interval saved");
    reboot();
    check(900U == app_nvram_get_iec104_config()->periodical_send_interval,
          "IEC periodic: reboot preserves the saved interval");
    app_nvram_set_defaults();
    check(0U == app_nvram_get_iec104_config()->periodical_send_interval,
          "IEC periodic: factory reset disables publication");
}

void test_factory_iec_addresses_are_unchanged(void)
{
    boot_virgin();
    const breaker_t *breaker = app_nvram_get_breaker();
    for (uint32_t i = 0U; i < MAX_POWER_LINE_COUNT; i++)
    {
        const iec104_line_config_t *iec = &breaker->line[i].iec104;

        for (uint32_t phase = 0U; phase < 3U; phase++)
        {
            const uint32_t iec_fields[] = {iec104_ioa_3byte_to_uint32(iec->anlik_akim[phase]),
                                           iec104_ioa_3byte_to_uint32(iec->enerji_varyok[phase]),
                                           iec104_ioa_3byte_to_uint32(iec->yuk_akimi_varyok[phase]),
                                           iec104_ioa_3byte_to_uint32(iec->rf_haberlesme_varyok[phase])};
            for (size_t field = 0U; field < 4U; field++)
            {
                check(iec_fields[field] == (1000U + (i * 100U) + (((uint32_t)field + 3U) * 10U) + phase),
                      "factory IEC: every point address unchanged");
            }
        }
    }
}
void test_detailed_save_distinguishes_failed_and_primary_only(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(9U);
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(APP_NVRAM_SAVE_FAILED == app_nvram_save(false), "detailed: failed A is not a verified new record");
    check(APP_NVRAM_SAVE_COMPLETE == app_nvram_save(false), "detailed: retry repairs and saves both copies");
    app_nvram_set_gsm_log_level(10U);
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(APP_NVRAM_SAVE_PRIMARY_ONLY == app_nvram_save(false), "detailed: failed B distinguishes verified A");
    check(10U == img(MOCK_SLOT_A)->gsm_log_level, "detailed: verified A contains the new setting");
    reboot();
    check(10U == app_nvram_get_gsm_log_level(), "detailed: reboot selects the new setting");
    check(APP_NVRAM_SAVE_COMPLETE == app_nvram_save(false), "detailed: repaired copies are complete");
}

void test_rf_staged_save_with_real_flash_failures(void)
{
    boot_virgin();
    rf_store_init();
    const rf_feeder_t previous = *rf_store_get(FEEDER_1);

    check(rf_store_stage_begin(), "RF: staging begins");
    rf_store_get_mutable(FEEDER_1)->config.ia_threshold = 27.0f;
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(-1 == rf_store_sync(), "RF: A failure rejects candidate");
    check(0 == memcmp(&previous, rf_store_get(FEEDER_1), sizeof(previous)), "RF: A failure preserves published store");
    check(0 == memcmp(&previous, &app_nvram_get_breaker_rw()->line[0].rf, sizeof(previous)),
          "RF: A failure restores mirror");
    check(0 == app_nvram_sync(false), "RF: later unrelated save succeeds");
    reboot();
    rf_store_init();
    check(0 == memcmp(&previous, rf_store_get(FEEDER_1), sizeof(previous)),
          "RF: later save never persists rejected candidate");
    check(rf_store_stage_begin(), "RF: second staging begins");
    rf_store_get_mutable(FEEDER_1)->config.ia_threshold = 28.0f;
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(1 == rf_store_sync(), "RF: B failure reports primary only");
    check(28.0f == rf_store_get(FEEDER_1)->config.ia_threshold, "RF: B failure retains verified candidate");
    reboot();
    rf_store_init();
    check(28.0f == rf_store_get(FEEDER_1)->config.ia_threshold, "RF: reboot agrees with primary-only result");
    check(0 == rf_store_sync(), "RF: manual retry completes copies");
}

static void update_image_crc(uint32_t slot)
{
    app_nvram_t *image = img(slot);
    image->crc = crc32_finalize(crc32_update(crc32_init(), image, sizeof(*image) - sizeof(image->crc)));
}

void test_invalid_header_or_crc_uses_valid_peer_without_data_loss(void)
{
    for (uint32_t slot = 0U; 2U > slot; slot++)
    {
        for (uint8_t fault = 0U; 5U > fault; fault++)
        {
            boot_virgin();
            app_nvram_set_gsm_log_level(1U);
            check(0 == app_nvram_sync(false), "header: baseline saved");
            const uint32_t sequence = img(slot)->sequence;
            switch (fault)
            {
            case 0U:
                img(slot)->magic ^= 1U;
                break;
            case 1U:
                img(slot)->schema_version++;
                break;
            case 2U:
                img(slot)->length = 0U;
                break;
            case 3U:
                img(slot)->length = UINT32_MAX;
                break;
            default:
                img(slot)->crc ^= 1U;
                break;
            }
            if (4U != fault)
            {
                update_image_crc(slot);
            }
            reboot();
            check(1U == app_nvram_get_gsm_log_level(), "header: valid peer retains the committed settings");
            check(sequence == img(MOCK_SLOT_A)->sequence, "header: repair keeps the committed sequence");
            check(images_equal(), "header: bad copy repaired from peer");
            check(!app_nvram_is_busy(), "header: repair releases the lock");
        }
    }
}

void test_repair_interrupted_at_every_page_retains_committed_settings(void)
{
    const uint32_t pages = ((uint32_t)sizeof(app_nvram_t) + 255U) / 256U;
    for (uint32_t slot = 0U; 2U > slot; slot++)
    {
        for (uint32_t page = 0U; pages > page; page++)
        {
            boot_virgin();
            app_nvram_set_gsm_log_level(1U);
            check(0 == app_nvram_sync(false), "page: baseline saved");
            const uint32_t sequence = img(slot)->sequence;
            (void)memset(mock_slot_image_rw(slot), 0xFF, 4096U);
            /* The 4 KB image has at most 16 pages; the mock uses int. */
            mock_fail_page(slot, (int)page);
            reboot();
            check(1U == app_nvram_get_gsm_log_level(), "page: interrupted repair retains settings in RAM");
            check(!app_nvram_is_busy(), "page: interrupted repair unlocks");
            check(0 == app_nvram_sync(false), "page: repair retry succeeds");
            check(images_equal(), "page: retry reconstructs both images");
            check(sequence == img(MOCK_SLOT_A)->sequence, "page: repair does not create a new settings revision");
            reboot();
            check(1U == app_nvram_get_gsm_log_level(), "page: settings survive restart after retry");
        }
    }
}

void test_two_invalid_images_provision_verified_defaults(void)
{
    boot_virgin();
    app_nvram_set_gsm_log_level(1U);
    check(0 == app_nvram_sync(false), "defaults: baseline saved");
    img(MOCK_SLOT_A)->magic = 0U;
    img(MOCK_SLOT_B)->magic = 0U;
    reboot();
    check(2U == app_nvram_get_gsm_log_level(), "defaults: corrupt images do not publish previous RAM settings");
    check(NVRAM_MAGIC == img(MOCK_SLOT_A)->magic, "defaults: provisioned image has the current magic");
    check(NVRAM_SCHEMA_VERSION == img(MOCK_SLOT_A)->schema_version,
          "defaults: provisioned image has the current schema");
    check(images_equal(), "defaults: verified copies agree");
}

void test_rf_inventory_journal_survives_save_and_torn_clear(void)
{
    boot_virgin();
    rf_inventory_journal_t *journal = app_nvram_get_rf_inventory_journal();
    journal->pending = 1U;
    journal->count = 1U;
    journal->entries[0].eui64[0] = 0x11U;
    journal->entries[0].zone = 1U;
    journal->entries[0].phase = 1U;
    app_nvram_get_breaker_rw()->line[0].rf.r_eui64[0] = 0U;
    check(APP_NVRAM_SAVE_COMPLETE == app_nvram_save(false), "RF journal: pending identity and desired target saved together");
    reboot();
    journal = app_nvram_get_rf_inventory_journal();
    check(1U == journal->pending && 1U == journal->count && 0x11U == journal->entries[0].eui64[0],
          "RF journal: pending delete survives power cycle");
    *journal = (rf_inventory_journal_t){0};
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(APP_NVRAM_SAVE_FAILED == app_nvram_save(false), "RF journal: interrupted A clear is rejected");
    reboot();
    journal = app_nvram_get_rf_inventory_journal();
    check(1U == journal->pending, "RF journal: old backup keeps pending operation after torn clear");
    *journal = (rf_inventory_journal_t){0};
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(APP_NVRAM_SAVE_PRIMARY_ONLY == app_nvram_save(false),
          "RF journal: verified A clear is reported separately from B failure");
    reboot();
    check(0U == app_nvram_get_rf_inventory_journal()->pending && images_equal(),
          "RF journal: newest verified clear wins and repairs backup");
}

void test_service_move_marker_and_target_survive_real_store_save_and_torn_clear(void)
{
    boot_virgin();
    rf_store_init();
    check(rf_store_stage_begin(), "service move: stage target");
    rf_feeder_t *target = rf_store_get_mutable(FEEDER_1);
    memset(target->r_eui64, 0, sizeof(target->r_eui64));
    memset(target->t_eui64, 0, sizeof(target->t_eui64));
    target->t_eui64[0] = 0x11U;
    app_nvram_get_rf_inventory_journal()->reserved = 0xA540U;
    check(rf_store_sync() == 0, "service move: target and marker saved together");
    check(images_equal() && (img(MOCK_SLOT_A)->schema_version == 1U) && (img(MOCK_SLOT_A)->length == sizeof(app_nvram_t)),
          "service move: layout and schema unchanged");
    reboot();
    rf_store_init();
    check((app_nvram_get_rf_inventory_journal()->reserved == 0xA540U) && (rf_store_get(FEEDER_1)->r_eui64[0] == 0U) &&
              (rf_store_get(FEEDER_1)->t_eui64[0] == 0x11U),
          "service move: reboot restores pending marker with the new target");
    app_nvram_get_rf_inventory_journal()->reserved = 0U;
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_save(false) == APP_NVRAM_SAVE_FAILED, "service move: torn clear reports failure");
    reboot();
    rf_store_init();
    check((app_nvram_get_rf_inventory_journal()->reserved == 0xA540U) && (rf_store_get(FEEDER_1)->t_eui64[0] == 0x11U),
          "service move: old verified copy preserves the guard");
    app_nvram_get_rf_inventory_journal()->reserved = 0U;
    check(app_nvram_save(false) == APP_NVRAM_SAVE_COMPLETE, "service move: verified clear succeeds");
    reboot();
    check(app_nvram_get_rf_inventory_journal()->reserved == 0U, "service move: cleared marker survives reboot");
}

void test_modbus_config_primary_only_boot_selects_new(void)
{
    /* MB-07: a save that writes A (new baud) but fails on B leaves the
     * new image in A with a higher sequence. On reboot the A image wins
     * and the NEW baud is active - a RAM-only rollback does not undo
     * the Flash copy. */
    boot_virgin();
    {
        modbus_configs_t *cfg = (modbus_configs_t *)app_nvram_get_modbus_config();
        cfg->baud_rate = 9600U;
        cfg->device_addr = 17U;
    }
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(APP_NVRAM_SAVE_PRIMARY_ONLY == app_nvram_save(false), "Modbus cfg: A written, B failed -> PRIMARY_ONLY");

    reboot();
    const modbus_configs_t *active = app_nvram_get_modbus_config();
    check(active->baud_rate == 9600U, "Modbus cfg: reboot selects new baud from A");
    check(active->device_addr == 17U, "Modbus cfg: reboot selects new device_addr from A");
}

void test_schema_one_rejects_old_v5_image_and_loads_defaults(void)
{
    /* WP-J: BOTH slots carry a CRC-valid schema-5 image with non-default
     * settings. After reboot the schema mismatch must reject them and
     * load factory defaults (stop_bits=1, baud=115200, addr=23). */
    boot_virgin();
    for (uint32_t slot = 0U; 2U > slot; slot++)
    {
        app_nvram_t *image = img(slot);
        image->schema_version = 5U;
        image->modbus_config.stop_bits = 2U;
        image->modbus_config.baud_rate = 9600U;
        image->modbus_config.device_addr = 77U;
        image->length = (uint32_t)sizeof(app_nvram_t);
        image->crc = crc32_finalize(crc32_update(crc32_init(), image, sizeof(app_nvram_t) - sizeof(image->crc)));
    }

    reboot();

    /* Schema 5 != 1: factory defaults must be loaded, NOT the old
     * 9600/8N2/77 values from the schema-5 images. */
    const modbus_configs_t *cfg = app_nvram_get_modbus_config();
    check(cfg->stop_bits == 1U, "v5 image: stop_bits defaults to 1, not old 2");
    check(cfg->baud_rate == 115200U, "v5 image: baud defaults to 115200, not old 9600");
    check(cfg->device_addr == 23U, "v5 image: addr defaults to 23, not old 77");
}

void test_stop_bits_persisted_and_restored_on_reboot(void)
{
    /* WP-J: save with stop_bits=2, reboot, verify it's restored. */
    boot_virgin();
    {
        modbus_configs_t *cfg = (modbus_configs_t *)app_nvram_get_modbus_config();
        cfg->stop_bits = 2U;
        cfg->baud_rate = 9600U;
    }
    check(APP_NVRAM_SAVE_COMPLETE == app_nvram_save(false), "Save with stop_bits=2 and baud=9600");

    reboot();
    const modbus_configs_t *cfg = app_nvram_get_modbus_config();
    check(cfg->stop_bits == 2U, "stop_bits=2 survives reboot");
    check(cfg->baud_rate == 9600U, "baud=9600 survives reboot");

    /* Change back to 1 and verify round trip. */
    ((modbus_configs_t *)app_nvram_get_modbus_config())->stop_bits = 1U;
    check(APP_NVRAM_SAVE_COMPLETE == app_nvram_save(false), "Save with stop_bits=1");
    reboot();
    check(app_nvram_get_modbus_config()->stop_bits == 1U, "stop_bits=1 survives reboot");
}

void test_schema_three_uses_defaults_without_migration(void)
{
    boot_virgin();
    for (uint32_t slot = 0U; 2U > slot; slot++)
    {
        app_nvram_t *image = img(slot);
        image->schema_version = 3U;
        image->length = 2476U;
        image->modem_config.serial_number = 12345U;
        crc32_t crc = crc32_init();
        crc = crc32_update(crc, image, 2472U);
        const uint32_t stored_crc = crc32_finalize(crc);
        memcpy((uint8_t *)image + 2472U, &stored_crc, sizeof(stored_crc));
    }
    reboot();
    check(DEVICE_DEFAULT_SERIAL_NUMBER == app_nvram_get_device_serial_number(),
          "Schema 3: development images reset settings as explicitly chosen");
    check(NVRAM_SCHEMA_VERSION == img(MOCK_SLOT_A)->schema_version && images_equal(),
          "Schema 3: both slots become current schema without migration");
    check(0U == app_nvram_get_rf_inventory_journal()->pending, "Schema 3: no invented pending device operation");
}

void test_relay_states_and_retention(void)
{
    boot_virgin();
    check(app_nvram_retain_output_states(), "relay: retention enabled by default");
    check(0U == app_nvram_get_relay_states(), "relay: defaults OFF");
    for (uint8_t states = 0U; 4U > states; states++)
    {
        check(app_nvram_save_relay_states(states), "relay: save all combinations");
        reboot();
        check(states == app_nvram_get_relay_states(), "relay: reboot retains bits");
    }
    const uint32_t writes = mock_write_buff_calls(MOCK_SLOT_A);
    check(app_nvram_save_relay_states(3U), "relay: repeated command accepted");
    check(writes == mock_write_buff_calls(MOCK_SLOT_A), "relay: repeated command does not erase Flash");
    check(!app_nvram_save_relay_states(4U), "relay: invalid bits rejected");
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_BEFORE_ERASE);
    check(!app_nvram_save_relay_states(0U), "relay: failed A rejects command");
    check(3U == app_nvram_get_relay_states(), "relay: failed save restores RAM");
    reboot();
    check(3U == app_nvram_get_relay_states(), "relay: failed save keeps old Flash");
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_save_relay_states(1U), "relay: verified A accepts command");
    reboot();
    check(1U == app_nvram_get_relay_states(), "relay: verified A survives reboot");
    check(app_nvram_set_output_retention(false), "relay: disable retention");
    check(0 == app_nvram_sync(false), "relay: persist disabled preference");
    const uint32_t disabled_writes = mock_write_buff_calls(MOCK_SLOT_A);
    check(app_nvram_save_relay_states(2U), "relay: disabled tracks current RAM");
    check(disabled_writes == mock_write_buff_calls(MOCK_SLOT_A), "relay: disabled commands do not write Flash");
    check(app_nvram_set_output_retention(true), "relay: reenable with current state");
    check(0 == app_nvram_sync(false), "relay: save reenabled preference");
    reboot();
    check(app_nvram_retain_output_states() && (2U == app_nvram_get_relay_states()),
          "relay: enabling saves current state, not stale state");
}

void test_previous_layout_uses_defaults(void)
{
    boot_virgin();
    img(MOCK_SLOT_A)->modem_config.serial_number = 26000123U;
    uint8_t old_image[1976U];
    memset(old_image, 0, sizeof(old_image));
    memcpy(old_image, mock_slot_image_rw(MOCK_SLOT_A), offsetof(app_nvram_t, auth_records));
    const uint32_t old_schema = 1U;
    memcpy(&old_image[4], &old_schema, sizeof(old_schema));
    const uint32_t old_length = sizeof(old_image);
    memcpy(&old_image[8], &old_length, sizeof(old_length));
    const uint32_t crc = crc32_finalize(crc32_update(crc32_init(), old_image, sizeof(old_image) - sizeof(uint32_t)));
    memcpy(&old_image[sizeof(old_image) - sizeof(crc)], &crc, sizeof(crc));
    memcpy(mock_slot_image_rw(MOCK_SLOT_A), old_image, sizeof(old_image));
    memcpy(mock_slot_image_rw(MOCK_SLOT_B), old_image, sizeof(old_image));
    reboot();
    check(1U == NVRAM_SCHEMA_VERSION, "defaults: schema version stays 1");
    check(app_nvram_get_modem_config_rw()->serial_number == DEVICE_DEFAULT_SERIAL_NUMBER,
          "defaults: unsupported length resets old configuration");
    check(sizeof(app_nvram_t) == img(MOCK_SLOT_A)->length, "relay: old length reprovisions current layout");
    check(app_nvram_retain_output_states() && (0U == app_nvram_get_relay_states()),
          "relay: old CRC bytes cannot become output commands");
}

void test_previous_schema_one_length_keeps_configuration_and_adds_local_io(void)
{
    boot_virgin();
    const uint32_t old_length = NVRAM_V1_PRE_LOCAL_IO_LENGTH;
    const size_t old_crc_offset = old_length - sizeof(uint32_t);
    for (uint32_t slot = MOCK_SLOT_A; slot <= MOCK_SLOT_B; slot++)
    {
        app_nvram_t *image = img(slot);
        image->length = old_length;
        image->modem_config.serial_number = 26000123U;
        image->iec104_config.scada_port = 2415U;
        image->relay_states = 2U;
        const uint32_t crc = crc32_finalize(crc32_update(crc32_init(), image, old_crc_offset));
        memcpy(&mock_slot_image_rw(slot)[old_crc_offset], &crc, sizeof(crc));
    }
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_AFTER_ERASE);
    TEST_ASSERT_NOT_EQUAL(0, app_nvram_init());
    TEST_ASSERT_EQUAL_UINT32(old_length, img(MOCK_SLOT_B)->length);
    reboot();
    TEST_ASSERT_EQUAL_UINT32(26000123U, app_nvram_get_modem_config_rw()->serial_number);
    TEST_ASSERT_EQUAL_UINT16(2415U, app_nvram_get_iec104_config()->scada_port);
    TEST_ASSERT_EQUAL_UINT8(2U, app_nvram_get_relay_states());
    TEST_ASSERT_EQUAL_UINT32(1U, img(MOCK_SLOT_A)->schema_version);
    TEST_ASSERT_EQUAL_UINT32(sizeof(app_nvram_t), img(MOCK_SLOT_A)->length);
    TEST_ASSERT_TRUE(images_equal());
    const iec104_local_io_config_t defaults = IEC104_LOCAL_IO_DEFAULTS;
    TEST_ASSERT_EQUAL_MEMORY(&defaults, app_nvram_get_ioa_io(), sizeof(defaults));

    iec104_local_io_config_t local_io = defaults;
    local_io.din[3] = 800004U;
    app_nvram_set_ioa_io(&local_io);
    TEST_ASSERT_EQUAL_INT(0, app_nvram_sync(false));
    reboot();
    TEST_ASSERT_EQUAL_UINT32(800004U, app_nvram_get_ioa_io()->din[3]);
}

void test_password_save_handles_partial_flash_commit_and_factory_reset(void)
{
    boot_virgin();
    const auth_record_t defaults = *app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN);
    const uint32_t revision = app_nvram_auth_revision(AUTH_ACCOUNT_ADMIN);
    auth_record_t changed = defaults;
    changed.digest[0] ^= 1U;
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_BEFORE_ERASE);
    TEST_ASSERT_FALSE(app_nvram_save_auth_record(AUTH_ACCOUNT_ADMIN, &changed));
    TEST_ASSERT_EQUAL_UINT32(revision, app_nvram_auth_revision(AUTH_ACCOUNT_ADMIN));
    TEST_ASSERT_EQUAL_MEMORY(&defaults, app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN), sizeof(defaults));

    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    TEST_ASSERT_TRUE(app_nvram_save_auth_record(AUTH_ACCOUNT_ADMIN, &changed));
    TEST_ASSERT_EQUAL_UINT32(revision + 1U, app_nvram_auth_revision(AUTH_ACCOUNT_ADMIN));
    reboot();
    TEST_ASSERT_EQUAL_MEMORY(&changed, app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN), sizeof(changed));
    app_nvram_set_defaults();
    TEST_ASSERT_EQUAL_UINT32(revision + 2U, app_nvram_auth_revision(AUTH_ACCOUNT_ADMIN));
    TEST_ASSERT_EQUAL_INT(0, app_nvram_sync(true));
    reboot();
    TEST_ASSERT_EQUAL_MEMORY(&defaults, app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN), sizeof(defaults));
}

void test_previous_password_iterations_reset_settings_once(void)
{
    boot_virgin();
    const auth_record_t default_admin = *app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN);
    const auth_record_t default_factory = *app_nvram_get_auth_record(AUTH_ACCOUNT_FACTORY);
    for (uint32_t slot = MOCK_SLOT_A; slot <= MOCK_SLOT_B; slot++)
    {
        app_nvram_t *image = img(slot);
        image->auth_iterations = 0U;
        image->modem_config.serial_number = 26000123U;
        image->auth_records[AUTH_ACCOUNT_ADMIN].digest[0U] ^= 1U;
        image->auth_records[AUTH_ACCOUNT_FACTORY].digest[0U] ^= 1U;
        craft_sequence(slot, 7U);
    }

    reboot();
    TEST_ASSERT_EQUAL_UINT16(AUTH_DEFAULT_ITERATIONS, img(MOCK_SLOT_A)->auth_iterations);
    TEST_ASSERT_EQUAL_UINT32(DEVICE_DEFAULT_SERIAL_NUMBER, app_nvram_get_modem_config_rw()->serial_number);
    TEST_ASSERT_EQUAL_MEMORY(&default_admin, app_nvram_get_auth_record(AUTH_ACCOUNT_ADMIN), sizeof(default_admin));
    TEST_ASSERT_EQUAL_MEMORY(&default_factory, app_nvram_get_auth_record(AUTH_ACCOUNT_FACTORY), sizeof(default_factory));
    TEST_ASSERT_TRUE(images_equal());

    app_nvram_get_modem_config_rw()->serial_number = 26000124U;
    TEST_ASSERT_EQUAL_INT(0, app_nvram_sync(false));
    reboot();
    TEST_ASSERT_EQUAL_UINT32(26000124U, app_nvram_get_modem_config_rw()->serial_number);
}

void test_rfwu_save_reports_failure_and_preserves_durable_state(void)
{
    boot_virgin();
    const rfwu_nvram_t previous = *app_nvram_get_rfwu();
    rfwu_nvram_t next = previous;
    next.magic = 0xFEEDFACEU;
    next.total_size = 8192U;
    next.received_bytes = 4096U;
    check(!app_nvram_set_rfwu(NULL), "RFWU: null record rejected");
    mock_fail_write(MOCK_SLOT_A, MOCK_FAIL_BEFORE_ERASE);
    check(!app_nvram_set_rfwu(&next), "RFWU: primary failure reported");
    check(memcmp(&previous, app_nvram_get_rfwu(), sizeof(previous)) == 0, "RFWU: failed save restores RAM record");
    reboot();
    check(memcmp(&previous, app_nvram_get_rfwu(), sizeof(previous)) == 0, "RFWU: reboot retains previous checkpoint");
    mock_fail_write(MOCK_SLOT_B, MOCK_FAIL_AFTER_ERASE);
    check(app_nvram_set_rfwu(&next), "RFWU: verified primary is durable with backup failure");
    reboot();
    check(memcmp(&next, app_nvram_get_rfwu(), sizeof(next)) == 0,
          "RFWU: durable primary survives reboot and repairs backup");
}

void setUp(void)
{
}

void tearDown(void)
{
}

/*** end of file ***/
