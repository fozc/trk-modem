---
name: ceedling-test-generator
description: Designs, generates, and verifies evidence-based Ceedling unit and regression tests for MCU embedded C/C++ using the repository's existing Unity and CMock setup. Use when tests must be written for a module, after test-gap analysis, or for a confirmed defect's regression test, to create meaningful tests grounded in reachable production flows, boundaries, contracts, and actual code behavior without modifying production code by default.
compatibility: Requires repository access and an existing or explicitly approved Ceedling environment. Uses the repository's Ceedling, Unity, CMock, compiler, project.yml, test conventions, and commands. Target-only behavior may require SIL, simulator, or HIL instead of a host unit test.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c-testing
---

# Ceedling Test Generator

Create meaningful Ceedling tests from actual repository behavior, confirmed defects, requirements, and evidence-backed coverage gaps. Do not generate tests solely to increase line coverage.

Supported modes:

```text
MODE: plan | generate | generate-and-verify
```

Default mode is `generate-and-verify`. A test-only request does not authorize production changes. If the current task already includes a production fix, that authorization carries through the proof/fix/test workflow without a separate request.

Read:

- `references/test-design-checklist.md`
- `references/ceedling-cmock-guidance.md`
- `references/report-format.md`

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Core rules

- Use the existing `project.yml`, test directory layout, naming, helper, compiler, defines, plugins, and command conventions.
- Do not create a second Ceedling project when one already exists.
- Do not add or upgrade Ceedling, Unity, CMock, Ruby gems, plugins, or other dependencies without explicit permission.
- Do not add `#ifdef UNIT_TEST`, expose static functions, remove `const`, or change production visibility merely to make testing easier.
- Do not rewrite the production algorithm inside the test.
- Mock only external boundaries whose contracts are established in the repository.
- Do not mock the behavior under test or every dependency by default.
- Do not change an expected result to match an existing bug.
- Preserve existing tests and user changes.
- Store exploratory harnesses, logs, and temporary mutations under `.temp_files/`; permanent test files belong in the repository's established test path only in `generate` or `generate-and-verify` mode.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy.

## Phase 1: Discover the Ceedling environment

Record:

- Ceedling version and invocation method;
- `project.yml` location and relevant `:paths`, `:defines`, `:project`, `:unity`, `:cmock`, `:plugins`, and tool settings;
- source, include, test, support, generated-mock, and build paths;
- Unity/CMock conventions, helper assertions, fixture style, and naming;
- focused-test and full-suite commands;
- coverage command/plugin if already configured;
- host compiler and target differences relevant to the proposed tests.

Run no test until the command and configuration are understood. Do not edit `project.yml` unless explicitly requested and necessary.

If no Ceedling project (`project.yml`) is found for the scope, or the test commands are `TODO` and cannot be derived from the repository (shared policy section 3), report it and continue only in `plan` mode. Do not scaffold a new Ceedling project without explicit approval.

## Phase 2: Establish the production contract and flow

For each requested scenario, trace:

- public entry point and real callers;
- input origin, validation, reachable values, and configuration;
- state and preconditions;
- dependencies and side effects;
- return values, output parameters, callbacks, persistent effects, and error propagation;
- existing tests covering the same path;
- expected behavior source: requirement, API contract, existing verified behavior, confirmed fix, or invariant.

Produce a compact production-flow trace. If expected behavior cannot be established, report `Requirement ambiguity` and do not generate that test.

## Phase 3: Select high-value tests

Prioritize:

1. permanent regression for a confirmed defect;
2. safety/security/risk-control behavior;
3. reachable boundaries and malformed external input;
4. error, timeout, retry, abort, reset, and recovery paths;
5. state transitions and side effects;
6. normal behavior needed to anchor adjacent edge cases.

### Test levels in Ceedling

For an authorized production change, cover each changed behavior at every level it affects. For a coverage-gap request, use the level recommended in the gap bundle unless the evidence shows a different level is needed. Write only host-level tests here; SIL, simulator and HIL work goes to `device-functional-test-designer` or `hardware-test`.

1. **Unit:** one module through its public API; collaborators replaced at their established contract.
2. **Algorithm:** the computation over realistic input sequences, not a single call. Examples: filter or average over a sample stream including fill-up and wrap, CRC against known vectors, a state machine over complete event sequences (enter, stay, leave, return) and every forbidden transition. Expected values come from the requirement, a standard, published test vectors or a documented hand calculation; never from re-implementing the algorithm in the test.
3. **Flow:** real collaborating modules linked together and driven through the real entry points (for example ISR handler, main-loop process and command parser). Replace only hardware, HAL, time and persistent-storage boundaries with mocks or fakes. Assert the end-to-end observable result, for example: received frame -> settings updated -> alarm state changed -> response frame built.

For an authorized production change, unit tests are required for every changed module. Algorithm tests are required when the change affects a computation or state machine. Flow tests are required when the change affects data or control passing between modules. Place flow tests where the repository convention puts integration tests. If no integration location exists, propose one and ask the user before creating it (a new test layout is a structural decision). In Ceedling, including a real module header (without the `mock_` prefix) links that module's source; use version-specific directives only after checking the installed Ceedling version.

