/*
 * bist_flash.c
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * AT25SF321B surucusu. Komut sirasi production w25qxx.c ile aynidir:
 * WREN, komut, sonra durum yazmaci BUSY biti sifirlanana kadar okunur.
 * Her bekleme DWT ile olculur; boylece production zaman asimi icin gercek
 * sure ve okuma sayisi elde edilir.
 */

#include "bist_flash.h"

#include "bist_board.h"

#include <string.h>

#define CMD_READ_DATA       0x03U
#define CMD_PAGE_PROGRAM    0x02U
#define CMD_WRITE_ENABLE    0x06U
#define CMD_READ_STATUS_1   0x05U
#define CMD_SECTOR_ERASE    0x20U
#define CMD_BLOCK32_ERASE   0x52U
#define CMD_BLOCK64_ERASE   0xD8U
#define CMD_JEDEC_ID        0x9FU
#define CMD_READ_STATUS_3   0x15U
#define CMD_WRITE_STATUS_3  0x11U
#define CMD_VOLATILE_WREN   0x50U
#define STATUS_BUSY         0x01U
#define WRITE_ALIGN         1U

/* Test firmware'inin kendi ust sinirlari: veri sayfasi en kotu degerlerinin
 * (Rev. I s.55: tPP 3.4 ms, 4K 250 ms, 32K 450 ms, 64K 700 ms) uzerinde. */
static const uint32_t timeout_ms[FLASH_OP_COUNT] = { 20U, 1000U, 2000U, 2000U };
static const uint8_t  erase_cmd[FLASH_OP_COUNT]  = { 0U, CMD_SECTOR_ERASE, CMD_BLOCK32_ERASE, CMD_BLOCK64_ERASE };

static flash_op_stats_t stats[FLASH_OP_COUNT];

static void send_address(uint8_t command, uint32_t addr)
{
    (void)flash_spi_transfer(command);
    /* Guvenli: maskelenen degerler 0..255 araligindadir. */
    (void)flash_spi_transfer((uint8_t)((addr >> 16U) & 0xFFU));
    (void)flash_spi_transfer((uint8_t)((addr >> 8U) & 0xFFU));
    (void)flash_spi_transfer((uint8_t)(addr & 0xFFU));
}

static void write_enable(void)
{
    flash_cs_low();
    (void)flash_spi_transfer(CMD_WRITE_ENABLE);
    flash_cs_high();
}

static uint8_t read_status(void)
{
    flash_cs_low();
    (void)flash_spi_transfer(CMD_READ_STATUS_1);
    const uint8_t status = flash_spi_transfer(0xFFU);
    flash_cs_high();

    return status;
}

/* Islem baslatildiktan sonra cagrilir; BUSY sifirlanana kadar bekler. */
static bool wait_ready(flash_op_t op, uint32_t start_cycles)
{
    const uint32_t limit_cycles = timeout_ms[op] * (BOARD_CPU_HZ / 1000UL);
    uint32_t       polls        = 0U;
    bool           is_ready     = false;
    uint32_t       elapsed      = 0U;

    while (!is_ready && (elapsed < limit_cycles))
    {
        is_ready = ((read_status() & STATUS_BUSY) == 0U);
        polls++;
        elapsed = board_cycles() - start_cycles;
    }

    flash_op_stats_t *entry = &stats[op];

    entry->count++;
    entry->cycles_sum += elapsed;
    entry->polls_sum  += polls;

    if ((entry->count == 1U) || (elapsed < entry->cycles_min)) {
        entry->cycles_min = elapsed;
    }

    if (elapsed > entry->cycles_max) {
        entry->cycles_max = elapsed;
    }

    if (polls > entry->polls_max) {
        entry->polls_max = polls;
    }

    if (!is_ready) {
        entry->timeout_count++;
    }

    return is_ready;
}

void flash_read_id(uint8_t id[3])
{
    flash_cs_low();
    (void)flash_spi_transfer(CMD_JEDEC_ID);

    for (size_t i = 0U; i < 3U; i++) {
        id[i] = flash_spi_transfer(0xFFU);
    }

    flash_cs_high();
}

uint8_t flash_read_status3(void)
{
    flash_cs_low();
    (void)flash_spi_transfer(CMD_READ_STATUS_3);
    const uint8_t status = flash_spi_transfer(0xFFU);
    flash_cs_high();

    return status;
}

