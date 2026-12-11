# AGENTS.md 

This file is the agent entry point for this repository. `CLAUDE.md` imports
it for Claude Code. Full standards live in:

- `.github/copilot-instructions.md` — embedded engineering directives
- `.github/instructions/coding-standard.instructions.md` — project C coding
  standard (derived from BARR-C:2018; rules cited as `CS-x.y`)
- `.github/instructions/cpp.instructions.md` — Embedded C++20 subset rules
- `.github/instructions/cortex-m-atomic-isr.instructions.md` — ISR/main-context
  shared state: synchronization policy (mandatory reference for ISR sharing)
- `.agents/project/project-overview.md` — product, target, toolchain, source
  tree, test infrastructure, project decisions (read before any task)
- `.agents/project/hardware-test-environment.md` — console, probe, flashing
  and on-device verification facts

Read those files when writing or reviewing C/C++ in this repo. The
non-negotiable rules are restated here so they are never missed.

## Project

Embedded firmware project. Project facts (product, MCU, toolchain, source tree)
and decisions are in `.agents/project/project-overview.md`; read it before any
task. This is a reusable structure; product, hardware, build system and
kernel/RTOS facts must be recorded there for each project, not inferred
from examples.

## Mandatory coding rules

- **No system heap** — no `malloc/calloc/realloc/free` or `alloca()`.
  Normal C++ `new/delete` and allocating STL are allowed only through a
  statically backed, fixed-capacity memory pool, following the allocation
  contract in `.github/instructions/cpp.instructions.md`. This permission
  does not establish that a pool or operator overrides already exist.
- **C11 / Embedded C++20**, warning-free under
  `-Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion -Wformat=2`.
- **Integer type policy:** use `<stdint.h>` fixed-width types
  (`uint8_t`..`uint64_t`, `int8_t`..`int64_t`) for integer data, counters,
  IDs, protocol fields, and stored values. Use `size_t` for buffer sizes,
  lengths, and array indices; `ptrdiff_t` for pointer differences; `bool`
  for Boolean state; enums for named status/state codes. `char` for text
  and `float`/`double` for required
  real-valued measurements remain allowed. Do not introduce plain
  `int`, `unsigned int`, `short`, or `long` for application data.
  Standard-library, HAL, and existing public API signatures may require
  these types: preserve their contracts and convert explicitly only at
  the boundary after proving the value range. Do not bulk-replace types
  or add casts merely to silence warnings. Format arguments must match
  the formatter's actual supported formats and expected argument types.
  **`errno` is forbidden** — use the project `status_t` enum.
- **MISRA essentials** — every `switch` has a `default`; every
  `if ... else if` ends with an `else`; no VLA, no recursion, no
  `goto` (CS-1.7), no commented-out code.
- **ISR-shared state & atomics:** follow
  `.github/instructions/cortex-m-atomic-isr.instructions.md` section 2.1:
  prove actual access paths, ownership, protocol role and existing
  protection before choosing synchronization. Use the simplest adequate
  mechanism. If all competing accesses are excluded by a short targeted
  IRQ critical section, do not add redundant atomics. Preserve the prior
  IRQ state and verify compiler/CMSIS barriers; masking one IRQ does not
  exclude other ISRs, tasks or DMA. For remaining atomic semantics, use
  C11 `<stdatomic.h>` with explicit operations and memory orders
  (`atomic_fetch_or` to set flags, `atomic_exchange` for atomic
  read-and-clear, release/acquire for publication, `relaxed` for
  independent counters). `volatile` alone is **not** a synchronization
  primitive (MMIO / simple single-writer flags, or access visibility
  under proven IRQ exclusion). Multi-field transactions use short
  critical sections; prefer the relevant IRQ over global PRIMASK when
  sufficient. Enforce lock-free for
  ISR-path atomics with
  `_Static_assert(__atomic_always_lock_free(sizeof(T), 0), ...)`
  next to the definition. Verify generated code with the actual compiler,
  version, target options and ABI; this template makes no target-specific
  lock-free or instruction-sequence claim.
  Exact-width atomic
  typedefs (`atomic_uint8_t` etc.) are C11-optional — use `_Atomic T`
  or the mandatory `atomic_uint_leastN_t`/`_fastN_t` family.
