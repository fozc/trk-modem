---
description: "Project C coding standard derived from BARR-C:2018 (rules cited as CS-x.y). Apply with AGENTS.md, copilot-instructions.md and cortex-m-atomic-isr.instructions.md."
applyTo: "**/*.{c,h}"
---

# Embedded C Coding Standard

Project coding standard for C11 firmware, derived from the Barr Group
Embedded C Coding Standard (BARR-C:2018) and adapted by repository decisions.
Section numbers follow BARR-C so that existing references stay valid; a
removed BARR-C rule is noted where it used to be.

Cite rules as `CS-<section>` (for example `CS-1.3`, `CS-9.12`). Reviews and
the rule checker use these identifiers.

## Scope and precedence

- Applies to every C source and header written or edited in this repository.
  C++ files follow `cpp.instructions.md`, plus the rules here that do not
  conflict with it.
- New files follow this standard fully. Edits inside an existing file match
  the surrounding code where its formatting differs, but mandatory rules
  (`AGENTS.md` "Mandatory coding rules") always apply.
- `AGENTS.md` summarizes the mandatory rules; this file is the single
  detailed source for style, naming and statement rules. Interrupt sharing
  is governed by `cortex-m-atomic-isr.instructions.md` section 2.1; C++
  allocation by `cpp.instructions.md`.
- Vendor and generated code (`Drivers/`, CubeMX output outside
  `USER CODE BEGIN/END` markers) is not reformatted to this standard.

Mechanical rules are checked by
`.agents/skills/firmware-code-reviewer/scripts/check-rules.sh`; the
enforcement summary at the end maps each rule to its check.

---

## 1  General Rules

### CS-1.1  Language Baseline

- C code complies with **C11** (ISO/IEC 9899:2011).
- Proprietary keywords, `#pragma` and inline assembly are kept to the minimum
  and localized to driver/BSP modules.
- `#define` never renames or alters a C keyword or language construct.

```c
/* YASAK */
#define begin  {
#define end    }
```

### CS-1.2  Line Width

- **120 columns** is the wrapping guide.
- Keep readable statements on one line; wrap only very long expressions at
  logical break points.
- Align continuation lines with the first argument or the start of the
  continued expression, not with the statement's indentation.

```c
status = frame_encode(&response_frame, tx_buffer, sizeof(tx_buffer),
                      &frame_len);
```

### CS-1.3  Braces

- Braces always surround the body of `if`, `else`, `switch`, `while`, `do`
  and `for`, even for a single or empty statement.
- Placement depends on the body length. It applies to `if`, `else if`,
  `else`, `for`, `while`, `do`, `switch`, function definitions and
  `struct`/`union`/`enum` bodies:
  - **Single-line body** (exactly one line, a statement or a comment): `{`
    stays at the end of the controlling line, after one space.
  - **Multi-line body** (two or more lines, including one statement wrapped
    over several lines): `{` goes on its own line directly below the
    controlling statement, at the same indentation (Allman).
- `}` stands on its own line, aligned with the first character of the
  controlling statement.
- `if` / `else if` / `else` chains: when every branch has a single-line body,
  write `} else {` and `} else if (...) {` on one line. When any branch has a
  multi-line body, the whole chain uses Allman.
- `do ... while`: single-line body ends with `} while (cond);`; multi-line
  body puts `}` on its own line followed by `while (cond);`.

```c
/* Tek satirlik govde: '{' kontrol satirinin sonunda. */
if (status != STATUS_OK) {
    return status;
}

/* Birden fazla satirlik govde: Allman. */
if (status != STATUS_OK)
{
    log_error(status);
    return status;
}

/* Tum dallar tek satirsa else ayni satirda. */
if (depth_ft > MAX_DEPTH_FT) {
    dive_stage = DIVE_DEEP;
} else {
    dive_stage = DIVE_SURFACE;
}

/* Bir dal cok satirliysa zincirin tamami Allman. */
if (depth_ft > MAX_DEPTH_FT)
{
    dive_stage = DIVE_DEEP;
    alarm_raise(ALARM_DEPTH);
}
else
{
    dive_stage = DIVE_SURFACE;
}
```

### CS-1.4  Parentheses

- Do not rely on operator precedence; use parentheses to make evaluation
  order obvious.
- Each operand of `&&` and `||` is parenthesized unless it is a single
  identifier or constant.

```c
if ((depth_cm > 0) && (depth_cm < MAX_DEPTH_CM) && is_sensor_ready) {
    depth_ft = cm_to_ft(depth_cm);
}
```

### CS-1.5  Abbreviations

- Use abbreviations only when they are widely understood; the accepted list
  is in the appendix "Accepted Abbreviations".
- `second`, `minute`, `hour`, `day`, `week`, `month` and `year` are never
  abbreviated.

### CS-1.6  Casts

- Prefer code that needs no cast.
- A comment proving correctness over the full value range is **required**
  for narrowing casts, casts that change signedness, and pointer casts.
- Widening casts and casts that are obviously value-preserving
  (`uint8_t` to `uint32_t`) need no comment.

```c
/* Guvenli: frame_len en fazla MAX_FRAME_LEN (64) olabilir, uint8_t'ye sigar. */
header[LEN_OFFSET] = (uint8_t)frame_len;

total_ticks = (uint32_t)sample_count * TICKS_PER_SAMPLE;
```

### CS-1.7  Keywords to Avoid