/* Veri sayfasi 11.3: 50h yalniz sonraki durum yazmasini gecici kopyaya
 * yonlendirir; kalici bitlere ve Flash omrune dokunmaz. Gecici kopya
 * yalniz Flash'in guc acilisinda kalici degerlere doner. */
void flash_write_volatile_status3(uint8_t value)
{
    flash_cs_low();
    (void)flash_spi_transfer(CMD_VOLATILE_WREN);
    flash_cs_high();

    flash_cs_low();
    (void)flash_spi_transfer(CMD_WRITE_STATUS_3);
    (void)flash_spi_transfer(value);
    flash_cs_high();

    while ((read_status() & STATUS_BUSY) != 0U) {
        /* Gecici yazma kisa surer; yine de BUSY beklenir. */
    }
}

bool flash_read(uint32_t addr, void *buffer, size_t len)
{
    uint8_t *bytes = (uint8_t *)buffer;

    flash_cs_low();
    send_address(CMD_READ_DATA, addr);

    for (size_t i = 0U; i < len; i++) {
        bytes[i] = flash_spi_transfer(0xFFU);
    }

    flash_cs_high();

    return true;
}

static bool program_page(uint32_t addr, const uint8_t *bytes, size_t len)
{
    write_enable();
    flash_cs_low();
    send_address(CMD_PAGE_PROGRAM, addr);

    for (size_t i = 0U; i < len; i++) {
        (void)flash_spi_transfer(bytes[i]);
    }

    const uint32_t start = board_cycles();
    flash_cs_high();

    return wait_ready(FLASH_OP_PROGRAM, start);
}

bool flash_program(uint32_t addr, const void *buffer, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)buffer;

    while (len > 0U)
    {
        const size_t room  = SPI_FLASH_PAGE_SIZE - (size_t)(addr % SPI_FLASH_PAGE_SIZE);
        const size_t chunk = (len < room) ? len : room;

        if (!program_page(addr, bytes, chunk)) {
            return false;
        }

        /* Guvenli: chunk en fazla SPI_FLASH_PAGE_SIZE (256) olabilir. */
        addr  += (uint32_t)chunk;
        bytes += chunk;
        len   -= chunk;
    }

    return true;
}

bool flash_erase(flash_op_t op, uint32_t addr)
{
    if ((op == FLASH_OP_PROGRAM) || (op >= FLASH_OP_COUNT)) {
        return false;
    }

    write_enable();
    flash_cs_low();
    send_address(erase_cmd[op], addr);

    const uint32_t start = board_cycles();
    flash_cs_high();

    return wait_ready(op, start);
}

const flash_op_stats_t *flash_get_stats(flash_op_t op)
{
    return &stats[op];
}

void flash_reset_stats_for(flash_op_t op)
{
    if (op < FLASH_OP_COUNT) {
        (void)memset(&stats[op], 0, sizeof(stats[op]));
    }
}

void flash_reset_stats(void)
{
    (void)memset(stats, 0, sizeof(stats));
}

static bool nvram_erase(uint32_t addr)
{
    return flash_erase(FLASH_OP_ERASE_4K, addr);
}

static int log_read(uint32_t addr, void *buffer, size_t len)
{
    return flash_read(addr, buffer, len) ? 0 : -1;
}

static int log_program(uint32_t addr, const void *buffer, size_t len)
{
    return flash_program(addr, buffer, len) ? 0 : -1;
}

static int log_erase(uint32_t addr)
{
    return flash_erase(FLASH_OP_ERASE_4K, addr) ? 0 : -1;
}

static const nvram_port_t nvram_port =
{
    .read         = flash_read,
    .program      = flash_program,
    .erase        = nvram_erase,
    .erase_size   = SPI_FLASH_SECTOR_SIZE,
    .program_size = SPI_FLASH_PAGE_SIZE,
    .write_align  = WRITE_ALIGN,
};

const nvram_port_t *flash_get_nvram_port(void)
{
    return &nvram_port;
}

log_flash_ops_t flash_get_log_ops(void)
{
    const log_flash_ops_t ops =
    {
        .read         = log_read,
        .program      = log_program,
        .erase_sector = log_erase,
    };

    return ops;
}

/*** end of file ***/
