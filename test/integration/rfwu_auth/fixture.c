/*
 * fixture.c
 *
 *  Created on: Oct 03, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host-only RFWU dependency double; no hardware access. Oturum kaydi
 * gercek spi_flash_log ile RAM'deki NOR modeline (RFWU_LOG) yazilir.
 */
#include "raw_tcp_fw_update.h"
#include "app_ipc.h"
#include "boot.h"
#include "bsp.h"
#include "bsp_random.h"
#include "flash_storage.h"
#include "spi_flash_organization.h"
#include <string.h>

#define SESSION_SECTOR_SIZE    4096U

/* raw_tcp_fw_update.c icindeki rfwu_session_t ile ayni duzen (24 bayt). */
typedef struct
{
    uint32_t magic;
    uint32_t file_hash;
    uint32_t total_size;
    uint32_t received_bytes;
    uint32_t fw_crc;
    uint32_t fw_size;
} session_t;

static uint8_t session_flash[RFWU_LOG_SIZE];
static const fw_info_t installed_fw;
static uint32_t init_count;
static uint32_t write_count;
static uint32_t reboot_count;
static uint8_t response[64];
static uint32_t response_len;
static uint32_t tick;
static uint32_t nonce_word;
static bool rng_failure;
static bool init_failure;
static bool write_failure;
static bool finish_failure;
static bool persistence_failure;
static uint32_t finish_count;
static uint32_t written_bytes;
static uint32_t init_offset;

static uint8_t *session_bytes(uint32_t address, size_t length)
{
    if ((address < RFWU_LOG_ADDR) || ((address - RFWU_LOG_ADDR) + length > sizeof(session_flash)))
    {
        return NULL;
    }
    return &session_flash[address - RFWU_LOG_ADDR];
}

static int read_flash(uint32_t address, void *data, size_t length)
{
    const uint8_t *source = session_bytes(address, length);
    if (source == NULL)
    {
        return -1;
    }
    (void)memcpy(data, source, length);
    return 0;
}

static int program_flash(uint32_t address, const void *data, size_t length)
{
    uint8_t *target = session_bytes(address, length);
    const uint8_t *bytes = data;
    if ((target == NULL) || persistence_failure)
    {
        return -1;
    }
    for (size_t index = 0U; index < length; index++)
    {
        target[index] &= bytes[index];
    }
    return 0;
}

static int erase_flash(uint32_t address)
{
    uint8_t *target = session_bytes(address, SESSION_SECTOR_SIZE);
    if ((target == NULL) || persistence_failure)
    {
        return -1;
    }
    (void)memset(target, 0xFF, SESSION_SECTOR_SIZE);
    return 0;
}

const log_flash_ops_t *flash_storage_get_log_ops(void)
{
    static const log_flash_ops_t ops = {
        .read = read_flash, .program = program_flash, .erase_sector = erase_flash
    };
    return &ops;
}

void bsp_kick_wdt(void)
{
}

const fw_info_t *boot_get_installed_fw_info(void)
{
    return &installed_fw;
}

bool boot_is_installed_fw_approved(void)
{
    return false;
}

