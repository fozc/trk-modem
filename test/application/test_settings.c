/*
 * test_settings.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * settings modulunun gercek libnvram ve spi_flash_log ile NOR modeli
 * uzerindeki davranisi: varsayilanlar, kalicilik, hata yollari, role
 * koruma gecisleri, fabrika ayari kesintisi, guvenilmeyen SYSTEM ve AUTH
 * guveni.
 */

#include "unity.h"

#include "settings.h"
#include "nor_flash_model.h"
#include "spi_flash_organization.h"

#include <string.h>

TEST_SOURCE_FILE("nvram.c")
TEST_SOURCE_FILE("crc32.c")
TEST_SOURCE_FILE("spi_flash_log.c")
TEST_SOURCE_FILE("nor_flash_model.c")
TEST_SOURCE_FILE("flash_storage_model.c")

/* flash_storage_model.c saglar. flash_storage.h eklenirse Ceedling gercek
 * flash_storage.c'yi de baglar; bu yuzden bildirim burada yapilir. */
const nvram_port_t *flash_storage_get_nvram_port(void);

/* CSLOG cikisi testte kullanilmaz. */
bool console_logger_is_enabled_flag = false;

/* ELOG yerine cagri kaydi. Kayit politikasi gercek elog.c ile
 * test_elog_uart_recovery.c icinde sinanir; burada blok kimligi, sonuc ve
 * islem oncesi/sonrasi saglik dogrulanir. */
typedef struct
{
    uint16_t        block_id;
    nvram_result_t  result;
    nvram_health_t  previous_health;
    nvram_health_t  health;
} nvram_report_t;

#define MAX_REPORTS 32U

static nvram_report_t   reports[MAX_REPORTS];
static size_t           report_count;

void elog_log_nvram_block(uint16_t block_id, nvram_result_t result, nvram_health_t previous_health,
                          nvram_health_t health)
{
    /* Cok sayida acilis yapan testler yalniz ilk kayitlara bakar. */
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

/* spi_flash_log tam okumada watchdog besler; testte etkisizdir. */
void bsp_kick_wdt(void)
{
}

/* Modelde ayar bolgesinin baslangici 0'dir (flash_storage_model.c). */
#define MODEL_ADDR(addr)        ((uint32_t)(addr) - NVRAM_BLOCKS_ADDR)
#define SYSTEM_SLOT_A           MODEL_ADDR(NVRAM_BLOCK_ADDR(0U))
#define SYSTEM_SLOT_B           (SYSTEM_SLOT_A + (NVRAM_BLOCK_SIZE / 2U))
#define SYSTEM_BLOCK_ID         1U      /* settings.c SETTINGS_SYSTEM_ID */
#define OTHER_SYSTEM_VERSION    2U
#define AUTH_SLOT_A             MODEL_ADDR(NVRAM_BLOCK_ADDR(3U))
#define AUTH_SLOT_B             (AUTH_SLOT_A + (NVRAM_BLOCK_SIZE / 2U))

#define RELAY_LOG_START         MODEL_ADDR(RELAY_STATE_LOG_ADDR)
#define RELAY_LOG_END           (RELAY_LOG_START + RELAY_STATE_LOG_SIZE)

#define RELAY_1                 0x01U
#define RELAY_2                 0x02U

static void reboot(void)
{
    nor_model_clear_faults();
    settings_init();
}

static nvram_result_t set_retain(bool is_enabled)
{
    settings_system_t candidate = *settings_get_system();

    candidate.retain_output_states = is_enabled ? 1U : 0U;

    return settings_save_system(&candidate);
}

/* Fabrika varsayilaninda koruma kapalidir; koruma acik senaryolar bunu
 * baslangic kosulu olarak kurar. */
static void enable_retain(void)
{
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));
    TEST_ASSERT_EQUAL_UINT8(1U, settings_get_system()->retain_output_states);
}

