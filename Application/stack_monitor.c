/*
 * stack_monitor.c
 *
 *  Created on: Mar 11, 2026
 *      Author: Fatih Ozcan
 *              fatihozcan@gmail.com
 */
#include "stack_monitor.h"
#include <stddef.h>
#include "cmsis_compiler.h"  /* __get_MSP() */


#define STACK_WM_PATTERN      0xDEADBEEFU
#define STACK_WORDS_UNSCANNED UINT32_MAX    /* no scan performed yet */


/* Cached count of intact (free) watermark words from stack base.
 * STACK_WORDS_UNSCANNED means the next call must do a full upward scan. */
static uint32_t s_cached_free_words = STACK_WORDS_UNSCANNED;



/* Linker-provided symbols: _estack is the initial stack top (highest address),
 * _Min_Stack_Size is the configured stack size in bytes. */
extern uint32_t _estack;
extern uint32_t _Min_Stack_Size;

static inline uint32_t *stack_base(void)
{
    return (uint32_t *)((uintptr_t)&_estack - (uintptr_t)&_Min_Stack_Size);
}

static inline uint32_t stack_total_bytes(void)
{
    /* Sembolun adresi stack boyutudur (linker: 0x1000); uint32_t'ye sigar. */
    return (uint32_t)(uintptr_t)&_Min_Stack_Size;
}

/* Paint the region [base, current_sp) with the watermark pattern.
 * MUST NOT be called from an interrupt/exception handler: MSP in exception
 * context points to the interrupt frame, not the thread-mode stack top,
 * which would corrupt active stack frames. */
static void stack_paint(void)
{
    /* IPSR != 0 means CPU is executing an exception (IRQ, fault, SysTick…). */
    if (__get_IPSR() != 0U) {
        STACK_MONITOR_ASSERT(0); /* configurable hook — see stack_monitor.h */
        return;
    }

    uint32_t       *p          = stack_base();
    const uint32_t *current_sp = (const uint32_t *)__get_MSP();

    while (p < current_sp) {
        *p++ = STACK_WM_PATTERN;
    }
}

/* ---- Public API ---- */

void stack_monitor_init(void)
{
    stack_paint();
    s_cached_free_words = STACK_WORDS_UNSCANNED;
}

void stack_monitor_reset(void)
{
    stack_paint();
    s_cached_free_words = STACK_WORDS_UNSCANNED;
}

stack_monitor_stats_t stack_monitor_get_stats(void)
{
    const uint32_t *base        = stack_base();  /* read-only after paint */
    const uint32_t  total       = stack_total_bytes();
    const uint32_t  total_words = total / 4U;

    /* Tabandan ilk bozulmus word'e kadar yukari taranir. Fonksiyonlar
     * cercevelerini tek komutla ayirip icini kismen yazdigindan (yerel
     * tamponlar, FPU lazy stacking alani) eski sinirin hemen altindaki word
     * dokunulmamis kalabilir; yalniz o word'e bakan asagi tarama daha derin
     * kullanimi kaciriyordu. Sinirin ustu zaten kirli oldugundan tarama eski
     * sinirda biter. */
    const uint32_t limit = (s_cached_free_words == STACK_WORDS_UNSCANNED) ?
                           total_words : s_cached_free_words;
    uint32_t i = 0U;
    while ((i < limit) && (base[i] == STACK_WM_PATTERN)) {
        i++;
    }
    s_cached_free_words = i;

    const uint32_t free_bytes = s_cached_free_words * 4U;
    const uint32_t used_bytes = (free_bytes <= total) ? (total - free_bytes) : total;
    const uint8_t  usage_pct  = (total > 0U) ? (uint8_t)(used_bytes * 100U / total) : 0U;

    return (stack_monitor_stats_t){
        .total_bytes = total,
        .used_bytes  = used_bytes,
        .free_bytes  = free_bytes,
        .usage_pct   = usage_pct,
    };
}

uint32_t stack_monitor_get_free(void)
{
    return stack_monitor_get_stats().free_bytes;
}

uint32_t stack_monitor_get_used(void)
{
    return stack_monitor_get_stats().used_bytes;
}

uint32_t stack_monitor_get_total(void)
{
    return stack_total_bytes();
}

uint8_t stack_monitor_get_usage_pct(void)
{
    return stack_monitor_get_stats().usage_pct;
}
