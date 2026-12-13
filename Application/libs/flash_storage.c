/*
 * flash_storage.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * W25Qxx surucusunu libnvram ve spi_flash_log arayuzlerine baglar.
 */

#include "flash_storage.h"

#include "spi.h"
#include "spi_flash_organization.h"
#include "w25qxx.h"

#include <string.h>

/* Erisim yonga sinirlari icinde olmalidir; len 4 MB'yi gecmez ve
 * uint32_t'ye sigar. */
static bool is_range_valid(uint32_t addr, size_t len)
{
    return (len <= SPI_FLASH_TOTAL_SIZE) && (addr <= (SPI_FLASH_TOTAL_SIZE - (uint32_t)len));
}

/* NOTE: w25qxx_read_buff() sonuc dondurmez. SPI hatasi spi.c icinde
 * kalicidir ve w25qxx_reset() cagrilana kadar temizlenmez; bu nedenle
 * hata durumu okumadan sonra sorgulanir (runtime_stats.c ile ayni). */
static bool read_flash(uint32_t addr, void *buffer, size_t len)
{
    if ((buffer == NULL) || (len == 0U) || !is_range_valid(addr, len)) {
        return false;
    }

    (void)memset(buffer, 0xFF, len);
    w25qxx_read_buff(addr, buffer, (uint32_t)len);

    return spi_get_transfer_status() == SPI_TRANSFER_OK;
}

/* Erase yapmayan sayfa programlama; w25qxx_write_buff() oku-sil-yaz yaptigi
 * icin her iki kutuphanenin kesinti garantisini bozar. */
static bool program_flash(uint32_t addr, const void *buffer, size_t len)
{
    if ((buffer == NULL) || (len == 0U) || (len > W25QXX_PAGE_SIZE) || !is_range_valid(addr, len)) {
        return false;
    }

    return w25qxx_page_write(addr, buffer, (uint32_t)len) == 0;
}

static bool erase_flash(uint32_t addr)
{
    if (!is_range_valid(addr, W25QXX_SECTOR_SIZE)) {
        return false;
    }

    return w25qxx_erase_sector(addr) == 0;
}

/* spi_flash_log arayuzu int dondurur: 0 basari. */
static int log_read(uint32_t addr, void *buffer, size_t len)
{
    return read_flash(addr, buffer, len) ? 0 : -1;
}

static int log_program(uint32_t addr, const void *buffer, size_t len)
{
    return program_flash(addr, buffer, len) ? 0 : -1;
}

static int log_erase_sector(uint32_t addr)
{
    return erase_flash(addr) ? 0 : -1;
}

static const nvram_port_t nvram_port =
{
    .read         = read_flash,
    .program      = program_flash,
    .erase        = erase_flash,
    .erase_size   = W25QXX_SECTOR_SIZE,
    .program_size = W25QXX_PAGE_SIZE,
    .write_align  = 1U,
};

static const log_flash_ops_t log_ops =
{
    .read         = log_read,
    .program      = log_program,
    .erase_sector = log_erase_sector,
};

const nvram_port_t *flash_storage_get_nvram_port(void)
{
    return &nvram_port;
}

const log_flash_ops_t *flash_storage_get_log_ops(void)
{
    return &log_ops;
}

/*** end of file ***/
