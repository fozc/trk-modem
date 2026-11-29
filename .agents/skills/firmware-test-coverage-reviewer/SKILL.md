---
name: firmware-test-coverage-reviewer
description: Reviews MCU embedded C/C++ tests against production behavior, interfaces, risks, boundaries, failures, and configurations. Use when asked whether a module is adequately tested, to identify meaningful missing tests, weak or misleading assertions, untested error paths, and gaps across host, SIL, integration, simulator, and HIL levels. Review-only; implementation goes to ceedling-test-generator.
compatibility: Requires repository access and visibility of production code plus available test/build configuration. Coverage tools are optional; target-only gaps may require the project simulator or HIL environment.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c
---

# Firmware Test Coverage Reviewer

Evaluate whether the existing test set meaningfully covers scoped firmware behavior and risk. This skill reviews and proposes tests; it does not modify production code or add permanent tests. Requested implementation is handed to `ceedling-test-generator` (host) or `device-functional-test-designer` (device).

Read `references/audit-checklist.md` during Phases 1-2, `references/coverage-model.md` before Phase 3, and `references/report-format.md` for the report.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Core rules

- Zero confirmed gaps is a valid result.
- Review-only: do not write permanent tests or modify production code. When implementation is requested, hand confirmed gaps to `ceedling-test-generator` (host) or `device-functional-test-designer` / `hardware-test` (device) with the coverage-gap bundle (shared policy section 4.5).
- If hardware or proprietary tools are unavailable, name the exact blocker and the required `E3` evidence instead of claiming confirmation.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy.

## Phase 1: Inventory behavior and tests

For the scoped production module, identify:

- public/internal entry points and callers;
- inputs, outputs, states, invariants, error paths, timeouts, retries, concurrency, hardware boundaries, compile-time variants, and persistent data;
- existing unit, host, SIL, integration, simulator, and HIL tests;
- test doubles, stubs, fixtures, assertions, and build configurations;
- available line/branch/MC/DC reports, while treating numerical coverage as supporting evidence only.

Create a behavior-to-test matrix (columns in `references/report-format.md`). Distinguish tested behavior, indirectly tested behavior, missing behavior, and behavior requiring target/HIL.

## Phase 2: Discover gaps

Prioritize high-value gaps in manageable batches; do not manufacture gaps or stop authorized coverage at an arbitrary count. Prioritize:

1. safety/security/risk-control behavior;
2. error, timeout, recovery, reset, and power-loss paths;
3. boundaries, integer limits, malformed inputs, and state transitions;
4. ISR/DMA/concurrency and target-dependent behavior;
5. configuration and compile-time variants;
6. weak tests that execute code but cannot detect the failure.

Do not report every uncovered line. Each gap must include production location, relevant existing tests, missing scenario, failure that could escape, best test level, required controllability/observability, and priority.

## Phase 3: Prove the gap

For each candidate gap, demonstrate at least one of:

- no test maps to the behavior after repository search and matrix review;
- mutation or controlled fault is not detected by the current test;
- an existing assertion permits observably wrong output;
- an existing test never reaches the claimed branch/state/configuration;
- a target-only requirement has no HIL procedure or observable pass criterion.

Build mutants and instrumented variants only from copies under `.temp_files/` (shared policy section 5); never edit production files in the working tree.

If evidence is insufficient, mark the item `Unverified risk` (cannot be shown) or `Requirement ambiguity` (expected behavior unknown), not a confirmed `Coverage gap`.

## Phase 4: Design the missing test

For each confirmed gap specify:

- test name and level: unit, host, SIL, integration, simulator, or HIL;
- preconditions and configuration;
- input/event/fault sequence;
- expected outputs, state, timing, side effects, and persistent effects;
- stubs/fakes and their contracts;
- pass/fail assertions;
- boundary cases;
- independence and cleanup requirements;
- why this level is the least expensive valid level.

Do not add permanent tests. If implementation is requested, hand each confirmed gap to `ceedling-test-generator` with the coverage-gap bundle (shared policy section 4.5).

## Phase 5: Prioritize and report

Rank gaps by risk reduction, likelihood of regression, ability to detect real defects, implementation effort, and required equipment. Separate quick host tests from target/HIL work. List numeric coverage changes only when actual tools were run.

## Final report and task completion

Use `references/report-format.md` and shared workflow policy section 8.
