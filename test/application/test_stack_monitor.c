/*
 * test_stack_monitor.c
 *
 *  Created on: Nov 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Stack watermark taramasinin tepe kullanimi dogru raporladigini sahte
 * 1 KB stack uzerinde uretim koduyla dogrular.
 */
#include "unity.h"

#include <stdint.h>
#include <string.h>

/* Linker sembolleri test kontrolundeki isaretcilere yonlendirilir:
 * &_estack sahte stack'in sonunu, &_Min_Stack_Size stack boyutunu verir.
 * Isaretciler yalniz adres olarak kullanilir, okunmaz. */
#define _estack         (*fake_estack_end)
#define _Min_Stack_Size (*fake_stack_size_marker)
#include "../../Application/stack_monitor.c"
#undef _estack
#undef _Min_Stack_Size

#define FAKE_STACK_WORDS 256U
#define PATTERN          0xDEADBEEFU

uint32_t fake_stack[FAKE_STACK_WORDS];
uint32_t *fake_estack_end = &fake_stack[FAKE_STACK_WORDS];
uint32_t *fake_stack_size_marker = (uint32_t *)(uintptr_t)(FAKE_STACK_WORDS * 4U);
uint32_t fake_ipsr;
uintptr_t fake_msp_addr;

/* Verilen word araligini fonksiyon cercevesi yazmis gibi doldurur. */
static void touch_words(uint32_t first, uint32_t last)
{
    for (uint32_t index = first; index <= last; index++)
    {
        fake_stack[index] = 0x11111111U;
    }
}

static uint32_t true_used_bytes(void)
{
    uint32_t free_words = 0U;
    while ((free_words < FAKE_STACK_WORDS) && (fake_stack[free_words] == PATTERN))
    {
        free_words++;
    }
    return (FAKE_STACK_WORDS - free_words) * 4U;
}

void setUp(void)
{
    memset(fake_stack, 0, sizeof(fake_stack));
    fake_ipsr = 0U;
    /* Ust 56 word kullanimda; boyama [0, 200) araligini kapsar. */
    fake_msp_addr = (uintptr_t)&fake_stack[200];
    stack_monitor_init();
}

void tearDown(void)
{
}

/**
 * @brief Ilk tarama tabandan ilk bozulmus word'e gore hesaplanir.
 */
void test_first_scan_reports_used_bytes(void)
{
    touch_words(150U, FAKE_STACK_WORDS - 1U);

    const stack_monitor_stats_t stats = stack_monitor_get_stats();

    TEST_ASSERT_EQUAL_UINT32(1024U, stats.total_bytes);
    TEST_ASSERT_EQUAL_UINT32(true_used_bytes(), stats.used_bytes);
    TEST_ASSERT_EQUAL_UINT32(600U, stats.free_bytes);
}

/**
 * @brief Eski sinirin altini bos birakan daha derin cagri da gorulur.
 *
 * Kaynak: AR-02; cerceveler tek komutla ayrilip kismen yazildigindan
 * sinirin hemen altindaki word dokunulmamis kalabilir.
 */
void test_deeper_call_with_untouched_gap_is_reported(void)
{
    touch_words(150U, FAKE_STACK_WORDS - 1U);
    (void)stack_monitor_get_stats();

    /* Daha derin cagri 60..80 word'lerini yazar, 81..149 bos kalir. */
    touch_words(60U, 80U);

    const stack_monitor_stats_t stats = stack_monitor_get_stats();

    TEST_ASSERT_EQUAL_UINT32(784U, true_used_bytes());
    TEST_ASSERT_EQUAL_UINT32(true_used_bytes(), stats.used_bytes);
    TEST_ASSERT_EQUAL_UINT32(240U, stats.free_bytes);
}

/**
 * @brief Daha sig bir cagri tepe degeri dusurmez.
 */
void test_shallower_activity_keeps_peak(void)
{
    touch_words(60U, FAKE_STACK_WORDS - 1U);
    const uint32_t peak = stack_monitor_get_stats().used_bytes;

    touch_words(180U, 190U);

    TEST_ASSERT_EQUAL_UINT32(peak, stack_monitor_get_stats().used_bytes);
}

/**
 * @brief Taban word'u bozulursa stack tamamen kullanilmis raporlanir.
 */
void test_full_stack_use_is_reported(void)
{
    touch_words(150U, FAKE_STACK_WORDS - 1U);
    (void)stack_monitor_get_stats();
    touch_words(0U, 0U);

    const stack_monitor_stats_t stats = stack_monitor_get_stats();

    TEST_ASSERT_EQUAL_UINT32(1024U, stats.used_bytes);
    TEST_ASSERT_EQUAL_UINT32(0U, stats.free_bytes);
    TEST_ASSERT_EQUAL_UINT8(100U, stats.usage_pct);
}

/*** end of file ***/
