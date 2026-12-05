/*
 * test_rf_bridge_shell_access.c
 *
 *  Created on: Dec 06, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * rf-bridge komutunu gercek shell dagitimi uzerinden sinar: web terminali
 * (uzak oturum) kopruyu acamaz, seri konsol acabilir.
 */
#include "unity.h"
#undef NO_SHELL_LOG
#undef DISABLE_SHELL_LOG
#include "uart_tx_test_platform.h"
#include "mock_bsp.h"
#include "mock_console_logger.h"
#include "xprintf.h"
#include "xscanf.h"
#include "../../Application/shell/shell.c"
/* SHELL_LOG ciktisi icin kopru kaynagi test birimine dahil edilir. */
#include "../../Application/rf/rf_uart_bridge.c"

USART_TypeDef test_uart_instances[6];
static char   output[1024];
static size_t output_used;

uint32_t LL_USART_IsActiveFlag_TXE_TXFNF(const USART_TypeDef *uart)
{
    (void)uart;
    return 1U;
}

void LL_USART_TransmitData8(USART_TypeDef *uart, uint8_t value)
{
    (void)uart;
    (void)value;
}

uint32_t LL_LPUART_IsActiveFlag_TXE_TXFNF(const USART_TypeDef *uart)
{
    (void)uart;
    return 1U;
}

void LL_LPUART_TransmitData8(USART_TypeDef *uart, uint8_t value)
{
    (void)uart;
    (void)value;
}

static void capture(int chr)
{
    TEST_ASSERT_TRUE((output_used + 1U) < sizeof(output));
    output[output_used++] = (char)chr;
    output[output_used]   = '\0';
}

void setUp(void)
{
    memset(cmd_list, 0, sizeof(cmd_list));
    cmd_list_counter = 0U;
    session_level    = SHELL_LVL_USER;
    output_used      = 0U;
    output[0]        = '\0';
    shell_init("test", "testpass", capture);
    rf_uart_bridge_init();
}

void tearDown(void)
{
}

/**
 * @brief Web terminali yonetici oturumunda da kopruyu acamaz.
 *
 * Bastaki bosluk shell tarafindan atlanir; engel komut ayristirildiktan
 * sonra calistigi icin bu girdi de reddedilir.
 */
void test_remote_session_cannot_enable_bridge(void)
{
    shell_execute_remote("rf-bridge on", SHELL_LVL_SUPER_USER);
    shell_execute_remote(" \trf-bridge  on", SHELL_LVL_FACTORY);

    TEST_ASSERT_FALSE(rf_uart_bridge_is_enabled());
    TEST_ASSERT_NOT_NULL(strstr(output, "yalniz seri konsoldan"));
}

/**
 * @brief Durum sorgusu web terminalinde acik kalir.
 */
void test_remote_session_can_query_bridge_state(void)
{
    shell_execute_remote("rf-bridge", SHELL_LVL_USER);

    TEST_ASSERT_NOT_NULL(strstr(output, "durum: OFF"));
}

/**
 * @brief Seri konsolda yonetici oturumu kopruyu acar.
 *
 * Kopru kapatilamadigi icin bu test dosyada en son calisir.
 */
void test_zz_console_admin_session_enables_bridge(void)
{
    session_level = SHELL_LVL_SUPER_USER;
    console_logger_set_enabled_Expect(false, false);

    shell_on_command_received("rf-bridge on");

    TEST_ASSERT_TRUE(rf_uart_bridge_is_enabled());
}

/*** end of file ***/
