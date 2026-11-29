---
name: device-functional-test-designer
description: Scans MCU embedded-firmware codebases and derives evidence-based, operator-facing functional test checklists to be executed on the real device. Use when a device test checklist, acceptance test plan or device-level gap analysis is requested, to convert reachable user, service, communication, sensor, actuator, alarm, interlock, fault, recovery, initialization, and power-cycle flows into structured tests with hierarchical preconditions, numbered actions, numbered expected results, explicit acceptance criteria, evidence fields, and technical traceability.
compatibility: Requires repository access. Better results are obtained when requirements, risk controls, user manuals, interface specifications, hardware variants, existing checklists, and device test capabilities are available. The skill designs device tests but does not claim that physical tests were executed.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-device-functional-testing
---

# Device Functional Test Designer

Analyze an MCU embedded-firmware codebase and derive functional test checklists that a tester can execute directly on the physical device.

The primary output is an **operator-facing checklist**, not a source-code review report. Code analysis and traceability remain available in a separate technical appendix.

Every test must guide a tester who did not write the firmware by stating:

1. applicable preconditions;
2. numbered actions to perform;
3. numbered expected results;
4. explicit acceptance criteria;
5. evidence or observation to record.

Read each reference when entering the phase that uses it:

- Phase 2: `references/functional-flow-analysis.md`
- Phase 3: `references/precondition-model.md`
- Phase 4: `references/test-derivation-rules.md`, `references/safety-and-feasibility.md`
- Phase 5 and report: `references/report-format.md` (single checklist schema), `assets/checklist-template.md`

Not in scope: host unit tests (`ceedling-test-generator`) and running tests, flashing or capturing logs on the device (`hardware-test`).

### Checklist language

Write the checklist in the conversation language. IDs (`GP-`, `FGP-`, `TP-`, `DFT-`) and result values stay as defined in `references/report-format.md`; field labels may be translated consistently. Turkish checklists are documents, not code: use Turkish characters and follow `.agents/skills/turkish-anti-ai-skill/references/teknik-belge-kontrolu.md`.

## Supported modes

```text
MODE: inventory | generate-checklist | update-existing-checklist | gap-analysis
```

Default mode: `generate-checklist`.

- `inventory`: Extract product variants, observable functions, device flows, interlocks, alarms, faults, and recovery paths. Do not generate the final checklist.
- `generate-checklist`: Generate a new operator-facing device functional test checklist.
- `update-existing-checklist`: Compare an existing checklist with the codebase and minimally add, revise, merge, or retire items with evidence.
- `gap-analysis`: Map current tests to actual device behavior and report missing, duplicate, unreachable, obsolete, or insufficient tests without rewriting the checklist.

## Shared workflow policy

Apply `.agents/skills/_shared/workflow-policy.md` sections 1 (authorization), 3 (project facts), 4.4 (classifications and severity), 4.5 (handoff bundles) and 8 (completion). This skill designs device tests only: it never modifies production code and never runs physical tests. Coverage gaps handed over from `firmware-test-coverage-reviewer` arrive as coverage-gap bundles and are re-checked against the repository.

## Codebase-Grounded Evidence Policy

Apply this policy to every test, precondition, expected result, recommendation, and exclusion.

### Required evidence chain

```text
Repository or requirement fact
-> reachable user/device input
-> firmware entry point
-> call, state, data, and ownership flow
-> guard, validation, interlock, or fault detection
-> physical output, status, alarm, response, or safe-state behavior
-> device-level observation and acceptance criterion
```

For every retained test:

- cite exact paths, symbols, and line ranges;
- identify real entry points, callers, ISRs, callbacks, tasks, messages, and state transitions;
- establish input ranges, state conditions, timing values, variants, and feature flags from repository or approved documents;
- identify the source of expected behavior;
- distinguish repository facts, documented requirements, assumptions, and unavailable hardware evidence;
- show why the scenario is reachable and meaningful on the actual product;
- avoid rewording source patterns as tests without reconstructing the device flow.

### Evidence levels

- `E0 - Observation`: a source pattern only; insufficient for a checklist item.
- `E1 - Codebase trace`: a reachable flow and observable device behavior are established.
- `E2 - Executed host/SIL evidence`: supporting software behavior is reproduced using the actual implementation.
- `E3 - Device/Simulator/HIL evidence`: target-dependent behavior is observed on the device, simulator, or HIL.