- **Coding standard** — `coding-standard.instructions.md` is the single
  detailed source for style, naming and statement rules. Key points:
  braces per CS-1.3 (single-line body: `{` at the end of the controlling
  line; multi-line body: Allman), 4 spaces, LF, no tabs, 120-column guide
  with continuation lines aligned to the first argument (CS-1.2); C files
  use only `/* */` comments (CS-2.1); `uint8_t *buffer` pointer style;
  aligned declarations, struct members, assignments and `#define` groups
  (CS-3.2); `return value;` without parentheses; conventional comparisons
  with no Yoda conditions (CS-8.6); `for (;;)` for infinite loops;
  `break` aligned with its `case` (CS-8.3); `/*** end of file ***/`
  trailer and the CS-9.15 header in new files.
- **Naming prefixes (decided 2026-08-20):** do NOT use the `g_` / `s_`
  variable prefixes or the `p_` pointer prefix — use plain descriptive
  snake_case names for globals, statics, pointers, and parameters (CS-7.1).
  The `_ptr` suffix is allowed for pointers (decided 2026-12-11), for
  example a pointer that advances through a buffer (`data_ptr`).
- **Naming discipline:** before introducing a function or variable,
  THINK FIRST and pick the widely accepted, conventional name from
  general programming practice that reads naturally in context
  (e.g. `buffer_len`, `frame_len`, `is_valid`, `has_pending`,
  `parse_frame`, `send_request`, `handle_response`). Prefer the most
  common, meaningful term; avoid invented synonyms, cute names, or
  unnecessary abbreviations. Names are written for the next reader,
  not the author.
- **Code comments:** write new or edited comments and Doxygen text in
  Turkish using ASCII characters only (e.g. `Tampon doluysa hata dondurur.`).
  Keep identifiers in English and preserve established API/protocol terms.
  Do not bulk-translate unrelated code or vendor/generated comments.
  Code remains ASCII-only; natural-language documents use Turkish characters.
- **File header author:** every new or edited C/C++ file header must use
  the author name and email defined in `.agents/project/project-overview.md`
  ("Project-specific rules"). Use the CS-9.15 header template; keep it ASCII.
- Functions <= 150 lines (decided 2026-12-11), <= 5 parameters; private functions `static`;
  include order: own header, project, HAL, standard.
- **Logging:** use the project logging module defined in the project
  overview — no bare `printf`/`sprintf`. Logging compile-time removable.

## Evidence and simplicity before implementation

- Before proposing or coding a fix, verify that the reported condition
  exists in the current code and is reachable in the actual call path.
  State the trigger and evidence (source lines, a reproduction, or tests).
  Separate confirmed behavior from assumptions and untested hardware.
- Inspect the exact versions of the existing HAL, drivers, libraries,
  and frameworks first. Check whether they already handle the condition,
  including their recovery paths, limits, and return values. Use local
  source and authoritative documentation; do not invent probabilities,
  hardware behavior, or requirements. If evidence is missing, investigate
  or report the uncertainty before designing a workaround.
- Implement only after presenting the evidence and the smallest adequate
  solution. Reuse existing infrastructure. Prefer simple control flow
  and minimal state; do not add speculative fallback algorithms, retry
  layers, background processes, resets, or abstractions without a
  demonstrated need. Complexity must have a concrete, explained benefit.
- Keep verification proportional to the change and test the actual failure
  path. These rules do not replace the user approval requirements below.
- Regression tests belong in the repository's existing test infrastructure,
  not only in temporary scripts. Exercise actual production entry points and
  observable behavior; mock hardware/transport boundaries, not the algorithm
  being verified. Include invalid-input behavior and preservation of existing
  valid state where relevant. Host tests do not prove physical timing.
- Do not create standalone evidence or acceptance report documents unless
  explicitly requested. Report changes, test results and remaining limits
  in the conversation; keep repeatable tests and usage documentation.
  An explicit deferral is not a fix. Recheck current sources before
  reopening an old finding; historical line numbers or counts are not
  current evidence.

## Repo-specific constraints

