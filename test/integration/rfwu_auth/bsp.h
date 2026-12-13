/*
 * bsp.h
 *
 *  Created on: Oct 03, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host-only RFWU v2 dependency double.
 */
#ifndef TEST_RFWU_BSP_H
#define TEST_RFWU_BSP_H
#include <stdint.h>
#include "console_logger.h"
uint32_t bsp_get_tick(void);
void bsp_kick_wdt(void);
#endif
/*** end of file ***/