A checklist may be designed from E1 evidence, but it must not claim the physical test has passed. Target behavior that cannot be established must be marked for device verification, HIL, or requirement clarification.

### No artificial or redundant tests

Do not generate:

- code paths unreachable from a real device input or approved service path;
- values impossible under types, callers, configuration, protocol, calibration, or earlier validation;
- state transitions unavailable from a real initial state and event sequence;
- interrupt or DMA schedules impossible under actual priorities and masking;
- features absent from the selected product or hardware variant;
- tests for non-installed displays, wireless controls, accessories, sensors, actuators, or interfaces;
- duplicate tests with the same preconditions, action, expected behavior, and root flow;
- generic statements such as `device shall work correctly`;
- timing, tolerance, cycle count, or electrical limits without an identified source;
- fault injections outside the approved product fault model;
- tests whose primary purpose is line or branch coverage;
- tests for purely internal implementation details with no device-observable behavior.

If expected behavior or safe execution cannot be established, classify as `Requirement ambiguity`, `Product-variant ambiguity`, `Unverified device behavior`, or `Safety review required`. Do not invent a test result.

## Phase 0: Scope, source, and output gate

Resolve the requested product/module from the conversation and repository. Whole-product requests are valid; divide them into bounded functional groups without requiring the user to choose the same scope again.

Acceptable scope examples:

```text
SCOPE: Src/motion/ Inc/motion/ Src/remote/
SCOPE: entire product, inventory only
SCOPE: existing checklist + changed modules since release X
```

Record available evidence sources:

- source and headers;
- build configuration and feature flags;
- hardware/product variant definitions;
- requirements and risk controls;
- user/service manuals;
- protocol/interface documents;
- existing checklist and prior test evidence.

If the product or variant remains materially ambiguous after a shallow functional map, ask one concise question with only the relevant alternatives. Otherwise state the inferred scope and continue. Do not require a fixed candidate count or a new turn between functional groups.

Do not run physical tests or claim device observations.

## Phase 1: Product variant gate

Before deriving tests, read `.agents/project/project-overview.md` (Product: variants and out-of-scope features) and `.agents/project/hardware-test-environment.md` (Console tests, Verification markers) for recorded variants, console commands and observable markers; treat `TODO` values as unknown. Then establish:

- product and model;
- hardware revision;
- firmware version/configuration;
- enabled and disabled feature flags;
- installed controls, displays, communication interfaces, sensors, actuators, alarms, and accessories;
- manual, service, manufacturing, or diagnostic modes;
- supported power sources and startup modes;
- unavailable or optional equipment.

Create a feature-presence matrix. If a variant is unknown, do not assume the feature exists. Mark variant-dependent tests explicitly or request clarification.

## Phase 2: Functional inventory

Build an inventory of device-observable functions:

- user controls and commands;
- service/diagnostic operations;
- communication commands and responses;
- initialization and startup behavior;
- operating states and state transitions;
- actuator outputs and feedback;
- sensor inputs and plausibility checks;
- interlocks, limits, and command rejection;
- alarms, indicators, logs, and status reporting;
- timeouts, retries, abort, and cancellation;
- fault detection and safe-state behavior;
- recovery, reconnection, reset, and power-cycle behavior;
- persistent settings, calibration, and stored state.

For each function, reconstruct:

```text
Device input
-> firmware entry point
-> processing and validation
-> state/guard/interlock
-> driver or actuator command
-> feedback/completion/fault
-> device-observable result
```

Use `references/functional-flow-analysis.md`.

## Phase 3: Build hierarchical preconditions

Do not duplicate common preconditions in every test.

Categorize preconditions into exactly three levels:

1. **Global Preconditions (`GP-xxx`)**
   - Apply broadly across the document or product test session.
   - Examples: approved firmware loaded, hardware revision identified, device safely powered, test area clear, required calibration complete.

2. **Feature-Group Preconditions (`FGP-<GROUP>-xxx`)**
   - Apply to one functional group such as movement, communication, alarm, power, calibration, or service.
   - Examples: movement path clear, communication tool connected, alarm memory cleared.

3. **Test-Specific Preconditions (`TP-<TEST-ID>-xx`)**
   - Apply only to one test and cannot be represented correctly at a higher level.
   - Examples: upper-limit input active, device at a defined state, a particular fault safely injected.

