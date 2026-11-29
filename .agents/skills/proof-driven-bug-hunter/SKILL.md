---
name: proof-driven-bug-hunter
description: Reproduces suspected defects and performs evidence-based minimal fixes in MCU embedded C/C++. Use for a reported bug or field symptom (including triage to locate the cause), a finding handed off for proof, or an explicitly requested audit-and-fix cycle. Review-only requests remain review-only; this is not the default workflow for ordinary feature work. Confirmed findings require applicable executed or deterministic tool evidence; target-dependent concerns remain unverified without target evidence.
compatibility: Requires repository file access and a shell/compiler environment for C/C++. Target-only findings may require the project's cross-toolchain, simulator, debugger, or HIL setup. No network access or new dependencies are required.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c
---

# Proof-Driven Bug Hunter

Audit existing MCU-based embedded C/C++ firmware through a strictly scoped, evidence-based workflow. Preserve the evidence-before-fix sequence. Complete authorized phases without a turn boundary between them; do not expand scope or report speculation as a confirmed defect.

Read the supporting references when entering the relevant phase:

- Bug classes and embedded C/C++ checks: [references/embedded-c-checklist.md](references/embedded-c-checklist.md)
- Proof selection and execution rules: [references/proof-methods.md](references/proof-methods.md)
- Severity and classification rules: [references/severity-model.md](references/severity-model.md)
- Report evidence fields: [references/report-format.md](references/report-format.md)

Reusable report template: [assets/report-template.md](assets/report-template.md)

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Non-negotiable principles

- Prefer one proven defect over several plausible defects.
- Zero confirmed findings is a valid outcome.
- Separate `Bug`, `Performance`, `Improvement`, and `Unverified risk` (mapped to the shared classifications in [references/severity-model.md](references/severity-model.md)).
- Preserve unrelated behavior.
- Never modify files outside the confirmed scope.
- Every confirmed bug or performance claim requires executed, reproducible evidence.
- Compile the real scoped C/C++ implementation whenever feasible. Do not reproduce the algorithm by rewriting it in a test.
- Do not treat `volatile` as atomicity, ordering, mutual exclusion, or synchronization.
- Distinguish undefined, unspecified, implementation-defined, and hardware-dependent behavior.
- Do not weaken watchdogs, assertions, safety checks, security checks, memory protection, or fault handling to make tests pass.
- Do not classify a coding-standard violation as a functional bug without a demonstrated failure mode.
- Do not fabricate build, target, test, timing, or coverage results.

## Phase 0: Resolve scope and entry mode

Apply sections 2 and 3 of the shared workflow policy, then select exactly one entry mode:

| Entry mode | Input | Next phase |
|------------|-------|------------|
| `Handoff` | A defect bundle from another skill or a precise code-level claim | Re-check the bundle against the current repository (paths, lines, reachability, expected-behavior source). If it still holds, record it as candidate `F1` and go to Phase 2. Do not run broad discovery. |
| `Symptom` | An observed failure without a located cause (field report, test failure, reset, hang, wrong output) | Phase 1S |
| `Audit` | An explicitly requested audit-and-fix of a module | Phase 1 |

A handoff that no longer matches the code is reported as stale with the differences; it is not silently re-scoped.

## Ground rules

### Temporary artifacts

Store all proof harnesses, stubs, scripts, logs, generated assembly, maps, and benchmark outputs under repository-root `.temp_files/` only.

Preferred names:

```text
.temp_files/prove_F<ID>_<slug>.c
.temp_files/verify_F<ID>_<slug>.c
.temp_files/run_F<ID>_<slug>.sh
.temp_files/stubs_F<ID>_<slug>.c
.temp_files/prove_F<ID>_<slug>.log
.temp_files/verify_F<ID>_<slug>.log
```

The bundled `scripts/init-audit.sh` may create this structure; it never overwrites an existing `.temp_files/README.md`. The bundled `scripts/validate-skill.sh` validates the skill package itself, not the target firmware.

### Repository and toolchain preservation

Before production changes:

- record repository status and pre-existing changes;
- detect the configured C/C++ standard, compiler, target MCU, ABI, optimization, defines, linker script, RTOS, and build/test commands, following shared policy section 3 (project overview first; derive `TODO` values from build files; ask instead of guessing flags);
- run relevant baseline build/tests when available;
- use the existing compiler, build system, test framework, analyzer, simulator, and standard library;
- add no third-party dependency;
- do not alter production build configuration only to enable proof;
- do not reformat, rename, refactor, or clean unrelated code; the only exception is the touched-function cleanup (shared workflow policy section 1) after Phase 5;
- preserve public APIs, vectors, linker symbols, sections, binary/protocol/NVM layouts, boot metadata, and calibration formats unless the proven defect is in that exact surface.

