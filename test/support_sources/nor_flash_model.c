/*
 * nor_flash_model.c
 *
 *  Created on: Dec 13, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 *
 * Host testleri icin parametreli NOR Flash modeli.
 */

#include "nor_flash_model.h"

#include <string.h>

#define ERASED_BYTE    0xFFU

static uint8_t                 flash[NOR_MODEL_SIZE];
static bool                    is_unit_programmed[NOR_MODEL_SIZE];
/* Yarim kalan islemden kalan kararsiz bitler; silme temizler. */
static uint8_t                 unstable_bits[NOR_MODEL_SIZE];
static nvram_port_t            port;
static nor_model_violations_t  violations;
static nor_model_counters_t    counters;

/* Hata enjeksiyonu: 0 kapali; n, sayac sifirlandiktan sonraki n'inci cagri. */
static uint32_t fail_program_call;
static uint32_t fail_after_program_call;
static uint32_t drop_program_call;
static uint32_t fail_erase_call;
static uint32_t fail_read_call;
static uint32_t flip_read_call;
static uint32_t fail_read_start;
static uint32_t fail_read_end;
static uint32_t cut_after_writes;
static bool     is_cut_armed;
static uint32_t write_count;
static bool     is_power_cut;
static bool     is_tear_armed;
static uint32_t tear_permille;
static uint32_t tear_random_state;
static uint32_t read_random_state;
static bool     is_tear_unstable;

/* Okuma gurultusu ayri ureticiden gelir; yirtilma deseni okuma sayisina
 * bagli olmasin diye. */
#define READ_SEED_MIX    UINT32_C(0x9E3779B9)

/* xorshift32: testler tekrarlanabilir olsun diye sabit tohumlu. */
static uint32_t next_random(uint32_t *state)
{
    *state ^= *state << 13U;
    *state ^= *state >> 17U;
    *state ^= *state << 5U;

    return *state;
}

/* Her biti permille/1000 olasilikla secilmis bir bayt maskesi doner. */
static uint8_t random_mask(uint32_t permille, uint32_t *state)
{
    uint8_t mask = 0U;

    for (uint32_t bit = 0U; bit < 8U; bit++)
    {
        if ((next_random(state) % 1000U) < permille) {
            mask = (uint8_t)(mask | (uint8_t)(1U << bit));
        }
    }

    return mask;
}

static bool is_in_range(uint32_t addr, size_t len)
{
    return (len <= NOR_MODEL_SIZE) && (addr <= (NOR_MODEL_SIZE - len));
}

/* Enerji kesintisi sayacini ilerletir; kesildiyse true doner. */
static bool count_write_and_check_cut(void)
{
    if (is_power_cut) {
        return true;
    }

    write_count++;

    if (is_cut_armed && (write_count > cut_after_writes)) {
        is_power_cut = true;
    }

    return is_power_cut;
}

/* Bu yazma islemi yarida kesilecek mi? Sayaci ilerletmez. */
static bool is_torn_write(void)
{
    return is_tear_armed && !is_power_cut && ((write_count + 1U) > cut_after_writes);
}

/* Degisen bitleri uygular; degismeyenleri istenirse kararsiz isaretler. */
static void apply_torn_bits(uint32_t addr, uint8_t target, bool is_erase)
{
    const uint8_t pending = is_erase ? (uint8_t)(~flash[addr] & target) : (uint8_t)(flash[addr] & ~target);
    const uint8_t changed = (uint8_t)(pending & random_mask(tear_permille, &tear_random_state));

    flash[addr] = is_erase ? (uint8_t)(flash[addr] | changed) : (uint8_t)(flash[addr] & ~changed);

    if (is_tear_unstable) {
        unstable_bits[addr] = (uint8_t)(unstable_bits[addr] | (uint8_t)(pending & ~changed));
    }
}

/* Yarida kalan islemi uygular, enerjiyi keser. */
static void tear_write(uint32_t addr, const uint8_t *source, size_t len, bool is_erase)
{
    for (size_t i = 0U; i < len; i++) {
        apply_torn_bits(addr + (uint32_t)i, is_erase ? 0xFFU : source[i], is_erase);
    }

    write_count++;
    is_power_cut  = true;
    is_tear_armed = false;
}

static bool model_read(uint32_t addr, void *buffer, size_t len)
{
    counters.read_calls++;

    /* Enerji kesildikten sonra MCU calismaz; okuma da yapilamaz. */
    if (is_power_cut) {
        return false;
    }

    if (!is_in_range(addr, len))
    {
        violations.out_of_range++;
        return false;
    }

    if ((fail_read_call != 0U) && (counters.read_calls == fail_read_call)) {
        return false;
    }

    if ((fail_read_end > fail_read_start) && (addr < fail_read_end) && ((addr + len) > fail_read_start)) {
        return false;
    }

    (void)memcpy(buffer, &flash[addr], len);

    for (size_t i = 0U; i < len; i++)
    {
        const uint8_t unstable = unstable_bits[addr + i];

        if (unstable != 0U) {
            const uint8_t noise = random_mask(500U, &read_random_state);

            ((uint8_t *)buffer)[i] = (uint8_t)((((uint8_t *)buffer)[i] & ~unstable) | (noise & unstable));
        }
    }

    if ((flip_read_call != 0U) && (counters.read_calls == flip_read_call) && (len > 0U)) {
        ((uint8_t *)buffer)[0] ^= 0x01U;
    }

    return true;
}

