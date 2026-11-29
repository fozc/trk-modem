# Shared Skill Workflow Policy

Common workflow rules for the repository's embedded audit, proof and test skills. Each `SKILL.md` that links here applies this file before its own phases. Skill-specific rules may be stricter; they must not weaken this policy, `AGENTS.md` or `.github/copilot-instructions.md`.

This file is the single owner of the rules below. Do not copy them back into individual skills.

## 1. Task intent and authorization

Resolve scope and mode from the full conversation, selected files and repository context; literal `SCOPE:` or `MODE:` fields are optional. Review requests are review-only by default. Existing instructions to fix, test or commit remain valid across phases and skill handoffs; no separate turn or renewed permission is required for the same authorized work.

Follow `AGENTS.md`, current repository decisions and explicit exclusions. Routine verification and directly required regression tests may proceed within the authorized task. A genuinely new architecture, API, protocol, persistent-data, test-layout or hardware decision still needs the applicable approval. Ask only about a material unresolved choice and continue independent work while waiting. A skill handoff continues the workflow; it does not automatically spawn another agent.

### Production-code edit ownership

- Review-only skills (`firmware-code-reviewer`, `state-machine-auditor`, `concurrency-isr-auditor`, `embedded-c-runtime-safety-auditor`, `firmware-test-coverage-reviewer`, `protocol-conformance-auditor`, `fault-handling-auditor`, `firmware-resource-analyzer`, `bootloader-security-auditor`) never modify production code unless the user explicitly asked that skill to fix. Without that authorization they stop after proof and hand confirmed findings to `proof-driven-bug-hunter` with the evidence bundle in section 4.5.
- `proof-driven-bug-hunter` is the default skill for production fixes.
- `firmware-feature-implementer` writes new production code for an authorized feature task and may fix its own new code after self-review; changes to pre-existing code outside the feature go to `proof-driven-bug-hunter`.
- `persistent-data-change` changes stored-record layouts and their load/save code only after the user approves its design.
- `firmware-refactorer` changes existing production code on an explicit refactoring request and only with behavior-preserving steps; it never fixes defects in the same diff.
- **Touched-function cleanup:** `firmware-feature-implementer` and `proof-driven-bug-hunter` may simplify a function they already change, using only the small steps marked "touched-function" in `.agents/skills/firmware-refactorer/references/refactoring-catalog.md`. The cleanup is a separate step applied after the fix or feature is verified, is re-verified with the same build and tests, never touches MMIO or ISR-shared accesses, and is listed separately in the report. Functions that are not otherwise changed are not cleaned up.
- Permanent host tests are written by `ceedling-test-generator` rules (section 7), whichever skill triggers them.

## 2. Scope resolution (Phase 0)

Infer concrete paths and the requested behavior from the conversation and repository. State a useful assumption and proceed when the target is clear; do not ask the user to choose files already identifiable from a module name, diff or prior finding.

An explicit whole-repository request is valid scope. Map it into bounded module passes, prioritize exposed/high-risk paths and continue through the authorized coverage; do not treat broad scope as missing or imply complete coverage after only one pass.

If materially different targets remain plausible after a shallow map, ask one concise clarification. Offer only the relevant choices, with no fixed option count or waiting phrase. Do not make dependent production changes while that choice is unresolved; continue independent read-only work.

Keep changes within the authorized behavior and explicit exclusions. Directly required callers and regression tests belong to a behavior-level fix unless the user restricted the file set. A genuinely new behavior or excluded-file change must be explained and approved; do not silently broaden scope.

### Language scope

The skills cover C11 and the Embedded C++20 subset. For C++ sources, additionally apply `.github/instructions/cpp.instructions.md` (pool allocation contract, placement-new lifetime, `-fno-exceptions`/`-fno-rtti`, `-fno-threadsafe-statics`, `std::optional::value()` ban). Report when a C-specific check does not apply to a C++ construct instead of forcing it.

## 3. Project facts, build and test commands

1. Read `.agents/project/project-overview.md` first (Target, Toolchain and build, Test infrastructure, Project-specific rules, Project decisions). For target work also read `.agents/project/hardware-test-environment.md`.
2. If a needed value is `TODO`, derive it from the repository's own build files (`.cproject`, `Makefile`, `project.yml`, scripts, CI configuration) and state the source.
3. If it is still ambiguous, ask. Never guess compiler flags, target options, test commands, addresses or hardware facts.
4. A missing value blocks only the steps that depend on it; continue independent read-only work.

## 4. Codebase-grounded evidence

Apply this section to every analysis, recommendation, finding, generated test and code change.

### 4.1 Evidence chain

A confirmed claim must include a traceable chain:

```text
Repository fact
-> reachable code path or execution flow
-> trigger and preconditions
-> observed or deterministically derived behavior
-> user/system impact
-> verification method and actual result
```

