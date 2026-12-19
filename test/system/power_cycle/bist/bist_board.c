/*
 * bist_board.c
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Kart baslatma: Core/Src/main.c icindeki SystemClock_Config, MX_SPI2_Init ve
 * MX_LPUART1_UART_Init ayarlarinin aynisi. Diger cevrebirimler reset
 * durumunda (analog giris) kalir: GSM, RF, roleler ve sarj devresi kapali.
 */

#include "bist_board.h"

#include "stm32u3xx_hal.h"
#include "stm32u3xx_ll_bus.h"
#include "stm32u3xx_ll_gpio.h"
#include "stm32u3xx_ll_lpuart.h"
#include "stm32u3xx_ll_spi.h"
#include "stm32u3xx_ll_usart.h"

#include <stddef.h>

#define FLASH_CS_PORT       GPIOD
#define FLASH_CS_PIN        LL_GPIO_PIN_5
#define EWDT_FEED_PORT      GPIOE
#define EWDT_FEED_PIN       LL_GPIO_PIN_6
#define CONSOLE_BAUD        230400U
#define RS485_BAUD          115200U
#define DIGITS_MAX          10U

/* Core/Src/stm32u3xx_hal_msp.c ile ayni: PWR saati olmadan EPOD ve
 * gerilim ayari basarisiz olur. */
void HAL_MspInit(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
}

void SysTick_Handler(void)
{
    HAL_IncTick();
}

static void halt(void)
{
    for (;;) {
        /* Saat kurulamadiysa calisacak guvenli bir yol yok. */
    }
}

/* Core/Src/main.c SystemClock_Config ile ayni: MSIS 96 MHz, Flash latency 2. */
static void init_clock(void)
{
    RCC_OscInitTypeDef osc   = {0};
    RCC_ClkInitTypeDef clock = {0};

    if (HAL_RCCEx_EpodBoosterClkConfig(RCC_EPODBOOSTER_SOURCE_MSIS, RCC_EPODBOOSTER_DIV1) != HAL_OK) {
        halt();
    }

    if (HAL_PWREx_EnableEpodBooster() != HAL_OK) {
        halt();
    }

    if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK) {
        halt();
    }

    __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_2);

    osc.OscillatorType = RCC_OSCILLATORTYPE_MSIS;
    osc.MSISState      = RCC_MSI_ON;
    osc.MSISSource     = RCC_MSI_RC0;
    osc.MSISDiv        = RCC_MSI_DIV1;

    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        halt();
    }

    clock.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 |
                           RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_PCLK3;
    clock.SYSCLKSource   = RCC_SYSCLKSOURCE_MSIS;
    clock.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clock.APB1CLKDivider = RCC_HCLK_DIV1;
    clock.APB2CLKDivider = RCC_HCLK_DIV1;
    clock.APB3CLKDivider = RCC_HCLK_DIV1;

    if (HAL_RCC_ClockConfig(&clock, FLASH_LATENCY_2) != HAL_OK) {
        halt();
    }
}

/* EWDT besleme pini Debug derlemesindeki gibi giris yapilir; bu kartta
 * besleme hatti bosta kalinca harici watchdog devre disi kalir. */
static void init_gpio(void)
{
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOD);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOE);

    LL_GPIO_SetPinMode(EWDT_FEED_PORT, EWDT_FEED_PIN, LL_GPIO_MODE_INPUT);

    LL_GPIO_SetOutputPin(FLASH_CS_PORT, FLASH_CS_PIN);
    LL_GPIO_SetPinOutputType(FLASH_CS_PORT, FLASH_CS_PIN, LL_GPIO_OUTPUT_PUSHPULL);
    LL_GPIO_SetPinSpeed(FLASH_CS_PORT, FLASH_CS_PIN, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetPinPull(FLASH_CS_PORT, FLASH_CS_PIN, LL_GPIO_PULL_NO);
    LL_GPIO_SetPinMode(FLASH_CS_PORT, FLASH_CS_PIN, LL_GPIO_MODE_OUTPUT);
}

/* SPI2 mod 0, PCLK1 (96 MHz) / 2 = 48 MHz. Uretim simdilik /32 = 3 MHz
 * kullanir; 48 MHz once BIST'te veri butunlugu ile sinanir. AT25SF321B
 * 03h okuma icin en fazla 55 MHz kabul eder (veri sayfasi Rev. I). */
