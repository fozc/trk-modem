/*
 * bist_flash.h
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * AT25SF321B SPI NOR surucusu; her yazma ve silmenin suresini olcer.
 */

#ifndef BIST_FLASH_H
#define BIST_FLASH_H

#include "nvram_port.h"
#include "spi_flash_log.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPI_FLASH_PAGE_SIZE     256U
#define SPI_FLASH_SECTOR_SIZE   4096U

typedef enum
{
    FLASH_OP_PROGRAM = 0,
    FLASH_OP_ERASE_4K,
    FLASH_OP_ERASE_32K,
    FLASH_OP_ERASE_64K,
    FLASH_OP_COUNT
} flash_op_t;

/** @brief Bir islem turunun sure istatistigi (DWT cevrimi, 96 MHz). */
typedef struct
{
    uint32_t    count;
    uint32_t    timeout_count;
    uint32_t    cycles_min;
    uint32_t    cycles_max;
    uint64_t    cycles_sum;
    uint32_t    polls_max;
    uint64_t    polls_sum;
} flash_op_stats_t;

/** @brief JEDEC kimligini okur (AT25SF321B: 1F 87 01). */
void flash_read_id(uint8_t id[3]);

/** @brief len bayti okur; her zaman true dondurur. */
bool flash_read(uint32_t addr, void *buffer, size_t len);

/** @brief Status Register 3'u okur (15h). */
uint8_t flash_read_status3(void);

/** @brief Status Register 3'un yalniz gecici kopyasini yazar (50h + 11h). */
void flash_write_volatile_status3(uint8_t value);

/** @brief Sayfa sinirlarinda bolerek programlar. Zaman asiminda false. */
bool flash_program(uint32_t addr, const void *buffer, size_t len);

/** @brief Verilen boyutta silme yapar. Zaman asiminda false. */
bool flash_erase(flash_op_t op, uint32_t addr);

/** @brief Islem turunun istatistigini dondurur. */
const flash_op_stats_t *flash_get_stats(flash_op_t op);

/** @brief Tek islem turunun istatistigini sifirlar. */
void flash_reset_stats_for(flash_op_t op);

/** @brief Tum istatistikleri sifirlar. */
void flash_reset_stats(void);

/** @brief libnvram port tanimi. */
const nvram_port_t *flash_get_nvram_port(void);

/** @brief spi_flash_log islevleri. */
log_flash_ops_t flash_get_log_ops(void);

#endif /* BIST_FLASH_H */

/*** end of file ***/
