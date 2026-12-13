/*
 * File: test_firmware_update_scenario.c
 * Created on: Oct 28, 2026
 * Author: Fatih Ozcan
 *         fatihozcan@gmail.com
 *
 * Production HTTP/RFWU handlers and shared writer; only platform boundaries
 * are doubled. Failed NOR writes may have partially changed the sector.
 */
#include "unity.h"
#include "gsm_firmware_update.h"
#include "http_handlers.h"
#include "raw_tcp_fw_update.h"
#include "hmac_sha256.h"
#include "efw_crc.h"
#include "rfwu_product_key.h"
#include "spi_flash_log.h"
#include "spi_flash_organization.h"
#include "flash_storage.h"
#include "mock_w25qxx.h"
#include "mock_spi.h"
#include "mock_boot.h"
#include "mock_app_ipc.h"
#include "mock_reboot.h"
#include "mock_periodic_reset.h"
#include "mock_elog.h"
#include "mock_bsp.h"
#include "mock_bsp_random.h"
#include "mock_http_response.h"
#include <string.h>

TEST_SOURCE_FILE("json.c")
TEST_SOURCE_FILE("sha256.c")
TEST_SOURCE_FILE("flash_storage.c")
TEST_SOURCE_FILE("spi_flash_log.c")
TEST_SOURCE_FILE("crc32.c")

/* raw_tcp_fw_update.c icindeki rfwu_session_t ile ayni duzen (24 bayt). */
typedef struct
{
    uint32_t magic;
    uint32_t file_hash;
    uint32_t total_size;
    uint32_t received_bytes;
    uint32_t fw_crc;
    uint32_t fw_size;
} test_session_t;

static uint8_t image[12288];
static uint8_t response[64];
static char json_response[1024];
static char tx[2048];
static uint8_t session_flash[RFWU_LOG_SIZE];
static fw_info_t installed_fw;
static bool is_install_approved;
static uint32_t write_failures;
static uint32_t write_count;
static bool persist_failure;
static uint32_t reset_defer_count;

static void defer_reset(int call_count)
{
    (void)call_count;
    reset_defer_count++;
}

static int write_flash(uint32_t address, const void *data, uint32_t length, int call_count)
{
    (void)call_count;
    TEST_ASSERT_TRUE(address >= FIRMWARE_A_ADDRESS);
    const uint32_t offset = address - FIRMWARE_A_ADDRESS;
    TEST_ASSERT_TRUE(offset + length <= sizeof(image));
    write_count++;
    if (write_failures != 0U)
    {
        write_failures--;
        memcpy(image + offset, data, length / 2U);
        return W25QXX_RES_WRITE_FAIL;
    }
    memcpy(image + offset, data, length);
    return W25QXX_RES_OK;
}

/* RFWU oturum gunlugu bolgesinin NOR modeli; persist_failure programlama
 * ve silme hatasidir. */
static uint8_t *session_bytes(uint32_t address, uint32_t length)
{
    TEST_ASSERT_TRUE(address >= RFWU_LOG_ADDR);
    TEST_ASSERT_TRUE((address - RFWU_LOG_ADDR) + length <= sizeof(session_flash));
    return &session_flash[address - RFWU_LOG_ADDR];
}

static void read_session_flash(uint32_t address, void *data, uint32_t length, int call_count)
{
    (void)call_count;
    memcpy(data, session_bytes(address, length), length);
}

static int program_session_flash(uint32_t address, const void *data, uint32_t length, int call_count)
{
    (void)call_count;
    uint8_t *target = session_bytes(address, length);
    const uint8_t *bytes = data;
    if (persist_failure)
    {
        return W25QXX_RES_ERROR;
    }
    for (uint32_t index = 0U; index < length; index++)
    {
        target[index] &= bytes[index];
    }
    return W25QXX_RES_OK;
}

static int erase_session_flash(uint32_t address, int call_count)
{
    (void)call_count;
    if (persist_failure)
    {
        return W25QXX_RES_ERROR;
    }
    memset(session_bytes(address, 4096U), 0xFF, 4096U);
    return W25QXX_RES_OK;
}

