/*
 * bsp.c
 *
 *  Created on: Sep 16, 2025
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#include "bsp.h"
#include "main.h"
#include "console_port.h"
#include "contiki.h"
#include "gpio.h"
#include "uart.h"
#include "led_driver.h"
#include "gsm_signal_led.h"
#include "time_service.h"

#include <stdbool.h>
#include <stddef.h>


static const char *banner =  "\r\n+=================TROIKA======================+\r\n";


#define SYSTICK_US_DELAY
#define AHB_FREQ 96000000UL

#define SYSTICK_TICKS_PER_US (AHB_FREQ / 1000000UL)
#define SYSTICK_MAX_DELAY_US \
    ((SysTick_LOAD_RELOAD_Msk + 1UL) / SYSTICK_TICKS_PER_US)

_Static_assert(0UL == (AHB_FREQ % 1000000UL),
               "Microsecond delay requires an integer ticks/us ratio");
_Static_assert((2UL <= SYSTICK_TICKS_PER_US) &&
               (SYSTICK_TICKS_PER_US <= SysTick_LOAD_RELOAD_Msk + 1UL),
               "One microsecond must use a valid nonzero reload");
_Static_assert(0UL < SYSTICK_MAX_DELAY_US,
               "SysTick must support at least one microsecond");

static volatile uint32_t life_timer = 0;
static volatile uint32_t life_timer_wraps = 0; /* life_timer'in 2^32 ms sarma sayisi */
static uint32_t base_epoch_time = 0;

void bsp_tick_handler(void)
{
	life_timer++;
	if (0U == life_timer) /* 0xFFFFFFFF -> 0 sarmasi aninda sayilir */
	{
		life_timer_wraps++;
	}
	time_service_tick(); /* life_timer ile kilit adim: ikisi de bu kesmede
	                      * +1 artar; millis() ile yazilan select_time
	                      * karsilastirmalari buna dayanir */
	if(etimer_pending()) {
		etimer_request_poll();
	}

	clock_tick();

	void bsp_rtc_process(void);
	bsp_rtc_process();
}

static bsp_rtc_t rtc = {0, 0, 0, 0, 1, 1, 26};

void bsp_rtc_process(void)
{
	static const uint8_t days_lookup[2][13] ={
			{ 0U, 31U, 28U, 31U, 30U, 31U, 30U,
			  31U, 31U, 30U, 31U, 30U, 31U },
			{ 0U, 31U, 29U, 31U, 30U, 31U, 30U,
			  31U, 31U, 30U, 31U, 30U, 31U }
	};

	if (++rtc.millisec >= 1000)
	{
		rtc.millisec = 0;
		if (++rtc.second >= 60)
		{
			rtc.second = 0;
			rtc.minute++;
			if (rtc.minute == 60)
			{
				rtc.minute = 0;
				rtc.hour++;
				if (rtc.hour == 24)
				{
					rtc.hour = 0;
					rtc.day++;

					// days_lookup[leap_year ? 1 : 0][month]
					if (rtc.day > days_lookup[ ((rtc.year % 4 == 0 && rtc.year % 100 != 0) || (rtc.year % 400 == 0)) ? 1 : 0][rtc.month])
					{
						rtc.day = 1;
						rtc.month++;

						if (rtc.month == 13)
						{
							rtc.month = 1;
							rtc.year++;
						}
					}
				}
			}
		}
	}
}

static uint32_t rtc_irq_disable(void)
{
    const uint32_t was_enabled = NVIC_GetEnableIRQ(TIM17_IRQn);
    NVIC_DisableIRQ(TIM17_IRQn);
    return was_enabled;
}

static void rtc_irq_restore(uint32_t was_enabled)
{
    if (0U != was_enabled)
    {
        NVIC_EnableIRQ(TIM17_IRQn);
    }
}

void bsp_set_datetime(const bsp_rtc_t *datetime)
{
    if (NULL == datetime)
    {
        return;
    }
    const uint32_t was_enabled = rtc_irq_disable();
    rtc = *datetime;
    rtc_irq_restore(was_enabled);
}

