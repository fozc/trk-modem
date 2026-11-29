# Simple Code Rules

Simple code is code a reader can follow top to bottom without jumping around or holding many things in mind. These rules apply shared workflow policy section 6 to new code. Examples follow the repository brace and comment rules.

## Structure

- One function does one job; its name says the job. Split only when a part has its own clear name and purpose, not to meet a line count.
- Validate inputs at the top with early returns; the normal path then reads without nesting.
- Keep nesting at most two levels; deeper logic moves into a named `static` function or a `switch`.
- Prefer a plain sequence of statements over callbacks, tables of function pointers or generic dispatch, unless the codebase already uses that pattern for the same problem.
- One place owns each piece of state; other code calls that owner's functions.
- Keep data in the narrowest scope: local before file `static`, file `static` before global.

## Expressions

- One idea per statement; give intermediate results a name instead of nesting calls.
- No clever bit tricks, comma operators, assignments inside conditions or chained ternaries.
- Parenthesize mixed operators; compare explicitly (`count != 0U`, `buffer == NULL`).
- Named constants for every magic number, defined next to where they are used or in the module's config header.

## Abstraction

- Do not add a layer, wrapper, manager, registry, config switch or generic container until two real uses need it.
- Do not add a parameter "for later"; add it when a caller needs it.
- Reuse existing helpers; do not write a second version of something that exists.
- A thin hardware wrapper is the exception that is always required: hardware is reached only through it.

## Errors and resources

- Return a specific `status_t`; never ignore a returned status.
- On failure, leave the module state unchanged or explicitly reset; release only what was acquired.
- Loops and waits are bounded and their bound is named.

## Comments

- Comment why, not what: constraints, units, protocol references, non-obvious ordering.
- Turkish, ASCII only; identifiers stay English.
- A function with a good name and simple body needs only its Doxygen block (public) or no comment (private).

## Example

Harder to follow:

```c
int proc(uint8_t *d, int l)
{
    if (d && l > 0 && l <= 64) {
        for (int i = 0; i < l; i++) { if (d[i] == 0xA5) { st = 1; idx = i; break; } }
        return st ? 0 : -1;
    }
    return -2;
}
```

Simple and conventional:

```c
#define FRAME_SOF        UINT8_C(0xA5)
#define MAX_FRAME_LEN    64U

/**
 * @brief Tamponda ilk cerceve baslangic baytinin konumunu bulur.
 *
 * @param[in]  buffer      Aranacak bayt dizisi.
 * @param[in]  buffer_len  Tampondaki bayt sayisi.
 * @param[out] sof_index   Bulunan baslangic baytinin konumu.
 *
 * @return Bulunursa STATUS_OK; bulunamazsa STATUS_ERROR_NOT_FOUND;
 *         parametre gecersizse STATUS_ERROR_INVALID_PARAM.
 */
status_t frame_find_sof(const uint8_t *buffer, size_t buffer_len, size_t *sof_index)
{
    if ((buffer == NULL) || (sof_index == NULL)) {
        return STATUS_ERROR_INVALID_PARAM;
    }

    if ((buffer_len == 0U) || (buffer_len > MAX_FRAME_LEN)) {
        return STATUS_ERROR_INVALID_PARAM;
    }

    for (size_t index = 0U; index < buffer_len; index++)
    {
        if (buffer[index] == FRAME_SOF)
        {
            *sof_index = index;
            return STATUS_OK;
        }
    }

    return STATUS_ERROR_NOT_FOUND;
}
```

The status names above are illustrative; use the project's existing `status_t` values.