/* Gunlukteki en yeni oturum kaydi; kayit yoksa sifir. */
static test_session_t stored_session(void)
{
    const log_config_t config = {
        .base_addr    = RFWU_LOG_ADDR,
        .sector_count = RFWU_LOG_SIZE / 4096U,
        .payload_size = sizeof(test_session_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    log_ctx_t ctx;
    test_session_t session = {0};
    bool is_found = false;
    TEST_ASSERT_EQUAL(LOG_OK, log_init(&ctx, &config));
    TEST_ASSERT_EQUAL(LOG_OK, log_read_newest(&ctx, &session, sizeof(session), &is_found));
    return session;
}

/* Sonraki acilis icin gunluge dogrudan oturum kaydi yazar. */
static void store_session(test_session_t session)
{
    const log_config_t config = {
        .base_addr    = RFWU_LOG_ADDR,
        .sector_count = RFWU_LOG_SIZE / 4096U,
        .payload_size = sizeof(test_session_t),
        .ops          = *flash_storage_get_log_ops(),
    };
    log_ctx_t ctx;
    TEST_ASSERT_EQUAL(LOG_OK, log_init(&ctx, &config));
    TEST_ASSERT_EQUAL(LOG_OK, log_write_verified(&ctx, &session));
}

static bool read_install_approval(int call_count)
{
    (void)call_count;
    return is_install_approved;
}

static int read_image_id(uint32_t *crc, uint32_t *size, int call_count)
{
    (void)call_count;
    *crc = 0x12345678U;
    *size = 1023U;
    return 0;
}

static bool random_word(uint32_t *word, int call_count)
{
    *word = (uint32_t)call_count + 1U;
    return true;
}

static int capture(const void *data, int length)
{
    TEST_ASSERT_TRUE((length > 0) && ((size_t)length <= sizeof(response)));
    memcpy(response, data, (size_t)length);
    return length;
}

static void capture_json(const char *data, int length, int call_count)
{
    (void)call_count;
    TEST_ASSERT_TRUE((length >= 0) && ((size_t)length < sizeof(json_response)));
    memcpy(json_response, data, (size_t)length);
    json_response[length] = '\0';
}

static void put_u32(uint8_t *data, uint32_t value)
{
    for (size_t index = 0U; index < 4U; index++)
    {
        data[index] = (uint8_t)(value >> (index * 8U));
    }
}

static void send_packet(rfwu_cmd_t command, const uint8_t *payload, uint16_t length)
{
    uint8_t frame[RFWU_MAX_PACKET_SIZE] = {0};
    put_u32(frame, RFWU_MAGIC);
    frame[4] = (uint8_t)command;
    frame[6] = (uint8_t)length;
    frame[7] = (uint8_t)(length >> 8U);
    if (length != 0U)
    {
        memcpy(frame + RFWU_HEADER_SIZE, payload, length);
    }
    efw_crc_t crc = efw_crc_init();
    crc = efw_crc_update(crc, frame, RFWU_HEADER_SIZE + length);
    put_u32(frame + RFWU_HEADER_SIZE + length, (uint32_t)efw_crc_finalize(crc));
    rfwu_on_receive(frame, (int)(RFWU_HEADER_SIZE + length + RFWU_CRC_SIZE));
}

static void hello(uint32_t size)
{
    uint8_t payload[RFWU_HELLO_SIZE] = {0};
    uint8_t message[5U + RFWU_NONCE_SIZE + 8U];
    uint8_t tag[32];
    const uint8_t key[RFWU_KEY_SIZE] = RFWU_PRODUCT_KEY_BYTES;
    send_packet(RFWU_CMD_CHALLENGE, NULL, 0U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_CHALLENGE, response[4]);
    put_u32(payload, size);
    put_u32(payload + 4U, 1234U);
    memcpy(message, "RFWU2", 5U);
    memcpy(message + 5U, response + RFWU_HEADER_SIZE, RFWU_NONCE_SIZE);
    memcpy(message + 5U + RFWU_NONCE_SIZE, payload, 8U);
    hmac_sha256(tag, key, sizeof(key), message, sizeof(message));
    memcpy(payload + 8U, tag, RFWU_TAG_SIZE);
    send_packet(RFWU_CMD_HELLO, payload, sizeof(payload));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
}

static void send_data(uint32_t offset, uint8_t value, uint16_t length)
{
    uint8_t payload[RFWU_MAX_DATA_LEN];
    put_u32(payload, offset);
    memset(payload + 4U, value, length);
    send_packet(RFWU_CMD_DATA, payload, (uint16_t)(length + 4U));
}

void setUp(void)
{
    memset(image, 0xFF, sizeof(image));
    memset(session_flash, 0xFF, sizeof(session_flash));
    memset(&installed_fw, 0, sizeof(installed_fw));
    write_failures = 0U;
    write_count = 0U;
    persist_failure = false;
    reset_defer_count = 0U;
    periodic_reset_defer_for_update_StubWithCallback(defer_reset);
    boot_get_download_address_IgnoreAndReturn(FIRMWARE_A_ADDRESS);
    w25qxx_write_buff_StubWithCallback(write_flash);
    w25qxx_read_buff_StubWithCallback(read_session_flash);
    w25qxx_page_write_StubWithCallback(program_session_flash);
    w25qxx_erase_sector_StubWithCallback(erase_session_flash);
    spi_get_transfer_status_IgnoreAndReturn(SPI_TRANSFER_OK);
    bsp_kick_wdt_Ignore();
    boot_get_installed_fw_info_IgnoreAndReturn(&installed_fw);
    is_install_approved = false;
    boot_is_installed_fw_approved_StubWithCallback(read_install_approval);
    bsp_random_secure_word_StubWithCallback(random_word);
    bsp_get_tick_IgnoreAndReturn(0U);
    http_send_json_StubWithCallback(capture_json);
    http_send_error_Ignore();
    http_send_bad_request_Ignore();
    elog_log_fw_update_Ignore();
    app_ipc_read_download_image_id_IgnoreAndReturn(-1);
    http_handlers_init(tx, sizeof(tx));
    fw_update_reset();
    rfwu_init(capture);
    gsm_firmware_update_init();
    gsm_firmware_update_rfwu_init();
}

void tearDown(void)
{
}

void test_rfwu_retry_after_partial_nor_failure_preserves_exact_image(void)
{
    hello(8192U);
    for (uint32_t offset = 0U; offset < 3072U; offset += 1024U)
    {
        send_data(offset, 0xA1U, 1024U);
        TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    }
    write_failures = 1U;
    send_data(3072U, 0xA1U, 1024U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_NACK, response[4]);
    send_data(3072U, 0xA1U, 1024U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    for (uint32_t offset = 4096U; offset < 8192U; offset += 1024U)
    {
        send_data(offset, 0xB2U, 1024U);
        TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    }
    uint8_t size[4];
    put_u32(size, 8192U);
    app_ipc_read_download_image_id_StopIgnore();
    app_ipc_read_download_image_id_StubWithCallback(read_image_id);
    send_packet(RFWU_CMD_FINISH, size, sizeof(size));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    for (size_t index = 0U; index < sizeof(image); index++)
    {
        const uint8_t expected = index < 4096U ? 0xA1U : index < 8192U ? 0xB2U : 0xFFU;
        TEST_ASSERT_EQUAL_UINT8(expected, image[index]);
    }
}

void test_http_apply_before_finish_does_not_arm_update_or_reset(void)
{
    uint8_t data[16] = {1U};
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    handle_fw_apply();
    TEST_ASSERT_EQUAL_UINT32(0U, write_count);
    TEST_ASSERT_NOT_NULL(strstr(json_response, "no firmware"));
}

void test_http_failed_finish_cannot_apply_and_fresh_transfer_recovers(void)
{
    uint8_t data[16] = {1U};
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    write_failures = 1U;
    handle_fw_finish(NULL);
    TEST_ASSERT_NOT_NULL(strstr(json_response, "verify fail"));
    handle_fw_apply();
    TEST_ASSERT_NOT_NULL(strstr(json_response, "no firmware"));
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    handle_fw_finish(NULL);
    app_ipc_request_update_ExpectAndReturn(0U, 0U, false, APP_IPC_OK);
    reboot_system_delayed_Expect(10000U);
    handle_fw_apply();
    TEST_ASSERT_EQUAL_UINT8_ARRAY(data, image, sizeof(data));
}

void test_rfwu_hello_invalidates_completed_http_image(void)
{
    uint8_t data[16] = {1U};
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    handle_fw_finish(NULL);
    hello(8192U);
    handle_fw_apply();
    TEST_ASSERT_NOT_NULL(strstr(json_response, "no firmware"));
}

void test_transport_switch_invalidates_http_resume_and_rfwu_session(void)
{
    uint8_t data[4096];
    memset(data, 0xA1, sizeof(data));
    handle_fw_start("{\"s\":8192,\"c\":2,\"h\":1}");
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    hello(8192U);
    handle_fw_chunk(4096U, data, sizeof(data), false, 0U);
    TEST_ASSERT_NOT_NULL(strstr(json_response, "no update"));
    handle_fw_start("{\"s\":8192,\"c\":2,\"h\":1}");
    TEST_ASSERT_NOT_NULL(strstr(json_response, "\"received\":0"));
    send_data(0U, 0xB2U, 1024U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_NACK, response[4]);
    TEST_ASSERT_EQUAL_UINT8(RFWU_ERR_NO_SESSION, response[RFWU_HEADER_SIZE]);
    TEST_ASSERT_EQUAL_UINT32(0U, stored_session().magic);
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    memset(data, 0xB2, sizeof(data));
    handle_fw_chunk(4096U, data, sizeof(data), false, 0U);
    handle_fw_finish(NULL);
    TEST_ASSERT_EQUAL_UINT8(0xA1U, image[0]);
    TEST_ASSERT_EQUAL_UINT8(0xB2U, image[4096]);
}

void test_http_start_does_not_take_writer_when_rfwu_cancel_cannot_be_persisted(void)
{
    hello(8192U);
    persist_failure = true;
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    TEST_ASSERT_NOT_NULL(strstr(json_response, "flash init"));
    persist_failure = false;
    send_data(0U, 0xA1U, 1024U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
}

void test_http_non_aligned_chunks_cross_two_sectors_without_changing_the_image(void)
{
    uint8_t data[4608];
    handle_fw_start("{\"s\":9000,\"c\":3,\"h\":1}");
    memset(data, 0xA1, sizeof(data));
    handle_fw_chunk(0U, data, 4090U, false, 0U);
    memset(data, 0xB2, sizeof(data));
    handle_fw_chunk(4090U, data, sizeof(data), false, 0U);
    memset(data, 0xC3, sizeof(data));
    handle_fw_chunk(8698U, data, 302U, false, 0U);
    handle_fw_finish(NULL);
    for (size_t index = 0U; index < sizeof(image); index++)
    {
        const uint8_t expected = index < 4090U ? 0xA1U : index < 8698U ? 0xB2U :
                                 index < 9000U ? 0xC3U : 0xFFU;
        TEST_ASSERT_EQUAL_UINT8(expected, image[index]);
    }
}

void test_rfwu_partial_sector_finish_can_retry_after_a_partial_nor_failure(void)
{
    hello(1023U);
    send_data(0U, 0xA1U, 1023U);
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    uint8_t size[4];
    put_u32(size, 1023U);
    write_failures = 1U;
    app_ipc_read_download_image_id_StopIgnore();
    app_ipc_read_download_image_id_StubWithCallback(read_image_id);
    send_packet(RFWU_CMD_FINISH, size, sizeof(size));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_NACK, response[4]);
    TEST_ASSERT_EQUAL_UINT32(0U, stored_session().received_bytes);
    send_packet(RFWU_CMD_FINISH, size, sizeof(size));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    TEST_ASSERT_EQUAL_UINT32(1023U, stored_session().received_bytes);
    TEST_ASSERT_EQUAL_HEX32(0x12345678U, stored_session().fw_crc);
    for (size_t index = 0U; index < 1023U; index++)
    {
        TEST_ASSERT_EQUAL_UINT8(0xA1U, image[index]);
    }
    TEST_ASSERT_EQUAL_UINT8(0xFFU, image[1023]);
}

void test_http_new_update_defers_reset_but_chunks_and_same_session_do_not(void)
{
    uint8_t data[16] = {1U};
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    TEST_ASSERT_EQUAL_UINT32(1U, reset_defer_count);
    handle_fw_chunk(0U, data, sizeof(data), false, 0U);
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    TEST_ASSERT_EQUAL_UINT32(1U, reset_defer_count);
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":2}");
    TEST_ASSERT_EQUAL_UINT32(2U, reset_defer_count);
}

void test_rejected_http_start_does_not_defer_reset(void)
{
    handle_fw_start("{\"s\":0,\"c\":1}");
    TEST_ASSERT_EQUAL_UINT32(0U, reset_defer_count);
    persist_failure = true;
    handle_fw_start("{\"s\":16,\"c\":1,\"h\":1}");
    TEST_ASSERT_NOT_NULL(strstr(json_response, "flash init"));
    TEST_ASSERT_EQUAL_UINT32(0U, reset_defer_count);
}

void test_rfwu_start_and_resume_defer_reset_but_data_and_rejected_hello_do_not(void)
{
    uint8_t invalid_hello[RFWU_HELLO_SIZE] = {0};
    send_packet(RFWU_CMD_HELLO, invalid_hello, sizeof(invalid_hello));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_NACK, response[4]);
    TEST_ASSERT_EQUAL_UINT32(0U, reset_defer_count);
    hello(8192U);
    TEST_ASSERT_EQUAL_UINT32(1U, reset_defer_count);
    send_data(0U, 0xA1U, 1024U);
    TEST_ASSERT_EQUAL_UINT32(1U, reset_defer_count);
    rfwu_on_disconnect();
    hello(8192U);
    TEST_ASSERT_EQUAL_UINT32(2U, reset_defer_count);
}

/* Yeniden acilis: RFWU durumu sifirlanir, oturum gunlukten yeniden okunur. */
static void reboot_rfwu(void)
{
    rfwu_init(capture);
    gsm_firmware_update_rfwu_init();
}

static void complete_bound_transfer(void)
{
    uint8_t size[4];
    hello(1023U);
    send_data(0U, 0xA1U, 1023U);
    put_u32(size, 1023U);
    app_ipc_read_download_image_id_StopIgnore();
    app_ipc_read_download_image_id_StubWithCallback(read_image_id);
    send_packet(RFWU_CMD_FINISH, size, sizeof(size));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_ACK, response[4]);
    TEST_ASSERT_EQUAL_UINT32(1023U, stored_session().received_bytes);
}