static void check_program_rules(uint32_t addr, size_t len)
{
    if (((addr % port.write_align) != 0U) || ((len % port.write_align) != 0U)) {
        violations.unaligned++;
    }

    if ((len == 0U) || ((addr / port.program_size) != ((addr + len - 1U) / port.program_size))) {
        violations.page_crossed++;
    }

    for (uint32_t unit = addr - (addr % port.write_align); unit < (addr + len); unit += port.write_align)
    {
        if (is_unit_programmed[unit]) {
            violations.double_program++;
        }

        is_unit_programmed[unit] = true;
    }
}

static bool model_program(uint32_t addr, const void *buffer, size_t len)
{
    const uint8_t *source = buffer;

    counters.program_calls++;

    if (is_torn_write() && is_in_range(addr, len))
    {
        check_program_rules(addr, len);
        tear_write(addr, source, len, false);
        return false;
    }

    if (count_write_and_check_cut()) {
        return false;
    }

    if (!is_in_range(addr, len))
    {
        violations.out_of_range++;
        return false;
    }

    if ((fail_program_call != 0U) && (counters.program_calls == fail_program_call)) {
        return false;
    }

    check_program_rules(addr, len);

    if ((drop_program_call != 0U) && (counters.program_calls == drop_program_call)) {
        return true;
    }

    /* NOR: programlama yalniz 1 bitleri 0'a cevirebilir. */
    for (size_t i = 0U; i < len; i++) {
        flash[addr + i] &= source[i];
    }

    return !((fail_after_program_call != 0U) && (counters.program_calls == fail_after_program_call));
}

static bool model_erase(uint32_t addr)
{
    counters.erase_calls++;

    if (is_torn_write() && ((addr % port.erase_size) == 0U) && is_in_range(addr, port.erase_size))
    {
        /* Yarim silinen sektor yeniden programlanabilir sayilmaz; bir sonraki
         * kayit once silmelidir. */
        tear_write(addr, NULL, port.erase_size, true);
        return false;
    }

    if (count_write_and_check_cut()) {
        return false;
    }

    if (((addr % port.erase_size) != 0U) || !is_in_range(addr, port.erase_size))
    {
        violations.out_of_range++;
        return false;
    }

    if ((fail_erase_call != 0U) && (counters.erase_calls == fail_erase_call)) {
        return false;
    }

    (void)memset(&flash[addr], ERASED_BYTE, port.erase_size);
    (void)memset(&is_unit_programmed[addr], 0, port.erase_size);
    (void)memset(&unstable_bits[addr], 0, port.erase_size);

    return true;
}

void nor_model_clear_faults(void)
{
    (void)memset(&violations, 0, sizeof(violations));
    (void)memset(&counters, 0, sizeof(counters));
    fail_program_call       = 0U;
    fail_after_program_call = 0U;
    drop_program_call       = 0U;
    fail_erase_call         = 0U;
    fail_read_call          = 0U;
    flip_read_call          = 0U;
    fail_read_start         = 0U;
    fail_read_end           = 0U;
    cut_after_writes        = 0U;
    is_cut_armed            = false;
    write_count             = 0U;
    is_power_cut            = false;
    is_tear_armed           = false;
    tear_permille           = 0U;
    is_tear_unstable        = false;
}

void nor_model_reset(uint32_t erase_size, uint32_t program_size, uint32_t write_align)
{
    (void)memset(flash, ERASED_BYTE, sizeof(flash));
    (void)memset(is_unit_programmed, 0, sizeof(is_unit_programmed));
    (void)memset(unstable_bits, 0, sizeof(unstable_bits));
    tear_random_state = 1U;
    read_random_state = 1U;

    port = (nvram_port_t)
    {
        .read         = model_read,
        .program      = model_program,
        .erase        = model_erase,
        .erase_size   = erase_size,
        .program_size = program_size,
        .write_align  = write_align,
    };

    nor_model_clear_faults();
}

const nvram_port_t *nor_model_port(void)
{
    return &port;
}

void nor_model_fail_program_at(uint32_t call_number)
{
    fail_program_call = counters.program_calls + call_number;
}

void nor_model_fail_after_program_at(uint32_t call_number)
{
    fail_after_program_call = counters.program_calls + call_number;
}

void nor_model_drop_program_at(uint32_t call_number)
{
    drop_program_call = counters.program_calls + call_number;
}

void nor_model_fail_erase_at(uint32_t call_number)
{
    fail_erase_call = counters.erase_calls + call_number;
}

void nor_model_fail_read_at(uint32_t call_number)
{
    fail_read_call = counters.read_calls + call_number;
}

void nor_model_flip_read_at(uint32_t call_number)
{
    flip_read_call = counters.read_calls + call_number;
}

void nor_model_fail_reads_in(uint32_t start, uint32_t end)
{
    fail_read_start = start;
    fail_read_end   = end;
}

void nor_model_cut_power_after(uint32_t writes)
{
    cut_after_writes = write_count + writes;
    is_cut_armed     = true;
}

bool nor_model_is_power_cut(void)
{
    return is_power_cut;
}

void nor_model_tear_power_after(uint32_t writes, uint32_t permille, uint32_t seed, bool is_unstable)
{
    cut_after_writes = write_count + writes;
    is_cut_armed     = true;
    is_tear_armed    = true;
    tear_permille    = permille;
    tear_random_state = (seed != 0U) ? seed : 1U;
    read_random_state = ((seed ^ READ_SEED_MIX) != 0U) ? (seed ^ READ_SEED_MIX) : 1U;
    is_tear_unstable = is_unstable;
}

void nor_model_poke(uint32_t addr, uint8_t value)
{
    flash[addr] = value;
}

uint8_t nor_model_peek(uint32_t addr)
{
    return flash[addr];
}

nor_model_violations_t nor_model_get_violations(void)
{
    return violations;
}

nor_model_counters_t nor_model_get_counters(void)
{
    return counters;
}

/*** end of file ***/
