/*
 * fixture.h
 *
 *  Created on: Oct 20, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Temporary bench fault commands, excluded from production builds.
 */
#ifndef DEVICE_FAULT_FIXTURE_H
#define DEVICE_FAULT_FIXTURE_H

#include "shell.h"
#include "uart.h"
#include "main.h"
#include <string.h>

extern UART_HandleTypeDef huart4;

/* Only the cooperative shell and abort call paths access these values.
 * They are not accessed from an interrupt handler. */
static bool fixture_abort_error;
static bool fixture_deinit_error;
static bool fixture_irq_masked;

HAL_StatusTypeDef __real_HAL_UART_AbortTransmit(UART_HandleTypeDef *handle);
HAL_StatusTypeDef __real_HAL_DMA_DeInit(DMA_HandleTypeDef *handle);
HAL_StatusTypeDef __wrap_HAL_UART_AbortTransmit(UART_HandleTypeDef *handle);
HAL_StatusTypeDef __wrap_HAL_DMA_DeInit(DMA_HandleTypeDef *handle);
void hw_fault_fixture_init(void);

HAL_StatusTypeDef __wrap_HAL_UART_AbortTransmit(UART_HandleTypeDef *handle)
{
    const HAL_StatusTypeDef result = __real_HAL_UART_AbortTransmit(handle);
    if ((&huart4 == handle) && fixture_abort_error)
    {
        fixture_abort_error = false;
        return HAL_ERROR;
    }
    return result;
}

HAL_StatusTypeDef __wrap_HAL_DMA_DeInit(DMA_HandleTypeDef *handle)
{
    const HAL_StatusTypeDef result = __real_HAL_DMA_DeInit(handle);
    if ((huart4.hdmatx == handle) && fixture_deinit_error)
    {
        fixture_deinit_error = false;
        return HAL_ERROR;
    }
    return result;
}

static int hw_fault_command(int argc, char **argv)
{
    if ((2 != argc) || (NULL == argv))
    {
        SHELL_LOG("hwtest hardfault|stkof-big|stkof-mid|stkof-edge|timeout|recover|fail|resume|status\r\n");
        return -1;
    }
    if (0 == strcmp(argv[1], "hardfault"))
    {
        SHELL_LOG("HWTEST: triggering undefined instruction\r\n");
        __asm volatile("udf #0");
    }
    else if (0 == strcmp(argv[1], "stkof-big"))
    {
        /* Yigin bolken buyuk bir yerel alan ayirma: SP guncellemesi MSPLIM
         * altina iner. Fault yoksa watchdog resetine kadar beklenir. */
        SHELL_LOG("HWTEST: triggering stack overflow (large frame)\r\n");
        __asm volatile("sub sp, sp, #0x2000");
        for (;;) {
            /* Beklenen fault olusmadi; harici watchdog resetler. */
        }
    }
    else if (0 == strcmp(argv[1], "stkof-mid"))
    {
        /* MSP sinirin 256 bayt ustune alinir: exception cercevesi sigar,
         * ancak C isleyicisi icin ayrilan paydan az yer kalir. */
        SHELL_LOG("HWTEST: triggering stack overflow (frame fits)\r\n");
        __asm volatile("mrs r0, msplim      \n"
                       "add r0, r0, #256    \n"
                       "mov sp, r0          \n"
                       "sub sp, sp, #0x2000 \n");
        for (;;) {
            /* Beklenen fault olusmadi; harici watchdog resetler. */
        }
    }
    else if (0 == strcmp(argv[1], "stkof-edge"))
    {
        /* MSP sinirin 8 bayt ustune alinir; sonraki push siniri asar ve
         * exception girisinde cerceve icin yer kalmaz. */
        SHELL_LOG("HWTEST: triggering stack overflow (at limit)\r\n");
        __asm volatile("mrs r0, msplim \n"
                       "add r0, r0, #8 \n"
                       "mov sp, r0     \n"
                       "push {r0-r3}   \n");
        for (;;) {
            /* Beklenen fault olusmadi; harici watchdog resetler. */
        }
    }
    else if (0 == strcmp(argv[1], "resume"))
    {
        if (fixture_irq_masked)
        {
            NVIC_EnableIRQ(GPDMA1_Channel2_IRQn);
            fixture_irq_masked = false;
        }
        SHELL_LOG("HWTEST: DMA IRQ restored\r\n");
    }
    else if (0 == strcmp(argv[1], "status"))
    {
        SHELL_LOG("HWTEST: uart=%u dma=%u irq=%u\r\n",
                  (unsigned)huart4.gState,
                  (unsigned)huart4.hdmatx->State,
                  (unsigned)NVIC_GetEnableIRQ(GPDMA1_Channel2_IRQn));
    }
    else if ((0 == strcmp(argv[1], "timeout")) ||
             (0 == strcmp(argv[1], "recover")) ||
             (0 == strcmp(argv[1], "fail")))
    {
        if ((HAL_UART_STATE_READY != huart4.gState) ||
            (HAL_DMA_STATE_READY != huart4.hdmatx->State))
        {
            SHELL_LOG("HWTEST: busy, not armed\r\n");
            return -1;
        }
        fixture_abort_error = (0 != strcmp(argv[1], "timeout"));
        fixture_deinit_error = (0 == strcmp(argv[1], "fail"));
        if (0U == NVIC_GetEnableIRQ(GPDMA1_Channel2_IRQn))
        {
            SHELL_LOG("HWTEST: DMA IRQ already masked, not armed\r\n");
            return -1;
        }
        NVIC_DisableIRQ(GPDMA1_Channel2_IRQn);
        fixture_irq_masked = true;
        SHELL_LOG("HWTEST: armed %s; send one Modbus request\r\n",
                  argv[1]);
    }
    else
    {
        return -1;
    }
    return 0;
}

void hw_fault_fixture_init(void)
{
    shell_register_command(&(shell_cmd_t){
        .cmd = "hwtest", .desc = "Temporary fault fixture",
        .level = SHELL_LVL_SUPER_USER, .func = hw_fault_command
    });
    CSLOG_WARN("HWTEST FIXTURE ACTIVE - NOT PRODUCTION\r\n");
}

#endif
/*** end of file ***/