/* Bir cihaz durumu kaydinin kac programlama cagrisi surdugunu olcer; son
 * cagri kaydin tamamlandigi (CRC'nin yazildigi) adimdir. */
static uint32_t relay_record_program_calls(void)
{
    const uint8_t states = settings_get_relay_states();

    nor_model_clear_faults();
    TEST_ASSERT_TRUE(settings_save_relay_states((uint8_t)(states ^ RELAY_2)));
    const uint32_t calls = nor_model_get_counters().program_calls;
    /* Koruma kapaliysa kayit yazilmaz ve hata enjeksiyonu bos kalir. */
    TEST_ASSERT_TRUE(calls > 0U);
    TEST_ASSERT_TRUE(settings_save_relay_states(states));
    nor_model_clear_faults();

    return calls;
}

static void set_baud_rate(uint32_t baud_rate)
{
    settings_system_t candidate = *settings_get_system();

    candidate.modbus.baud_rate = baud_rate;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
}

/* SYSTEM blogunun iki kopyasini saklar ve geri yazar; Flash'taki kaydin
 * eslestigi firmware'e donusu (veya bozulmanin giderilmesini) taklit eder. */
static uint8_t system_image[NVRAM_BLOCK_SIZE];

static void save_system_image(void)
{
    for (uint32_t offset = 0U; offset < NVRAM_BLOCK_SIZE; offset++) {
        system_image[offset] = nor_model_peek(SYSTEM_SLOT_A + offset);
    }
}

static void restore_system_image(void)
{
    for (uint32_t offset = 0U; offset < NVRAM_BLOCK_SIZE; offset++) {
        nor_model_poke(SYSTEM_SLOT_A + offset, system_image[offset]);
    }
}

/* SYSTEM'e baska surumde gecerli bir kayit yazar: acilista settings bunu
 * NVRAM_ERR_VERSION olarak gorur. Kayit guncel SYSTEM degerlerini tasir. */
static void write_other_system_version(void)
{
    static settings_system_t other_data;
    static settings_system_t other_defaults;
    nvram_t                  other =
    {
        .id         = SYSTEM_BLOCK_ID,
        .version    = OTHER_SYSTEM_VERSION,
        .data       = &other_data,
        .defaults   = &other_defaults,
        .size       = sizeof(settings_system_t),
        .flash_addr = NVRAM_BLOCK_ADDR(0U),
        .slot_size  = NVRAM_BLOCK_SIZE / 2U,
        .port       = flash_storage_get_nvram_port(),
    };

    other_defaults = *settings_get_system();
    nor_model_clear_faults();
    TEST_ASSERT_EQUAL(NVRAM_ERR_VERSION, nvram_load(&other));
    TEST_ASSERT_EQUAL(NVRAM_OK, nvram_restore_defaults(&other));
}

/* AUTH slotunun veri alaninda bir bayti bozar (basliktan sonraki ilk bayt). */
static void corrupt_slot(uint32_t slot_addr)
{
    const uint32_t addr = slot_addr + 32U;

    nor_model_poke(addr, (uint8_t)(nor_model_peek(addr) ^ 0x01U));
}

void setUp(void)
{
    nor_model_reset(4096U, 256U, 1U);
    report_count = 0U;
    settings_init();
}

void tearDown(void)
{
}

/* ------------------------------------------------------- varsayilanlar */

void test_blank_flash_loads_defaults(void)
{
    const settings_system_t *system = settings_get_system();

    TEST_ASSERT_EQUAL_UINT32(115200U, system->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(1U, system->modbus.stop_bits);
    TEST_ASSERT_EQUAL_UINT8(0U, system->retain_output_states);
    TEST_ASSERT_EQUAL_UINT32(99999999U, system->modem.serial_number);
    TEST_ASSERT_EQUAL_UINT16(45U, settings_get_iec104()->global.t1_max);
    TEST_ASSERT_EQUAL_UINT32(0U, settings_get_iec104()->global.periodical_send_interval);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_NOT_NULL(settings_get_auth());
}

void test_blank_flash_is_not_written_at_boot(void)
{
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().erase_calls);
}