| Keyword | Rule |
|---------|------|
| `goto` | **Forbidden.** Use early returns, a `static` helper or a single cleanup block reached by normal control flow. |
| `register` | **Forbidden.** |
| `auto` | **Forbidden** in C (C++ use follows `cpp.instructions.md`). |

`continue` is allowed (the BARR-C restriction is removed); use it only for a
clear early skip at the top of a loop body.

### CS-1.8  Keywords to Use Frequently

- **`static`**: every module-internal function and file-scope variable.
- **`const`**: on read-only variables, parameters, pointer targets and
  return types.
- **`volatile`**: for MMIO and for access visibility where the proven
  synchronization contract requires it. It never replaces atomics or proven
  IRQ exclusion (see CS-9.4).

```c
timer_reg_t volatile *const timer = (timer_reg_t volatile *)HW_TIMER_ADDR;
```

---

## 2  Comment Rules

### CS-2.1  Comment Format

- **C files use only `/* ... */` comments.** C++ files may also use `//`.
- A comment body never contains `/*`, `//` or `\`.
- No commented-out code. Existing `#if 0 ... #endif` blocks are preserved
  unless the user asks to remove them; do not add new ones.

```c
/* YASAK: Kod yorum satiriyla kapatilmaz. */
/* safety_checker(); */

/* Kaldirilmasi istenmedikce mevcut kapali blok korunur. */
#if 0
safety_checker();
#endif
```

### CS-2.2  Comment Content

- New or edited comments and Doxygen text are **Turkish, ASCII only**,
  written as complete sentences. Identifiers and established API/protocol
  terms stay in English.
- A comment precedes the block it describes, at the same indentation.
- Explain **why**, not what. Do not restate the code. End-of-line comments
  are only for lines whose intent is not clear from names and operations.
- State assumptions; cite the datasheet, standard or specification when an
  algorithm or value comes from it.
- **Doxygen is required for the module (file header) and every public
  function and type.** A `static` function gets no Doxygen block; add a short
  "why" comment only when its name does not explain it.
- Markers:

| Marker | Usage |
|--------|-------|
| `WARNING:` | Risk if this code is changed (for example an empirically tuned value). |
| `NOTE:` | Why the code is this way (for example an errata workaround). |
| `TODO:` | Unfinished work, with a description of what remains. |

```c
/* NOTE: Errata ES0123 2.4.1 nedeniyle bayrak iki kez okunur. */
(void)uart_read_status();
status_flags = uart_read_status();
```

---

## 3  White Space Rules

### CS-3.1  Spaces

