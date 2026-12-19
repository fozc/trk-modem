/*
 * bist_main.c
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Guc kesintisi BIST firmware'inin giris noktasi. Bootloader olmadan
 * 0x08000000 adresinden calisir.
 */

#include "bist_board.h"
#include "bist_flash.h"
#include "bist_test.h"

#include <stdint.h>

int main(void)
{
    uint8_t id[3] = {0};

    board_init();
    console_write("\r\nBIST basladi ms=");
    console_write_u32(board_ms());
    flash_read_id(id);
    console_write(" id=");
    console_write_u32(((uint32_t)id[0] << 16U) | ((uint32_t)id[1] << 8U) | (uint32_t)id[2]);
    console_write("\r\n");

    bist_verify_boot();
    bist_run_workload();
}

/*** end of file ***/