/* ------------------------------------------------------- kalicilik */

void test_saved_system_survives_reboot(void)
{
    settings_system_t candidate = *settings_get_system();

    candidate.modbus.stop_bits = 2U;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));

    reboot();

    TEST_ASSERT_EQUAL_UINT8(2U, settings_get_system()->modbus.stop_bits);
}

void test_saved_iec104_interval_survives_reboot(void)
{
    settings_iec104_t candidate = *settings_get_iec104();

    candidate.global.periodical_send_interval = 30U;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_iec104(&candidate));

    reboot();

    TEST_ASSERT_EQUAL_UINT32(30U, settings_get_iec104()->global.periodical_send_interval);
}

void test_failed_save_keeps_ram_and_flash(void)
{
    settings_system_t candidate = *settings_get_system();

    candidate.modbus.baud_rate = 9600U;
    nor_model_fail_program_at(1U);

    TEST_ASSERT_NOT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);

    reboot();

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
}

void test_same_data_is_not_rewritten_when_both_copies_are_valid(void)
{
    settings_system_t candidate = *settings_get_system();

    candidate.modbus.device_addr = 7U;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
    nor_model_clear_faults();

    candidate = *settings_get_system();
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));

    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().erase_calls);
}

void test_rf_save_does_not_touch_other_blocks(void)
{
    settings_rf_t candidate = *settings_get_rf();

    candidate.feeder[0].in_use = true;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_rf(&candidate));

    reboot();

    TEST_ASSERT_TRUE(settings_get_rf()->feeder[0].in_use);
    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
}

/* ------------------------------------------------------- role durumu */

void test_retained_relay_state_survives_reboot(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1 | RELAY_2));

    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_1 | RELAY_2, settings_get_relay_states());
}

void test_unretained_relay_state_is_ram_only(void)
{
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    nor_model_clear_faults();

    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));

    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
}

void test_relay_state_is_rejected_when_write_fails(void)
{
    enable_retain();
    nor_model_fail_program_at(1U);

    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
}

/* F19: koruma kapatilip acilinca guncel durum korunur ve yeniden kaydedilir;
 * kapaliyken gunluk 0'a cekildigi icin acilista eski kayit uygulanmaz. */
void test_retain_off_then_on_keeps_and_logs_current_state(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));

    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
    reboot();
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());

    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());

    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
}

/* F19: koruma kapaliyken baska bir SYSTEM kaydi guncel durumu degistirmez ve
 * role gunlugune yazmaz. */
void test_system_save_with_retain_off_keeps_relay_state_and_log(void)
{
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    uint32_t checksum_before = 0U;
    for (uint32_t addr = RELAY_LOG_START; addr < RELAY_LOG_END; addr++) {
        checksum_before = (checksum_before * 31U) + nor_model_peek(addr);
    }

    set_baud_rate(9600U);

    uint32_t checksum_after = 0U;
    for (uint32_t addr = RELAY_LOG_START; addr < RELAY_LOG_END; addr++) {
        checksum_after = (checksum_after * 31U) + nor_model_peek(addr);
    }
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
    TEST_ASSERT_EQUAL_UINT32(checksum_before, checksum_after);
}

void test_retain_on_logs_current_state_before_system(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_2));

    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));

    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_2, settings_get_relay_states());
}

void test_retain_on_is_refused_when_relay_log_write_fails(void)
{
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    nor_model_fail_program_at(1U);

    TEST_ASSERT_EQUAL(NVRAM_ERR_WRITE, set_retain(true));
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_system()->retain_output_states);
}

/* F22: Koruma acilirken SYSTEM commit'i Flash'a ulasir ama geri okunamaz.
 * Commit, baslik (16) + veri + CRC (4) sonrasindadir; write_align 1'dir. */