### Edge cases

For every selected behavior, walk through these categories and add a test for each case that is reachable on the real path. In the report, list the categories skipped and why (unreachable, not applicable, already covered by a named test):

- empty / zero, one element, exact capacity, capacity + 1 (first rejected value);
- type and contract minimum / maximum, negative values, zero crossing;
- wrap-around of indices, tick counters and sequence numbers;
- threshold and hysteresis values exactly at the boundary and one step on each side;
- partial, truncated, oversized, duplicated and out-of-order input;
- repeated calls, call before init, call after an error, re-init after use;
- failure injected at each step of a multi-step operation, then the next valid request;
- persistent data that is blank, corrupted (bad CRC / length) or from an older layout.

These cases follow the "No artificial scenarios" rule: an edge case that no real caller, input or schedule can produce is not added.

Reject impossible, duplicate, already-covered, target-only, or assertion-free scenarios. Host unit tests must not claim to verify real ISR timing, DMA/cache behavior, MMIO semantics, watchdog reset, power interruption, or target ABI unless the repository provides an applicable simulation layer.

For each selected test record:

```text
ID
production path and symbols
real entry/call flow
scenario and preconditions
input/event/fault sequence
expected behavior and source
mocks/fakes and contract basis
assertions and observable side effects
adjacent boundary cases
test level: Host | SIL | Simulator | HIL
test scope: Unit | Algorithm | Flow
edge-case categories covered and skipped (with reason)
reason this test is necessary and non-duplicate
```

## Phase 4: Implement according to mode

### Plan

Return the evidence-backed design only. Create no permanent files and run no tests.

### Generate

Create or minimally update test/support files following repository conventions. Respect an explicit generate-only/no-run request; otherwise routine compilation and verification within the task need no renewed permission.

### Generate and verify

Create or minimally update tests, then:

1. run the focused test file;
2. correct only test-side compile, fixture, include, mock, or assertion issues;
3. run relevant module/integration checks required by the change and repository rules; run the full suite when requested, required by the standard workflow, or justified by cross-module risk;
4. run configured coverage only when requested or already part of the standard command;
5. capture exact commands and actual outputs.

If a new test exposes a production defect, do not weaken it. When the task already authorizes that production fix, continue with the proof-driven workflow and re-check the evidence. For a test-only task, report the defect and required production scope instead of changing it without authorization.

### Test documentation

New test and support files follow shared policy section 7: CS-9.15 header (`coding-standard.instructions.md`) with the author from `.agents/project/project-overview.md` (ask if it is `TODO`) and the `/*** end of file ***/` trailer.

Every permanent test function must be readable without the generation report. Write the notes in Turkish with ASCII characters only, following the repository comment rules.

Place a Doxygen block directly above each test function:

```c
/**
 * @brief LEN alani tampon kapasitesini asan cerceve reddedilir.
 *
 * On kosul: Parser bos durumda, gecerli esik ayari yuklu.
 * Yontem:   Kapasitenin bir fazlasi LEN degerli cerceve parser'a
 *           bayt bayt verilir.
 * Beklenen: STATUS_ERROR_INVALID_PARAM doner, tampon disina yazilmaz,
 *           mevcut esik ayari degismez.
 * Kaynak:   <gereksinim, API sozlesmesi veya bulgu ID>
 */
```

- `@brief` states the behavior under test, not the function name.
- `On kosul` lists only state that matters for the result.
- `Yontem` states the input or event sequence and why it reaches the path.
- `Beklenen` lists every asserted output: return value, state, output buffer, side effect, preserved state.
- `Kaynak` names the expected-behavior source from Phase 2. A test without a source is not generated.

Inside the test body, add short comments only where the reason is not visible from the code:

- why an input value was chosen (boundary, first rejected value, wrap point);
- what a fake or mock stands for and which contract it models;
- before a key assertion, what must hold and why it matters (for example, that rejected input must not overwrite valid state).

Do not comment every line or restate an assertion in words. Keep the notes consistent with the assertions; a note that describes behavior the test does not check is a defect.

## Phase 5: Test quality checks

Before retaining a generated test, confirm:

- it fails for the intended representative defect or mutation when safe and practical;
- it passes for the repository-defined expected behavior;
- assertions cover outputs, state, side effects, and important interactions;
- the documentation block exists and its expected results match the assertions;
- setup and teardown leave no hidden inter-test dependency;
- mocks implement real contracts and do not bypass the tested behavior;
- strict call ordering is used only when ordering is a real contract;
- pointer parameters are checked by meaningful content when required;
- the test is deterministic and has a clear failure message;
- target-only behavior is clearly excluded or assigned to SIL/HIL.

Mutation checks use a copy of the production source under `.temp_files/` (shared policy section 5); never edit production files in the working tree.

## Phase 6: Report and task completion

Use `references/report-format.md` as an evidence-field guide. Summarize test changes and any production fix included in the existing authorization; link files and provide full diffs when requested.

Then complete per shared workflow policy section 8.
