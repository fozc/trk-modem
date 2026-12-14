/*
 * test_relay_scheduler_scenario.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Gercek Contiki scheduler, gercek modbus_process ve gercek relay.c ile
 * ayni kanala ters yonde iki komutun ayni process_run() turunda gelmesi.
 * Surecler uretimdeki sirayla (modbus, IEC104, role) baslatilir; IEC104
 * tick'i bir test sureciyle temsil edilir.
 */
#undef NO_SHELL_LOG
#include "unity.h"
#include "mock_runtime_stats.h"
#include "mock_bsp.h"
#include "power_board_scp.h"
#include "mock_power_board_control.h"
#include "mock_elog.h"
#include "mock_shell.h"
#include "mock_relay_pwm.h"
#include "mock_settings.h"
#include "mock_utils.h"

TEST_SOURCE_FILE("power_board_scp.c")
TEST_SOURCE_FILE("contiki_replay_scheduler.c")
TEST_SOURCE_FILE("cp56time2a.c")
TEST_SOURCE_FILE("relay.c")
#include "mock_modbus_config.h"
#include "mock_modbus_system_stats.h"
#include "mock_modbus_bms_stats.h"
#include "mock_modbus_gsm_stats.h"
#include "mock_breaker.h"
#include "mock_rf.h"
#include "mock_fault_log.h"
#include "mock_reboot.h"
#include "mock_uart.h"
#include "mock_rtc.h"
#include "relay.h"
#include "modbus_rtu_slave.h"
#include "modbus_power_stats.h"

#include "../../Application/modbus_process.c"
#include "../../Application/modbus_line_data.c"

static uint32_t fake_tick;
static uint8_t  saved_states;
static uint16_t duty[RELAY_CH_COUNT];
static bool     iec104_off_result;
static uint32_t iec104_off_calls;

/* rf_config.h imzalari CMock ile uyumlu degildir; modbus scheduler
 * senaryosundaki yerel stub kullanilir. */
const rf_feeder_t *rf_store_get(feeder_id_t line_id);

const rf_feeder_t *rf_store_get(feeder_id_t line_id)
{
    (void)line_id;
    return NULL;
}

static modbus_configs_t modbus_cfg =
{
    .device_addr = 1U,
    .baud_rate   = 115200U,
    .stop_bits   = 1U,
};

/* modbus_process.c yanit yolunun donanim ucu; yanit icerigi bu testte
 * denetlenmez. */
UART_HandleTypeDef huart4;

HAL_StatusTypeDef HAL_UART_Transmit_DMA(UART_HandleTypeDef *huart, const uint8_t *data, uint16_t size)
{
    (void)data;
    (void)size;
    huart->gState = 0x20U; /* READY */
    return HAL_OK;
}

