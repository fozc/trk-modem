---
name: fault-handling-auditor
description: Audits fault handling in MCU embedded C/C++ firmware end to end, from detection to reaction, safe state, recording and recovery. Use when reviewing HardFault and other exception handlers, assert and error paths, watchdog configuration and refresh strategy, reset-cause handling, crash-information capture across reset, stack overflow detection, brown-out handling, boot-loop protection or safe-state behavior. Builds a fault matrix for every fault source and proves gaps; target-only behavior is left for authorized hardware tests. Review-only.
compatibility: Requires repository access. Fault-handler, watchdog and reset behavior need target, debugger or HIL evidence; fault injection on hardware requires explicit user authorization through hardware-test.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-fault-handling
---

# Fault Handling Auditor

Every failure the firmware can detect should lead to a defined reaction, a safe output state, a record that survives the reset and a bounded recovery. Undefined reactions, lost evidence and endless reset loops are the defects this skill looks for.

Read `references/fault-checklist.md` in Phases 1-3.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. Review-only: confirmed defects go to `proof-driven-bug-hunter`; device fault-injection tests go to `device-functional-test-designer` and `hardware-test`.

## Core rules

- The safe state and the required reaction to each fault come from requirements, the project overview or the user. If they are not documented, prepare a proposal: for each output and actuator, the proposed safe state with its reasoning from the code and hardware facts. Present it for approval; once approved, propose recording it in `.agents/project/project-overview.md` "Project decisions" and audit against it. Until approved, the items stay `Requirement ambiguity`.
- Expected defaults unless the project decides otherwise:
  - unrecoverable faults (exceptions, assert): drive outputs to the safe state, store the crash record, reset; repeated resets are caught by boot-loop protection that enters a safe, limited mode;
  - crash record: written to a no-init RAM section at fault time (no Flash writes in the fault handler) and copied to persistent storage or the log during the next boot, then cleared;
  - watchdog: refreshed from a single place only when every required process/task has reported progress; refresh from an interrupt or from a loop that runs regardless of progress is a finding.
- Never invent core or peripheral details (fault status registers, watchdog clock, timeout ranges); cite the reference manual or the Arm architecture documentation used by the project.
- Fault injection, reset or watchdog tests on a device need explicit authorization (`hardware-test` rules).
- State-machine and ISR-sharing depth are handed to `state-machine-auditor` and `concurrency-isr-auditor`; this skill traces the fault path through them.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Scope is usually the whole fault path: startup code, exception handlers, assert macro and handler, watchdog driver and its callers, reset-cause handling, error-propagation paths of the modules in scope, and safe-state output code.

## Phase 1: Fault inventory

List every fault source with its detection point:

- CPU exceptions: HardFault, MemManage, BusFault, UsageFault, SecureFault where present, NMI, and the default handler for unused vectors;
- software: project assert, invariant checks, `status_t` errors that cannot be handled locally;
- watchdog: independent and window watchdog expiry, early-warning interrupt;
- power: brown-out and power-on reset, supply monitoring;
- resources: stack overflow, pool exhaustion, queue overflow, timeouts;
- peripherals and external: communication loss, sensor plausibility, actuator feedback mismatch, clock failure (CSS).

## Phase 2: Fault matrix

For each source trace and record with code locations:

| Column | Question |
|--------|----------|
| Detection | Where and how is the fault detected? Can it be missed? |
| Reaction | What runs next (handler, error return, state change)? Is it bounded and safe in that context? |
| Safe state | Which outputs/actuators are forced to which state, and how fast? |
| Record | What evidence is stored (cause, PC/LR, fault registers, counters), where, and does it survive the reset? |
| Recovery | Reset, retry, degraded mode or latch? Is it bounded? Boot-loop protection? |
| Report | How does the user, log or host learn about it after recovery? |

Mark each cell `Defined`, `Missing`, `Unsafe` or `Unknown` with evidence.

## Phase 3: Discover candidates

Walk `references/fault-checklist.md` against the matrix. Prioritize: faults with no safe state, reactions that can hang or recurse, evidence lost across reset, watchdog strategies that can be satisfied by a stuck system, and unbounded reset loops.

## Phase 4: Prove

- Logic that runs on the host (assert path, error propagation, refresh decision, boot counter, record encoding) is proven with a host harness around the real code, including a control case.
- Handler entry, stacked-frame decoding, watchdog timing, reset-cause registers and noinit RAM retention need target evidence (`E3`). Without an authorized target run, keep them `Unverified risk` and specify the exact device test: trigger, expected observation, how to restore the device.
- Assembly and linker evidence (handler placement, noinit section, stack limits) count as toolchain proof when they directly show the defect.

## Phase 5: Report

Report in the conversation language: the fault matrix, findings with classification, severity and evidence level, unverified target items with the proposed device tests, requirement ambiguities with the questions to resolve them, and handoffs.

Then complete per shared workflow policy section 8.
