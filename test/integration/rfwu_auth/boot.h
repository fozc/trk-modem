/*
 * boot.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host-only RFWU dependency double: kurulu imaj bilgisi ve onay durumu.
 */
#ifndef TEST_RFWU_BOOT_H
#define TEST_RFWU_BOOT_H
#include <stdbool.h>
#include <stdint.h>
typedef struct
{
    uint32_t size;
    uint32_t fw_crc;
} fw_info_t;
const fw_info_t *boot_get_installed_fw_info(void);
bool boot_is_installed_fw_approved(void);
#endif
/*** end of file ***/