For every finding or test scenario:

- cite exact file paths, symbols, and line ranges;
- identify entry points and callers that make the path reachable;
- trace relevant calls, callbacks, ISR/task transitions, state transitions, data ownership, and error propagation;
- establish inputs and ranges from code, configuration, interfaces, tests, protocol definitions, linker data, or documented requirements;
- distinguish repository facts from assumptions and external hardware requirements;
- show why the behavior matters in the actual codebase, not merely in generic C theory;
- prefer repository build/test commands and the actual implementation over rewritten examples;
- record exact commands, configurations, tools, and actual outputs used as evidence.

### 4.2 Reachability and flow requirements

Do not create a finding or test merely because a suspicious pattern exists. Before retaining it, answer:

1. Where does the value, event, state, or pointer originate?
2. Which real entry point, caller, ISR, callback, task, or message reaches it?
3. Which validation, guard, conversion, state transition, or ownership transfer occurs on the path?
4. Under which build flags, target configuration, state, timing, or hardware condition is the path active?
5. What observable behavior or violated invariant results?
6. Which existing test, requirement, interface contract, or code invariant defines the expected behavior?

If reachability or expected behavior cannot be established, classify the item as `Unverified risk` or `Requirement ambiguity`. Do not report it as a confirmed defect and do not generate a permanent regression test for it.

### 4.3 No artificial scenarios

Do not create unnecessary, impossible, duplicate, or low-value scenarios. Exclude:

- inputs rejected by earlier validated layers unless bypass is itself reachable;
- values impossible under declared types, protocol limits, configuration, or caller contracts;
- concurrency schedules impossible under actual priorities and interrupt masking;
- state transitions unavailable from any real initial state and event sequence;
- target behaviors inferred only from a dissimilar host ABI;
- duplicated findings with the same root cause and impact;
- tests that only increase coverage without checking meaningful behavior;
- mocks that bypass the logic or contract being tested;
- fault cases outside the product's defined operating or fault model unless robustness requirements explicitly include them.

Boundary and fault scenarios are valid only when tied to a real interface boundary, requirement, prior defect, safety control, parser contract, hardware behavior, or reachable error path.

### 4.4 Evidence levels and classifications

Label evidence explicitly:

- `E0 - Observation`: source pattern only; not a finding.
- `E1 - Codebase trace`: reachable path and violated invariant established from repository evidence.
- `E2 - Executed host/SIL evidence`: actual implementation reproduced with repository toolchain or applicable harness.
- `E3 - Target/simulator/HIL evidence`: target-dependent behavior reproduced with captured output or trace.

A functional defect normally requires at least `E2`. A deterministic compiler/linker/map/assembly result produced with the project toolchain counts as `E2` when it directly establishes the failure (for example a generated library call in an ISR path or a map-file overflow). Target-dependent claims require `E3` or must remain unverified.

Use one classification vocabulary across skills:

| Classification | Meaning |
|----------------|---------|
| `Candidate` | Pre-proof item under investigation; never appears as a final result. |
| `Confirmed defect` | Reachable, expected behavior sourced, failure shown at the required evidence level. |
| `Unverified risk` | Plausible and reachable, but required evidence (often target) is unavailable. |
| `Requirement ambiguity` | Behavior is reachable but the expected behavior has no authoritative source. |
| `Improvement` | No defect; a maintainability, robustness or performance change with a stated benefit. |
| `Coverage gap` | Real, reachable behavior or risk not checked by any existing test (coverage skills only). |

Skills may refine these (for example `Bug`/`Performance` as kinds of `Confirmed defect`) but must map back to this table.

Severity (one scale for every skill):

- **Critical:** reachable condition that can directly cause uncontrolled hazardous behavior, defeat a critical security boundary, irrecoverably corrupt executable or persistent state, or prevent a required safety control with no effective mitigation.
- **High:** major loss of function, repeatable crash/reset/deadlock, substantial data corruption, security-relevant bypass, or unsafe output under realistic conditions.
- **Medium:** bounded or recoverable incorrect behavior, intermittent communication/state corruption, meaningful resource or timing violation, or a failure that needs specific but realistic conditions.
- **Low:** limited-impact failure, narrow edge case, misleading diagnostic, or a preventive improvement with low operational consequence.

Always state the demonstrated effect, trigger and reachability, affected contexts or callers, detection/containment/recovery, and assumptions. Never raise severity solely because of the product domain; if no hazard analysis is available, say so.

### 4.5 Handoff bundles

Defect handoff (to `proof-driven-bug-hunter` or between auditors):

```text
ID
classification and evidence level
exact paths and symbols
entry point and reachable call/flow trace
trigger and preconditions
expected behavior and its source
actual behavior
impact
assumptions and unknowns
proof command/procedure and output
recommended next skill/action
```

Coverage-gap handoff (to `ceedling-test-generator`, `device-functional-test-designer` or `hardware-test`):