/* R1: imaj kimligi okunamazsa aktarim tamamlanmis sayilmaz; kimliksiz
 * tamamlanmis oturum hic yazilmaz. */
void test_rfwu_finish_without_image_id_is_rejected_and_not_completed(void)
{
    uint8_t size[4];
    hello(1023U);
    send_data(0U, 0xA1U, 1023U);
    put_u32(size, 1023U);
    send_packet(RFWU_CMD_FINISH, size, sizeof(size));
    TEST_ASSERT_EQUAL_UINT8(RFWU_RESP_NACK, response[4]);
    TEST_ASSERT_EQUAL_UINT8(RFWU_ERR_FLASH, response[RFWU_HEADER_SIZE]);
    const test_session_t session = stored_session();
    TEST_ASSERT_NOT_EQUAL_UINT32(1023U, session.received_bytes);
    TEST_ASSERT_EQUAL_UINT32(0U, session.fw_crc);
}

/* Kurulu ve onayli imajla eslesen tamamlanmis oturum acilistan sonra kapanir:
 * ayni dosyanin HELLO'su bastan baslar. */
void test_rfwu_installed_and_approved_session_is_closed_after_reboot(void)
{
    complete_bound_transfer();
    installed_fw.fw_crc = 0x12345678U;
    installed_fw.size = 1023U;
    is_install_approved = true;
    reboot_rfwu();
    hello(1023U);
    TEST_ASSERT_EQUAL_UINT32(0U, stored_session().received_bytes);
    TEST_ASSERT_EQUAL_UINT32(0U, stored_session().fw_crc);
}

