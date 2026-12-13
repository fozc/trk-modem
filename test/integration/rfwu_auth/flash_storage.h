/*
 * flash_storage.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host-only RFWU dependency double: RFWU gunlugu RAM'deki NOR modelindedir.
 */
#ifndef TEST_RFWU_FLASH_STORAGE_H
#define TEST_RFWU_FLASH_STORAGE_H
#include "spi_flash_log.h"
const log_flash_ops_t *flash_storage_get_log_ops(void);
#endif
/*** end of file ***/
