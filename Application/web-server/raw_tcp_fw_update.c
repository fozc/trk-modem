/*
 * raw_tcp_fw_update.c
 *
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * RFWU - Raw Firmware Update Protocol over TCP port 80.
 *
 * Parser state machine:
 *   WAIT_HEADER (12 bytes) -> WAIT_DATA (data_len bytes) -> WAIT_CRC (4 bytes)
 *   -> validate CRC -> dispatch command -> WAIT_HEADER
 *
 * Received-bytes tracking:
 *   write_head        - in-memory offset of next expected byte (advances per chunk).
 *   session.received_bytes - NVRAM-persisted progress; only advances at 4 KB sector
 *                           boundaries so resume always starts on an aligned offset.
 */

#define CSLOG_MODULE LOG_MOD_HTTP
#include "raw_tcp_fw_update.h"

#include "boot.h"
#include "efw_crc.h"
#include "elog.h"
#include "app_ipc.h"
#include "bsp.h"
#include "bsp_random.h"
#include "hmac_sha256.h"
#include "rfwu_product_key.h"
#include "flash_storage.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"

#include <string.h>
#include <stddef.h>

/* -- Parser states ------------------------------------------------ */

typedef enum {
    PARSE_WAIT_HEADER = 0,
    PARSE_WAIT_DATA,
    PARSE_WAIT_CRC,
} parse_state_t;

/* -- Module state ------------------------------------------------- */

static struct {
    /* Packet parser */
    parse_state_t parse_state;
    uint8_t       buf[RFWU_MAX_PACKET_SIZE];
    uint16_t      buf_fill;
    uint16_t      need;         /* bytes still required for current phase */
    rfwu_header_t hdr;          /* decoded header of the current packet  */

    /* Transfer state */
    uint8_t  nonce[RFWU_NONCE_SIZE];
    uint32_t nonce_tick;
    bool     nonce_valid;
    bool     authenticated;     /* HELLO auth passed on this connection  */
    bool     session_active;
    uint32_t write_head;        /* next byte offset expected from client */

    /* Callbacks */
    const rfwu_fw_ops_t *fw_ops;
    int (*send_handler)(const void *data, int len);
} s;

#define RFWU_AUTH_TIMEOUT_MS 60000U
#define RFWU_AUTH_FAILURE_LIMIT 5U

static const uint8_t product_key[RFWU_KEY_SIZE] = RFWU_PRODUCT_KEY_BYTES;
static uint8_t auth_failures;
static bool auth_locked;
static uint32_t auth_lock_tick;

/* Failure counters survive disconnect; cleared only at boot or success. */
static bool auth_is_locked(void)
{
    if (auth_locked &&
        (RFWU_AUTH_TIMEOUT_MS <= (uint32_t)(bsp_get_tick() - auth_lock_tick)))
    {
        auth_locked = false;
        auth_failures = 0U;
    }
    return auth_locked;
}

static void auth_record_failure(void)
{
    auth_failures++;
    if (RFWU_AUTH_FAILURE_LIMIT <= auth_failures)
    {
        auth_locked = true;
        auth_lock_tick = bsp_get_tick();
    }
}

/* -- CRC-32 helper ------------------------------------------------ */

static uint32_t crc32_calc(const uint8_t *data, uint16_t len)
{
    efw_crc_t crc = efw_crc_init();
    crc = efw_crc_update(crc, data, (size_t)len);
    return (uint32_t)efw_crc_finalize(crc);
}

/* -- Little-endian read helpers ----------------------------------- */

static uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8U));
}

static uint32_t read_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8U)
         | ((uint32_t)p[2] << 16U)
         | ((uint32_t)p[3] << 24U);
}

/* -- Response builders -------------------------------------------- */

/*
 * Build and send an RFWU response packet.
 * Largest response payload is RESP_STATUS at 17 bytes.
 * Buffer: header(12) + data(max 17) + crc(4) = 33 bytes.
 */
