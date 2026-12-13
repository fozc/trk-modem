/*
 * nor_flash_model.h
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host testleri icin parametreli NOR Flash modeli. nvram_port_t
 * islevlerini saglar; programlama yalniz 1'den 0'a yazar, hizalama, sayfa
 * siniri ve ayni yazma biriminin ikinci kez programlanmasini denetler.
 */

#ifndef NOR_FLASH_MODEL_H
#define NOR_FLASH_MODEL_H

#include "nvram_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOR_MODEL_SIZE    0x10000U

/** @brief Kural ihlali sayaclari; dogru surucu hepsini sifirda tutar. */
typedef struct
{
    uint32_t    out_of_range;      /**< Model disina erisim. */
    uint32_t    unaligned;         /**< addr veya len write_align kati degil. */
    uint32_t    page_crossed;      /**< Programlama program_size sinirini gecti. */
    uint32_t    double_program;    /**< Silinmeden ikinci kez programlanan yazma birimi. */
} nor_model_violations_t;

/** @brief Islem sayaclari. */
typedef struct
{
    uint32_t    read_calls;
    uint32_t    program_calls;
    uint32_t    erase_calls;
} nor_model_counters_t;

/** @brief Modeli silinmis duruma getirir ve olcuyu ayarlar. */
void nor_model_reset(uint32_t erase_size, uint32_t program_size, uint32_t write_align);

/** @brief Model olcusuyle doldurulmus port tanimi. */
const nvram_port_t *nor_model_port(void);

/** @brief Sayaclari ve hata enjeksiyonlarini sifirlar; Flash icerigi korunur. */
void nor_model_clear_faults(void);

/** @brief Bundan sonraki n'inci programlama false doner ve hicbir sey yazmaz. */
void nor_model_fail_program_at(uint32_t call_number);

/** @brief Bundan sonraki n'inci programlama yazar ama false doner. */
void nor_model_fail_after_program_at(uint32_t call_number);

/** @brief Bundan sonraki n'inci programlama true doner ama hicbir sey yazmaz. */
void nor_model_drop_program_at(uint32_t call_number);

/** @brief Bundan sonraki n'inci silme false doner ve silmez. */
void nor_model_fail_erase_at(uint32_t call_number);

/** @brief Bundan sonraki n'inci okuma false doner. */
void nor_model_fail_read_at(uint32_t call_number);

/** @brief Bundan sonraki n'inci okuma basarili doner ama ilk baytin bir biti cevrilir. */
void nor_model_flip_read_at(uint32_t call_number);

/** @brief [start, end) araligina dokunan butun okumalar false doner. */
void nor_model_fail_reads_in(uint32_t start, uint32_t end);

/**
 * @brief n'inci yazma islemi (programlama veya silme) sonrasinda enerji
 *        kesilir: sonraki butun yazmalar false doner ve hicbir sey yazmaz.
 */
void nor_model_cut_power_after(uint32_t writes);

/** @brief Enerji kesildi mi. */
bool nor_model_is_power_cut(void);

/** @brief Flash'a dogrudan bayt yazar (bozulma senaryolari). */
void nor_model_poke(uint32_t addr, uint8_t value);

/** @brief Flash'tan dogrudan bayt okur. */
uint8_t nor_model_peek(uint32_t addr);

/** @brief Kural ihlali sayaclari. */
nor_model_violations_t nor_model_get_violations(void);

/** @brief Islem sayaclari. */
nor_model_counters_t nor_model_get_counters(void);

#endif /* NOR_FLASH_MODEL_H */

/*** end of file ***/