void bsp_set_rtc_milisec(uint16_t milliseconds)
{
	const uint32_t was_enabled = rtc_irq_disable();
	rtc.millisec = milliseconds;
	rtc_irq_restore(was_enabled);
}

void bsp_set_rtc(uint8_t second, uint8_t minute, uint8_t hour, uint8_t day, uint8_t month, uint8_t year)
{
    const uint32_t was_enabled = rtc_irq_disable();
    rtc.second = second;
    rtc.minute = minute;
    rtc.hour = hour;
    rtc.day = day;
    rtc.month = month;
    rtc.year = year;
    rtc_irq_restore(was_enabled);
}

uint32_t bsp_power_panic_irq_disable(void)
{
    const uint32_t was_enabled = NVIC_GetEnableIRQ(EXTI15_IRQn);
    NVIC_DisableIRQ(EXTI15_IRQn);
    return was_enabled;
}

void bsp_power_panic_irq_restore(uint32_t was_enabled)
{
    if (0U != was_enabled)
    {
        NVIC_EnableIRQ(EXTI15_IRQn);
    }
}

/* rtc yapısı TIM17 ISR'i (bsp_rtc_process) içinde güncellenir; ana bağlamdan
 * çok-alanlı kopyalamada torn-read oluşabilir (örn. saniye 0'a dönmüş ama dakika
 * henüz artmamış). Kopyayı kısa bir kritik bölge altında atomik alıyoruz.
 * Contiki critical_enter bu derlemede no-op olduğundan doğrudan CMSIS kullanıyoruz. */
static bsp_rtc_t rtc_snapshot(void)
{
	bsp_rtc_t snap;
	uint32_t primask = __get_PRIMASK();
	__disable_irq();
	snap = rtc;
	__set_PRIMASK(primask);
	return snap;
}

bsp_rtc_t bsp_get_datetime(void)
{
	return rtc_snapshot();
}

const char * bsp_get_rtc_str(void)
{
	static char buff[24] = {0};
	bsp_rtc_t snap = rtc_snapshot();

	xsprintf(buff, "%02d/%02d/%02d %02d:%02d:%02d:%03d", snap.year, snap.month,
			snap.day, snap.hour, snap.minute, snap.second, snap.millisec);

	return buff;
}
void bsp_print_datetime(void)
{
	bsp_rtc_t snap = rtc_snapshot();
	xprintf("%02d/%02d/%02d %02d:%02d:%02d:%03d ", snap.year, snap.month,
			snap.day, snap.hour, snap.minute, snap.second, snap.millisec);
}

uint32_t bsp_get_run_time(void)
{
	return life_timer;
}

/* life_timer + sarma sayisini tutarli ikili olarak oku; ikisi de TIM17
 * ISR'inde guncellenir. Kilitsiz okuma sarma aninda (wraps eski, ticks
 * yeni) 49,7 gunluk hata uretir - o yuzden PRIMASK (rtc_snapshot deseni).
 * 2^32 ms = 4294967,296 s oldugundan toplam 64-bit hesaplanir; base'e
 * katlama yapsak her sarmada 0,296 s birikirdi. */
static uint64_t life_timer_total_ms(void)
{
	uint32_t wraps;
	uint32_t ticks;
	uint32_t primask = __get_PRIMASK();

	__disable_irq();
	wraps = life_timer_wraps;
	ticks = life_timer;
	__set_PRIMASK(primask);

	return (((uint64_t)wraps << 32) + (uint64_t)ticks);
}

uint32_t bsp_get_epoch_time(void)
{
	return (uint32_t)(life_timer_total_ms() / 1000U) + base_epoch_time;
}

pdate_t bsp_get_pdate(void)
{
	bsp_rtc_t snap = rtc_snapshot();
	return (pdate_t){
		.year = snap.year & 0x3FU,
		.month = snap.month & 0x0FU,
		.day = snap.day & 0x1FU,
		.hour = snap.hour & 0x1FU,
		.min = snap.minute & 0x3FU,
		.sec = snap.second & 0x3FU
	};
}

void bsp_set_epoch_time(uint32_t epoch_time)
{
	base_epoch_time = epoch_time - (uint32_t)(life_timer_total_ms() / 1000U);
}

