/*
 * flash_storage_model.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * flash_storage.h arayuzunun NOR modeli uzerindeki test karsiligi. Ayar
 * bolgesi (NVRAM_BLOCKS_ADDR..) modelin 0 adresine eslenir; boylece nvram
 * ve spi_flash_log ayni modelde, gercek adreslerle calisir.
 */

#include "flash_storage.h"

#include "nor_flash_model.h"
#include "spi_flash_organization.h"

#define MODEL_BASE    NVRAM_BLOCKS_ADDR

_Static_assert((RFWU_LOG_ADDR + RFWU_LOG_SIZE - MODEL_BASE) <= NOR_MODEL_SIZE,
               "NOR modeli ayar bolgesini kapsamali");

static bool translate(uint32_t addr, uint32_t *model_addr)
{
    if (addr < MODEL_BASE) {
        return false;
    }
    *model_addr = addr - MODEL_BASE;

    return true;
}

static bool model_read(uint32_t addr, void *buffer, size_t len)
{
    uint32_t model_addr = 0U;

    return translate(addr, &model_addr) && nor_model_port()->read(model_addr, buffer, len);
}

static bool model_program(uint32_t addr, const void *buffer, size_t len)
{
    uint32_t model_addr = 0U;

    return translate(addr, &model_addr) && nor_model_port()->program(model_addr, buffer, len);
}

static bool model_erase(uint32_t addr)
{
    uint32_t model_addr = 0U;

    return translate(addr, &model_addr) && nor_model_port()->erase(model_addr);
}

static int log_read(uint32_t addr, void *buffer, size_t len)
{
    return model_read(addr, buffer, len) ? 0 : -1;
}

static int log_program(uint32_t addr, const void *buffer, size_t len)
{
    return model_program(addr, buffer, len) ? 0 : -1;
}

static int log_erase(uint32_t addr)
{
    return model_erase(addr) ? 0 : -1;
}

static const nvram_port_t port =
{
    .read         = model_read,
    .program      = model_program,
    .erase        = model_erase,
    .erase_size   = 4096U,
    .program_size = 256U,
    .write_align  = 1U,
};

static const log_flash_ops_t log_ops =
{
    .read         = log_read,
    .program      = log_program,
    .erase_sector = log_erase,
};

const nvram_port_t *flash_storage_get_nvram_port(void)
{
    return &port;
}

const log_flash_ops_t *flash_storage_get_log_ops(void)
{
    return &log_ops;
}

/*** end of file ***/
