/*
 * test_gsm_timer.c
 *
 *  Created on: Nov 28, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * GSM zamanlayicisinin sure, esitlik ve tick tasmasi davranisini dogrular.
 */

#include "unity.h"
#include "gsm_timer.h"
#include "mock_gsm_engine.h"

#include <string.h>

void setUp(void)
{
}

void tearDown(void)
{
}

/**
 * @brief Sure dolmadan once false, tam hedef aninda true doner.
 *
 * Beklenen: Esitlikte dolmus sayilir (onceki ">=" davranisi).
 */
void test_expires_exactly_at_interval(void)
{
    gsm_timer_t timer = {0};

    gsm_get_tick_ExpectAndReturn(1000U);
    gsm_timer_set(&timer, 500U);

    gsm_get_tick_ExpectAndReturn(1499U);
    TEST_ASSERT_FALSE(gsm_timer_expired(&timer));

    gsm_get_tick_ExpectAndReturn(1500U);
    TEST_ASSERT_TRUE(gsm_timer_expired(&timer));
}

/**
 * @brief Tasmadan once kurulan zamanlayici tasmadan sonra zamaninda dolar.
 *
 * Beklenen: Erken tetiklenmez, hedef aninda tetiklenir.
 */
void test_expires_on_time_across_tick_wrap(void)
{
    gsm_timer_t timer = {0};

    gsm_get_tick_ExpectAndReturn(0xFFFFFFF0U);
    gsm_timer_set(&timer, 0x20U);

    gsm_get_tick_ExpectAndReturn(0xFFFFFFFFU);
    TEST_ASSERT_FALSE(gsm_timer_expired(&timer));

    gsm_get_tick_ExpectAndReturn(0x0000000FU);
    TEST_ASSERT_FALSE(gsm_timer_expired(&timer));

    gsm_get_tick_ExpectAndReturn(0x00000010U);
    TEST_ASSERT_TRUE(gsm_timer_expired(&timer));
}

/**
 * @brief Sifirla doldurulmus zamanlayici her tick degerinde dolmus sayilir.
 *
 * Beklenen: memset sonrasi kurulmamis zamanlayici hemen calisir.
 */
void test_zeroed_timer_is_expired_at_any_tick(void)
{
    gsm_timer_t timer;
    memset(&timer, 0, sizeof(timer));

    gsm_get_tick_ExpectAndReturn(0U);
    TEST_ASSERT_TRUE(gsm_timer_expired(&timer));

    gsm_get_tick_ExpectAndReturn(0x90000000U);
    TEST_ASSERT_TRUE(gsm_timer_expired(&timer));
}

/**
 * @brief Restart ayni sureyi simdiki tick'ten yeniden baslatir.
 */
void test_restart_keeps_interval_and_moves_start(void)
{
    gsm_timer_t timer = {0};

    gsm_get_tick_ExpectAndReturn(100U);
    gsm_timer_set(&timer, 60000U);

    gsm_get_tick_ExpectAndReturn(70000U);
    gsm_timer_restart(&timer);

    TEST_ASSERT_EQUAL_UINT32(70000U, timer.start);
    TEST_ASSERT_EQUAL_UINT32(60000U, timer.interval);

    gsm_get_tick_ExpectAndReturn(129999U);
    TEST_ASSERT_FALSE(gsm_timer_expired(&timer));
}

/**
 * @brief Gecen sure tasmanin iki tarafinda dogru hesaplanir.
 */
void test_elapsed_is_correct_across_tick_wrap(void)
{
    gsm_timer_t timer = {0};

    gsm_get_tick_ExpectAndReturn(0xFFFFFF00U);
    gsm_timer_set(&timer, 1000U);

    gsm_get_tick_ExpectAndReturn(0x00000100U);
    TEST_ASSERT_EQUAL_UINT32(0x200U, gsm_timer_elapsed(&timer));
}

/**
 * @brief NULL zamanlayici guvenli bicimde reddedilir.
 */
void test_null_timer_is_rejected(void)
{
    gsm_timer_set(NULL, 10U);
    gsm_timer_restart(NULL);

    TEST_ASSERT_FALSE(gsm_timer_expired(NULL));
    TEST_ASSERT_EQUAL_UINT32(0U, gsm_timer_elapsed(NULL));
}

/*** end of file ***/