Any hardware stub must implement an observed repository contract or available device/HAL contract. List all stubs and assumptions in the report.

## Phase 1S: Triage a symptom

Locate the cause before proposing any candidate. Do not guess a fix from the symptom.

1. **Collect evidence.** Firmware version/build ID and configuration, exact symptom, frequency, first occurrence, conditions (load, temperature, power, communication state), logs, reset cause, fault status registers and stacked PC/LR when available, and recent changes. Ask the user for evidence that only they can provide; continue with what exists.
2. **Map evidence to code.** Resolve addresses with the matching map/ELF, follow log messages and error codes to their emitting sites, and identify the entry points active at the time of failure.
3. **Form hypotheses.** List each hypothesis with the code location it implicates, the evidence that supports it and the evidence that contradicts it. Rank by consistency with all evidence, not by how common the bug class is.
4. **Discriminate.** For the top hypotheses, design the cheapest experiment whose result differs between them (host harness, extra logging in a `.temp_files/` build, stress loop, debugger watchpoint, bench configuration change). Target experiments follow the `hardware-test` authorization rules.
5. **Narrow by history when available.** If the repository is under version control and a known-good version exists, compare the versions or bisect (`git bisect run` with an automated proof script when the failure is host-reproducible). Read-only history inspection needs no approval; checking out other revisions in the user's working tree does, so prefer a separate worktree.
6. **Converge.** A hypothesis becomes candidate `F<ID>` only when it explains every recorded symptom detail. If none does, report the remaining hypotheses with the missing evidence as `Unverified risk`; do not fix a partial explanation.

Then go to Phase 2 with the selected candidate(s).

## Phase 1: Discover (Audit mode)

Read the scope and [references/embedded-c-checklist.md](references/embedded-c-checklist.md). Prioritize candidate findings in manageable batches without a fixed quota or an early end to authorized coverage:

1. functional, safety, or security bugs;
2. performance or real-time failures;
3. concrete improvements only when no bug or performance issue is proven.

Do not pad the list. Deduplicate candidates with the same root cause unless fixes differ materially.

Record each candidate (in every entry mode) as:

```text
ID: F1 | F2 | F3
Entry mode: Handoff | Symptom | Audit
Type: Bug | Performance | Improvement | Unverified risk
Domain: Memory | Integer | ISR/Concurrency | DMA | MMIO | Timing | Protocol | State machine | Bootloader | NVM | Safety | Security | Other
Location: path + line range + function/symbol
Target context: MCU/compiler/RTOS/configuration
Claim: precise falsifiable sentence
Trigger: exact input/state/interleaving/timing/hardware condition
Impact: observable or system-level consequence
Severity: Critical | High | Medium | Low
Severity basis: demonstrated impact and reachability
Confidence: Candidate | Confirmed | Unverified
```

Use [references/severity-model.md](references/severity-model.md). Safety relevance alone does not automatically make a finding Critical.

For `Bootloader` findings (image validation, update, anti-rollback, slot handling, key storage), prove only the concrete defect in scope; when the boot or update design itself has not been reviewed, recommend `bootloader-security-auditor`.

## Phase 2: Prove the problem

Read and follow [references/proof-methods.md](references/proof-methods.md).

Prove each candidate against unmodified production code using the least synthetic practical method:

1. existing project test;
2. existing host/SIL framework;
3. minimal C/C++ harness compiling the real scoped implementation (see "Compiling the real module on the host" in the proof methods);
4. simulator/emulator;
5. target/HIL reproduction;
6. compiler, linker, sanitizer, analyzer, preprocessor, assembly, or map-based deterministic proof.

When the defect itself is a build artifact (an unexpected library call in an ISR path, a section or map overflow, a wrong preprocessor branch), the toolchain proof in item 6 is the most direct method and is used first.

Every proof includes a **control case**: the same harness, stubs and build run on a nearby input or schedule that the code handles correctly, and that case must pass. A proof whose control case fails demonstrates a broken harness, not a defect.

For each candidate create an executable proof entry point or orchestration artifact in `.temp_files/`, run it, save the log, and retain the exact command.

A bug proof must define preconditions, print `EXPECTED:` and `ACTUAL:`, and produce observable wrong behavior, assertion/fault/timeout, invalid transition, or deterministic compiler/linker evidence. It must exit non-zero or print `PROBLEM CONFIRMED` while the bug exists.

For an intermittent failure (race, timing, rare input), run a fixed number of iterations and record the failure count `k` out of `n` before the fix; this rate is the reproduction baseline for Phase 5 (see "Intermittent defects" in the proof methods).

