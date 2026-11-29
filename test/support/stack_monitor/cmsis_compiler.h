/*
 * cmsis_compiler.h
 *
 *  Created on: Nov 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * stack_monitor host testi icin CMSIS cekirdek fonksiyonlarinin yerine gecer.
 */

#ifndef TEST_STACK_MONITOR_CMSIS_COMPILER_H
#define TEST_STACK_MONITOR_CMSIS_COMPILER_H

#include <stdint.h>

/* Test dosyasi bu degiskenlerle istisna baglamini ve SP'yi belirler. */
extern uint32_t fake_ipsr;
extern uintptr_t fake_msp_addr;

static inline uint32_t __get_IPSR(void)
{
    return fake_ipsr;
}

static inline uintptr_t __get_MSP(void)
{
    return fake_msp_addr;
}

#endif /* TEST_STACK_MONITOR_CMSIS_COMPILER_H */

/*** end of file ***/