void test_uncertain_retain_on_locks_relay_writes(void)
{
    const uint32_t commit_addr = SYSTEM_SLOT_A + 16U + (uint32_t)sizeof(settings_system_t) + 4U;

    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    /* Iki kopya da gecerli oldugundan kutuphane once A slotunu yazar. */
    nor_model_fail_reads_in(commit_addr, commit_addr + 4U);

    TEST_ASSERT_EQUAL(NVRAM_ERR_UNCERTAIN, set_retain(true));

    /* Kalici koruma bilinmiyor: OFF kabul edilirse reboot'ta ON geri gelir. */
    TEST_ASSERT_FALSE(settings_save_relay_states(0U));
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());

    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
}

/* ------------------------------------------- guvenilmeyen SYSTEM (K12) */

/* Iki SYSTEM kopyasi bozuk: RAM'deki varsayilan (koruma kapali) gecicidir;
 * roleler enerjisiz baslar ve saglam role gunlugu sifirlanmaz. */
void test_corrupt_system_starts_relays_off_and_keeps_relay_log(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    save_system_image();
    corrupt_slot(SYSTEM_SLOT_A);
    corrupt_slot(SYSTEM_SLOT_B);

    nor_model_clear_faults();
    settings_init();

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);

    restore_system_image();
    reboot();

    TEST_ASSERT_EQUAL_UINT8(1U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
}

/* Bozuk SYSTEM'de koruma acilirsa once guncel durum yazilir; eski ON kaydi
 * acilista geri gelmez. */
void test_corrupt_system_retain_on_logs_current_state(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    corrupt_slot(SYSTEM_SLOT_A);
    corrupt_slot(SYSTEM_SLOT_B);
    reboot();

    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_2));
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));
    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_2, settings_get_relay_states());
}

/* SYSTEM'in bir kopyasi okunamiyor: okunamayan kopya daha yeni olabilir.
 * Roleler enerjisiz baslar, role kayitlari ve fabrika ayari Flash'a
 * dokunmadan reddedilir; okuma duzelince son kayit gelir. */
void test_unreadable_system_locks_relay_writes(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));

    nor_model_clear_faults();
    nor_model_fail_reads_in(SYSTEM_SLOT_B, SYSTEM_SLOT_B + (NVRAM_BLOCK_SIZE / 2U));
    settings_init();

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_2));
    TEST_ASSERT_FALSE(settings_save_relay_states(0U));
    TEST_ASSERT_FALSE(settings_factory_reset());
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().erase_calls);

    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
}

/* SYSTEM baska surumde: roleler enerjisiz baslar, komut yalniz RAM'de
 * uygulanir. Koruma acma girisimi SYSTEM kilitli oldugu icin role gunlugune
 * yazmadan reddedilir; kayda uyan firmware'e donulunce eski durum gelir. */
void test_other_system_version_rejects_retain_on_without_touching_relay_log(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_2));
    save_system_image();
    write_other_system_version();
    reboot();

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    nor_model_clear_faults();

    TEST_ASSERT_EQUAL(NVRAM_ERR_LOCKED, set_retain(true));
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().program_calls);
    TEST_ASSERT_EQUAL_UINT32(0U, nor_model_get_counters().erase_calls);

    restore_system_image();
    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_2, settings_get_relay_states());
}

/* SYSTEM baska surumde: fabrika ayari libnvram'in surum kurtarma yoluyla
 * tamamlanir ve acilis guncel surumle yapilir. */
void test_other_system_version_allows_factory_reset(void)
{
    enable_retain();
    set_baud_rate(9600U);
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    write_other_system_version();
    reboot();

    TEST_ASSERT_TRUE(settings_factory_reset());
    reboot();

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_2));
}

/* ------------------------------------------------------- fabrika ayari */

void test_factory_reset_restores_defaults_and_clears_relays(void)
{
    settings_system_t candidate = *settings_get_system();

    enable_retain();
    candidate.modbus.baud_rate = 9600U;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));

    TEST_ASSERT_TRUE(settings_factory_reset());

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());

    reboot();

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_system()->retain_output_states);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
}

