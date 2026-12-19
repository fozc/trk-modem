/*
 * bist_board.h
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Guc kesintisi BIST firmware'i icin kart erisimi: saat, konsol, SPI ve sure olcumu.
 */

#ifndef BIST_BOARD_H
#define BIST_BOARD_H

#include <stdbool.h>
#include <stdint.h>

/** @brief CPU saat frekansi; production ile ayni (MSIS 96 MHz). */
#define BOARD_CPU_HZ    96000000UL

/** @brief Saati, konsolu, SPI2'yi ve DWT sayacini baslatir. */
void board_init(void);

/**
 * @brief Bu acilisin sifirlama bayraklari: RCC_CSR bit 25-31, 0. bitten.
 *        Bit 2 (BORRSTF) besleme BOR esiginin altina dustugunde set olur.
 */
uint32_t board_reset_flags(void);

/** @brief Kullanilabilen TAMP yedek register sayisi. */
#define BACKUP_REG_COUNT    32U

/** @brief RTC pilli yedek register'i okur; gecersiz indekste 0 dondurur. */
uint32_t backup_read(uint32_t index);

/** @brief RTC pilli yedek register'a yazar; gecersiz indeks yok sayilir. */
void backup_write(uint32_t index, uint32_t value);

/** @brief DWT cevrim sayaci (96 MHz). */
uint32_t board_cycles(void);

/** @brief Acilistan beri gecen milisaniye. */
uint32_t board_ms(void);

/** @brief Belirtilen sure kadar bekler. */
void board_delay_ms(uint32_t delay_ms);

/** @brief Konsola metin yazar (LPUART1, 230400 baud). */
void console_write(const char *text);

/** @brief Konsola onluk sayi yazar. */
void console_write_u32(uint32_t value);

/** @brief Bekleyen bir karakter varsa okur. */
bool console_read_char(char *ch);

/** @brief Flash CS hattini surer. */
void flash_cs_low(void);
void flash_cs_high(void);

/** @brief SPI2 uzerinden bir bayt gonderir ve gelen bayti dondurur. */
uint8_t flash_spi_transfer(uint8_t data);

#endif /* BIST_BOARD_H */

/*** end of file ***/
