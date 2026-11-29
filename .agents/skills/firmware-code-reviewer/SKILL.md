---
name: firmware-code-reviewer
description: Performs a complete professional review of MCU embedded C/C++ code or of a change (diff, branch, PR or file set) against the repository's rules and embedded risks. Use when asked to review, inspect or approve code or a change. Runs mechanical rule checks and configured build/analysis tools, reviews behavior and contracts, applies the concurrency, state-machine, runtime-safety, test-coverage, protocol-conformance, fault-handling and bootloader-security auditors to every applicable area, and returns one deduplicated report with blocking status, severity, evidence level and an explicit check-coverage table. Review-only; fixes go to proof-driven-bug-hunter.
compatibility: Requires repository access. A shell with POSIX sh and grep runs the bundled rule checker. Build, static analysis and target checks use the project's own toolchain when available; unavailable checks are reported, not assumed.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c-review
---

# Firmware Code Reviewer

Review embedded C/C++ code or a change the way a senior embedded reviewer would: every applicable layer is examined, every finding carries evidence, and every layer that could not be examined is named with the reason. A review that silently skips a layer is incomplete.

Read `references/review-checklist.md` in Phase 3 and `references/report-format.md` for the report. Run `scripts/check-rules.sh` in Phase 2.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization, scope resolution, project facts and build/test commands, evidence levels, classifications and severity, handoff bundles, temporary artifacts and report completion.

## Core rules

- Review-only. Do not modify production or test code. When fixes are requested, hand confirmed findings to `proof-driven-bug-hunter` with the defect bundle; trivial mechanical fixes (tabs, line endings, missing trailer) are applied only when the user explicitly asks this skill to apply them.
- Every applicable layer in the check-coverage table is examined. A layer is marked `Not applicable` only with a concrete reason from the scope, and `Not checked` only with the exact blocker.
- Specialist analysis is performed by applying the specialist skill's own phases inside this review; do not replace it with a shallow restatement, and do not duplicate it in this skill's own checklist.
- Zero findings is a valid result when the coverage table shows the layers were examined.
- Distinguish confirmed defects (`E2`/`E3`), traced risks (`E1`), observations (`E0`) and style preferences. Observations and preferences are never `Blocking`.

## Phase 0: Resolve scope and depth

Apply sections 2 and 3 of the shared workflow policy, then fix:

| Scope type | Input | Review boundary |
|------------|-------|-----------------|
| `Change` | git diff, commit range, branch, PR, or a before/after file pair | Changed lines, every function containing a change, their direct callers and callees, and any contract the change touches (public API, protocol, persistent layout, ISR/task sharing, linker/memory) |
| `Code` | Files, a module or a directory | Every function in scope, plus direct callers of its public API |

If the repository is not under version control and no baseline is supplied, a change request is reviewed as `Code` scope over the named files; state this.

Depth:

- `full` (default): Phases 1-6.
- `quick`: only on explicit request; Phases 1, 2, 3 and 6. The coverage table marks Phase 4 layers as `Not checked: quick review requested`.

Exclude vendor and generated code (`Drivers/`, CubeMX output outside `USER CODE` regions, third-party libraries) unless the user includes it; list the exclusion.

## Phase 1: Understand the code or change

- State what the code does, or what the change intends and which behavior it alters.
- Build the call/flow context: entry points, callers, ISR/task/callback contexts, shared objects, resources acquired and released, persistent data touched.
- Identify contracts in play: public API, return/`status_t` semantics, protocol fields, NVM layout, timing assumptions, layer boundaries (application -> service/driver -> HAL).
- For a change, identify removed behavior and behavior that callers may still depend on.
- Read `.agents/project/project-overview.md` "Project decisions" and check the change against them.

## Phase 2: Mechanical rules and toolchain

1. Run `scripts/check-rules.sh <files>` on every in-scope C/C++ source and header. Record its output. `ERROR` lines are rule violations; `WARN` lines are candidates that need judgment in Phase 3 (for example a plain `int` that may be a required library boundary).
2. Build with the project's configured toolchain and flags when available (shared policy section 3). Any warning under the repository's `-Werror` flag set is a finding.
3. Run static analysis that the repository already configures (cppcheck, MISRA addon, PC-lint, clang-tidy). Do not add new tools. If none is configured, the MISRA tool layer is `Not checked: no configured analyzer`.
4. When a build is available, collect size/map differences and `-fstack-usage` output if the project already produces it.

## Phase 3: Behavioral and rule review

Walk `references/review-checklist.md` over the scope boundary from Phase 0: correctness and error paths, contracts and compatibility, resource handling, layering and hardware access, repository rules needing judgment, maintainability. Record each candidate with location, trigger, expected behavior and its source, and impact.

## Phase 4: Specialist analysis

Decide applicability for each specialist from Phase 1 facts, then apply that skill's discovery and proof phases (review-only) to the scope boundary:

| Specialist | Applicable when the scope contains | Apply |
|------------|------------------------------------|-------|
| `concurrency-isr-auditor` | ISR or callback code, data shared with ISR/task/DMA, critical sections, atomics, `volatile`, RTOS or event-queue calls | Phases 1-3 |
| `state-machine-auditor` | State/mode variables, transition logic, timeouts/retries, protothread or process continuations | Phases 1-3 |
| `embedded-c-runtime-safety-auditor` | Arithmetic on sizes/indexes/time, buffers, strings, pointer derivation, casts, parsing of external input, C++ object lifetime | Phases 1-4 |
| `firmware-test-coverage-reviewer` | Any behavior change, or `Code` scope with existing tests | Phases 1-3 |
| `protocol-conformance-auditor` | Protocol framing, parsing, encoding, dispatch or timing code, and the specification is available | Phases 1-4 for the clauses the scope touches |
| `fault-handling-auditor` | Exception handlers, assert handler, watchdog, reset-cause or crash-record code, safe-state outputs | Phases 1-4 |
| `bootloader-security-auditor` | Bootloader, jump-to-application, image header or verification, update/OTA/DFU code, key storage, protection or option-byte handling | Phases 1-5 for the parts the scope touches |

A change to a stored record's layout, version, integrity check or load/save path is checked against the `persistent-data-change` design rules and test matrix; a missing approval or migration is `Blocking`.

A specialist is `Not applicable` only when the scope contains none of its triggers; state which triggers were searched. Specialist findings keep their own IDs, evidence and classification and are merged in Phase 5.

## Phase 5: Consolidate

- Deduplicate findings with the same root cause; keep the strongest evidence and list the other locations.
- Assign each finding: classification and severity (shared policy section 4.4), evidence level, and review status:
  - `Blocking`: a confirmed or `E1`-traced defect with Medium or higher severity, a mandatory repository rule violation (`AGENTS.md` "Mandatory coding rules"), a broken contract, or a build/analysis failure.
  - `Non-blocking`: Low-severity defects, unverified risks with a stated verification path, and test gaps.
  - `Style`: preferences beyond the written rules; listed separately and never blocking.
- Confirmed defects that need proof or a fix are prepared as defect bundles for `proof-driven-bug-hunter`; test gaps as coverage-gap bundles for `ceedling-test-generator`.

## Phase 6: Report

Use `references/report-format.md`. The report ends with a verdict (`Approve`, `Approve with non-blocking comments`, `Changes required`) and the check-coverage table. The verdict cannot be `Approve` while any applicable layer is `Not checked` without the user accepting that gap; in that case use `Approve with non-blocking comments` and name the gap.

Then complete per shared workflow policy section 8.