static void init_spi(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};
    LL_GPIO_InitTypeDef      pins   = {0};
    LL_SPI_InitTypeDef       spi    = {0};

    periph.PeriphClockSelection = RCC_PERIPHCLK_SPI2;
    periph.Spi2ClockSelection   = RCC_SPI2CLKSOURCE_PCLK1;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        halt();
    }

    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_SPI2);

    pins.Pin        = LL_GPIO_PIN_1 | LL_GPIO_PIN_3 | LL_GPIO_PIN_4;
    pins.Mode       = LL_GPIO_MODE_ALTERNATE;
    pins.Speed      = LL_GPIO_SPEED_FREQ_VERY_HIGH;
    pins.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
    pins.Pull       = LL_GPIO_PULL_NO;
    pins.Alternate  = LL_GPIO_AF_5;
    (void)LL_GPIO_Init(GPIOD, &pins);

    spi.TransferDirection = LL_SPI_FULL_DUPLEX;
    spi.Mode              = LL_SPI_MODE_MASTER;
    spi.DataWidth         = LL_SPI_DATAWIDTH_8BIT;
    spi.ClockPolarity     = LL_SPI_POLARITY_LOW;
    spi.ClockPhase        = LL_SPI_PHASE_1EDGE;
    spi.NSS               = LL_SPI_NSS_SOFT;
    spi.BaudRate          = LL_SPI_BAUDRATEPRESCALER_DIV2;
    spi.BitOrder          = LL_SPI_MSB_FIRST;
    spi.CRCCalculation    = LL_SPI_CRCCALCULATION_DISABLE;
    spi.CRCPoly           = 0x7U;
    (void)LL_SPI_Init(SPI2, &spi);
    LL_SPI_SetStandard(SPI2, LL_SPI_PROTOCOL_MOTOROLA);
    LL_SPI_EnableNSSPulseMgt(SPI2);
    LL_SPI_Enable(SPI2);
    LL_SPI_StartMasterTransfer(SPI2);
}

/* Core/Src/main.c MX_LPUART1_UART_Init ile ayni; kesme kullanilmaz. */
static void init_console(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};
    LL_GPIO_InitTypeDef      pins   = {0};
    LL_LPUART_InitTypeDef    uart   = {0};

    periph.PeriphClockSelection  = RCC_PERIPHCLK_LPUART1;
    periph.Lpuart1ClockSelection = RCC_LPUART1CLKSOURCE_PCLK3;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        halt();
    }

    LL_APB3_GRP1_EnableClock(LL_APB3_GRP1_PERIPH_LPUART1);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOC);

    pins.Pin        = LL_GPIO_PIN_0 | LL_GPIO_PIN_1;
    pins.Mode       = LL_GPIO_MODE_ALTERNATE;
    pins.Speed      = LL_GPIO_SPEED_FREQ_LOW;
    pins.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
    pins.Pull       = LL_GPIO_PULL_NO;
    pins.Alternate  = LL_GPIO_AF_8;
    (void)LL_GPIO_Init(GPIOC, &pins);

    uart.PrescalerValue      = LL_LPUART_PRESCALER_DIV1;
    uart.BaudRate            = CONSOLE_BAUD;
    uart.DataWidth           = LL_LPUART_DATAWIDTH_8B;
    uart.StopBits            = LL_LPUART_STOPBITS_1;
    uart.Parity              = LL_LPUART_PARITY_NONE;
    uart.TransferDirection   = LL_LPUART_DIRECTION_TX_RX;
    uart.HardwareFlowControl = LL_LPUART_HWCONTROL_NONE;
    (void)LL_LPUART_Init(LPUART1, &uart);
    LL_LPUART_DisableFIFO(LPUART1);
    LL_LPUART_Enable(LPUART1);
}

/* Modbus RS-485 hatti ikinci konsoldur (UART4 PC10/PC11, AF8). FTDI karti
 * besledigi icin guc testinde baglanamaz; RS-485 donusturucu beslemez.
 * PE14 alici-verici beslemesi, PA15 surucu etkin (yuksek: gonder). */
static void init_rs485(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};
    LL_GPIO_InitTypeDef      pins   = {0};
    LL_USART_InitTypeDef     uart   = {0};

    periph.PeriphClockSelection = RCC_PERIPHCLK_UART4;
    periph.Uart4ClockSelection  = RCC_UART4CLKSOURCE_PCLK1;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        halt();
    }

    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_UART4);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOA);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOC);
    LL_AHB2_GRP1_EnableClock(LL_AHB2_GRP1_PERIPH_GPIOE);

    LL_GPIO_ResetOutputPin(GPIOA, LL_GPIO_PIN_15);
    LL_GPIO_SetPinMode(GPIOA, LL_GPIO_PIN_15, LL_GPIO_MODE_OUTPUT);
    LL_GPIO_SetOutputPin(GPIOE, LL_GPIO_PIN_14);
    LL_GPIO_SetPinMode(GPIOE, LL_GPIO_PIN_14, LL_GPIO_MODE_OUTPUT);

    pins.Pin        = LL_GPIO_PIN_10 | LL_GPIO_PIN_11;
    pins.Mode       = LL_GPIO_MODE_ALTERNATE;
    pins.Speed      = LL_GPIO_SPEED_FREQ_LOW;
    pins.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
    pins.Pull       = LL_GPIO_PULL_UP;
    pins.Alternate  = LL_GPIO_AF_8;
    (void)LL_GPIO_Init(GPIOC, &pins);

    uart.PrescalerValue      = LL_USART_PRESCALER_DIV1;
    uart.BaudRate            = RS485_BAUD;
    uart.DataWidth           = LL_USART_DATAWIDTH_8B;
    uart.StopBits            = LL_USART_STOPBITS_1;
    uart.Parity              = LL_USART_PARITY_NONE;
    uart.TransferDirection   = LL_USART_DIRECTION_TX_RX;
    uart.HardwareFlowControl = LL_USART_HWCONTROL_NONE;
    uart.OverSampling        = LL_USART_OVERSAMPLING_16;
    (void)LL_USART_Init(UART4, &uart);
    LL_USART_DisableFIFO(UART4);
    LL_USART_ConfigAsyncMode(UART4);
    LL_USART_Enable(UART4);
}