void test_factory_reset_power_cut_is_completed_at_next_boot(void)
{
    settings_system_t candidate = *settings_get_system();

    candidate.modbus.baud_rate = 9600U;
    candidate.retain_output_states = 1U;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));

    /* Bekleyen isaret yazilir, ilk blok varsayilana donerken enerji kesilir. */
    for (uint32_t writes = 1U; writes < 40U; writes++)
    {
        nor_model_reset(4096U, 256U, 1U);
        settings_init();
        TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_system(&candidate));
        TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
        nor_model_clear_faults();
        nor_model_cut_power_after(writes);

        (void)settings_factory_reset();

        reboot();

        /* Ya hicbir sey yazilmadi ya da sifirlama tamamlandi; karisik
         * durumda ON role kalmaz. */
        if (settings_get_system()->modbus.baud_rate == 115200U) {
            TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
        } else {
            TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
        }
    }
}

void test_unfinished_factory_reset_blocks_relay_writes(void)
{
    enable_retain();
    /* Isaret yazilir, SYSTEM varsayilana donemez. */
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    nor_model_fail_erase_at(1U);

    TEST_ASSERT_FALSE(settings_factory_reset());

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));
}

/* ------------------------------------------------------- AUTH */

void test_corrupt_auth_copies_are_not_trusted(void)
{
    settings_auth_t candidate = *settings_get_auth();

    candidate.record[0].salt[0] ^= 0x5AU;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_auth(&candidate));

    corrupt_slot(AUTH_SLOT_A);
    corrupt_slot(AUTH_SLOT_B);
    reboot();

    TEST_ASSERT_NULL(settings_get_auth());
}

void test_unreadable_auth_is_not_trusted(void)
{
    settings_auth_t candidate = *settings_get_auth();

    candidate.record[0].salt[0] ^= 0x5AU;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_auth(&candidate));

    nor_model_clear_faults();
    nor_model_fail_reads_in(AUTH_SLOT_A, AUTH_SLOT_A + NVRAM_BLOCK_SIZE);
    settings_init();

    TEST_ASSERT_NULL(settings_get_auth());
}

void test_single_valid_auth_copy_is_trusted(void)
{
    settings_auth_t candidate = *settings_get_auth();

    candidate.record[0].salt[0] ^= 0x5AU;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_auth(&candidate));

    corrupt_slot(AUTH_SLOT_A);
    reboot();

    TEST_ASSERT_NOT_NULL(settings_get_auth());
    TEST_ASSERT_EQUAL_UINT8(candidate.record[0].salt[0], settings_get_auth()->record[0].salt[0]);
}

void test_factory_reset_restores_auth_trust(void)
{
    settings_auth_t candidate = *settings_get_auth();

    candidate.record[0].salt[0] ^= 0x5AU;
    TEST_ASSERT_EQUAL(NVRAM_OK, settings_save_auth(&candidate));
    corrupt_slot(AUTH_SLOT_A);
    corrupt_slot(AUTH_SLOT_B);
    reboot();
    TEST_ASSERT_NULL(settings_get_auth());

    TEST_ASSERT_TRUE(settings_factory_reset());

    TEST_ASSERT_NOT_NULL(settings_get_auth());
}

/* ------------------------------------------- belirsiz yazim (K12, F20, F21) */

/* K12: kayit Flash'a tamamen yazildi ama surucu hata dondu. Geri okuma istenen
 * kaydi dogrular: islem basarilidir ve acilista ayni durum gelir. */
void test_relay_write_landed_with_error_is_accepted_after_readback(void)
{
    enable_retain();
    const uint32_t calls = relay_record_program_calls();
    nor_model_fail_after_program_at(calls);

    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());

    reboot();

    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
}

/* K12: kayit hic yazilmadi. Geri okuma onceki kaydi dogrular: islem basarisiz,
 * guncel durum degismez ve ayni istek tekrar geldiginde yeniden yazilir. */
