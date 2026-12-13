/*
 * flash_storage.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Harici W25Qxx SPI NOR Flash icin libnvram portu ve spi_flash_log
 * donanim islevleri. Iki kutuphanenin tek donanim adaptorudur.
 */

#ifndef FLASH_STORAGE_H
#define FLASH_STORAGE_H

#include "libnvram/nvram_port.h"
#include "spi_flash_log.h"

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief libnvram icin W25Qxx portunu dondurur.
 *
 * @return Her zaman gecerli, sabit port adresi. Okuma, SPI hata durumu
 *         veya yonga disi adres icin false dondurur.
 */
const nvram_port_t *flash_storage_get_nvram_port(void);

/**
 * @brief spi_flash_log icin W25Qxx donanim islevlerini dondurur.
 *
 * @return Her zaman gecerli, sabit islev tablosu; log_config_t.ops alanina
 *         kopyalanir.
 */
const log_flash_ops_t *flash_storage_get_log_ops(void);

#ifdef __cplusplus
}
#endif

#endif /* FLASH_STORAGE_H */

/*** end of file ***/
