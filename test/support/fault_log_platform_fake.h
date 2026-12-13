/*
 * fault_log_platform_fake.h
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * fault_log testleri icin shell ve BSP karsiliklari. Flash, NOR modeli
 * (flash_storage_model.c) uzerinden calisir.
 */

#ifndef TEST_FAULT_LOG_PLATFORM_FAKE_H
#define TEST_FAULT_LOG_PLATFORM_FAKE_H

#include <stdint.h>

#include "shell.h"

/* Komutu calistiran oturum seviyesini ayarlar. */
void mock_set_session_level(uint8_t level);

/* Son kaydedilen shell komutunu calistirir; komut yoksa -1 doner. */
int mock_run_registered_command(int argc, char *argv[]);

#endif /* TEST_FAULT_LOG_PLATFORM_FAKE_H */

/*** end of file ***/
