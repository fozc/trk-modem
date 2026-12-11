# Review Checklist

Apply each section to the Phase 0 review boundary. A checklist item is a candidate, not a finding, until it has a location, a reachable trigger and an expected-behavior source. Concurrency, state-machine, runtime-safety and test-coverage depth belong to the specialist skills in Phase 4; this list covers what they do not.

## 1. Correctness of the change

- The code does what the stated intent or requirement says, including edge values the intent implies.
- Every changed branch has a reachable caller; dead or unreachable new code is questioned.
- Removed or reordered statements do not drop a side effect that callers rely on (status update, flag clear, resource release, notification).
- Return values are checked immediately; no non-void result is ignored (`status_t`, HAL status, library return codes).
- Error paths return a specific status, leave state consistent and release only what was acquired.
- Output parameters are written on success only, or the contract states otherwise.
- Initialization order: nothing is used before its init function on every startup and re-init path.
- Units, scaling and time bases are consistent across the change (ms vs ticks, raw vs scaled values).

## 2. Contracts and compatibility

- Public API signature, semantics and documented `@return` values are unchanged, or every caller is updated and the change is approved.
- Protocol fields, byte order, lengths and timing are unchanged unless the change is about them.
- Persistent data: layout, versioning and defaults follow `.agents/project/project-overview.md` "Persistent-data layout"; no silent layout change.
- Linker, memory map, section placement and vector table are unchanged unless approved.
- Configuration and compile-time variants: every `#if` branch affected by the change still builds and behaves.
- Behavior relied on by other modules (timing, ordering, idempotence) is preserved.

## 3. Resources and bounded execution

- Every acquired resource (bus, lock, buffer, DMA channel, peripheral) is released on every path, including errors and aborts.
- Loops and waits are bounded; blocking delays are not used outside initialization (`copilot-instructions.md` "What NOT to Generate").
- No recursion, VLA, `alloca` or system-heap use; C++ allocation follows the pool contract.
- Large automatic objects, deep call chains or ISR-local buffers are questioned for stack impact.
- Watchdog refresh is not used to hide a stalled path.

## 4. Layering and hardware access

- Application and library code reach hardware only through project wrappers; no vendor HAL/LL, CMSIS register macro or peripheral register access outside the wrapper/BSP layer.
- Wrapper headers expose no vendor types and map vendor results to `status_t`.
- CubeMX-generated files are edited only between `USER CODE BEGIN/END` markers.
- No hardware detail (register, timing, clock) is introduced without a cited source; unknowns are `TODO` with a question.
- Interrupt masking does not rely on unverified kernel/RTOS helpers (see the project's port caveats).

## 5. Repository rules needing judgment

Mechanical violations come from `scripts/check-rules.sh`; confirm or dismiss each `WARN` here.

- Integer types: plain `int`/`long`/`short` only at a preserved library/HAL/public-API boundary with a proven range; otherwise fixed-width types, `size_t`, `bool` or enums.
- Signed/unsigned not mixed; unsigned constants suffixed; every cast has a comment proving the range.
- MISRA essentials: `switch` with `default`, `if ... else if` ending with `else`, no `goto` (CS-1.7), no commented-out code (`#if 0` blocks are preserved, not flagged).
- Naming: conventional, descriptive snake_case; no `g_`/`s_`/`p_` prefixes; recommended verbs from `coding-standard.instructions.md` CS-6.1; no Yoda conditions.
- Braces, spaces, alignment and blank lines per `coding-standard.instructions.md` CS-1.3 and CS-3; 4-space indentation; 120-column guide; `break` aligned with `case` (CS-8.3).
- Comments: Turkish ASCII for new/edited comments, explaining why rather than what; Doxygen on public APIs.
- File header: CS-9.15 template with the author from the project overview; `/*** end of file ***/` trailer.
- Include order: own header, project, HAL, standard; no unused includes.
- Logging: project logging module only; shell handlers use the shell output channel defined in the project overview.
- Functions at most 150 lines and 5 parameters; private functions `static`; `const` where data is read-only.

## 6. Maintainability

- The change is the smallest that achieves the intent; no unrelated formatting, renaming or refactoring mixed in.
- No new layer, global/hidden state, task, timer, queue, retry or feature flag without a demonstrated need (shared policy section 6).
- Names and comments let the next reader understand the invariant; magic numbers are named constants.
- Duplicate logic is not introduced; existing helpers are reused.
- Tests that accompany the change exercise behavior, not implementation details.
