/*
 * test_app_boot_log.c
 *
 *  Created on: Nov 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Bootloader olay kodlarinin uygulama tarafindaki cozumunu dogrular.
 */
#include "unity.h"
#include "mock_w25qxx.h"
#include "mock_shell.h"
#include "mock_boot.h"
#include "mock_utils.h"
TEST_SOURCE_FILE("xprintf.c")

/* Ozel cozucu fonksiyonlarina erismek icin uretim kodu dahil edilir. */
#include "../../Application/app_ipc/app_boot_log.c"

#include <string.h>

void setUp(void)
{
}

void tearDown(void)
{
}

/**
 * @brief 0x14 IPC_ERASE_FAIL olayi adiyla ve nedeniyle cozulur.
 *
 * Kaynak: SBI-06; bootloader boot_fw_clear_previous_ipc() bu kodu yazar,
 * uygulama UNKNOWN gosteriyordu.
 */
void test_ipc_erase_fail_event_is_decoded(void)
{
    boot_log_entry_t entry;
    char text[128];

    memset(&entry, 0, sizeof(entry));
    entry.event_id = BOOT_LOG_IPC_ERASE_FAIL;

    TEST_ASSERT_EQUAL_STRING("IPC_ERASE_FAIL", boot_log_event_name(BOOT_LOG_IPC_ERASE_FAIL));

    entry.detail = 0U;
    boot_log_event_desc(&entry, text, sizeof(text));
    TEST_ASSERT_NOT_NULL(strstr(text, "IPC temizligi basarisiz (silme)"));

    entry.detail = 1U;
    boot_log_event_desc(&entry, text, sizeof(text));
    TEST_ASSERT_NOT_NULL(strstr(text, "(geri okuma)"));
}

/**
 * @brief Tanimsiz olay kodu yine UNKNOWN olarak kalir.
 */
void test_undefined_event_stays_unknown(void)
{
    TEST_ASSERT_EQUAL_STRING("UNKNOWN", boot_log_event_name(0x7FU));
}

/*** end of file ***/
