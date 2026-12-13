/*
 * test_flash_storage.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * W25Qxx adaptorunun sonuc esleme ve sinir davranisi testleri.
 */

#include "unity.h"
#include "flash_storage.h"
#include "spi_flash_organization.h"
#include "mock_w25qxx.h"
#include "mock_spi.h"

#include <string.h>

static uint8_t driver_fill;

/* Surucunun tampona yazdigi degeri taklit eder. */
static void fill_buffer(uint32_t addr, void *buff, uint32_t len, int calls)
{
    (void)addr;
    (void)calls;
    memset(buff, driver_fill, len);
}

void setUp(void)
{
    driver_fill = 0x5AU;
}

void tearDown(void)
{
}

void test_nvram_port_describes_w25qxx_geometry(void)
{
    const nvram_port_t *port = flash_storage_get_nvram_port();

    TEST_ASSERT_NOT_NULL(port);
    TEST_ASSERT_EQUAL_UINT32(4096U, port->erase_size);
    TEST_ASSERT_EQUAL_UINT32(256U, port->program_size);
    TEST_ASSERT_EQUAL_UINT32(1U, port->write_align);
}

void test_read_returns_driver_data_when_spi_ok(void)
{
    uint8_t buffer[8];

    w25qxx_read_buff_Stub(fill_buffer);
    spi_get_transfer_status_ExpectAndReturn(SPI_TRANSFER_OK);

    TEST_ASSERT_TRUE(flash_storage_get_nvram_port()->read(NVRAM_BLOCKS_ADDR, buffer, sizeof(buffer)));
    TEST_ASSERT_EACH_EQUAL_UINT8(0x5AU, buffer, sizeof(buffer));
}

void test_read_reports_spi_error(void)
{
    uint8_t buffer[8];

    w25qxx_read_buff_Stub(fill_buffer);
    spi_get_transfer_status_ExpectAndReturn(SPI_TRANSFER_TIMEOUT);

    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->read(NVRAM_BLOCKS_ADDR, buffer, sizeof(buffer)));
    spi_get_transfer_status_ExpectAndReturn(SPI_TRANSFER_TIMEOUT);
    TEST_ASSERT_EQUAL_INT(-1, flash_storage_get_log_ops()->read(RELAY_STATE_LOG_ADDR, buffer, sizeof(buffer)));
}

/* Surucu aralik hatasinda tampona dokunmadan doner; adaptor bunu bos
 * Flash gibi gostermemelidir. */
void test_read_rejects_range_outside_chip(void)
{
    uint8_t buffer[8];

    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->read(SPI_FLASH_TOTAL_SIZE - 4U, buffer, sizeof(buffer)));
    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->read(NVRAM_BLOCKS_ADDR, NULL, sizeof(buffer)));
    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->read(NVRAM_BLOCKS_ADDR, buffer, 0U));
}

void test_program_maps_driver_result(void)
{
    const uint8_t data[4] = {1U, 2U, 3U, 4U};

    w25qxx_page_write_ExpectAndReturn(NVRAM_BLOCKS_ADDR, data, 4U, 0);
    TEST_ASSERT_TRUE(flash_storage_get_nvram_port()->program(NVRAM_BLOCKS_ADDR, data, sizeof(data)));

    w25qxx_page_write_ExpectAndReturn(NVRAM_BLOCKS_ADDR, data, 4U, 1);
    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->program(NVRAM_BLOCKS_ADDR, data, sizeof(data)));

    w25qxx_page_write_ExpectAndReturn(RFWU_LOG_ADDR, data, 4U, 0);
    TEST_ASSERT_EQUAL_INT(0, flash_storage_get_log_ops()->program(RFWU_LOG_ADDR, data, sizeof(data)));
}

void test_program_rejects_more_than_one_page(void)
{
    static const uint8_t data[257] = {0};

    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->program(NVRAM_BLOCKS_ADDR, data, sizeof(data)));
    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->program(NVRAM_BLOCKS_ADDR, data, 0U));
}

void test_erase_maps_driver_result_and_range(void)
{
    w25qxx_erase_sector_ExpectAndReturn(IEC104_REPLAY_LOG_ADDR, 0);
    TEST_ASSERT_TRUE(flash_storage_get_nvram_port()->erase(IEC104_REPLAY_LOG_ADDR));

    w25qxx_erase_sector_ExpectAndReturn(IEC104_REPLAY_LOG_ADDR, 1);
    TEST_ASSERT_EQUAL_INT(-1, flash_storage_get_log_ops()->erase_sector(IEC104_REPLAY_LOG_ADDR));

    TEST_ASSERT_FALSE(flash_storage_get_nvram_port()->erase(SPI_FLASH_TOTAL_SIZE));
}

/*** end of file ***/
