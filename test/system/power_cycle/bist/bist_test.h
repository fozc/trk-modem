/*
 * bist_test.h
 *
 *  Created on: Dec 18, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Guc kesintisi BIST'i: acilis dogrulamasi ve surekli yazma yuku.
 */

#ifndef BIST_TEST_H
#define BIST_TEST_H

/** @brief Acilista kalici verileri dogrular, sonucu kaydeder ve yazdirir. */
void bist_verify_boot(void);

/** @brief Guc kesilene kadar yazma yukunu calistirir; geri donmez. */
_Noreturn void bist_run_workload(void);

#endif /* BIST_TEST_H */

/*** end of file ***/
