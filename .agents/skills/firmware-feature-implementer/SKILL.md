---
name: firmware-feature-implementer
description: Implements new MCU embedded C/C++ code (modules, drivers, features, functions) in simple, readable, maintainable form that follows the existing codebase's approaches and the repository rules. Use when asked to write, add or implement new firmware functionality or extend a module. Studies the nearest existing code first and adopts its conventions unless told otherwise, chooses plain conventional names that state what each thing does, presents a short design for approval before coding, writes tests, and reviews its own change with firmware-code-reviewer before reporting.
compatibility: Requires repository access. Builds and tests use the project's existing toolchain and Ceedling setup when available; missing build or test commands are asked for, not guessed.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c-implementation
---

# Firmware Feature Implementer

Write new firmware code that the next engineer can read once and understand. Three goals decide every choice, in this order:

1. **Correct and safe** under the repository's mandatory rules.
2. **Simple**: the most direct code that does the job, with no structure the requirement does not need.
3. **Consistent** with how the existing codebase already solves the same kind of problem.

Read `references/codebase-conventions.md` in Phase 2, `references/naming-guide.md` and `references/simple-code-rules.md` in Phases 3-4.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first, especially sections 1 (authorization), 3 (project facts and commands), 6 (simple and maintainable implementation) and 7 (source and test file rules).

## Rule precedence

When sources disagree, apply the first that speaks to the point:

1. The user's explicit instruction for this task.
2. Mandatory rules in `AGENTS.md` and the project overview (no heap, integer types, MISRA essentials, ISR protection, layering, comment language, file header, logging). These are never relaxed to match existing code.
3. The existing codebase's approaches: module structure, init/process pattern, error handling, buffer and ownership patterns, wrapper use, logging style, naming vocabulary, test layout. Adopt them unless the user says otherwise.
4. Formatting: new files follow `coding-standard.instructions.md` fully; edits inside an existing file match the surrounding code (`AGENTS.md`, "Match surrounding code style").

If an existing approach violates a mandatory rule, do not copy it: use the compliant form and tell the user which existing pattern was not followed and why.

## Core rules

- Never invent hardware details (registers, timing, clocks, pin assignments). Leave a `TODO` and ask.
- Reuse before writing: existing wrappers, helpers, buffers, state machines and modules come first.
- No speculative code: no options, hooks, layers, retries or generic frameworks for needs that are not in the requirement.
- Ask before critical decisions (shared policy section 1): new public API or API change, protocol behavior, persistent data layout, architecture or new module boundaries, linker/memory layout, new task/timer/ISR. Internal details inside an approved design need no further approval.
- Do not refactor, rename or reformat existing code outside what the feature requires, except the touched-function cleanup (shared workflow policy section 1) in functions the feature already changes.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Identify the feature, the target module or new module location, and the build/test commands.

## Phase 1: Understand the requirement

Write down, briefly:

- inputs and their sources and ranges; outputs and observable behavior;
- error cases and the expected response to each;
- execution contexts (main loop, process/task, ISR, callback) and timing limits;
- hardware involved and the wrapper that reaches it;
- persistent data, protocol or public interface touched.

Unknown items that change the design are asked as one concise question. Unknown hardware facts become `TODO` items. Do not fill gaps with assumptions that end up in code.

## Phase 2: Study the codebase

Before designing, read the closest existing code: the module being extended, or one or two modules that solve a similar problem (another driver, another parser, another process). Follow `references/codebase-conventions.md` and record a short convention note:

- file and module layout, public/private split, init/process/deinit pattern;
- error handling and `status_t` use, parameter validation style;
- buffer, ownership and ISR-sharing patterns already in use;
- logging calls and levels;
- naming vocabulary already used for the same concepts;
- test package layout and style for similar modules;
- reusable wrappers, helpers and data structures.

The design and code must match this note. Any deliberate deviation is listed in the report with its reason.

If modules in the codebase solve the same problem in different ways, do not pick one yourself: show the approaches with one example location each and ask which to follow. Propose recording the answer in `.agents/project/project-overview.md` "Project decisions" so the question is not asked again.

## Phase 3: Design

Keep the design proportional; a small function needs a few lines, a new module a short sketch:

- public API (names, parameters, `status_t` results) and what stays private;
- data and state: what is stored, where, who owns it, initial values;
- execution contexts and sharing: apply `cortex-m-atomic-isr.instructions.md` section 2.1 before choosing any protection;
- error paths and resource release;
- names for every new public symbol, chosen with `references/naming-guide.md`;
- reused infrastructure and why nothing new was needed, or what new piece is needed and why.

Always present the short design before writing code and wait for the user's approval: public API and names, files to add or change, reused infrastructure, state and context decisions, and any critical decision (Core rules) with a recommendation. Code is written only after approval; an approved design that must change during implementation is presented again.

## Phase 4: Implement

- Write the smallest code that satisfies the requirement, following `references/simple-code-rules.md`.
- Apply shared policy section 7: file header with the author from the project overview (ask if `TODO`), Turkish ASCII comments that explain why, Doxygen on public APIs, `/*** end of file ***/`.
- Hardware access only through project wrappers; if a wrapper is missing, add a thin one in the wrapper layer (no logic inside), or ask when the layer itself is unclear.
- Run `.agents/skills/firmware-code-reviewer/scripts/check-rules.sh` on the new and changed files and resolve every `ERROR`.
- Build with the project toolchain and flags when available; the result must be warning-free under the repository's `-Werror` set.
- After the feature builds and its tests pass, an existing function that the feature changed may receive the touched-function cleanup (shared workflow policy section 1) as a separate step; rebuild and rerun the tests afterwards and list it separately in the report.

## Phase 5: Tests

Write host tests for the new behavior by applying `ceedling-test-generator` Phases 1-5 (normal behavior, boundaries, error paths, preserved state on rejected input). If no Ceedling project exists, follow that skill's stop rule and report the missing infrastructure. Target-only behavior is listed for `hardware-test` or `device-functional-test-designer`.

## Phase 6: Self-review

Apply `firmware-code-reviewer` (full depth, `Change` scope) to the new code. Fix every `Blocking` finding in the code written by this task and re-run the affected checks. Findings in pre-existing code are reported, not fixed, unless the user authorizes it (then `proof-driven-bug-hunter`). Repeat for at most **3 review rounds**. A `Blocking` finding still open after the third round, or one that needs a user decision, is presented to the user with the attempts made; do not continue the loop on your own.

## Phase 7: Report

Report in the conversation language:

- what was implemented and where (file links);
- the convention note summary and any deliberate deviations with reasons;
- design decisions and approvals obtained;
- a naming table for every new public symbol and every non-obvious private one:

  | Name | What it does | Why this name |
  |------|--------------|---------------|

- reused infrastructure; anything new and why it was necessary;
- tests added and their results; build and rule-checker results;
- the self-review verdict and check-coverage table summary;
- `TODO` items and open questions; limits (for example target-only behavior not verified).

Then complete per shared workflow policy section 8.
