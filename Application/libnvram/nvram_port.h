/*
 * nvram_port.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * NVRAM kutuphanesinin bellege eristigi port arayuzu.
 */

#ifndef NVRAM_PORT_H
#define NVRAM_PORT_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Bir bellek icin okuma, programlama ve silme islevleri.
 *
 * Bir bellek icin bir kez tanimlanir; o bellekteki butun bloklar ayni
 * nesneyi kullanir. Islevler bloklayicidir: dondugunde islem bitmistir.
 * Silinmis bellek 0xFF okunmalidir.
 */
typedef struct
{
    /** @brief len bayti okur. Basarida true; okuma hatasinda false. */
    bool (*read)(uint32_t addr, void *buffer, size_t len);

    /**
     * @brief len bayti programlar. Basarida true.
     *
     * Cagri program_size sinirini gecmez; addr ve len write_align katidir.
     */
    bool (*program)(uint32_t addr, const void *buffer, size_t len);

    /** @brief addr adresindeki tek silme birimini siler. Basarida true. */
    bool (*erase)(uint32_t addr);

    uint32_t erase_size;     /**< Silme birimi, bayt (ornek: 4096). */
    uint32_t program_size;   /**< Tek programlamanin gecemeyecegi sinir (sayfa), bayt. */
    uint32_t write_align;    /**< En kucuk yazma birimi: 1, 2, 4, 8 veya 16 bayt. */
} nvram_port_t;

#ifdef __cplusplus
}
#endif

#endif /* NVRAM_PORT_H */

/*** end of file ***/