/* TAMP yedek register'lari RTC pili ile beslemesiz kalir. */
static void init_backup(void)
{
    HAL_PWR_EnableBkUpAccess();
    __HAL_RCC_RTCAPB_CLK_ENABLE();
}

uint32_t backup_read(uint32_t index)
{
    const volatile uint32_t *regs = &TAMP->BKP0R;

    return (index < BACKUP_REG_COUNT) ? regs[index] : 0U;
}

void backup_write(uint32_t index, uint32_t value)
{
    volatile uint32_t *regs = &TAMP->BKP0R;

    if (index < BACKUP_REG_COUNT) {
        regs[index] = value;
    }
}

static void init_cycle_counter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT       = 0U;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint32_t reset_flags;

uint32_t board_reset_flags(void)
{
    return reset_flags;
}

void board_init(void)
{
    /* Sifirlama nedeni HAL'den once okunur ve temizlenir; sonraki acilis
     * yalniz kendi nedenini gorur. */
    reset_flags = RCC->CSR >> RCC_CSR_OBLRSTF_Pos;
    RCC->CSR   |= RCC_CSR_RMVF;

    (void)HAL_Init();
    init_clock();
    init_gpio();
    init_spi();
    init_console();
    init_rs485();
    init_backup();
    init_cycle_counter();
}

uint32_t board_cycles(void)
{
    return DWT->CYCCNT;
}

uint32_t board_ms(void)
{
    return HAL_GetTick();
}

void board_delay_ms(uint32_t delay_ms)
{
    const uint32_t start = HAL_GetTick();

    while ((HAL_GetTick() - start) < delay_ms) {
        /* Kisa acilis beklemesi. */
    }
}

/* Metin hem LPUART1'e hem RS-485'e yazilir. RS-485 surucusu yalniz
 * gonderim boyunca etkindir; boylece komutlar da alinabilir. */
void console_write(const char *text)
{
    LL_GPIO_SetOutputPin(GPIOA, LL_GPIO_PIN_15);

    for (const char *ch = text; *ch != '\0'; ch++)
    {
        while (LL_LPUART_IsActiveFlag_TXE_TXFNF(LPUART1) == 0U) {
            /* Verici bosalana kadar bekle. */
        }

        LL_LPUART_TransmitData8(LPUART1, (uint8_t)*ch);

        while (LL_USART_IsActiveFlag_TXE_TXFNF(UART4) == 0U) {
            /* Verici bosalana kadar bekle. */
        }

        LL_USART_TransmitData8(UART4, (uint8_t)*ch);
    }

    while (LL_USART_IsActiveFlag_TC(UART4) == 0U) {
        /* Son bayt hattan cikana kadar suruculuk korunur. */
    }

    LL_GPIO_ResetOutputPin(GPIOA, LL_GPIO_PIN_15);
}

void console_write_u32(uint32_t value)
{
    char   digits[DIGITS_MAX + 1U];
    size_t index = DIGITS_MAX;

    digits[index] = '\0';

    do
    {
        index--;
        /* Guvenli: value % 10 her zaman 0..9 araligindadir. */
        digits[index] = (char)('0' + (char)(value % 10U));
        value /= 10U;
    } while (value != 0U);

    console_write(&digits[index]);
}

bool console_read_char(char *ch)
{
    if (LL_USART_IsActiveFlag_ORE(UART4) != 0U) {
        LL_USART_ClearFlag_ORE(UART4);
    }

    if (LL_USART_IsActiveFlag_RXNE_RXFNE(UART4) != 0U)
    {
        *ch = (char)LL_USART_ReceiveData8(UART4);
        return true;
    }

    if (LL_LPUART_IsActiveFlag_ORE(LPUART1) != 0U) {
        LL_LPUART_ClearFlag_ORE(LPUART1);
    }

    if (LL_LPUART_IsActiveFlag_RXNE_RXFNE(LPUART1) == 0U) {
        return false;
    }

    *ch = (char)LL_LPUART_ReceiveData8(LPUART1);

    return true;
}

void flash_cs_low(void)
{
    LL_GPIO_ResetOutputPin(FLASH_CS_PORT, FLASH_CS_PIN);
}

void flash_cs_high(void)
{
    LL_GPIO_SetOutputPin(FLASH_CS_PORT, FLASH_CS_PIN);
}

uint8_t flash_spi_transfer(uint8_t data)
{
    while (LL_SPI_IsActiveFlag_TXP(SPI2) == 0U) {
        /* TX FIFO yer acana kadar bekle. */
    }

    LL_SPI_TransmitData8(SPI2, data);

    while (LL_SPI_IsActiveFlag_RXP(SPI2) == 0U) {
        /* Gelen bayti bekle. */
    }

    return LL_SPI_ReceiveData8(SPI2);
}

/*** end of file ***/
