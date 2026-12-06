/*
 * test_reset_source.c
 *
 *  Created on: Dec 06, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Reset nedeni siniflandirmasini kartta olculen RCC->CSR degerleriyle sinar.
 */
#include "unity.h"

#include "mock_bsp.h"
#include "mock_shell.h"

#include <stdint.h>

/* RCC->CSR icin host yazmaci; bit konumlari stm32u375xx.h ile aynidir. */
typedef struct
{
    uint32_t CSR;
} test_rcc_t;

static test_rcc_t test_rcc;

#define RCC                 (&test_rcc)
#define RCC_CSR_RMVF        (UINT32_C(1) << 23U)
#define RCC_CSR_OBLRSTF     (UINT32_C(1) << 25U)
#define RCC_CSR_PINRSTF     (UINT32_C(1) << 26U)
#define RCC_CSR_BORRSTF     (UINT32_C(1) << 27U)
#define RCC_CSR_SFTRSTF     (UINT32_C(1) << 28U)
#define RCC_CSR_IWDGRSTF    (UINT32_C(1) << 29U)
#define RCC_CSR_WWDGRSTF    (UINT32_C(1) << 30U)
#define RCC_CSR_LPWRRSTF    (UINT32_C(1) << 31U)

#include "../../Application/libs/reset_source.c"

/* 2026-12-06 kart olcumleri (elog RESET_CAUSE raw alani). */
#define CSR_COLD_BOOT         UINT32_C(0x0C005500)
#define CSR_EXTERNAL_WATCHDOG UINT32_C(0x04005500)
#define CSR_SOFTWARE_RESET    UINT32_C(0x14005500)

void setUp(void)
{
}

void tearDown(void)
{
}

static void boot_with_csr(uint32_t csr)
{
    test_rcc.CSR = csr;
    reset_source_init();
}

void test_reset_source_brownout_is_abnormal(void)
{
    boot_with_csr(CSR_COLD_BOOT);

    TEST_ASSERT_EQUAL_HEX32(RESET_SOURCE_BROWNOUT | RESET_SOURCE_EXTERNAL_PIN, reset_source_get_flags());
    TEST_ASSERT_EQUAL_HEX32(CSR_COLD_BOOT, reset_source_get_raw());
    TEST_ASSERT_TRUE(reset_source_is_abnormal());
}

void test_reset_source_pin_only_is_abnormal(void)
{
    boot_with_csr(CSR_EXTERNAL_WATCHDOG);

    TEST_ASSERT_EQUAL_HEX32(RESET_SOURCE_EXTERNAL_PIN, reset_source_get_flags());
    TEST_ASSERT_TRUE(reset_source_is_abnormal());
}

void test_reset_source_software_reset_is_normal(void)
{
    boot_with_csr(CSR_SOFTWARE_RESET);

    TEST_ASSERT_EQUAL_HEX32(RESET_SOURCE_SOFTWARE | RESET_SOURCE_EXTERNAL_PIN, reset_source_get_flags());
    TEST_ASSERT_FALSE(reset_source_is_abnormal());
}

void test_reset_source_internal_watchdog_is_abnormal(void)
{
    boot_with_csr(RCC_CSR_IWDGRSTF | RCC_CSR_PINRSTF);

    TEST_ASSERT_TRUE(reset_source_is_abnormal());
}

void test_reset_source_init_clears_flags_with_rmvf(void)
{
    boot_with_csr(CSR_EXTERNAL_WATCHDOG);

    TEST_ASSERT_NOT_EQUAL(0U, test_rcc.CSR & RCC_CSR_RMVF);
}

/*** end of file ***/
