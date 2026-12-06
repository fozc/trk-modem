/*
 * test_shell_rx_handoff.c
 *
 *  Created on: Nov 29, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Konsol RX satir tamponunun ISR ile shell sureci arasindaki sahiplik
 * devrini uretim koduyla dogrular.
 */
#include "unity.h"
#include "mock_bsp.h"

#include <stdatomic.h>

/* Release fence noktasinda bir kez calisacak kesme benzetimi. Uretim
 * kodundaki fence, surecin tampon devri sirasindaki tek kesilme noktasini
 * isaretler; test bu noktada RX kesmesini calistirabilir. */
static void (*release_fence_hook)(void) = NULL;

static void run_signal_fence(memory_order order)
{
    atomic_signal_fence(order);
    if ((order == memory_order_release) && (release_fence_hook != NULL))
    {
        void (*hook)(void) = release_fence_hook;

        release_fence_hook = NULL;
        hook();
    }
}

#undef atomic_signal_fence
#define atomic_signal_fence(order) run_signal_fence(order)

/* Ozel RX durumunu okuyabilmek icin uretim kodu dogrudan dahil edilir. */
#include "../../Application/shell/shell.c"

#include <stdint.h>
#include <string.h>

static uint32_t ping_calls;

static int handle_ping(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    ping_calls++;
    return 0;
}

static void discard_output(int chr)
{
    (void)chr;
}

/* RX kesmesinin bir satiri bayt bayt teslim etmesini taklit eder. */
static void receive(const char *text)
{
    for (; *text != '\0'; text++)
    {
        shell_on_rx_received((unsigned char)*text);
    }
}

static void assert_receiver_owns_buffer(void)
{
    TEST_ASSERT_EQUAL_UINT8(1U, rx_state);
    TEST_ASSERT_EQUAL_INT(0, shell_rx_ready());
    TEST_ASSERT_EQUAL_UINT32(0U, rx_idx);
}

void setUp(void)
{
    static const shell_cmd_t ping =
    {
        .cmd   = "ping",
        .desc  = "RX handoff test command",
        .level = SHELL_LVL_USER,
        .func  = handle_ping
    };

    memset(cmd_list, 0, sizeof(cmd_list));
    cmd_list_counter = 0U;
    session_level = SHELL_LVL_USER;
    ping_calls = 0U;
    shell_init("test", "testpass", discard_output);
    shell_reset_rx();
    shell_clear_rx_special_ready();
    /* shell_init yerlesik komutlari kaydeder; ping onlardan sonra eklenir. */
    const int index = shell_register_command(&ping);
    TEST_ASSERT_TRUE((index >= 0) && (index < SHELL_MAX_CMD_LIST_COUNT));
}

void tearDown(void)
{
}

/**
 * @brief Enter satiri surece devreder, islendikten sonra tampon ISR'ye doner.
 */
void test_enter_hands_line_to_process_and_process_returns_it(void)
{
    receive("ping\r");

    TEST_ASSERT_EQUAL_UINT8(0U, rx_state);
    TEST_ASSERT_EQUAL_INT(1, shell_rx_ready());
    TEST_ASSERT_EQUAL_STRING("ping\r", (const char *)rx_buff);

    shell_process();

    TEST_ASSERT_EQUAL_UINT32(1U, ping_calls);
    assert_receiver_owns_buffer();
}

/**
 * @brief Satir surecteyken gelen baytlar bekleyen satiri bozmaz.
 */
void test_bytes_while_line_is_pending_do_not_touch_buffer(void)
{
    receive("ping\r");
    receive("xx\r");

    TEST_ASSERT_EQUAL_STRING("ping\r", (const char *)rx_buff);

    shell_process();

    TEST_ASSERT_EQUAL_UINT32(1U, ping_calls);
    assert_receiver_owns_buffer();
}

/**
 * @brief Tampon geri verildikten hemen sonra gelen Enter kaybolmaz.
 *
 * Sahiplik devrinden sonra surec rx_ready'ye yazmadigi icin ISR'nin yeni
 * bildirimi korunur ve ikinci satir da islenir (SBI-03).
 */
void test_enter_right_after_handback_is_not_lost(void)
{
    receive("ping\r");
    shell_process();

    receive("ping\r");

    TEST_ASSERT_EQUAL_INT(1, shell_rx_ready());
    shell_process();
    TEST_ASSERT_EQUAL_UINT32(2U, ping_calls);
    assert_receiver_owns_buffer();
}

static void receive_line_in_isr(void)
{
    receive("ping\r");
}

/**
 * @brief Tampon devrinin ortasinda gelen Enter konsolu kilitlemez.
 *
 * Kaynak: shell.c sahiplik sozlesmesi - surec once rx_ready'yi temizler,
 * tamponu en son rx_state = 1 ile ISR'ye verir; aksi halde arada gelen
 * Enter'in bildirimi silinir ve konsol kilitlenir. Kesme, iki yazma
 * arasindaki release fence noktasinda benzetilir.
 */
void test_shell_reset_rx_enter_during_handback_does_not_lock_console(void)
{
    receive("ping\r");
    release_fence_hook = receive_line_in_isr;
    shell_process();
    TEST_ASSERT_NULL(release_fence_hook);
    TEST_ASSERT_EQUAL_UINT32(1U, ping_calls);

    /* Ya tampon ISR'dedir ya da teslim edilen satir bildirilmistir. */
    TEST_ASSERT_TRUE((rx_state == 1U) || (shell_rx_ready() != 0));

    if (shell_rx_ready() != 0) {
        shell_process();
    }
    receive("ping\r");
    TEST_ASSERT_EQUAL_INT(1, shell_rx_ready());
    shell_process();
    TEST_ASSERT_TRUE(ping_calls >= 2U);
    assert_receiver_owns_buffer();
}

/**
 * @brief Art arda gelen CRLF satirlari ayri komutlar olarak islenir.
 */
void test_back_to_back_crlf_lines_are_processed_once_each(void)
{
    receive("ping\r\n");
    shell_process();
    receive("ping\r\n");
    shell_process();

    TEST_ASSERT_EQUAL_UINT32(2U, ping_calls);
    assert_receiver_owns_buffer();
}

/*** end of file ***/