```text
ID
production location (paths, symbols, lines)
existing tests checked and why they miss the behavior
missing scenario and its preconditions
failure that could escape today
recommended test level and why
controllability/observability at that level
expected behavior and its source
```

The receiving skill must re-check the bundle against the current repository state. It must not inherit the prior conclusion as truth.

## 5. Temporary artifacts and mutations

- Store harnesses, scripts, stubs, logs, traces, preprocessor output, assembly, maps and measurements under repository-root `.temp_files/`.
- Never mutate production files in the working tree for proof, mutation testing or instrumentation. Build mutants and instrumented variants from copies under `.temp_files/` and point the build at the copy.
- Record repository status before any edit and preserve pre-existing user changes.
- Do not delete `.temp_files/` or its contents unless the user asks.

## 6. Simple and maintainable implementation

Apply this section whenever proposing or implementing production code, test code, fixtures, scripts, mocks, or configuration changes.

### 6.1 Preferred solution

Choose the smallest complete solution that fixes the proven root cause and remains understandable to the next maintainer. Prefer, in order:

1. correction of the existing local logic;
2. reuse of an established project abstraction or helper;
3. one small, clearly named helper when it removes real duplication or clarifies an invariant;
4. a broader structural change only when the local alternatives cannot correctly satisfy the proven behavior.

### 6.2 Required qualities

The implementation must be:

- minimal and directly traceable to a confirmed finding or approved test requirement;
- explicit about ownership, state, bounds, units, error handling, and side effects;
- consistent with existing project architecture, naming, control flow, build system, and language standard;
- deterministic and bounded for MCU execution;
- easy to review, test, revert, and maintain;
- free from unrelated formatting, renaming, cleanup, or opportunistic refactoring (the touched-function cleanup in section 1 is the only exception).

### 6.3 Avoid unnecessary complexity

Do not introduce, unless the evidence proves they are necessary:

- new layers, frameworks, managers, factories, generic containers, callback registries, or abstraction hierarchies;
- new global state, hidden state, dynamic allocation, background tasks, timers, queues, or configuration switches;
- duplicate wrappers around an existing project API;
- generic solutions for hypothetical future requirements;
- macros or conditional compilation that obscure normal control flow;
- clever bit tricks, compressed expressions, or implicit side effects when straightforward code is available;
- defensive branches for impossible states without first proving reachability or defining an invariant response;
- multiple helpers used only once when direct code is clearer;
- API, binary layout, protocol, persistent-data, linker, or timing changes not required by the finding;
- broad interrupt masking, polling, retries, delays, or watchdog servicing used to hide the root cause.

### 6.4 Complexity budget

Before editing, state:

- why the change is needed;
- why the selected approach is the simplest correct option;
- which existing alternative was reused or why reuse was unsuitable;
- estimated impact on control flow, state, stack, RAM, flash, execution time, interfaces, and tests;
- what was deliberately not changed.

Name rejected alternatives only when a real tradeoff exists; do not invent them for a straightforward local change. If the proposed fix requires disproportionate complexity relative to the proven impact, stop and report the tradeoff instead of implementing it automatically.

### 6.5 Post-change simplicity check

Before retaining the change, verify:

- the root cause is fixed rather than masked;
- no unnecessary new state or execution path was added;
- control-flow complexity did not increase without justification;
- names and comments explain intent rather than restating syntax;
- duplicate logic was not introduced;
- error and cleanup paths remain bounded and understandable;
- tests verify behavior without coupling to irrelevant implementation details;
- the diff contains only necessary lines.

When a change has material maintainability or resource effects, briefly explain the chosen approach and those effects in the conversation's language.

## 7. Source and test file rules

Apply to every new or edited C/C++ source, header and test file:

- New files start with the CS-9.15 header (`.github/instructions/coding-standard.instructions.md`) and end with `/*** end of file ***/` followed by one blank line.
- The author name and email come from `.agents/project/project-overview.md` ("File header author"). If that value is `TODO`, ask the user; never invent or copy an author.
- New or edited comments and Doxygen text are Turkish, ASCII only; identifiers stay English (`AGENTS.md`, "Code comments").
- Follow brace, naming and integer-type rules in `AGENTS.md`; match surrounding style in existing files.
- Edit generated code only between its `USER CODE BEGIN/END` markers.

## 8. Report and task completion

Use the skill's `references/report-format.md` as an evidence-field guide, scaled to the task. Include exact commands, actual outputs, assumptions, limitations, a change summary with file links (full diff when requested) and all `.temp_files/` artifacts.

Continue remaining phases, module passes and skill handoffs already authorized by the task; completing one pass does not require another turn. Commit only when explicitly requested, within the authorized scope, and do not push without authorization. Finish with the actual outcome, verification and remaining limits in the conversation's language; no fixed closing phrase is required.
