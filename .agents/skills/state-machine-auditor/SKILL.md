---
name: state-machine-auditor
description: Extracts and audits explicit or implicit state machines in MCU embedded C/C++ for missing, invalid, unreachable, unsafe, and non-recoverable transitions. Use when reviewing device modes, alarms, communication sessions, motion control, boot/update flows, or fault-recovery logic. Review-only by default; confirmed defects go to proof-driven-bug-hunter.
compatibility: Requires repository access and a C/C++ build/test environment. Hardware-triggered transitions may require simulator, event injection, trace, or HIL execution.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c
---

# State Machine Auditor

Extract and audit explicit or implicit state machines in MCU embedded C/C++. Focus on states, events, guards, actions, invariants, timeouts, reset paths, and recovery. Do not turn the audit into a general refactor.

Read `references/audit-checklist.md` during Phases 1-2, `references/proof-playbook.md` before Phase 3, and `references/report-format.md` for the report.

Scope boundary: races on the state variable between ISR/task/DMA contexts belong to `concurrency-isr-auditor`; this skill records the write contexts and hands the access question over.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Core rules

- Zero confirmed findings is a valid result.
- Review-only by default: without explicit fix authorization, stop after proof and hand confirmed findings to `proof-driven-bug-hunter` (shared policy section 1).
- If hardware or proprietary tools are unavailable, name the exact blocker and the required `E3` evidence instead of claiming confirmation.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy.

## Phase 1: Extract the machine

Identify:

- state variables, sub-states, modes, phases, and initialization values;
- events from main loop, ISR, RTOS, communication, timers, sensors, faults, and user input;
- guards, actions, side effects, entry/exit behavior, timeouts, retries, and reset behavior;
- state ownership and all write sites;
- expected safe/fault state and recovery policy when documented.

Produce a state inventory and a transition matrix with these columns: `current state | event | guard | action | next state | source (file:line) | inferred (Y/N)`. Mark inferred transitions and unknown requirements explicitly. Do not invent intended behavior.

Also check how the machine handles a state value outside the defined set (after restore from persistent storage, uninitialized RAM or corruption): the expected response is the documented safe/fault state.

## Phase 2: Discover candidates

Prioritize candidates in manageable batches, without a finding quota or premature end to authorized coverage:

1. reachable invalid or unsafe transitions;
2. missing timeout, abort, fault, or reset recovery;
3. stale state or side effects after partial transition;
4. unreachable/dead states with concrete impact;
5. repeated-event, re-entry, or retry non-idempotence;
6. improvements only if no defect is proven.

Each candidate must state initial state, event sequence, guard values, resulting state/action, expected state/action, impact, severity (`references/report-format.md`), and requirement source or invariant.

## Phase 3: Prove

Use existing state tests, a host event-sequence harness compiling the real module, simulator event injection, or target/HIL trace. Drive the exact event sequence and print every transition and action. The proof must show `INITIAL`, `EVENT`, `EXPECTED STATE/ACTION`, `ACTUAL STATE/ACTION`, and `PROBLEM CONFIRMED`.

If the expected behavior depends on an unavailable requirement, classify it as `Requirement ambiguity` or `Unverified risk`, not a bug, and do not modify production code.

## Phase 4: Propose and, only when authorized, apply a minimal fix

Without explicit fix authorization, stop here: propose the change and hand the finding to `proof-driven-bug-hunter` with the defect bundle (shared policy section 4.5).

Document the violated invariant and minimal transition/guard/action change. Check callers, stored state, timers, outputs, actuator commands, alarms, and nested machines. Preserve valid transitions and binary/protocol behavior.

Do not perform a broad switch-to-framework refactor. Do not add silent transitions or auto-recovery without evidence that they are required and safe.

Run baseline and post-fix builds/tests. Capture full transition proof and production diff.

## Phase 5: Verify

Replay the original event sequence, then relevant adjacent sequences such as timeout just before/at threshold, repeated event, reset during transition, fault during action, communication loss, retry, or normal happy path. Verify state, actions, outputs, timers, and recovery invariants.

## Final report and task completion

Use `references/report-format.md` and shared workflow policy section 8.