static void send_response(uint8_t resp_cmd, const uint8_t *data, uint8_t data_len)
{
    if (s.send_handler == NULL) { return; }

    /* 12-byte header + up to 17 data bytes + 4-byte CRC = 33 bytes max */
    uint8_t  pkt[RFWU_HEADER_SIZE + 17U + RFWU_CRC_SIZE];
    uint16_t total = (uint16_t)(RFWU_HEADER_SIZE + (uint16_t)data_len + RFWU_CRC_SIZE);

    pkt[0]  = (uint8_t)(RFWU_MAGIC         & 0xFFU);
    pkt[1]  = (uint8_t)((RFWU_MAGIC >> 8U)  & 0xFFU);
    pkt[2]  = (uint8_t)((RFWU_MAGIC >> 16U) & 0xFFU);
    pkt[3]  = (uint8_t)((RFWU_MAGIC >> 24U) & 0xFFU);
    pkt[4]  = resp_cmd;
    pkt[5]  = 0x00U;
    pkt[6]  = data_len;
    pkt[7]  = 0x00U;
    pkt[8]  = 0x00U;
    pkt[9]  = 0x00U;
    pkt[10] = 0x00U;
    pkt[11] = 0x00U;

    if (data_len > 0U) {
        (void)memcpy(&pkt[RFWU_HEADER_SIZE], data, (size_t)data_len);
    }

    /* CRC covers header + data */
    uint32_t crc     = crc32_calc(pkt, (uint16_t)(RFWU_HEADER_SIZE + (uint16_t)data_len));
    uint8_t  crc_off = (uint8_t)(RFWU_HEADER_SIZE + data_len);
    pkt[crc_off + 0U] = (uint8_t)(crc         & 0xFFU);
    pkt[crc_off + 1U] = (uint8_t)((crc >> 8U)  & 0xFFU);
    pkt[crc_off + 2U] = (uint8_t)((crc >> 16U) & 0xFFU);
    pkt[crc_off + 3U] = (uint8_t)((crc >> 24U) & 0xFFU);

    (void)s.send_handler(pkt, (int)total);
}

/* ACK payload: received_bytes(4 LE) + chunk_size(2 LE) */
static void send_ack(uint32_t received)
{
    uint8_t data[6];
    data[0] = (uint8_t)(received             & 0xFFU);
    data[1] = (uint8_t)((received >> 8U)     & 0xFFU);
    data[2] = (uint8_t)((received >> 16U)    & 0xFFU);
    data[3] = (uint8_t)((received >> 24U)    & 0xFFU);
    data[4] = (uint8_t)(RFWU_MAX_CHUNK_SIZE        & 0xFFU);
    data[5] = (uint8_t)((RFWU_MAX_CHUNK_SIZE >> 8U) & 0xFFU);
    send_response((uint8_t)RFWU_RESP_ACK, data, (uint8_t)sizeof(data));
}

/* NACK payload: error_code(1) + expected_offset(4 LE) */
static void send_nack(rfwu_error_t err, uint32_t expected_offset)
{
    uint8_t data[5];
    data[0] = (uint8_t)err;
    data[1] = (uint8_t)(expected_offset         & 0xFFU);
    data[2] = (uint8_t)((expected_offset >> 8U)  & 0xFFU);
    data[3] = (uint8_t)((expected_offset >> 16U) & 0xFFU);
    data[4] = (uint8_t)((expected_offset >> 24U) & 0xFFU);
    send_response((uint8_t)RFWU_RESP_NACK, data, (uint8_t)sizeof(data));
}

/* -- Kalici oturum kaydi (RFWU_LOG) ----------------------------- */

/* Aktarim oturumu; her degisiklik gunluge tek kayit olarak dogrulanarak
 * yazilir. fw_crc/fw_size 0 ise imaj kimligi baglanmamistir. */
