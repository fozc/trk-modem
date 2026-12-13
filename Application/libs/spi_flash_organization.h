/*
 * spi_flash_organization.h
 *
 *  Created on: Sep 20, 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */

#ifndef LIBS_SPI_FLASH_ORGANIZATION_H_
#define LIBS_SPI_FLASH_ORGANIZATION_H_

#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  Flash boundaries                                                  */
/* ------------------------------------------------------------------ */
#define SPI_FLASH_START_ADDR    0x000000UL
#define SPI_FLASH_TOTAL_SIZE    0x400000UL   /* 4 MB */
#define SPI_FLASH_END_ADDR      (SPI_FLASH_START_ADDR + SPI_FLASH_TOTAL_SIZE - 1UL)

/* ------------------------------------------------------------------ */
/*  Layout struct: never instantiated, used only for offsetof/sizeof  */
/*                                                                    */
/*  Region                        Size     Computed Address           */
/* ------------------------------------------------------------------ */
typedef struct
{
    uint8_t SPIFLASH_SECTION_BOOTLOADER_SB                   [0x001000];  /*    4 KB  0x000000 */
    uint8_t SPIFLASH_SECTION_BOOTLOADER_SB_BACKUP            [0x001000];  /*    4 KB  0x001000 */
    uint8_t SPIFLASH_SECTION_BOOT_LOG                        [0x002000];  /*    8 KB  0x002000 */
    uint8_t SPIFLASH_SECTION_IPC                             [0x001000];  /*    4 KB  0x004000 */
    _Alignas(0x10000)
    uint8_t SPIFLASH_SECTION_FIRMWARE_A                      [0x100000];  /*    1 MB  0x010000 */
    _Alignas(0x10000)
    uint8_t SPIFLASH_SECTION_FIRMWARE_B                      [0x100000];  /*    1 MB  0x110000 */
    uint8_t SPIFLASH_SECTION_NVRAM                           [0x002000];  /*    8 KB  0x210000 */
    uint8_t SPIFLASH_SECTION_NVRAM_BACKUP                    [0x002000];  /*    8 KB  0x212000 */
    uint8_t SPIFLASH_SECTION_ELOG_LOG                        [0x002000];  /*    8 KB  0x214000 */
    uint8_t SPIFLASH_SECTION_FAULT_LOG_SUPERBLOCK            [0x001000];  /*    4 KB  0x216000 */
    uint8_t SPIFLASH_SECTION_FAULT_LOG_SUPERBLOCK_BACKUP     [0x001000];  /*    4 KB  0x217000 */
    uint8_t SPIFLASH_SECTION_FAULT_LOG                       [0x008000];  /*   32 KB  0x218000 */
    uint8_t SPIFLASH_SECTION_FAULT_LOG_BACKUP                [0x008000];  /*   32 KB  0x220000 */
    uint8_t SPIFLASH_SECTION_IEC104_EVTLOG                   [0x008000];  /*   32 KB  0x228000 */
    uint8_t SPIFLASH_SECTION_IEC104_LOG                      [0x002000];  /*    8 KB  0x230000 */
    /* 8 KB, address 0x232000. */
    uint8_t SPIFLASH_SECTION_RF_EVENT_LOG[0x002000];
    /* Former 64-byte stats records; no compatibility reader is retained. */
    uint8_t SPIFLASH_SECTION_RESERVED_STATS_V1[0x002000];
    uint8_t SPIFLASH_SECTION_RUNTIME_STATS[0x004000];
    /* 128 KB, address 0x23A000: 16 NVRAM bloklugu, blok basina 8 KB. */
    uint8_t SPIFLASH_SECTION_NVRAM_BLOCKS[0x020000];
    /* 8 KB, address 0x25A000. */
    uint8_t SPIFLASH_SECTION_RELAY_STATE_LOG[0x002000];
    /* 8 KB, address 0x25C000. */
    uint8_t SPIFLASH_SECTION_IEC104_REPLAY_LOG[0x002000];
    /* 8 KB, address 0x25E000. */
    uint8_t SPIFLASH_SECTION_RFWU_LOG[0x002000];
} spi_flash_layout_t;