A performance proof must state environment, compiler/optimization, input size, repetitions, measured quantity, acceptable limit/baseline and source, uncertainty, and whether results represent the target. Host timing may prove relative algorithmic behavior, not target deadline compliance.

If a candidate cannot be executed because hardware, proprietary tools, generated files, or the cross-compiler are unavailable:

- do not fabricate evidence;
- classify it as `Unverified risk`;
- state the blocker and minimum target evidence required;
- do not modify production code for it.

Drop any candidate that fails to reproduce. Do not retain it as a confirmed bug.

## Phase 3: Propose the fix

Before editing code, document for every confirmed finding:

- **Root cause:** relevant C rule, concurrency contract, register semantic, timing assumption, or violated state invariant.
- **Proposed change:** exact file/function and minimal correction.
- **Risk assessment:** reviewed call sites/configurations; ISR/task interactions; API, timing, stack, RAM, flash, protocol, binary-layout, and hardware effects.
- **Alternatives considered:** for a non-trivial fix, the reasonable options and why they were rejected; omit for a straightforward local correction.

If no minimal in-scope fix exists, do not edit code. Report the dependency.

## Phase 4: Apply the fix

Implement only the proposed minimal in-scope changes.

- Preserve all previously correct behavior.
- Do not add dependencies, unnecessary state, dynamic allocation, hidden retries, or configuration.
- Do not broadly disable interrupts to conceal a race.
- Do not add `volatile`, casts, warning suppression, or analyzer suppression as generic fixes.
- Check register semantics before changing MMIO access.
- Keep error handling bounded and deterministic.
- Add comments only for non-obvious correctness constraints; new or edited comments are Turkish ASCII and new files use the header rules in shared policy section 7 (ask if the author is `TODO`).
- Retain project style and configured C/C++ standard.

Run all relevant available checks: target build, unit/host tests, simulator/integration tests, configured lint/static analysis, warning checks, size/map comparison, and target/HIL tests required by the proof.

Do not claim checks not run. Preserve and report unrelated baseline failures rather than fixing them. Capture the full unified diff of changed production files.

## Phase 5: Prove the fix

For every confirmed finding create and run `.temp_files/verify_F<ID>_<slug>.c` or an equivalent target/orchestration artifact.

Verification must:

- exercise the same root cause in the same relevant environment;
- print `EXPECTED:` and `ACTUAL:`;
- print `FIX VERIFIED` and exit zero;
- include adjacent edge cases justified by the actual failure path, without a numerical quota;
- include one previously correct normal case when practical.

Relevant edge cases include zero/max length, exact buffer boundary, integer extrema, tick wraparound, timeout boundary, partial frames, repeated ISR events, DMA ownership orderings, aborted transitions, reset/retry, and permitted alignment variants.

For an intermittent failure, run the same harness, schedule and stress under the same conditions for at least `N = 3 * n / k` iterations (rule of three against the baseline `k/n`) and report `0` failures in `N` runs with the residual-rate statement. A shorter run is reported as reduced confidence, not as `FIX VERIFIED`.

For performance, repeat the same environment, compiler flags, optimization, input, repetitions, and instrumentation. Print before/after values, absolute delta, ratio, and limit status.

Re-run the original proof artifact against fixed code and record whether it still reproduces the defect. Re-run the relevant build/test/analysis baseline. For an authorized production fix, add or update the required regression tests in the existing test infrastructure as part of the same task. When the project uses Ceedling, write them by applying `ceedling-test-generator` Phases 1-5 to this finding's defect bundle, so its placement, documentation and quality rules apply. Respect an explicit test-file exclusion and report the resulting validation limit rather than silently bypassing it.

After the fix is verified, the fixed function may receive the touched-function cleanup (shared workflow policy section 1) as a separate step. Re-run the verification artifact and tests afterwards, and keep the fix and the cleanup distinguishable in the report.

Finally, search the repository for **sibling instances** of the same root-cause pattern (same API misuse, copied code, same unchecked length or ownership pattern). List each with its location and whether it is reachable. Fix siblings only when they are inside the authorized scope and proven by the same method; otherwise report them as candidates for a follow-up handoff.

## Phase 6: Report and task completion

Use [references/report-format.md](references/report-format.md) or [assets/report-template.md](assets/report-template.md) as an evidence-field guide, scaled to the task and conversation language.

Include the entry mode, the control-case result of each proof, before/after reproduction counts for intermittent failures and the sibling-instance list.

If no issue is proven:

- report zero confirmed findings;
- do not modify production code;
- list attempted proofs and rejection reasons;
- do not create a meaningless diff.

Then complete per shared workflow policy section 8.
