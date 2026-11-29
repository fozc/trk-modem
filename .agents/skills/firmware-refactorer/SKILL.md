---
name: firmware-refactorer
description: Simplifies existing MCU embedded C/C++ code without changing its behavior. Use when the user explicitly asks to refactor, simplify, clean up or restructure existing code. Pins current behavior with existing or characterization tests first, applies small behavior-preserving steps from a fixed catalog (reduce nesting, extract or inline functions, rename to conventional names, remove duplication and proven-dead code, name magic numbers), verifies build, tests and rules after every step, and reviews the result with firmware-code-reviewer. Defects found along the way are handed to proof-driven-bug-hunter, never fixed silently.
compatibility: Requires repository access and the project's build and Ceedling test setup. Without a way to build and run tests, the skill stops at a refactoring plan.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c-refactoring
---

# Firmware Refactorer

Make existing code simpler to read and maintain while every observable behavior stays exactly the same: outputs, return values, state, side effects, ordering of hardware accesses, timing class, persistent data and public interfaces.

Read `references/refactoring-catalog.md` before planning, and `.agents/skills/firmware-feature-implementer/references/codebase-conventions.md`, `naming-guide.md` and `simple-code-rules.md` for the target style.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first, especially sections 1 (authorization), 3 (project facts and commands), 5 (temporary artifacts), 6 (simplicity) and 7 (file rules).

## Core rules

- Full refactoring runs only on an explicit request with a stated scope. Inside fix and feature tasks only the touched-function cleanup (shared workflow policy section 1) is allowed, limited to the catalog steps marked "touched-function".
- Behavior is preserved. Refactoring and bug fixing are never mixed in one step or one diff.
- Every step comes from `references/refactoring-catalog.md` and respects its embedded hazards.
- No new abstraction, layer, global state, task, timer or configuration switch. The result has less structure, not different structure.
- Ask before critical decisions: public API names or signatures, file split/merge/move, persistent or protocol layout, linker placement, changes to ISR/task sharing. Internal renames and restructuring inside the scope need no further approval.
- Vendor and generated code is out of scope; edit CubeMX files only inside `USER CODE` regions. Existing `#if 0` blocks are preserved.
- Mandatory rules (`AGENTS.md`) and `coding-standard.instructions.md` apply to the result; follow the codebase's conventions unless the user says otherwise.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Confirm the files/functions in scope and the build and test commands. If the code cannot be built or tested, produce only the plan (Phases 1-3) and report the blocker.

## Phase 1: Understand the current behavior

For each function in scope record:

- callers and contexts (main loop, process/task, ISR, callback);
- inputs, outputs, return values, side effects, state and resources;
- contracts that must not change: public API, protocol, persistent data, timing assumptions, MMIO access order, ISR sharing and its protection;
- simple size measures: lines, nesting depth, parameter count, number of branches.

## Phase 2: Build the safety net

1. Run the existing tests for the scope and record the baseline result.
2. List behaviors in scope that no test checks.
3. For each unchecked behavior that a planned step could affect, add a **characterization test** by applying `ceedling-test-generator` Phases 1-5. A characterization test pins what the code does today, including odd results; its documentation block says so.
4. If current behavior looks wrong, do not change it and do not encode the bug as a requirement. Pin it with a test named and documented as current behavior, record the suspected defect, and hand it to `proof-driven-bug-hunter` with a defect bundle after the refactoring.
5. All tests must pass on the unmodified code before any refactoring step.

If no test infrastructure exists, follow the `ceedling-test-generator` stop rule and stay in plan mode.

## Phase 3: Plan

List the planned steps in order. Each step names one catalog transformation, its location, the reason (which rule or readability problem it fixes) and its hazards from the catalog. Order steps so the safest and most local come first. Present the plan when it contains a critical decision; otherwise continue.

## Phase 4: Apply step by step

For each step:

1. Apply the single transformation.
2. Build with the project toolchain and flags (warning-free).
3. Run the scope's tests and `.agents/skills/firmware-code-reviewer/scripts/check-rules.sh` on the changed files.
4. If anything fails, revert that step and either split it into smaller steps or drop it.

For pure renames and moves, compare the compiled object code of the scope before and after when the toolchain allows it (for example `objdump -d` of the `.o` files); identical code is the strongest evidence that behavior did not change.

## Phase 5: Verify equivalence

- All baseline and characterization tests pass.
- Size/map and stack-usage differences are reported when the build produces them; a material increase in stack use or code size is explained or the step is reverted.
- Hardware access order, ISR-shared accesses and critical sections are unchanged, or each change is explained and was approved.

## Phase 6: Review

Apply `firmware-code-reviewer` (full depth, `Change` scope). Fix `Blocking` findings that were introduced by the refactoring. Pre-existing defects go to the hand-off list, not into this diff.

## Phase 7: Report

Report in the conversation language:

- scope, baseline test result and characterization tests added;
- the applied steps in order, each with its catalog transformation and reason;
- steps planned but dropped, and why;
- before/after measures per function (lines, nesting depth, parameters, branches);
- naming table for every renamed symbol: old name, new name, what it does, why;
- equivalence evidence: tests, object-code comparison, size/stack deltas;
- suspected defects handed to `proof-driven-bug-hunter`;
- what was deliberately left unchanged.

Then complete per shared workflow policy section 8.