typedef struct
{
    uint32_t magic;
    uint32_t file_hash;
    uint32_t total_size;
    uint32_t received_bytes;
    uint32_t fw_crc;
    uint32_t fw_size;
} rfwu_session_t;

_Static_assert(sizeof(rfwu_session_t) == 24U, "rfwu_session_t dolgu");

#define RFWU_LOG_SECTOR_SIZE    4096U

static rfwu_session_t session;
static log_ctx_t      session_log;
static bool           is_session_loaded;
static bool           is_session_log_ready;

/* Gunlugu ilk kullanimda acar; okuma hatasinda oturum yok sayilir. */
static void load_session(void)
{
    const log_config_t config = {
        .base_addr    = RFWU_LOG_ADDR,
        .sector_count = RFWU_LOG_SIZE / RFWU_LOG_SECTOR_SIZE,
        .payload_size = sizeof(rfwu_session_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    bool is_found = false;

    (void)memset(&session, 0, sizeof(session));
    is_session_log_ready = (log_init(&session_log, &config) == LOG_OK);
    if (!is_session_log_ready ||
        (log_read_newest(&session_log, &session, sizeof(session), &is_found) != LOG_OK) || !is_found)
    {
        (void)memset(&session, 0, sizeof(session));
    }
    is_session_loaded = true;
}

static bool save_session(const rfwu_session_t *next)
{
    if (!is_session_log_ready || (log_write_verified(&session_log, next) != LOG_OK)) {
        return false;
    }
    session = *next;

    return true;
}

/* Tamamlanmis ve kimligi bagli oturum kurulup bootloader tarafindan
 * onaylandiysa bos kayitla kapatilir. Kosul her erisimde yeniden denenir;
 * basarisiz yazim sonraki erisimde tekrarlanir. 0/0 oturum hic eslesmez. */
static void close_installed_session(void)
{
    const fw_info_t *installed = boot_get_installed_fw_info();

    if ((session.magic != RFWU_SESSION_MAGIC) || (session.total_size == 0U) ||
        (session.received_bytes != session.total_size) ||
        (session.fw_crc == 0U) || (session.fw_size == 0U) ||
        (installed->fw_crc != session.fw_crc) || (installed->size != session.fw_size) ||
        !boot_is_installed_fw_approved())
    {
        return;
    }

    const rfwu_session_t empty = {0};

    if (save_session(&empty)) {
        CCSLOG(XCOLOR_GREEN, "[RFWU] Installed image approved; session closed\r\n");
    }
}

static const rfwu_session_t *get_session(void)
{
    if (!is_session_loaded) {
        load_session();
    }
    close_installed_session();

    return &session;
}

/* STATUS payload: active(1) + received_bytes(4 LE) + total_size(4 LE) */
static void send_status(void)
{
    const rfwu_session_t *stored     = get_session();
    bool               active   = s.session_active;
    uint32_t           whead    = active ? s.write_head : 0U;
    bool               has_nv   = (stored->magic == RFWU_SESSION_MAGIC);
    uint32_t           nv_total = has_nv ? stored->total_size     : 0U;
    uint32_t           nv_rx    = has_nv ? stored->received_bytes : 0U;
    uint32_t           nv_hash  = has_nv ? stored->file_hash      : 0U;

    /*
     * RESP_STATUS payload (17 bytes, all LE):
     *   [0]      active       uint8   1 = transfer currently in progress
     *   [1..4]   write_head   uint32  in-RAM offset (0 if not active)
     *   [5..8]   nv_total     uint32  NVRAM total_size  (0 if no session)
     *   [9..12]  nv_received  uint32  NVRAM received_bytes
     *   [13..16] nv_hash      uint32  NVRAM file_hash
     */
    uint8_t data[17];
    data[0]  = active ? 1U : 0U;
    data[1]  = (uint8_t)(whead         & 0xFFU);
    data[2]  = (uint8_t)((whead >>  8U) & 0xFFU);
    data[3]  = (uint8_t)((whead >> 16U) & 0xFFU);
    data[4]  = (uint8_t)((whead >> 24U) & 0xFFU);
    data[5]  = (uint8_t)(nv_total         & 0xFFU);
    data[6]  = (uint8_t)((nv_total >>  8U) & 0xFFU);
    data[7]  = (uint8_t)((nv_total >> 16U) & 0xFFU);
    data[8]  = (uint8_t)((nv_total >> 24U) & 0xFFU);
    data[9]  = (uint8_t)(nv_rx         & 0xFFU);
    data[10] = (uint8_t)((nv_rx >>  8U) & 0xFFU);
    data[11] = (uint8_t)((nv_rx >> 16U) & 0xFFU);
    data[12] = (uint8_t)((nv_rx >> 24U) & 0xFFU);
    data[13] = (uint8_t)(nv_hash         & 0xFFU);
    data[14] = (uint8_t)((nv_hash >>  8U) & 0xFFU);
    data[15] = (uint8_t)((nv_hash >> 16U) & 0xFFU);
    data[16] = (uint8_t)((nv_hash >> 24U) & 0xFFU);
    send_response((uint8_t)RFWU_RESP_STATUS, data, (uint8_t)sizeof(data));
}

/* -- NVRAM session helpers ---------------------------------------- */

/* Sektor sinirindaki ilerlemeyi kaydeder; diger alanlar korunur. */
static bool session_persist(uint32_t received_bytes)
{
    const rfwu_session_t *stored = get_session();
    rfwu_session_t        upd;

    upd.magic          = RFWU_SESSION_MAGIC;
    upd.file_hash      = stored->file_hash;
    upd.total_size     = stored->total_size;
    upd.received_bytes = received_bytes;
    upd.fw_crc         = stored->fw_crc;
    upd.fw_size        = stored->fw_size;

    return save_session(&upd);
}

/* Oturum kaydini bosaltir. */
static bool session_clear(void)
{
    const rfwu_session_t empty = {0};

    if (!is_session_loaded) {
        load_session();
    }
    if (!save_session(&empty))
    {
        return false;
    }
    s.session_active = false;
    s.write_head     = 0U;
    return true;
}

bool rfwu_cancel(void)
{
    if (!session_clear())
    {
        return false;
    }
    s.authenticated = false;
    s.nonce_valid = false;
    return true;
}

/* -- Command handlers --------------------------------------------- */

static void handle_cmd_challenge(void)
{
    s.nonce_valid = false;
    s.authenticated = false;
    s.session_active = false;
    s.write_head = 0U;
    if ((0U != s.hdr.data_len) || auth_is_locked())
    {
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }
    for (size_t index = 0U; RFWU_NONCE_SIZE > index; index += 4U)
    {
        uint32_t word = 0U;
        if (!bsp_random_secure_word(&word))
        {
            CSLOG_WARN("[RFWU] Hardware RNG unavailable\r\n");
            send_nack(RFWU_ERR_RNG, 0U);
            return;
        }
        s.nonce[index] = (uint8_t)word;
        s.nonce[index + 1U] = (uint8_t)(word >> 8U);
        s.nonce[index + 2U] = (uint8_t)(word >> 16U);
        s.nonce[index + 3U] = (uint8_t)(word >> 24U);
    }
    s.nonce_tick = bsp_get_tick();
    s.nonce_valid = true;
    send_response((uint8_t)RFWU_RESP_CHALLENGE, s.nonce,
                  (uint8_t)RFWU_NONCE_SIZE);
}

static void handle_cmd_hello(void)
{
    bool had_nonce = s.nonce_valid;
    s.nonce_valid = false;
    if (auth_is_locked())
    {
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }
    if ((RFWU_HELLO_SIZE != s.hdr.data_len) || !had_nonce ||
        (RFWU_AUTH_TIMEOUT_MS <= (uint32_t)(bsp_get_tick() - s.nonce_tick)))
    {
        auth_record_failure();
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }

    /* Bind v2 authentication to nonce, size and resume identity. */
    uint8_t message[5U + RFWU_NONCE_SIZE + 8U];
    uint8_t tag[32];
    uint32_t difference = 0U;
    const uint8_t *payload = &s.buf[RFWU_HEADER_SIZE];
    uint32_t total_size = read_u32_le(payload);
    uint32_t file_hash = read_u32_le(payload + 4U);
    const rfwu_session_t *stored = get_session();

    (void)memcpy(message, "RFWU2", 5U);
    (void)memcpy(message + 5U, s.nonce, RFWU_NONCE_SIZE);
    (void)memcpy(message + 5U + RFWU_NONCE_SIZE, payload, 8U);
    hmac_sha256(tag, product_key, sizeof(product_key), message,
                sizeof(message));
    for (size_t index = 0U; RFWU_TAG_SIZE > index; index++)
    {
        difference |= (uint32_t)(tag[index] ^ payload[8U + index]);
    }
    if (0U != difference)
    {
        auth_record_failure();
        elog_log_fw_update(ELOG_FW_SRC_RFWU, ELOG_FW_RESULT_AUTH_FAIL,
                           total_size);
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }
    auth_failures = 0U;
    auth_locked = false;

    /* Resume check: same file if magic + size + hash all match */
    uint32_t resume_offset = 0U;
    if ((stored->magic      == RFWU_SESSION_MAGIC) &&
        (stored->total_size == total_size)          &&
        (stored->file_hash  == file_hash))
    {
        resume_offset = stored->received_bytes;
        CCSLOG(XCOLOR_CYAN, "[RFWU] Resume from %lu bytes\r\n", resume_offset);
    }
    else
    {
        /* New transfer - write session record first */
        rfwu_session_t upd;
        upd.magic          = RFWU_SESSION_MAGIC;
        upd.file_hash      = file_hash;
        upd.total_size     = total_size;
        upd.received_bytes = 0U;
        upd.fw_crc         = 0U;
        upd.fw_size        = 0U;
        if (!save_session(&upd))
        {
            send_nack(RFWU_ERR_FLASH, 0U);
            return;
        }

        CCSLOG(XCOLOR_CYAN, "[RFWU] New transfer, size=%lu\r\n", total_size);
    }

    /* Initialise flash layer */
    if (s.fw_ops->fw_init(total_size, resume_offset) != 0) {
        send_nack(RFWU_ERR_FLASH, 0U);
        return;
    }

    s.session_active = true;
    s.authenticated  = true;
    s.write_head     = resume_offset;
    send_ack(s.write_head);
}

static void handle_cmd_data(void)
{
    if (!s.session_active) {
        send_nack(RFWU_ERR_NO_SESSION, 0U);
        return;
    }

    /* Payload: offset(4) + at least 1 firmware byte */
    if (s.hdr.data_len < 5U) {
        send_nack(RFWU_ERR_CRC, s.write_head);
        return;
    }

    const uint8_t *p        = &s.buf[RFWU_HEADER_SIZE];
    uint32_t       offset     = read_u32_le(p);
    uint32_t       chunk_size = (uint32_t)s.hdr.data_len - 4U;

    /* Retry: we already have this data */
    if (offset < s.write_head) {
        CCSLOG(XCOLOR_YELLOW, "[RFWU] Retry: offset=%lu < write_head=%lu, skipping\r\n",
               (unsigned long)offset, (unsigned long)s.write_head);
        send_ack(s.write_head);
        return;
    }

    /* Gap: client jumped ahead */
    if (offset > s.write_head) {
        CCSLOG(XCOLOR_RED, "[RFWU] Gap: offset=%lu, expected=%lu\r\n",
               (unsigned long)offset, (unsigned long)s.write_head);
        send_nack(RFWU_ERR_GAP, s.write_head);
        return;
    }

    /* Overflow: would write past declared file size */
    const rfwu_session_t *stored = get_session();
    if ((offset + chunk_size) > stored->total_size) {
        CCSLOG(XCOLOR_RED, "[RFWU] Overflow: offset=%lu + chunk=%lu > total=%lu\r\n",
               (unsigned long)offset, (unsigned long)chunk_size,
               (unsigned long)stored->total_size);
        send_nack(RFWU_ERR_OVERFLOW, s.write_head);
        return;
    }

    /* Write to flash */
    if (s.fw_ops->fw_write(p + 4U, chunk_size) != 0) {
        send_nack(RFWU_ERR_FLASH, s.write_head);
        return;
    }

    /* Advance write_head; persist to NVRAM at each 4 KB sector boundary */
    uint32_t prev_sector = s.write_head / 4096U;
    s.write_head += chunk_size;
    uint32_t new_sector = s.write_head / 4096U;

    /* FINISH alone publishes complete progress, including aligned files. */
    uint32_t checkpoint = new_sector * 4096U;
    if ((checkpoint == stored->total_size) && (checkpoint != 0U))
    {
        checkpoint -= 4096U;
    }
    if ((new_sector > prev_sector) && (checkpoint > stored->received_bytes) &&
        !session_persist(checkpoint))
    {
        /* The existing HELLO/resume path resets the shared writer to the
         * last durable checkpoint; DATA cannot continue with stale metadata. */
        s.session_active = false;
        s.authenticated = false;
        s.write_head = get_session()->received_bytes;
        send_nack(RFWU_ERR_FLASH, s.write_head);
        return;
    }

    send_ack(s.write_head);
}

static void handle_cmd_finish(void)
{
    if (!s.session_active) {
        send_nack(RFWU_ERR_NO_SESSION, 0U);
        return;
    }

    if (s.hdr.data_len != 4U) {
        send_nack(RFWU_ERR_CRC, s.write_head);
        return;
    }

    uint32_t total_size = read_u32_le(&s.buf[RFWU_HEADER_SIZE]);

    const rfwu_session_t *stored = get_session();
    if (total_size != stored->total_size) {
        send_nack(RFWU_ERR_SIZE_MISMATCH, s.write_head);
        return;
    }

    if (s.write_head != total_size) {
        send_nack(RFWU_ERR_SIZE_MISMATCH, s.write_head);
        return;
    }

    /* Flush any partial sector remaining in the flash buffer */
    if (s.fw_ops->fw_finish(total_size) != 0) {
        elog_log_fw_update(ELOG_FW_SRC_RFWU, ELOG_FW_RESULT_FAIL, total_size);
        send_nack(RFWU_ERR_FLASH, s.write_head);
        return;
    }

    /* Tamamlandi isareti ve imaj kimligi (BL-21) tek kayitta yazilir.
     * Kimlik okunamazsa aktarim tamamlanmis sayilmaz (R1): kimliksiz kurulum
     * istegi yoktur. Istemci FINISH'i tekrarlayabilir veya ABORT eder. */
    {
        rfwu_session_t upd = *get_session();
        uint32_t fw_crc  = 0U;
        uint32_t fw_size = 0U;

        if ((app_ipc_read_download_image_id(&fw_crc, &fw_size) != 0) || (fw_crc == 0U) || (fw_size == 0U)) {
            CCSLOG(XCOLOR_RED, "[RFWU] Image header unreadable - transfer not completed\r\n");
            elog_log_fw_update(ELOG_FW_SRC_RFWU, ELOG_FW_RESULT_FAIL, total_size);
            send_nack(RFWU_ERR_FLASH, s.write_head);
            return;
        }

        upd.magic          = RFWU_SESSION_MAGIC;
        upd.received_bytes = total_size;
        upd.fw_crc         = fw_crc;
        upd.fw_size        = fw_size;
        CCSLOG(XCOLOR_GREEN, "[RFWU] Image bound: crc=0x%08lX size=%lu\r\n",
               (unsigned long)fw_crc, (unsigned long)fw_size);

        if (!save_session(&upd))
        {
            send_nack(RFWU_ERR_FLASH, s.write_head);
            return;
        }
    }
    s.session_active = false;

    elog_log_fw_update(ELOG_FW_SRC_RFWU, ELOG_FW_RESULT_OK, total_size);

    CCSLOG(XCOLOR_GREEN, "[RFWU] Transfer complete: %lu bytes\r\n", total_size);
    send_ack(s.write_head);
}

static void handle_cmd_query(void)
{
    if (!s.authenticated) {
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }

    send_status();
}

/* Kurulum bekleyen, tamamen alinmis ve kimligi bagli imaj varsa true. */
static bool transfer_is_complete(void)
{
    const rfwu_session_t *stored = get_session();

    return (stored->magic == RFWU_SESSION_MAGIC) &&
           (stored->total_size != 0U) &&
           (stored->received_bytes == stored->total_size) &&
           (stored->fw_crc != 0U) && (stored->fw_size != 0U);
}

static void handle_cmd_reboot(void)
{
    if (!s.authenticated) {
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }

    CCSLOG(XCOLOR_RED, "[RFWU] Reboot requested\r\n");

    /* Without this the bootloader boots straight back into the running
     * application and the downloaded image is never installed. */
    if (transfer_is_complete()) {
        /* BL-21: istek, tamamlanmada kaydedilen kimlige baglanir. */
        const rfwu_session_t *stored = get_session();

        elog_log_fw_update(ELOG_FW_SRC_RFWU, ELOG_FW_RESULT_START, 0U);

        if (app_ipc_request_update(stored->fw_crc, stored->fw_size, false) != APP_IPC_OK) {
            CCSLOG(XCOLOR_RED, "[RFWU] IPC update request failed\r\n");
            send_nack(RFWU_ERR_FLASH, s.write_head);
            return;
        }
    }

    send_ack(s.write_head);

    if ((s.fw_ops != NULL) && (s.fw_ops->fw_reboot != NULL)) {
        s.fw_ops->fw_reboot();
    }
}

static void handle_cmd_abort(void)
{
    if (!s.authenticated) {
        send_nack(RFWU_ERR_AUTH, 0U);
        return;
    }

    CCSLOG(XCOLOR_YELLOW, "[RFWU] Transfer aborted\r\n");
    if (!session_clear())
    {
        send_nack(RFWU_ERR_FLASH, s.write_head);
        return;
    }
    send_ack(0U);
}

/* -- Packet parser ------------------------------------------------ */

static void reset_parser(void)
{
    s.parse_state = PARSE_WAIT_HEADER;
    s.buf_fill    = 0U;
    s.need        = RFWU_HEADER_SIZE;
}

static void decode_header(void)
{
    s.hdr.magic    = read_u32_le(&s.buf[0]);
    s.hdr.cmd      = s.buf[4];
    s.hdr.flags    = s.buf[5];
    s.hdr.data_len = read_u16_le(&s.buf[6]);
    s.hdr.seq      = read_u32_le(&s.buf[8]);
}

/* Called when a complete packet has been received; validates CRC and dispatches. */
static void process_packet(void)
{
    uint16_t payload_end  = (uint16_t)(RFWU_HEADER_SIZE + s.hdr.data_len);
    uint32_t expected_crc = read_u32_le(&s.buf[payload_end]);
    uint32_t computed_crc = crc32_calc(s.buf, payload_end);

    if (computed_crc != expected_crc) {
        CCSLOG(XCOLOR_RED, "[RFWU] CRC error\r\n");
        send_nack(RFWU_ERR_CRC, s.write_head);
        return;
    }

    if (0U != s.hdr.flags)
    {
        send_nack(RFWU_ERR_CRC, s.write_head);
        return;
    }

    if (s.fw_ops == NULL) {
        send_nack(RFWU_ERR_FLASH, 0U);
        return;
    }

    switch ((rfwu_cmd_t)s.hdr.cmd) {
        case RFWU_CMD_CHALLENGE: handle_cmd_challenge(); break;
        case RFWU_CMD_HELLO:  handle_cmd_hello();  break;
        case RFWU_CMD_DATA:   handle_cmd_data();   break;
        case RFWU_CMD_FINISH: handle_cmd_finish(); break;
        case RFWU_CMD_QUERY:  handle_cmd_query();  break;
        case RFWU_CMD_REBOOT: handle_cmd_reboot(); break;
        case RFWU_CMD_ABORT:  handle_cmd_abort();  break;
        default:
            CCSLOG(XCOLOR_RED, "[RFWU] Unknown cmd: 0x%02X\r\n", s.hdr.cmd);
            send_nack(RFWU_ERR_CRC, s.write_head);
            break;
    }
}

/* Advance the parser state after accumulating the required bytes. */
static void advance_state(void)
{
    switch (s.parse_state) {
        case PARSE_WAIT_HEADER:
            decode_header();
            if (s.hdr.magic != RFWU_MAGIC) {
                /* Not an RFWU packet - discard and re-sync */
                reset_parser();
            } else if (s.hdr.data_len > RFWU_MAX_DATA_LEN) {
                /* Oversized payload - reject */
                reset_parser();
            } else if (s.hdr.data_len == 0U) {
                s.parse_state = PARSE_WAIT_CRC;
                s.need        = RFWU_CRC_SIZE;
            } else {
                s.parse_state = PARSE_WAIT_DATA;
                s.need        = s.hdr.data_len;
            }
            break;

        case PARSE_WAIT_DATA:
            s.parse_state = PARSE_WAIT_CRC;
            s.need        = RFWU_CRC_SIZE;
            break;

        case PARSE_WAIT_CRC:
            process_packet();
            reset_parser();
            break;

        default:
            reset_parser();
            break;
    }
}

/* -- Public API --------------------------------------------------- */

void rfwu_init(int (*send_handler)(const void *data, int len))
{
    (void)memset(&s, 0, sizeof(s));
    s.send_handler = send_handler;
    /* Oturum ilk erisimde gunlukten yeniden okunur. */
    is_session_loaded = false;
    auth_failures = 0U;
    auth_locked = false;
    auth_lock_tick = 0U;
    reset_parser();
}

void rfwu_register_fw_ops(const rfwu_fw_ops_t *fw_ops)
{
    s.fw_ops = fw_ops;
}

void rfwu_on_receive(const uint8_t *data, int len)
{
    if ((data == NULL) || (len <= 0)) { return; }

    const uint8_t *p         = data;
    int            remaining  = len;

    while (remaining > 0) {
        /* Bytes to copy: the smaller of what we need and what is available */
        uint16_t can_copy = s.need;
        if ((uint32_t)can_copy > (uint32_t)remaining) {
            can_copy = (uint16_t)(uint32_t)remaining;
        }

        /* Bounds guard: should never trigger given the data_len check in advance_state */
        if (((uint32_t)s.buf_fill + (uint32_t)can_copy) > RFWU_MAX_PACKET_SIZE) {
            reset_parser();
            break;
        }

        (void)memcpy(&s.buf[s.buf_fill], p, (size_t)can_copy);
        s.buf_fill = (uint16_t)((uint32_t)s.buf_fill + (uint32_t)can_copy);
        s.need     = (uint16_t)((uint32_t)s.need     - (uint32_t)can_copy);
        p         += can_copy;
        remaining -= (int)can_copy;

        if (s.need == 0U) {
            advance_state();
        }
    }
}

void rfwu_on_disconnect(void)
{
    /* Reset parser; NVRAM session is preserved for resume on next connection */
    s.nonce_valid = false;
    (void)memset(s.nonce, 0, sizeof(s.nonce));
    reset_parser();
    s.session_active = false;
    s.authenticated  = false;
}