void test_relay_write_not_landed_fails_and_retry_is_written(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    nor_model_fail_program_at(1U);

    TEST_ASSERT_FALSE(settings_save_relay_states(0U));
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());

    nor_model_clear_faults();
    TEST_ASSERT_TRUE(settings_save_relay_states(0U));
    reboot();
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
}

/* K12: kayit yazildi, surucu hata dondu ve geri okuma da basarisiz. Komut
 * uygulanmaz, gunluk kilitlenir; yeni role kayitlari ve fabrika ayari
 * reddedilir. Yeniden baslatmada Flash'taki kayit (yeni durum) uygulanir. */
void test_unresolved_relay_write_locks_relay_log(void)
{
    enable_retain();
    const uint32_t calls = relay_record_program_calls();
    nor_model_fail_after_program_at(calls);
    nor_model_fail_reads_in(RELAY_LOG_START, RELAY_LOG_END);

    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());

    nor_model_clear_faults();
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_2));
    TEST_ASSERT_FALSE(settings_factory_reset());

    reboot();

    /* Bilinen kalan risk: reddedilen komutun kaydi acilista uygulanir. */
    TEST_ASSERT_EQUAL_UINT8(RELAY_1, settings_get_relay_states());
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_2));
}

/* F21-A: cihaz durumu acilista okunamazsa bekleyen sifirlama bilinemez; role
 * kayitlari koruma kapaliyken de reddedilir ve roleler kapali baslar. */
void test_unreadable_device_state_at_boot_locks_relay_writes(void)
{
    enable_retain();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(true));

    nor_model_clear_faults();
    nor_model_fail_reads_in(RELAY_LOG_START, RELAY_LOG_END);
    settings_init();

    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_FALSE(settings_factory_reset());

    /* Koruma kapaliyken de kilit gecerlidir; koruma guncel durum yazilamadigi
     * icin yeniden acilamaz. */
    TEST_ASSERT_EQUAL(NVRAM_OK, set_retain(false));
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));
    TEST_ASSERT_EQUAL(NVRAM_ERR_WRITE, set_retain(true));
}

/* F21-B: sifirlama isareti yazildi ama surucu hata dondu. Geri okuma isareti
 * dogrular ve sifirlama tamamlanir. */
void test_reset_flag_landed_with_error_completes_reset(void)
{
    enable_retain();
    set_baud_rate(9600U);
    const uint32_t calls = relay_record_program_calls();
    nor_model_fail_after_program_at(calls);

    TEST_ASSERT_TRUE(settings_factory_reset());

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
    reboot();
    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
}

/* F21-B: isaret yazildi, geri okuma basarisiz. Gunluk kilitlenir, role kaydi
 * isareti ezemez; yeniden baslatmada sifirlama tamamlanir. */
void test_unresolved_reset_flag_is_not_overwritten_and_completes_at_boot(void)
{
    enable_retain();
    set_baud_rate(9600U);
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    const uint32_t calls = relay_record_program_calls();
    nor_model_fail_after_program_at(calls);
    nor_model_fail_reads_in(RELAY_LOG_START, RELAY_LOG_END);

    TEST_ASSERT_FALSE(settings_factory_reset());
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());

    nor_model_clear_faults();
    TEST_ASSERT_FALSE(settings_save_relay_states(RELAY_1));

    reboot();

    TEST_ASSERT_EQUAL_UINT32(115200U, settings_get_system()->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
}

/* F20: isaret yazilamadi (onceki kayit dogrulandi). Sifirlama baslamaz, ayarlar
 * degismez; roleleri cagiran kapattigi icin guncel durum 0'dir. */