- **Project-specific rules:** file header author, logging and shell output
  channels, linker/VTOR, kernel/RTOS port caveats and persistent-data layout
  rules are in the "Project-specific rules" section of
  `.agents/project/project-overview.md`. They are mandatory.

- **Critical decisions require user approval:** never make or commit a
  decision that directly affects the user without asking first. This
  includes: git commits, git operations (push/merge/rebase/reset),
  architecture choices, API design changes, protocol behavior decisions,
  data model changes, linker/memory layout changes, and any destructive
  file operation. Present the options, state a recommendation, and wait
  for explicit approval when the decision is not already authorized.
  Existing user authorization persists; do not ask again for routine work
  within it. Read-only git inspection does not require mutation approval.
- **Layering:** Application -> Service/Driver -> HAL/HW. Direct register
  access is restricted to the project's HAL/BSP implementation.
- **Hardware access layer:** repository libraries and application code reach
  hardware only through thin project wrappers (`spi_read()`, `flash_write()`, ...);
  only those wrappers call the vendor HAL/LL or registers. Details are in
  `.github/copilot-instructions.md` (Platform-Specific Rules).
- **Generated code:** follow the generator's supported user sections.
  In CubeMX projects, edit only between `/* USER CODE BEGIN/END */` markers;
  everything else is regenerated.
- **Interrupt masking helpers:** never depend on a kernel/RTOS critical-section
  helper masking IRQs until the port is verified (see the project overview);
  use verified IRQ exclusion or appropriate atomics for ISR-shared state;
  `volatile` alone is not protection.
- Preserve code disabled with `#if 0`. Do not remove these blocks unless
  the user explicitly requests their removal. This is an exception to
  the commented-out-code cleanup rule.
- Match surrounding code style where it diverges from the coding standard;
  follow the standards fully for new files.
- When changing a module's logic, add/run the relevant tests using
  the existing infrastructure and paths described in
  `.agents/project/project-overview.md`. Use Ceedling where configured;
  use existing integration packages for applicable cross-module behavior.
  When a commit is requested, include the relevant regression tests.
- **Never invent hardware details** (registers, timing, clocks) — leave a
  `TODO` and ask.

## Existing project decisions

Current project decisions are recorded in the "Project decisions" section of
`.agents/project/project-overview.md`. Review them before changing the
affected behavior.

## Language & wording directive (docs, comments, commit messages)

- **Automatic Turkish writing skill:** for every task where Turkish text is
  written or edited — chat replies and progress updates, technical
  explanations and review reports, documentation, README text, code
  comments and Doxygen text, commit messages, UI/shell/log text and
  correspondence — read and apply
  `.agents/skills/turkish-anti-ai-skill/SKILL.md` without waiting for an
  explicit skill invocation. Follow its repo adaptation; this file takes
  precedence over conflicting style advice. This applies to newly written
  or requested text, not a bulk rewrite of existing files.

- **ASCII-only rule applies to code and code comments.** This section
  governs natural-language text the agent produces (documentation, README,
  explanations, commit messages).
- **Document creation guide:** for any technical document the agent
  writes or reformats (guides, specs, protocol docs), follow
  `.agents/skills/turkish-anti-ai-skill/references/teknik-belge-kontrolu.md`
  (section labels, "-malıdır" rule form, one rule in one place, protocol
  document skeleton) and
  `.agents/skills/turkish-anti-ai-skill/references/terminoloji-ve-belge-dili.md`
  (term choice, first-use form, abbreviations, units). If
  `.agents/project/project-overview.md` names a project document guide,
  apply it together with these references; the project guide takes
  precedence where they conflict.
- When writing Turkish text, prefer the **most common, widely-used word
  or expression** for a concept — avoid rare, dated, or overly literary
  synonyms. For example prefer "kullanici girisi" over obscure variants.
- For technical terms, keep the established **English term** (or add it in
  parentheses after the Turkish wording) so meaning is never lost:
  e.g. "bellegi tukendi (out of memory)", "gonderici (transmitter)".
  When no well-established Turkish equivalent exists, use the English
  term directly rather than a confusing literal translation.
- The goal is **semantic fidelity**: never let word choice obscure or
  change the technical meaning. If a Turkish rendering could be
  misinterpreted, state the English term alongside it.