/* Onay yoksa veya kurulu imaj farkliysa oturum korunur (kurulum bekliyor). */
void test_rfwu_completed_session_is_kept_until_install_is_approved(void)
{
    complete_bound_transfer();
    installed_fw.fw_crc = 0x12345678U;
    installed_fw.size = 1023U;
    reboot_rfwu();
    hello(1023U);
    TEST_ASSERT_EQUAL_UINT32(1023U, stored_session().received_bytes);

    installed_fw.fw_crc = 0x87654321U;
    is_install_approved = true;
    reboot_rfwu();
    hello(1023U);
    TEST_ASSERT_EQUAL_UINT32(1023U, stored_session().received_bytes);
}

/* 0/0 kimlikli eski oturum, kurulu bilgi de sifirken eslesmis sayilmaz. */
void test_rfwu_unbound_session_never_matches_an_empty_installed_image(void)
{
    store_session((test_session_t){.magic = RFWU_SESSION_MAGIC, .file_hash = 1234U,
                                   .total_size = 1023U, .received_bytes = 1023U});
    is_install_approved = true;
    reboot_rfwu();
    hello(1023U);
    TEST_ASSERT_EQUAL_UINT32(1023U, stored_session().received_bytes);
    TEST_ASSERT_EQUAL_UINT32(RFWU_SESSION_MAGIC, stored_session().magic);
}

/*** end of file ***/