HAL_StatusTypeDef HAL_DMA_DeInit(DMA_HandleTypeDef *hdma)
{
    (void)hdma;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_DMA_Init(DMA_HandleTypeDef *hdma)
{
    (void)hdma;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_AbortTransmit(UART_HandleTypeDef *huart)
{
    (void)huart;
    return HAL_OK;
}

void gpio_set_pin(gpio_port_t port, gpio_pin_t pin, uint8_t val)
{
    (void)port;
    (void)pin;
    (void)val;
}

uint32_t HAL_GetTick(void)
{
    return fake_tick;
}

clock_time_t clock_time(void)
{
    return (clock_time_t)fake_tick;
}

static uint32_t bsp_tick_cb(int call_count)
{
    (void)call_count;
    return fake_tick;
}

static uint8_t get_states_cb(int call_count)
{
    (void)call_count;
    return saved_states;
}

static bool save_states_cb(uint8_t states, int call_count)
{
    (void)call_count;
    saved_states = states;
    return true;
}

static void set_duty_cb(relay_pwm_channel_t channel, uint16_t duty_permille, int call_count)
{
    (void)call_count;
    duty[channel] = duty_permille;
}

/* IEC104 tick'inde onceden SELECT edilmis OFF komutunun EXECUTE'u. */
PROCESS(iec104_tick_process, "iec104 tick");

PROCESS_THREAD(iec104_tick_process, ev, data)
{
    (void)data;

    PROCESS_BEGIN();

    for (;;)
    {
        PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_CONTINUE);
        iec104_off_result = relay_set(RELAY_CH_1, false);
        iec104_off_calls++;
    }

    PROCESS_END();
}

static void pump(void)
{
    for (size_t step = 0U; step < 200U; step++)
    {
        if (process_run() == 0)
        {
            return;
        }
    }
    TEST_FAIL_MESSAGE("Scheduler did not settle");
}

/* Role 1'i ON yapan 8 baytlik FC06 cercevesini gercek ISR girisinden verir. */
static void isr_feed_relay_on(void)
{
    uint8_t  frame[8] = {1U, MODBUS_FC_WRITE_SINGLE_REGISTER, 0x27U, 0x12U, 0x00U, 0x01U, 0x00U, 0x00U};
    uint16_t crc      = 0xFFFFU;

    for (size_t index = 0U; index < 6U; index++)
    {
        crc = (uint16_t)(crc ^ frame[index]);
        for (uint8_t bit = 0U; bit < 8U; bit++) {
            crc = (uint16_t)((crc >> 1U) ^ (((crc & 1U) != 0U) ? 0xA001U : 0U));
        }
    }
    frame[6] = (uint8_t)(crc & 0xFFU);
    frame[7] = (uint8_t)(crc >> 8U);

    for (size_t index = 0U; index < sizeof(frame); index++) {
        modbus_process_isr_rx_byte(frame[index]);
    }
}

void setUp(void)
{
    runtime_stats_add_Ignore();
    modbus_system_stats_invalidate_snapshot_Ignore();
    elog_log_relay_change_Ignore();
    shell_register_command_IgnoreAndReturn(0);
    relay_pwm_init_Ignore();
    fake_tick          = 0U;
    saved_states       = 0U;
    iec104_off_result  = false;
    iec104_off_calls   = 0U;
    duty[RELAY_CH_1]   = 0U;
    duty[RELAY_CH_2]   = 0U;
    bsp_get_tick_StubWithCallback(bsp_tick_cb);
    settings_get_relay_states_StubWithCallback(get_states_cb);
    settings_save_relay_states_StubWithCallback(save_states_cb);
    relay_pwm_set_duty_StubWithCallback(set_duty_cb);
    modbus_config_get_device_addr_IgnoreAndReturn(1U);
    modbus_config_get_IgnoreAndReturn(&modbus_cfg);
    uart_send_buffer_rs485_Ignore();
    uart_set_rx_interrupt_Ignore();
    rf_get_phase_data_IgnoreAndReturn(false);
    rtc_get_unix_epoch_IgnoreAndReturn(0U);
    reboot_system_delayed_Ignore();

    /* Uretim sirasi (app_main.c): process_start listeyi bastan buyuttugu
     * icin do_poll() role surecini Modbus'tan once gecer. */
    process_init();
    process_start(&etimer_process, NULL);
    process_start(&modbus_process, NULL);
    process_start(&iec104_tick_process, NULL);
    relay_init();
    pump();
}

void tearDown(void)
{
}

/* Modbus ON, do_poll icinde role sureci gecildikten sonra kabul edilir. Ayni
 * turun do_event adiminda IEC104 OFF gelir: ON henuz uygulanmadigi icin ters
 * komut reddedilir ve ON PWM'e uygulanir. */
void test_iec104_off_in_same_run_does_not_override_pending_modbus_on(void)
{
    (void)process_post(&iec104_tick_process, PROCESS_EVENT_CONTINUE, NULL);
    isr_feed_relay_on();
    fake_tick += 4U;

    (void)process_run();

    TEST_ASSERT_EQUAL_UINT32(1U, iec104_off_calls);
    TEST_ASSERT_FALSE(iec104_off_result);
    TEST_ASSERT_EQUAL_HEX8(0x01U, saved_states);

    pump();

    TEST_ASSERT_EQUAL_UINT16(RELAY_PEAK_DUTY_PERMILLE, duty[RELAY_CH_1]);
    TEST_ASSERT_TRUE(relay_is_on(RELAY_CH_1));

    /* ON uygulandiktan sonra ters komut normal kabul edilir. */
    (void)process_post(&iec104_tick_process, PROCESS_EVENT_CONTINUE, NULL);
    pump();

    TEST_ASSERT_TRUE(iec104_off_result);
    TEST_ASSERT_EQUAL_UINT16(0U, duty[RELAY_CH_1]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, saved_states);
}

/*** end of file ***/