static bool open_session_log(log_ctx_t *ctx)
{
    const log_config_t config = {
        .base_addr    = RFWU_LOG_ADDR,
        .sector_count = RFWU_LOG_SIZE / SESSION_SECTOR_SIZE,
        .payload_size = sizeof(session_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    return log_init(ctx, &config) == LOG_OK;
}

/* Gunlukteki en yeni oturum; kayit yoksa sifir. */
static session_t stored_session(void)
{
    log_ctx_t ctx;
    session_t session = {0};
    bool is_found = false;
    if (open_session_log(&ctx))
    {
        (void)log_read_newest(&ctx, &session, sizeof(session), &is_found);
    }
    return session;
}

/* Imaj kimligi okunabilir: FINISH kimligi baglanmis oturum yazar. */
int app_ipc_read_download_image_id(uint32_t *crc, uint32_t *size)
{
    *crc = 0xC0FFEE01U;
    *size = 1U;
    return 0;
}

int app_ipc_request_update(uint32_t crc, uint32_t size, bool force)
{
    (void)crc;
    (void)size;
    (void)force;
    return APP_IPC_OK;
}

static int capture_response(const void *data, int len)
{
    if ((0 < len) && (sizeof(response) >= (size_t)len))
    {
        (void)memcpy(response, data, (size_t)len);
        response_len = (uint32_t)len;
    }
    return len;
}

static int fake_init(uint32_t size, uint32_t offset)
{
    (void)size;
    init_offset = offset;
    init_count++;
    return init_failure ? -1 : 0;
}

static int fake_write(const uint8_t *data, uint32_t size)
{
    (void)data;
    write_count++;
    if (write_failure)
    {
        return -1;
    }
    written_bytes += size;
    return 0;
}

static int fake_finish(uint32_t size)
{
    (void)size;
    finish_count++;
    return finish_failure ? -1 : 0;
}

static void fake_reboot(void)
{
    reboot_count++;
}

static const rfwu_fw_ops_t fw_ops =
{
    .fw_init = fake_init,
    .fw_write = fake_write,
    .fw_finish = fake_finish,
    .fw_reboot = fake_reboot
};

void fixture_reset(uint32_t key)
{

    (void)key;    /* Eski paylasilan anahtar alani kaldirildi; imza korunur. */
    (void)memset(session_flash, 0xFF, sizeof(session_flash));
    (void)memset(response, 0, sizeof(response));
    response_len = 0U;
    tick = 0U;
    nonce_word = 0x12345678U;
    rng_failure = false;
    init_failure = false;
    write_failure = false;
    finish_failure = false;
    persistence_failure = false;
    finish_count = 0U;
    written_bytes = 0U;
    init_offset = 0U;
    init_count = 0U;
    write_count = 0U;
    reboot_count = 0U;
    rfwu_init(capture_response);
    rfwu_register_fw_ops(&fw_ops);
}

uint32_t fixture_value(uint32_t field)
{
    switch (field)
    {
        case 0U: return response[4];
        case 1U: return response[RFWU_HEADER_SIZE];
        case 2U: return init_count;
        case 3U: return write_count;
        case 4U: return reboot_count;
        case 5U: return stored_session().total_size;
        case 6U: return stored_session().file_hash;
        case 7U: return finish_count;
        case 8U: return written_bytes;
        case 9U: return init_offset;
        case 10U: return stored_session().received_bytes;
        default: return 0U;
    }
}
uint32_t bsp_get_tick(void)
{
    return tick;
}

bool bsp_random_secure_word(uint32_t *value)
{
    *value = nonce_word++;
    return !rng_failure;
}

void fixture_advance_tick(uint32_t delta)
{
    tick += delta;
}

void fixture_rng_failure(bool failed)
{
    rng_failure = failed;
}

/* Kalici ilerlemeyi dogrudan gunluge yazar (sonraki erisimde okunur). */
void fixture_progress(uint32_t received)
{
    log_ctx_t ctx;
    session_t session = stored_session();
    session.received_bytes = received;
    if (open_session_log(&ctx))
    {
        (void)log_write_verified(&ctx, &session);
    }
    /* Yeniden acilis gibi: oturum gunlukten yeniden okunur. */
    rfwu_init(capture_response);
    rfwu_register_fw_ops(&fw_ops);
}

uint32_t fixture_response(uint8_t *data)
{
    (void)memcpy(data, response, sizeof(response));
    return response_len;
}

void fixture_fw_failure(uint8_t operation, bool failed)
{
    switch (operation)
    {
        case 1U: init_failure = failed; break;
        case 2U: write_failure = failed; break;
        case 3U: finish_failure = failed; break;
        case 4U: persistence_failure = failed; break;
        default: break;
    }
}
/*** end of file ***/