void test_reset_flag_not_written_keeps_settings_and_clears_current_relays(void)
{
    enable_retain();
    set_baud_rate(9600U);
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
    nor_model_fail_program_at(1U);

    TEST_ASSERT_FALSE(settings_factory_reset());

    TEST_ASSERT_EQUAL_UINT32(9600U, settings_get_system()->modbus.baud_rate);
    TEST_ASSERT_EQUAL_UINT8(0U, settings_get_relay_states());
    nor_model_clear_faults();
    TEST_ASSERT_TRUE(settings_save_relay_states(RELAY_1));
}

/* ------------------------------------------- NVRAM teshis kaydi (ELOG) */

void test_boot_reports_every_settings_block_load(void)
{
    TEST_ASSERT_EQUAL_UINT32(4U, report_count);

    for (size_t index = 0U; index < 4U; index++) {
        assert_report(index, (uint16_t)(index + 1U), NVRAM_DEFAULTS_LOADED, NVRAM_HEALTH_UNKNOWN,
                      NVRAM_HEALTH_NOT_PERSISTED);
    }
}

/* Bos Flash'ta ilk kayit: ikinci kopya silinemezse saglik NOT_PERSISTED'dan
 * dogrudan SINGLE_COPY'ye gecer; sonuc yine NVRAM_OK'dir. */
void test_first_save_reports_not_persisted_to_single_copy(void)
{
    report_count = 0U;
    nor_model_fail_erase_at(2U);

    set_baud_rate(9600U);

    TEST_ASSERT_EQUAL_UINT32(1U, report_count);
    assert_report(0U, SYSTEM_BLOCK_ID, NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED, NVRAM_HEALTH_SINGLE_COPY);
}

/* Commit okunamazsa blok kilitlenir ama saglik degismeyebilir; cagri yine
 * sonucu ve degismeyen sagligi iletir. */
void test_uncertain_save_reports_unchanged_health(void)
{
    const uint32_t commit_addr = SYSTEM_SLOT_A + 16U + (uint32_t)sizeof(settings_system_t) + 4U;

    report_count = 0U;
    nor_model_fail_reads_in(commit_addr, commit_addr + 4U);

    TEST_ASSERT_EQUAL(NVRAM_ERR_UNCERTAIN, set_retain(true));

    TEST_ASSERT_EQUAL_UINT32(1U, report_count);
    assert_report(0U, SYSTEM_BLOCK_ID, NVRAM_ERR_UNCERTAIN, NVRAM_HEALTH_NOT_PERSISTED,
                  NVRAM_HEALTH_NOT_PERSISTED);

    nor_model_clear_faults();
    TEST_ASSERT_EQUAL(NVRAM_ERR_LOCKED, set_retain(false));
    assert_report(1U, SYSTEM_BLOCK_ID, NVRAM_ERR_LOCKED, NVRAM_HEALTH_NOT_PERSISTED,
                  NVRAM_HEALTH_NOT_PERSISTED);
}

void test_corrupt_system_load_is_reported(void)
{
    set_baud_rate(9600U);
    corrupt_slot(SYSTEM_SLOT_A);
    corrupt_slot(SYSTEM_SLOT_B);
    report_count = 0U;

    reboot();

    assert_report(0U, SYSTEM_BLOCK_ID, NVRAM_ERR_CORRUPT, NVRAM_HEALTH_UNKNOWN, NVRAM_HEALTH_NOT_PERSISTED);
}

void test_factory_reset_reports_each_restored_block(void)
{
    set_baud_rate(9600U);
    report_count = 0U;

    TEST_ASSERT_TRUE(settings_factory_reset());

    TEST_ASSERT_EQUAL_UINT32(4U, report_count);
    assert_report(0U, SYSTEM_BLOCK_ID, NVRAM_OK, NVRAM_HEALTH_REDUNDANT, NVRAM_HEALTH_REDUNDANT);

    for (size_t index = 1U; index < 4U; index++) {
        assert_report(index, (uint16_t)(index + 1U), NVRAM_OK, NVRAM_HEALTH_NOT_PERSISTED,
                      NVRAM_HEALTH_REDUNDANT);
    }
}

/*** end of file ***/