Ordering, override (`Overrides GP-xxx`), deduplication and contradiction rules are defined in `references/precondition-model.md`; apply them to every test.


## Phase 4: Derive device tests

Derive only meaningful, reachable device tests. Prioritize:

1. normal user-visible functions;
2. limits and interlocks;
3. alarms and safe-state behavior;
4. fault detection and controlled recovery;
5. communication loss and restoration;
6. reset, startup, and power-cycle behavior;
7. persistent settings and calibration;
8. adjacent boundaries around confirmed defects or risk controls;
9. endurance/repetition only when a requirement, use profile, prior defect, counter, queue, resource, or wear risk justifies it.

For every candidate test, determine:

- actual device action available to the tester;
- equipment or fixture required;
- safe method for creating the condition;
- observable outputs;
- measurable acceptance criteria;
- cleanup and post-test device state;
- manual, semi-automatic, automatable, or HIL-required classification.

Use `references/test-derivation-rules.md` and `references/safety-and-feasibility.md`.

## Phase 5: Create the operator-facing checklist

Each test uses the checklist schema in `references/report-format.md` (single owner of field names): ID, category, title, applicable variant, referenced preconditions, overrides, test-specific preconditions, required equipment, execution type (`Manual | Semi-automatic | Automatable | HIL required`), safety classification, numbered actions, numbered expected results, acceptance criteria, result, evidence, post-test state.

### Action and expected-result alignment

- Number actions sequentially.
- Number expected results so critical results clearly map to the corresponding action.
- If one action has multiple observable results, use identifiers such as `2.1`, `2.2`.
- Do not combine several independent operations into one ambiguous step.
- Use commands that a tester can execute without reading source code.
- Use observable language: movement, output, alarm, indicator, response, state, measured value, log, or safe-state transition.
- Do not expose internal function names in the operator instructions.

### Acceptance criteria

Acceptance criteria must be explicit and observable. Avoid:

```text
Device works correctly.
Result is normal.
No problem occurs.
```

Prefer:

```text
Only the selected axis moves.
No movement command is applied while the upper limit is active.
The defined alarm becomes active and the actuator output is disabled.
The stale command is not executed after reconnection.
```

Use numeric timing, tolerance, force, position, voltage, current, or repetition values only when a source is cited. Otherwise mark the value as `Requirement clarification required`.

## Phase 6: Feasibility, safety, and deduplication review

Before retaining a test:

- verify variant applicability;
- verify the test can be executed on the physical device;
- verify the condition can be created safely;
- verify the expected result is observable with available equipment;
- merge duplicate tests;
- remove internal-only scenarios;
- separate HIL-required behavior from manual device tests;
- mark destructive or hazardous fault injection as `Safety review required`;
- ensure test-specific conditions do not contradict global/group conditions;
- add a post-test restoration step where needed.

## Phase 7: Technical traceability appendix

Keep code details out of the operator-facing checklist. Provide a separate traceability record for each test ID:

```text
Test ID
source files and line ranges
functions and symbols
entry point
reachable call/state/data flow
guards and interlocks
expected behavior source
requirement/risk references
evidence level
assumptions and unknowns
excluded duplicate/unreachable scenarios
```

This appendix allows engineering review without making the operational checklist difficult to follow.

### Implementation recommendations

If analysis reveals that device testability or observability would benefit from a code change, recommend only the smallest maintainable change. Do not redesign production architecture merely to simplify a test. Prefer existing diagnostics, status interfaces, logging, and service paths. Clearly separate required product corrections from optional testability improvements, and hand production changes to `proof-driven-bug-hunter` for proof and minimal implementation.

## Phase 8: Coverage and gap report

Report:

- functional inventory coverage;
- tests by category and execution type;
- functions excluded and reason;
- requirement and variant ambiguities;
- behavior requiring dedicated fixtures, automation, HIL, or safety approval;
- existing tests merged, revised, or retired in update mode;
- code paths with no safe or observable device-level test.

## Phase 9: Complete the requested workflow

Do not claim execution without actual device/HIL evidence; identify whether it was supplied or generated in this run. Checklist generation does not itself authorize production changes or physical tests. Continue separately authorized steps under the relevant workflow, respecting hardware permissions.

Then complete per shared workflow policy section 8.