/* ------------------------------------------------------------------ */
/*  Access macros                                                     */
/*  Usage: SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_A)         */
/*         SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_FIRMWARE_A)         */
/* ------------------------------------------------------------------ */
#define SPIFLASH_SECTION_ADDR(member)  ((uint32_t)offsetof(spi_flash_layout_t, member))
#define SPIFLASH_SECTION_SIZE(member)  ((uint32_t)sizeof(((spi_flash_layout_t *)0)->member))

/* ------------------------------------------------------------------ */
/*  Backward-compatible aliases                                       */
/* ------------------------------------------------------------------ */

/* Bootloader */
#define BOOTLOADER_SUPERBLOCK_SIZE          SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_BOOTLOADER_SB)
#define BOOTLOADER_SUPERBLOCK_ADDR          SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_BOOTLOADER_SB)
#define BOOTLOADER_SUPERBLOCK_BACKUP_ADDR   SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_BOOTLOADER_SB_BACKUP)

/* NVRAM */
#define NVRAM_FLASH_AREA_SIZE               SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_NVRAM)
#define NVRAM_ADDRESS                       SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_NVRAM)
#define NVRAM_BACKUP_ADDRESS                SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_NVRAM_BACKUP)

/* Event log (spi_flash_log append-only ring, 2 sectors) */
#define ELOG_LOG_AREA_SIZE                  SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_ELOG_LOG)
#define ELOG_LOGAREA_ADDRESS                SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_ELOG_LOG)
#define ELOG_LOG_SECTOR_COUNT               (ELOG_LOG_AREA_SIZE / 4096UL)

/* Eski ariza gecmisi alani (0x216000, 72 KB) kullanilmiyor ve ayrilmis
 * kaliyor; fider gecmisleri NVRAM bloklarindadir. */

/* IEC104 event log */
#define IEC104_EVTLOG_SECTOR_SIZE           4096U
#define IEC104_EVTLOG_SIZE                  SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_IEC104_EVTLOG)
#define IEC104_EVTLOG_ADDR                  SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_IEC104_EVTLOG)
#define IEC104_EVTLOG_SECTOR_COUNT          (IEC104_EVTLOG_SIZE / IEC104_EVTLOG_SECTOR_SIZE)

/* IEC104 diagnostic log (connection events; iec104_log module) */
#define IEC104_LOG_AREA_SIZE                SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_IEC104_LOG)
#define IEC104_LOGAREA_ADDRESS              SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_IEC104_LOG)
#define IEC104_LOG_SECTOR_COUNT             (IEC104_LOG_AREA_SIZE / 4096UL)

/* Complete RF event packets; existing fault regions stay unchanged. */
#define RF_EVENT_LOG_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_RF_EVENT_LOG)
#define RF_EVENT_LOG_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_RF_EVENT_LOG)

_Static_assert(RF_EVENT_LOG_ADDR == 0x232000U,
               "RF event region must follow the existing log regions");
_Static_assert(RF_EVENT_LOG_SIZE == 8192U,
               "RF event region must contain two 4 KB sectors");

/* Periodic operating counters, separate from configuration. */
#define RUNTIME_STATS_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_RUNTIME_STATS)
#define RUNTIME_STATS_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_RUNTIME_STATS)

_Static_assert(RUNTIME_STATS_ADDR == 0x236000U,
               "Runtime statistics must not move existing regions");

/* NVRAM bloklari: blok k, A slotu NVRAM_BLOCK_ADDR(k), B slotu
 * NVRAM_BLOCK_ADDR(k) + NVRAM_BLOCK_SLOT_SIZE. Blok adresleri sabittir;
 * veri yapisi buyudugunde degismez. */