uint32_t bsp_get_tick(void)
{
	return life_timer;
}

void bsp_delay_us(uint32_t us)
{
    if (0U == us)
    {
        return;
    }

#if defined(SYSTICK_US_DELAY)
    while (0U < us)
    {
        const uint32_t chunk_us = (us > SYSTICK_MAX_DELAY_US)
            ? (uint32_t)SYSTICK_MAX_DELAY_US : us;
        const uint32_t previous_ctrl = SysTick->CTRL;
        (void)previous_ctrl; /* Read to clear the previous COUNTFLAG. */

        SysTick->VAL = 0UL;
        SysTick->LOAD = SYSTICK_TICKS_PER_US * chunk_us - 1UL;
        SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk |
                        SysTick_CTRL_ENABLE_Msk;
        while (0U == (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk))
        {
            /* Wait for this bounded chunk to complete. */
        }

        SysTick->CTRL = 0UL;
        SysTick->VAL = 0UL;
        us -= chunk_us;
    }
#else
    bsp_delay(us);
#endif
}

uint32_t bsp_time_passes(uint32_t since)
{
	uint32_t now = life_timer;

	if(now >= since){
		return now - since;
	}

	return now + (1 + UINT32_MAX - since);
}

void bsp_delay_ms(uint32_t ms)
{
	uint32_t now = life_timer;
    while (bsp_time_passes(now) < ms){
    	//bsp_kick_wdt();
    }
}

void __attribute__ ((optimize("-O0"))) bsp_delay(uint32_t val)
{
	while(val--)
	{
		for(volatile uint8_t i = 0; i < 10; i++)
		{
			__NOP();
			__NOP();
			__NOP();
		}
	}
}

void bsp_putchr(int chr)
{
#if CONSOLE_OVER_MODBUS_PORT
	/* Test derlemesi: konsol RS-485 hattinda; yon pini her bayt icin
	 * acilip iletim bitince kapatilir. */
	const uint8_t data = (uint8_t)chr;

	uart_send_buffer_rs485(UART_4, MODBUS_OE_BSP_GPIO, MODBUS_OE_BSP_PIN,
	                       true, &data, 1U);
#else
	//uart_send_byte(UART_1, chr);
	while (!LL_LPUART_IsActiveFlag_TXE_TXFNF(LPUART1));
	LL_LPUART_TransmitData8(LPUART1, (uint8_t)chr);
#endif
}


void bsp_kick_wdt(void)
{
#ifndef DEBUG
	gpio_toggle_pin(EXT_WDT_KICK_GPIO, EXT_WDT_KICK_PIN);
#endif
}

void bsp_init()
{
	bsp_kick_wdt();
	xdev_out(bsp_io_putchr);
}

void bsp_system_reset(void)
{
	CSLOG("BSP System Reset!\r\n");
	NVIC_SystemReset();
	while(1);
}

const char * bsp_get_banner(void)
{
	return banner;
}

/* -----------------------------------------------------------------------
 *  GSM signal LED — BSP override of weak hook
 *
 *  Translates (tech, level) from gsm_signal_led module into
 *  led_driver GSM mode commands for RGB2.
 * --------------------------------------------------------------------- */

void gsm_signal_led_apply(gsm_signal_tech_t  tech,
                           gsm_signal_level_t level)
{
    bool is_weak = (level == GSM_SIGNAL_LEVEL_WEAK);

    switch (tech)
    {
        case GSM_SIGNAL_TECH_2G:
            led_driver_set_gsm_mode(is_weak ? LED_GSM_2G_WEAK
                                            : LED_GSM_2G);
            break;

        case GSM_SIGNAL_TECH_3G:
            led_driver_set_gsm_mode(is_weak ? LED_GSM_3G_WEAK
                                            : LED_GSM_3G);
            break;

        case GSM_SIGNAL_TECH_4G:
            led_driver_set_gsm_mode(is_weak ? LED_GSM_4G_WEAK
                                            : LED_GSM_4G);
            break;

        case GSM_SIGNAL_TECH_NONE:
        default:
            led_driver_set_gsm_mode(LED_GSM_OFF);
            break;
    }
}

/*** end of file ***/