| Context | Rule |
|---------|------|
| Keywords (`if`, `while`, `for`, `switch`, `return`) | One space after the keyword when followed by text. |
| Assignment operators (`=`, `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `\|=`, `^=`, `<<=`, `>>=`) | One space before and after. |
| Binary operators (`+`, `-`, `*`, `/`, `%`, `<`, `<=`, `>`, `>=`, `==`, `!=`, `<<`, `>>`, `&`, `\|`, `^`, `&&`, `\|\|`) | One space before and after. |
| Unary operators (`+`, `-`, `++`, `--`, `!`, `~`, `*`, `&`) | No space between operator and operand. |
| Pointer declarations | `*` attached to the name: `uint8_t *buffer`, `const frame_t *frame`. |
| Ternary (`? :`) | One space before and after `?` and `:`. |
| Member operators (`->`, `.`) and subscripts (`[]`) | No surrounding spaces. |
| Parentheses | No space inside `(` and `)`; no space between a function name and `(`. |
| Commas | One space after each comma. |
| `for` semicolons | One space after each semicolon. |
| Statement semicolon | No space before it. |
| Casts | No space between the cast and its operand: `(uint8_t)frame_len`. |

### CS-3.2  Alignment

Align vertically:

- names in consecutive variable declarations;
- `struct` and `union` member names;
- the `=` of consecutive assignment statements;
- names and values inside a `#define` group.

Related `#define` lines form one group, optionally with a short comment
above it; unrelated definitions start a new group after one blank line. `#`
is always in column 1; nested directives indent the keyword after `#`.
Value macros such as `UINT16_C(...)` take no space before `(`.

```c
/* CRC-16/CCITT-FALSE parametreleri. */
#define CRC_INITIAL       UINT16_C(0xFFFF)
#define CRC_POLYNOMIAL    UINT16_C(0x1021)

/* UART cerceve sinirlari. */
#define FRAME_SOF           UINT8_C(0xA5)
#define MAX_FRAME_LEN       64U
#define FRAME_HEADER_LEN    3U

typedef struct
{
    uint8_t     buffer[MAX_FRAME_LEN];
    size_t      frame_len;
    uint16_t    received_crc;
} frame_t;

uint32_t    sample_count = 0U;
bool        is_ready     = false;

head_index  = 0U;
tail_index  = 0U;
item_count  = 0U;
```

### CS-3.3  Blank Lines

- One statement per line.
- Leave one blank line after the closing `}` of an `if`, `for`, `while`, `do`
  or `switch` block before the next statement. No blank line is needed when
  the next line is `else`, the `while (...)` of a `do` loop or another `}`.
- No blank line is needed before a block that is the first statement of its
  enclosing block.
- Leave one blank line before the final `return` of a function unless it is
  the only statement.
- Every source file ends with `/*** end of file ***/` followed by one blank
  line.

```c
status_t settings_save(const settings_t *settings)
{
    if (settings == NULL) {
        return STATUS_ERROR_INVALID_PARAM;
    }

    status_t status = flash_erase_sector(SETTINGS_SECTOR);

    if (status == STATUS_OK) {
        status = flash_write(SETTINGS_ADDR, settings, sizeof(*settings));
    }

    return status;
}
```

### CS-3.4  Indentation

- Each level is **4 spaces**.
- `case` labels are indented one level from `switch`; the case body one level
  from `case`; `break` is aligned with its `case` (CS-8.3).
- Continuation lines follow CS-1.2.

### CS-3.5  Tabs

The tab character never appears in a source file. Use `'\t'` inside string
literals when a tab is needed at run time.

### CS-3.6  Line Endings and Characters

- Line endings are **LF** only.
- Code, including comments, is ASCII only. The only other permitted
  non-printing character is form feed.

---

## 4  Module Rules

### CS-4.1  Module Naming

- File names use lowercase letters, digits and underscores only.
- File names do not collide with C/C++ standard library header names
  (`string`, `math`, `stdio`, ...).
- A file containing `main()` has `main` in its name.
- (BARR-C's "unique within the first 8 characters" rule is removed.)

### CS-4.2  Header Files

- **Every `.c` file has exactly one header with the same root name.**
- Every header has an include guard named after the file; `#pragma once` is
  not used.
- Headers expose only the public interface: prototypes, public types and
  macros. No storage is allocated in a header and no variable is declared
  `extern` in it; provide accessor functions instead.
- Public headers do not include private headers.

```c
#ifndef FRAME_PARSER_H
#define FRAME_PARSER_H

#ifdef __cplusplus
extern "C"
{
#endif

/* Public API bildirimleri. */

#ifdef __cplusplus
}
#endif

#endif /* FRAME_PARSER_H */

/*** end of file ***/
```

### CS-4.3  Source Files

- Each source file encapsulates one entity (a driver, a parser, a protocol
  layer, a data type).
- Order inside a source file:
  1. file header comment (CS-9.15);
  2. `#include` directives (CS-9.9);
  3. types, constants and macros;
  4. file-scope (`static`) data;
  5. functions. **A `static` function is defined before its first use**, so
     no `static` prototypes are needed and the reader sees a helper before
     the code that calls it.
- The source file includes its own header first.
- Include paths are relative; no absolute paths.
- Remove unused includes. Never include a `.c` file.

### CS-4.4  File Templates

New files start from these templates; the header layout is defined in
CS-9.15.

```c
/*
 * module.h
 *
 *  Created on: MMM DD, YYYY
 *      Author: <AUTHOR_NAME>
 *              <AUTHOR_EMAIL>
 *
 * Modulun public arayuzu.
 */

#ifndef MODULE_H
#define MODULE_H

/* Public API bildirimleri. */

#endif /* MODULE_H */

/*** end of file ***/
```

```c
/*
 * module.c
 *
 *  Created on: MMM DD, YYYY
 *      Author: <AUTHOR_NAME>
 *              <AUTHOR_EMAIL>
 *
 * Modulun implementasyonu.
 */

#include "module.h"

/*** end of file ***/
```

---

## 5  Data Type Rules

### CS-5.1  Type Naming

- Type names are lowercase with underscores and end with `_t`.
- Every `struct`, `union` and `enum` is wrapped in a `typedef`.
- Public type names start with their module name: `module_type_t`.

```c
typedef struct
{
    uint16_t    count;
    uint16_t    max_count;
    uint16_t    reserved;
    uint16_t    control;
} timer_reg_t;
```

### CS-5.2  Integer Types

- Use `<stdint.h>` fixed-width types for integer data, counters, IDs,
  protocol fields and stored values; `size_t` for sizes, lengths and indices;
  `ptrdiff_t` for pointer differences; `bool` for Boolean state; enums for
  named states and status codes.
- Plain `int`, `unsigned int`, `short` and `long` are used only where a
  standard library, HAL or existing public API requires them; convert at that
  boundary after proving the value range (`AGENTS.md` "Integer type policy").
- `char` is only for text.

### CS-5.3  Signed and Unsigned Integers

- Bit-fields are never declared with signed types.
- Bitwise operators (`&`, `|`, `~`, `^`, `<<`, `>>`) are not applied to
  signed values.
- Signed and unsigned values are never mixed in a comparison or expression.
- Unsigned constants carry the `U` suffix: `6U`.

```c
uint16_t unsigned_a = 6U;
int16_t  signed_b   = -9;

/* YASAK: Isaretli ve isaretsiz degerler karistirilmaz. */
if ((unsigned_a + signed_b) < 4) {
    /* ... */
}
```

### CS-5.4  Floating Point

- Prefer fixed-point arithmetic when it is a viable alternative.
- When floating point is needed:
  - use `float` or `double` according to the required precision and the
    target cost;
  - append `f` to single-precision constants: `3.141592f`;
  - never compare floating-point values for equality or inequality;
  - check results with `isfinite()` where `INFINITY` or `NAN` can arise;
  - verify double-precision support at compile time when `double` is used.

```c
#include <float.h>
#if (DBL_DIG < 10)
#   error "Double precision is not available!"
#endif
```

### CS-5.5  Structures and Unions

- **Packed structures are allowed** for communication frames, persistent
  records and hardware overlays that have no CMSIS definition. Use
  `__attribute__((packed))` and state the reason in a comment.
- Every packed or layout-sensitive structure has compile-time checks for its
  size and the offset of each field that carries data:

```c
/* Kablo uzerindeki cerceve duzeni; protokol belgesi bolum 4.2. */
typedef struct __attribute__((packed))
{
    uint8_t     sof;
    uint8_t     command;
    uint16_t    payload_len;
    uint8_t     payload[MAX_PAYLOAD_LEN];
} wire_frame_t;

_Static_assert(sizeof(wire_frame_t) == (4U + MAX_PAYLOAD_LEN), "wire_frame_t size");
_Static_assert(offsetof(wire_frame_t, payload_len) == 2U, "payload_len offset");
```

- Do not take the address of a packed member and pass it to code that
  expects a naturally aligned pointer; copy the field to a local variable.
- Atomic objects are never placed inside a packed structure.
- Byte order and buffer access for packed structures follow CS-9.12.
- Verify bit-field layout with compile-time checks before relying on it.

### CS-5.6  Booleans

- Boolean variables use `bool` from `<stdbool.h>`.
- Convert to `bool` with a relational operator, not a cast.

```c
bool is_in_motion = (speed_mph != 0U);
```

---

## 6  Procedure Rules

### CS-6.1  Procedure Naming

- Names do not collide with C/C++ keywords or standard library functions and
  do not begin with an underscore.
- No fixed maximum length (BARR-C's 31-character limit is removed); a name is
  as short as possible while still unambiguous. Review judges readability.
- Function names are lowercase with underscores; macro names are uppercase
  with underscores.
- Public functions use `module_verb_object`: `adc_read()`,
  `uart_send_byte()`, `led_is_on()`. `static` functions use `verb_object`
  without the module prefix.
- Choose the plain, most common word for the job and keep one verb per
  meaning across the repository.

#### Recommended verbs

| Purpose | Verb | Example | Avoid |
|---------|------|---------|-------|
| Prepare / release module | `init` / `deinit` | `uart_init()`, `uart_deinit()` | `uart_setup()`, `uart_begin()` |
| Start / stop operation | `start` / `stop` | `adc_start()`, `adc_stop()` | `adc_run()`, `adc_go()` |
| Switch hardware on / off | `enable` / `disable` | `led_enable()`, `irq_disable()` | `led_on_off(bool)` |
| Return to initial state | `reset` | `parser_reset()` | `parser_clear_all()` |
| Periodic main-loop work | `process` / `poll` | `alarm_process()`, `uart_poll()` | `alarm_loop()`, `alarm_do()` |
| Fixed-period call | `tick` | `timer_tick()` | `timer_update_1ms()` |
| Hardware data access | `read` / `write` | `flash_read()`, `flash_write()` | `flash_get_data()` |
| Communication | `send` / `receive` | `uart_send()`, `uart_receive()` | `uart_tx_data()`, `uart_put()` |
| Query a value | `get` | `alarm_get_state()` | `alarm_state_return()` |
| Assign a value | `set` | `alarm_set_threshold()` | `alarm_threshold_update()` |
| Boolean query | `is` / `has` | `ring_is_empty()`, `frame_has_crc()` | `ring_empty()`, `check_ring()` |
| Decode input | `parse` / `decode` | `frame_parse()`, `temp_decode()` | `frame_handle_bytes()` |
| Build output | `build` / `encode` | `frame_build()`, `temp_encode()` | `frame_make()`, `frame_create()` |
| Input contract check | `validate` | `settings_validate()` | `settings_ok()`, `frame_verify()` |
| Operation result check | `verify` | `flash_verify()` (reads back written data) | `flash_check()` |
| Calculation | `calc` | `crc16_calc()` | `crc16_do()` |
| Queue / buffer | `push` / `pop` / `peek` | `ring_push()`, `ring_pop()` | `ring_add()`, `ring_take()` |
| Empty a buffer | `flush` | `uart_flush()` | `uart_empty_buffer()` |
| Event processing | `handle` | `alarm_handle_event()` | `alarm_event_func()` |
| State entry | `enter` | `alarm_enter_fault()` | `alarm_goto_fault()` |
| Time checks | `elapsed` / `expired` | `timer_elapsed_ms()`, `timeout_expired()` | `timer_check()` |
| Persistent settings | `load` / `save` | `settings_load()`, `settings_save()` | `settings_restore()`, `settings_store()` |
| Callback registration | `register` / `unregister` | `uart_register_rx_handler()` | `uart_set_cb()`, `uart_attach()` |
| Resource ownership | `acquire` / `release` | `dma_acquire_channel()` | `dma_get_channel()` |
| Pool block | `alloc` / `free` | `pool_alloc()`, `pool_free()` | `pool_get()`, `pool_put()` |
| Critical section | `lock` / `unlock` | `ring_lock()`, `ring_unlock()` | `ring_protect()` |
| Watchdog | `refresh` | `watchdog_refresh()` | mixing `kick` / `feed` |
| Flash erase | `erase` | `flash_erase_sector()` | `flash_clear()` |
| Unit conversion | `<source>_to_<target>` | `raw_to_centi_c()` | `convert_temp()` |
| Byte-order access | `read_` / `write_` + type + order | `read_uint16_big_endian()` | `be_to_uint16()` |
| Range limiting | `clamp` | `pwm_clamp_duty()` | `pwm_limit_fix()` |
| Notify a task | `post` / `notify` | `event_post()`, `alarm_notify()` | `alarm_signal_send()` |
| Bounded wait | `wait` with a timeout parameter | `uart_wait_tx_done(timeout_ms)` | `uart_block()` |
| Cancel a transfer | `abort` | `dma_abort()` | `dma_kill()` |
| Low power | `suspend` / `resume` | `sensor_suspend()` | `sensor_pause()` |
| Apply settings | `apply` | `settings_apply()` | `settings_activate()` |
| Restore defaults | `set_defaults` | `settings_set_defaults()` | `settings_factory()` |
| Invert output | `toggle` | `led_toggle()` | `led_flip()` |
| Self test | `self_test` | `ram_self_test()` | `ram_diag()` |
| Calibration | `calibrate` | `adc_calibrate()` | `adc_cal()` |
| Debug output | `dump` | `bootlog_dump()` | `bootlog_print_all()` |

#### Function kinds

| Function kind | Rule | Example |
|---------------|------|---------|
| ISR | Vector table name or `_isr` suffix (CS-6.5) | `USART2_IRQHandler()`, `adc_conversion_isr()` |
| Callback | `_handler` suffix; name the event, not the caller | `uart_rx_complete_handler()` |
| Task / thread / process | `_task`, `_thread` or `_process` suffix (CS-6.4) | `alarm_task()` |
| Module-private (`static`) | No module prefix; verb and object | `static void update_average(...)` |
| Unity test | `test_<function>_<scenario>` | `test_frame_parse_rejects_oversized_len()` |
| Test fake / stub | `fake_` or `stub_` prefix | `fake_flash_write()` |
| Application hook | `_hook` suffix | `app_idle_hook()` |
| Query that cannot fail | Returns the value directly | `bool ring_is_empty(const ring_t *ring)`, `uint32_t tick_get_ms(void)` |
| Query that can fail | Returns `status_t`; writes the value through an output parameter | `status_t sensor_get_temp(int32_t *temp_centi_c)` |

Vendor-defined callback names (for example `HAL_UART_RxCpltCallback`) keep
their required names.

### CS-6.2  Functions

- At most **150 lines** (excluding braces and blank lines; decided 2026-12-11) and at most **5
  parameters**; group related parameters into a structure.
- Validate parameters with early returns at the top; every exit keeps the
  required cleanup and state.
- Every public function has a prototype in the module header; every private
  function is `static`.
- Every parameter is explicitly typed and meaningfully named.
- The return type is on the same line as the function name.
- `return` takes no parentheses: `return status;`.

```c
static alarm_state_t next_state(alarm_event_t event)
{
    alarm_state_t state = ALARM_STATE_IDLE;

    if (event == ALARM_EVENT_TRIGGER) {
        state = ALARM_STATE_ACTIVE;
    } else {
        state = ALARM_STATE_IDLE;
    }

    return state;
}
```

### CS-6.3  Function-Like Macros

- Prefer `static inline` functions over parameterized macros (MISRA Dir 4.9).
- When a macro is unavoidable:
  1. parenthesize the whole body;
  2. parenthesize every use of a parameter;
  3. use each parameter at most once;
  4. never put `return`, `break` or another transfer of control in it.

```c
/* Bu makro biciminden kacin. */
#define MAX(A, B)    ((A) > (B) ? (A) : (B))

/* Bu fonksiyon bicimini tercih et. */
static inline int32_t max_int32(int32_t first, int32_t second) {
    return (first > second) ? first : second;
}
```

### CS-6.4  Threads of Execution

Functions that implement an RTOS task, thread or kernel process end with
`_task`, `_thread` or `_process`.

```c
void alarm_task(void *context)
{
    for (;;) {
        alarm_process();
    }
}
```

### CS-6.5  Interrupt Service Routines

- On Cortex-M use the standard calling convention; no vendor ISR pragma or
  `__attribute__((interrupt))`.
- ISR names match the vector table entry (`USART1_IRQHandler`) or end with
  `_isr`. Vector handlers keep the external linkage required by the startup
  code; application code never calls them.
- ISR bodies are minimal: acknowledge the source, move data or set an event,
  return.
- Unused vectors use the startup code's default handler, which is connected
  to the project fault path; do not add per-vector stubs to the generated
  startup file.

```c
void TIM3_IRQHandler(void)
{
    timer_clear_update_flag();
    (void)atomic_fetch_or_explicit(&event_flags, EVENT_TICK, memory_order_relaxed);
}
```

---

## 7  Variable Rules

### CS-7.1  Variable Naming

- Names do not collide with C/C++ keywords or standard library names
  (`errno`, `index` in POSIX headers, ...) and do not begin with an
  underscore.
- At least 3 characters. **Exception:** `i` and `j` may be used as the index
  of a short, simple loop; when the body is long or the index has a meaning,
  use a meaningful name (`sample`, `row`, `byte_index`).
- Lowercase with underscores; no numbers that encode a size (`array16`).
- No `g_`, `s_`, `p_` or type prefixes; use plain descriptive names for
  globals, statics, pointers and parameters.
- Choose the plain, most common term; reuse the word the codebase already
  uses for the same concept.

| Kind | Rule | Example | Avoid |
|------|------|---------|-------|
| Boolean | `is_`, `has_`, `should_`, `can_` prefix | `is_valid`, `has_pending` | `flag`, `valid`, `ok` |
| Physical quantity | Unit as suffix | `timeout_ms`, `temp_centi_c`, `voltage_mv` | `timeout`, `temp`, `delay` |
| Size in bytes | `_len` or `_size` | `frame_len`, `buffer_size` | `n`, `sz` |
| Number of elements | `_count` (preferred) or `num_` prefix | `sample_count` | `cnt`, `n` |
| Index | `_index` or a meaningful loop name (`i`/`j` only per the exception above) | `head_index`, `row` | `idx2` |
| Upper limit (constant) | `MAX_` prefix | `MAX_FRAME_LEN` | `LIMIT`, `BUF_SZ` |
| State | `state` or `_state` | `alarm_state`, `rx_state` | `mode` when the meaning differs |
| Raw vs processed | `raw_` prefix for unprocessed input | `raw_adc`, `temp_centi_c` | `adc1`, `adc2` |
| Tick / timestamp | `_ticks` | `last_sample_ticks` | `time`, `t0` |
| Buffer | Content plus `_buffer` or `_buff`; follow the codebase's existing choice | `rx_buffer`, `frame_buff` | `buf`, `data`, `tmp` |
| Pointer | Name the pointed-to object; the `_ptr` suffix is allowed (decided 2026-12-11), typically for a pointer that advances through a buffer | `frame`, `settings`, `data_ptr`, `payload_ptr` | `p_frame`, bare `ptr` |
| Global / static | Descriptive name | `sample_ring`, `current_settings` | `g_ring`, `s_settings` |
| Constant / macro | `UPPER_SNAKE_CASE` | `ALARM_HYSTERESIS_CENTI_C` | `alarmHyst` |
| Type | `_t` suffix | `alarm_state_t` | `AlarmState` |
| Enum value | Module prefix, uppercase | `ALARM_STATE_FAULT` | `FAULT` |
| Callback pointer | `_handler` suffix | `rx_complete_handler` | `rx_cb`, `callback` |
| Word order | `<object>_<qualifier>_<unit>` | `temp_high_centi_c` | `max_temp_c_high` |
| Duration vs absolute time | Duration: unit suffix; absolute: `deadline_ticks` | `timeout_ms`, `deadline_ticks` | `timeout` for both |
| Previous / next | `prev_`, `next_`; `last_` for the most recent event | `prev_state`, `last_rx_ticks` | `old_state`, `state2` |
| CRC | Keep received and calculated apart | `received_crc`, `calculated_crc` | `crc1`, `crc2` |
| Error counter | `_error_count` | `crc_error_count` | `errs` |
| Bit mask / position | `_MASK`, `_POS` | `ALARM_FLAG_MASK` | `ALARM_BITS` |
| Address / offset | `_addr`, `_offset` | `settings_addr`, `crc_offset` | `loc`, `pos` |
| Sequence number | `_seq` | `frame_seq` | `frame_no` |
| Ratio / frequency | `_pct`, `_permille`, `_hz` | `duty_pct`, `sample_rate_hz` | `duty`, `freq` |
| ISR-shared flag | Boolean prefix | `has_rx_pending` | `rx_flag` |
| Enum element count | Last enumerator `_COUNT` | `ALARM_STATE_COUNT` | `ALARM_STATE_MAX` |
| Default value | `DEFAULT_` prefix | `DEFAULT_TEMP_HIGH_CENTI_C` | `TEMP_HIGH_INIT` |
| Vendor handle | Keep the generated name | `huart2`, `hadc1` | Renaming it |

### CS-7.2  Variable Initialization

- Every variable has a value before it is used; initialize at the
  declaration when a meaningful value exists.
- Declare local variables close to their first use.
- Group file-scope and global variables at the top of the source file.
- A pointer without an initial target is initialized to `NULL`.

```c
uint32_t values[ROW_COUNT][COLUMN_COUNT] = {0U};

for (size_t row = 0U; row < ROW_COUNT; row++)
{
    for (size_t column = 0U; column < COLUMN_COUNT; column++) {
        values[row][column] = compute_value(row, column);
    }
}
```

---

## 8  Statement Rules

### CS-8.1  Variable Declarations

Declare one variable per line; never use the comma operator in a
declaration.

```c
/* YASAK */
char *name, initial;

/* DOGRU */
char *name;
char  initial;
```

### CS-8.2  Conditional Statements

- Order branches for readability: invalid input and early exits first, the
  normal path last. (BARR-C's "shortest clause first" rule is removed.)
- Nested `if ... else` does not exceed **two levels**; move deeper logic into
  a `static` function or a `switch`.
- No assignment inside an `if` or `else if` condition.
- Every `if ... else if` chain ends with an `else` (MISRA 15.7).

```c
if (object == NULL) {
    result = STATUS_ERROR_INVALID_PARAM;
} else if (count > MAX_COUNT) {
    result = STATUS_ERROR_BUFFER_OVERFLOW;
} else {
    result = process_object(object, count);
}
```

### CS-8.3  Switch Statements

- `break` is aligned with its `case`, not with the case body.
- Every `switch` has a `default` (MISRA 16.4).
- Intentional fall-through is stated in a comment.

```c
switch (error_code)
{
    case ERROR_A:
        handle_error_a();
    break;

    case ERROR_B:
        handle_error_b();
        /* Fall through: ERROR_C islemi de calistirilir. */
    case ERROR_C:
        handle_error_c();
    break;

    default:
        handle_unknown_error();
    break;
}
```

### CS-8.4  Loops

- No magic numbers in loop initialization or end conditions; use named
  constants.
- No assignment in a loop condition (except the `for` initializer and
  iterator clauses).
- Infinite loops use `for (;;)`, never `while (1)` or `while (true)`.
- An empty loop body has braces and a comment explaining why it is empty.
- Every loop is bounded except an intentional service loop under the
  scheduler contract.

### CS-8.5  Jumps

- `goto` is forbidden (CS-1.7).
- `abort()`, `exit()`, `setjmp()` and `longjmp()` are forbidden.

### CS-8.6  Comparisons

- Put the variable or function call on the left and the constant on the
  right: `if (object == NULL)`, `if (strcmp(key, "APN") == 0)`.
- Yoda conditions are not used. Assignments in conditions stay forbidden and
  `-Wparentheses` under `-Werror` catches accidental ones.

---

## 9  Project-Specific Rules

### CS-9.1  Compiler Flags

All C code compiles warning-free with at least:

```
-std=c11 -pedantic -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion -Wformat=2
```

### CS-9.2  `size_t`

Use `size_t` for object sizes, lengths and array indices.

### CS-9.3  No `errno`

`errno` is forbidden; report errors with the project `status_t`.

### CS-9.4  `volatile` and Atomics

`volatile` does not provide atomicity or ordering. Choose the protection for
shared state with `cortex-m-atomic-isr.instructions.md` section 2.1; that
file is the single source for atomics, memory order and IRQ exclusion.

### CS-9.5  No Variable Length Arrays

VLAs are forbidden; use fixed-size arrays and check sizing assumptions with
`_Static_assert`.

### CS-9.6  No Recursion

Recursion is forbidden. Work within each process or task invocation is
bounded; service loops may run forever under the scheduler contract.

### CS-9.7  No System Heap

`malloc`, `calloc`, `realloc`, `free` and `alloca` are forbidden. Use stack,
static storage or fixed-size pools; C++ allocation follows the pool contract
in `cpp.instructions.md`.

### CS-9.8  Alignment

Use `_Alignas` / `_Alignof` for DMA buffers and peripheral data structures,
and check the alignment with `_Static_assert`. Take the required value from
the configured peripheral and memory contract, not from an example.

```c
typedef struct
{
    _Alignas(32) uint8_t bytes[256];
} dma_buffer_t;

_Static_assert(_Alignof(dma_buffer_t) >= 32U, "DMA buffer alignment");
static dma_buffer_t dma_buffer;
```

### CS-9.9  Include Order

Four groups, separated by one blank line:

```c
/* 1. Modulun kendi basligi: prototip uyumunu derleyici kontrol eder. */
#include "frame_parser.h"

/* 2. Proje basliklari. */
#include "crc16.h"
#include "status.h"

/* 3. Platform / HAL basliklari. */
#include "stm32u3xx_hal.h"

/* 4. Standart kutuphane basliklari. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
```

### CS-9.10  Structure Initialization

- Use designated initializers.
- Zero-initialize structures before use with `= {0}`.

```c
static const frame_t default_frame =
{
    .command     = FRAME_CMD_GET,
    .payload_len = 0U,
    .payload     = {0U},
};

frame_t frame = {0};
```

### CS-9.11  Bit Manipulation

- Use `UINT32_C()` (or `UINT16_C()`, `UINT8_C()`) for the shifted operand.
- The bit position is less than the width of the target type (MISRA 12.2).
- Assign bit-test results to `bool`.

```c
reg |= (UINT32_C(1) << BIT_POS);
reg &= ~(UINT32_C(1) << BIT_POS);

bool is_set = ((reg & (UINT32_C(1) << BIT_POS)) != 0U);
```

### CS-9.12  Byte Order and Buffer Access

- Document the byte order of every communication frame and persistent
  record.
- When the byte order matches the target (Cortex-M is little-endian), packed
  structure fields may be used directly. State the assumption next to the
  type and keep the CS-5.5 size and offset checks.
- When the byte order differs (for example a big-endian protocol), read and
  write every multi-byte field through the descriptive helpers below or the
  project's existing equivalents. Never swap bytes inline.
- Copy a received byte buffer into a structure **only with `memcpy`, after
  checking the length**. Never cast a byte pointer to a structure pointer:
  that violates strict aliasing and can cause unaligned access.
- Copy a structure into a transmit buffer with `memcpy` as well.

```c
/**
 * @brief Big-endian sirali iki bayti uint16_t degerine cevirir.
 *
 * @param[in] bytes  En az iki baytlik kaynak; bytes[0] en anlamli bayttir.
 *
 * @return Okunan deger.
 */
static inline uint16_t read_uint16_big_endian(const uint8_t *bytes)
{
    return (uint16_t)(((uint32_t)bytes[0] << 8U) | (uint32_t)bytes[1]);
}

/**
 * @brief uint16_t degerini big-endian sirayla iki bayta yazar.
 *
 * @param[out] bytes  En az iki baytlik hedef; bytes[0] en anlamli bayttir.
 * @param[in]  value  Yazilacak deger.
 */
static inline void write_uint16_big_endian(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)(value >> 8U);
    bytes[1] = (uint8_t)(value & 0xFFU);
}

status_t frame_receive(const uint8_t *buffer, size_t buffer_len, wire_frame_t *frame)
{
    if ((buffer == NULL) || (frame == NULL) || (buffer_len < sizeof(*frame))) {
        return STATUS_ERROR_INVALID_PARAM;
    }

    (void)memcpy(frame, buffer, sizeof(*frame));

    return STATUS_OK;
}
```

The same naming applies to the other widths and orders:
`read_uint32_big_endian()`, `read_uint16_little_endian()`,
`write_uint32_little_endian()`, ...

### CS-9.13  Array and Buffer Safety

- Pass the buffer size with the pointer: `func(uint8_t *buffer, size_t buffer_len)`.
- Check bounds before every indexed access and before every copy.
- Use `sizeof` on the array, never on a pointer to it.
- Prefer `memcpy`/`memset` with an explicit, validated size over manual
  copy loops; `memcpy` is also the only conforming way to reinterpret bytes.

### CS-9.14  Project Assert Macro

- `<assert.h>` is not used.
- Use the project assert macro, which calls a `_Noreturn` fault handler.
- Assert internal invariants only; never validate external input with an
  assert.

```c
/* Ornek bildirim; uretimde projenin mevcut handler'i kullanilir.
 * int, __LINE__ arayuzune aittir; saklanan proje verisi degildir. */
_Noreturn void assert_handler(const char *file, int line);

#define PROJECT_ASSERT(expr)                        \
    do                                              \
    {                                               \
        if (!(expr)) {                              \
            assert_handler(__FILE__, __LINE__);     \
        }                                           \
    } while (0)
```

### CS-9.15  File Header Format

Every new `.c` and `.h` file starts with this block, without deviations in
spacing or field names:

```c
/*
 * module_name.c
 *
 *  Created on: MMM DD, YYYY
 *      Author: <AUTHOR_NAME>
 *              <AUTHOR_EMAIL>
 *
 * Modulun gorevini kisaca acikla.
 */
```

- `<AUTHOR_NAME>` and `<AUTHOR_EMAIL>` come from the "File header author"
  rule in `.agents/project/project-overview.md`; if they are `TODO`, ask.
- `Created on` is the actual creation date.
- The description states the module's single responsibility.

---

## Appendix: Naming Summary

| Element | Convention | Example |
|---------|-----------|---------|
| Files | `snake_case.c` / `.h` | `frame_parser.c` |
| Public functions | `module_verb_object` | `frame_parse()` |
| Private functions | `verb_object` | `update_average()` |
| Callbacks | `_handler` suffix | `uart_rx_complete_handler()` |
| Macros / constants | `UPPER_SNAKE_CASE` | `MAX_PAYLOAD_LEN` |
| Types | `snake_case_t` | `frame_t` |
| Enum values | `MODULE_UPPER_SNAKE` | `FRAME_CMD_GET` |
| Variables | `snake_case`, no prefixes | `frame_len`, `rx_buffer` |
| Booleans | `is_`, `has_`, `should_`, `can_` | `is_valid` |
| Pointers | Name of the pointed-to object; `_ptr` suffix allowed | `frame`, `data_ptr` |

## Appendix: Accepted Abbreviations

| Abbrev | Meaning | Abbrev | Meaning |
|--------|---------|--------|---------|
| `adc` | analog-to-digital converter | `ms` | millisecond (unit suffix) |
| `avg` | average | `msg` | message |
| `buff` | buffer | `next` | next item |
| `calc` | calculate | `ns` | nanosecond (unit suffix) |
| `cfg` / `config` | configuration | `num` | number (of) |
| `ctx` | context | `prev` | previous item |
| `curr` | current item | `prio` | priority |
| `dac` | digital-to-analog converter | `pwm` | pulse width modulation |
| `ee` | EEPROM | `q` | queue |
| `err` | error | `ref` | reference |
| `gpio` | general-purpose I/O | `reg` | register |
| `id` | identifier | `rx` | receive |
| `init` | initialize | `sem` | semaphore |
| `io` | input/output | `settings` | user-changeable settings |
| `isr` | interrupt service routine | `str` | string (null terminated) |
| `lcd` | liquid crystal display | `sync` | synchronize |
| `led` | light-emitting diode | `temp` | temperature |
| `len` | length | `tmp` | temporary |
| `max` | maximum | `tx` | transmit |
| `mbox` | mailbox | `us` | microsecond (unit suffix) |
| `mgr` | manager | `min` | minimum |

## Appendix: Enforcement Summary

| Rule | Check |
|------|-------|
| CS-1.1, CS-9.1 language and flags | Compiler with the CS-9.1 flags |
| CS-1.2 line width | `check-rules.sh` W04 (warning) |
| CS-1.3 braces, CS-3.1 spaces, CS-3.2 alignment, CS-3.3 blank lines | Review |
| CS-1.4 parentheses | Review; compiler `-Wparentheses` |
| CS-1.6 casts | Review; compiler `-Wconversion` |
| CS-1.7, CS-8.5 `goto`, `abort`, `exit`, `setjmp`, `longjmp` | `check-rules.sh` R10, R12 |
| CS-2.1 C comment format | `check-rules.sh` R13 |
| CS-2.2 comment language and Doxygen | Review |
| CS-3.5 tabs, CS-3.6 LF and ASCII | `check-rules.sh` R01, R02, R03 |
| CS-3.3 end-of-file line, CS-9.15 header | `check-rules.sh` R08, R09 |
| CS-4.2 include guard | `check-rules.sh` R07; review |
| CS-4.3 file layout and includes | Review |
| CS-5.2 integer types | `check-rules.sh` W01 (judgment); compiler `-Wconversion` |
| CS-5.3 signed/unsigned | Compiler `-Wsign-conversion` where configured; review |
| CS-5.5, CS-9.12 packed structures and byte order | Review; `_Static_assert` |
| CS-6.1, CS-7.1 naming | `check-rules.sh` W05 (prefixes); review |
| CS-6.2 function size and parameters | Review |
| CS-8.2 else-if chains | Review |
| CS-8.3 switch default | `check-rules.sh` W02; review |
| CS-8.4 infinite loops | `check-rules.sh` R11 |
| CS-8.6 comparisons | `check-rules.sh` W06; review |
| CS-9.3 `errno`, CS-9.7 heap, logging (`printf`) | `check-rules.sh` R06, R04, R05 |
| CS-9.14 `<assert.h>` | `check-rules.sh` R10 |

/*** end of file ***/
