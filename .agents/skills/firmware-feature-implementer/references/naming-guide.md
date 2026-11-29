# Naming Guide

A name is written for the next reader. It should say plainly what the thing is or does, using the word most engineers would use first. If a reader needs the comment to understand the name, the name is wrong.

The repository's verb and variable tables are in `.github/instructions/coding-standard.instructions.md` CS-6.1 and CS-7.1; use them, do not invent synonyms.

## Steps for every new name

1. **Use the codebase's word.** If the codebase already names this concept (`frame`, `rx_buffer`, `timeout_ms`), reuse that exact word.
2. **Otherwise use the most common term** from general embedded practice: `buffer_len`, `frame_len`, `is_ready`, `has_pending`, `parse_frame`, `send_request`, `handle_response`, `retry_count`, `timeout_ms`.
3. **Say what it does, not how.** `crc16_calc()`, not `crc16_loop_table()`; `is_frame_complete`, not `flag2`.
4. **Check the read-aloud test.** `if (is_rx_complete)`, `status = uart_send(frame, frame_len);` should read as a sentence.
5. **Check for collisions** with existing names, C/C++ keywords and standard library names.

## Rules

- Functions: `module_verb_object` for public functions, `verb_object` for `static` ones. One verb per meaning across the repository (`init`/`deinit`, `start`/`stop`, `read`/`write`, `send`/`receive`, `get`/`set`, `load`/`save`).
- Variables: descriptive `snake_case`; no `g_`, `s_`, `p_` or type prefixes.
- Booleans: `is_`, `has_`, `should_`, `can_` plus a state: `is_busy`, `has_error`.
- Quantities carry their unit: `timeout_ms`, `voltage_mv`, `period_us`, `temp_centi_c`.
- Sizes and counts: `_len` or `_size` for bytes, `_count` for elements, `_index` for positions.
- Constants and macros: `UPPER_SNAKE_CASE`, with `MAX_`, `DEFAULT_`, `_MASK`, `_POS` where they apply.
- Types: `snake_case_t`; enum values `MODULE_UPPER_SNAKE`; last enumerator `_COUNT` when a count is needed.
- Abbreviations: only the accepted list in `coding-standard.instructions.md` (`buff`, `cfg`, `init`, `len`, `rx`, `tx`, ...). Never abbreviate `second`, `minute`, `hour`.
- Length: no fixed limit; as short as possible while still unambiguous in its scope. `i`/`j` only as the index of a short, simple loop (CS-7.1); a module global needs its full meaning.

## Avoid

| Avoid | Why | Prefer |
|-------|-----|--------|
| `data`, `info`, `value`, `tmp`, `buf` alone | Says nothing | `rx_frame`, `sample_count`, `rx_buffer` |
| `flag`, `flag2`, `mode2` | Meaning hidden | `is_tx_done`, `alarm_state` |
| `manager`, `handler` for non-callbacks, `helper`, `util` | Vague role | Name the job: `settings_save()` |
| `do_`, `process2`, `handle_stuff` | Vague verb | `parse_frame()`, `send_response()` |
| Synonym mixing (`load`/`restore`, `send`/`transmit`) | Two words, one meaning | The repository's verb |
| Invented or literary words | Reader must guess | The common engineering term |
| Negative booleans (`is_not_ready`) | Double negation in conditions | `is_ready` |
| Numbers in names (`array16`, `crc2`) | Hidden meaning | `received_crc`, `calculated_crc` |

## Reporting names

For every new public symbol and every private name whose meaning is not obvious, add a row to the report's naming table: the name, what it does in one plain sentence, and why this word was chosen (codebase vocabulary, BARR-C table, or common term).
