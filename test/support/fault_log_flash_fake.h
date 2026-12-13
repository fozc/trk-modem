/*
 * fault_log_flash_fake.h
 *
 *  Created on: Oct 31, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Controls for per-feeder NOR images and copy-specific failure injection.
 */
#ifndef TEST_FAULT_LOG_FLASH_FAKE_H
#define TEST_FAULT_LOG_FLASH_FAKE_H

#include <stdint.h>
#include <stdbool.h>

#include "shell.h"

/* Wipe all slot images to 0xFF and clear all knobs/counters. */
void mock_reset(void);

/* Force the next n write attempts on the given feeder's copy to fail.
 * The plain knobs reject the call WITHOUT touching the flash image
 * (parameter/protection style); the _destructive knobs model the real
 * driver's erase-before-program failure mode and leave the target slot
 * ERASED (0xFF). */
void mock_fail_primary(uint8_t feeder, int n);
void mock_fail_backup(uint8_t feeder, int n);
void mock_fail_primary_destructive(uint8_t feeder, int n);
void mock_fail_backup_destructive(uint8_t feeder, int n);

/* Fail the next n sector ERASE calls on the given feeder's copy without
 * touching the image (models an erase command rejection). These affect
 * the raw repair path (w25qxx_erase_sector). */
void mock_fail_erase(uint8_t feeder, bool backup, int n);

/* Arm a one-shot torn page program on the given feeder's copy: the first
 * `pages` page programs succeed, the NEXT one programs only half of its
 * bytes and then fails (power cut mid-page); the knob disarms itself
 * after firing. Affects the raw repair path (w25qxx_page_write). */
void mock_torn_program(uint8_t feeder, bool backup, int pages);

/* Cumulative write attempts per feeder copy (failed attempts included). */
uint32_t mock_writes_primary(uint8_t feeder);
uint32_t mock_writes_backup(uint8_t feeder);

/* Direct image access (4096 bytes per feeder slot): tests construct
 * flash states the module itself must never produce. A failed write
 * (see the fail knobs) leaves the target slot ERASED, modelling the
 * real driver's erase-before-program failure mode. */
uint8_t *mock_slot_image_rw(bool backup, uint8_t feeder);

/* Gercek spi.c gibi kalici SPI zaman asimi: tetiklenen okuma yarisindan
 * sonra 0xFF dondurur; sonraki butun okumalar 0xFF, yazma ve silmeler hata
 * olur ve Flash degismez. mock_spi_recover() acilistaki w25qxx_reset()
 * karsiligidir. */
void mock_spi_timeout_at_read(uint32_t read_number); /* 1: bir sonraki okuma */
void mock_spi_timeout_on_image_read(void);           /* 256 B'tan uzun ilk okuma */
void mock_spi_recover(void);

/* 256 B'tan uzun bir sonraki okumada SPI hatasi olmadan bir bit cevrilir. */
void mock_flip_image_read(void);

/* Sahte shell: oturum seviyesini ayarlar ve son kaydedilen komutu calistirir. */
void mock_set_session_level(uint8_t level);
int mock_run_registered_command(int argc, char *argv[]);

#endif /* TEST_FAULT_LOG_FLASH_FAKE_H */

/*** end of file ***/