#define NVRAM_BLOCKS_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_NVRAM_BLOCKS)
#define NVRAM_BLOCKS_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_NVRAM_BLOCKS)
#define NVRAM_BLOCK_SIZE         0x2000UL
#define NVRAM_BLOCK_SLOT_SIZE    0x1000UL
#define NVRAM_BLOCK_COUNT        (NVRAM_BLOCKS_SIZE / NVRAM_BLOCK_SIZE)
#define NVRAM_BLOCK_ADDR(index)  (NVRAM_BLOCKS_ADDR + ((uint32_t)(index) * NVRAM_BLOCK_SIZE))

_Static_assert(NVRAM_BLOCKS_ADDR == 0x23A000U,
               "NVRAM blocks must follow the runtime statistics");
_Static_assert(NVRAM_BLOCK_COUNT == 16U, "NVRAM block region holds 16 blocks");
_Static_assert(NVRAM_BLOCK_SIZE == (2U * NVRAM_BLOCK_SLOT_SIZE),
               "NVRAM block holds two slots");

/* NVRAM blok tahsisi: ayarlar 0..3, fider ariza gecmisleri 4..10. Blok
 * kimlikleri ayrica tekildir (ayarlar 1..4, ariza gecmisi 16..22). */
#define NVRAM_INDEX_SETTINGS_FIRST      0U
#define NVRAM_INDEX_SETTINGS_COUNT      4U
#define NVRAM_INDEX_FAULT_LOG_FIRST     (NVRAM_INDEX_SETTINGS_FIRST + NVRAM_INDEX_SETTINGS_COUNT)
#define NVRAM_INDEX_FAULT_LOG_COUNT     7U

_Static_assert((NVRAM_INDEX_FAULT_LOG_FIRST + NVRAM_INDEX_FAULT_LOG_COUNT) <= NVRAM_BLOCK_COUNT,
               "NVRAM block allocation must fit the region");

/* Son durum gunlukleri; her biri iki 4 KB sektor. */
#define RELAY_STATE_LOG_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_RELAY_STATE_LOG)
#define RELAY_STATE_LOG_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_RELAY_STATE_LOG)
#define IEC104_REPLAY_LOG_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_IEC104_REPLAY_LOG)
#define IEC104_REPLAY_LOG_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_IEC104_REPLAY_LOG)
#define RFWU_LOG_ADDR \
    SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_RFWU_LOG)
#define RFWU_LOG_SIZE \
    SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_RFWU_LOG)

_Static_assert(RELAY_STATE_LOG_ADDR == 0x25A000U, "relay state log address");
_Static_assert(IEC104_REPLAY_LOG_ADDR == 0x25C000U, "IEC104 replay log address");
_Static_assert(RFWU_LOG_ADDR == 0x25E000U, "RFWU log address");
_Static_assert(sizeof(spi_flash_layout_t) == 0x260000U,
               "New regions end at 0x260000");

/* Firmware */
#define FIRMWARE_FLASH_AREA_SIZE            SPIFLASH_SECTION_SIZE(SPIFLASH_SECTION_FIRMWARE_A)
#define FIRMWARE_A_ADDRESS                  SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_A)
#define FIRMWARE_B_ADDRESS                  SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_B)
#define FIRMWARE_SECTION_END_ADDRESS        (FIRMWARE_B_ADDRESS + FIRMWARE_FLASH_AREA_SIZE)

/* ------------------------------------------------------------------ */
/*  Compile-time layout checks                                        */
/* ------------------------------------------------------------------ */
_Static_assert(sizeof(spi_flash_layout_t) <= SPI_FLASH_TOTAL_SIZE,
               "Flash layout exceeds flash boundary");

_Static_assert((SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_A) % 0x10000UL) == 0U,
               "Firmware A must be 64KB block-aligned");

_Static_assert((SPIFLASH_SECTION_ADDR(SPIFLASH_SECTION_FIRMWARE_B) % 0x10000UL) == 0U,
               "Firmware B must be 64KB block-aligned");

#endif /* LIBS_SPI_FLASH_ORGANIZATION_H_ */

/*** end of file ***/
