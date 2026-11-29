---
name: concurrency-isr-auditor
description: Audits MCU embedded C/C++ concurrency across interrupts, RTOS tasks, callbacks, DMA, and main-loop code. Use when reviewing ISR-shared state, critical sections, atomics, event delivery, or DMA buffer ownership, to find and prove races, lost events, torn access, reentrancy defects, priority problems, and ownership violations without treating volatile as synchronization. Review-only by default.
compatibility: Requires repository access and a C/C++ build/test environment. Target-only scheduling or interrupt behavior may require the project cross-toolchain, RTOS test hooks, simulator, debugger, trace, or HIL setup.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c
---

# Concurrency and ISR Auditor

Audit concurrency behavior in MCU-based C/C++ firmware. Focus exclusively on execution contexts, shared state, ownership, ordering, and bounded real-time behavior. Do not broaden into a general code-quality review.

Read `references/audit-checklist.md` during discovery, `references/proof-playbook.md` before confirmation, and `references/report-format.md` for the final response.

Scope boundary with `embedded-c-runtime-safety-auditor`: this skill owns ordering, atomicity and ownership transfer between contexts (including DMA hand-over and cache maintenance timing); the runtime-safety auditor owns object size, bounds and lifetime. Hand over, do not duplicate.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Core rules

- Zero confirmed findings is a valid result.
- Review-only by default: without explicit fix authorization, stop after proof and hand confirmed findings to `proof-driven-bug-hunter` (shared policy section 1).
- If hardware or proprietary tools are unavailable, name the exact blocker and the required `E3` evidence instead of claiming confirmation.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy.

## Phase 1: Build the execution-context model

Identify, only for the scoped module:

- main-loop code, ISRs, RTOS tasks, timers, callbacks, deferred handlers, and DMA callbacks;
- priorities, preemption relationships, scheduler state, and applicable ISR-safe APIs;
- shared objects and every read, write, and read-modify-write site;
- ownership transitions for buffers, descriptors, flags, queues, and peripherals;
- critical sections, interrupt masks, locks, queues, semaphores, atomics, barriers, and `volatile` usage.

Create a compact context-access matrix (columns in `references/report-format.md`). Unknown priorities or atomicity guarantees must be marked unknown, never assumed.

Before judging any protection, apply `.github/instructions/cortex-m-atomic-isr.instructions.md` section 2.1: prove the actual access paths, ownership and existing protection; the simplest adequate exclusion (for example one short targeted IRQ critical section that restores the prior IRQ state) may already be sufficient, and redundant atomics are not a fix.

## Phase 2: Discover candidates

Prioritize candidates in manageable batches without a fixed finding quota or stopping authorized coverage after one batch:

1. data races and torn access;
2. lost/duplicated events and invalid ownership transitions;
3. deadlock, starvation, priority inversion, invalid ISR API use;
4. unbounded ISR or critical-section behavior;
5. improvements only when no defect is confirmed.

For each candidate record ID, type, location, participating contexts, required interleaving, shared object, violated invariant, impact, severity, and confidence.

## Phase 3: Prove

Use the least synthetic available proof:

1. existing concurrency/RTOS test;
2. controlled host C harness with explicit interleaving hooks;
3. simulator/emulator interrupt injection;
4. target stress/HIL with trace, counters, GPIO, SWO, RTT, or debugger evidence;
5. compiler/assembly proof for non-atomic or reordered access where target applicability is established.

Compile the real scoped implementation. Do not prove a race merely by observing missing `volatile`, and do not prove correctness merely because `volatile` exists. Record priorities, access widths, MCU atomicity, optimization, reproduction iterations, and reproduction count.

A candidate that cannot be reproduced becomes `Unverified risk` and must not be fixed in this cycle.

## Phase 4: Propose and, only when authorized, apply a minimal fix

Without explicit fix authorization, stop here: propose the change and hand the finding to `proof-driven-bug-hunter` with the defect bundle (shared policy section 4.5).

Before an authorized edit, document root cause, minimal change and relevant effects on callers, timing and resources. Discuss alternatives when they explain a real tradeoff.

Select the protection per `cortex-m-atomic-isr.instructions.md` section 2.1 and its decision table: explicit ownership, counters/queues for repeated events, correct ISR-safe primitives, the narrowest bounded critical section that restores the prior IRQ state, or C11/`std::atomic` operations with explicit memory order and a lock-free `_Static_assert` where atomics are still needed. Do not combine atomics and IRQ masking without distinct needs. Do not broadly disable interrupts, add `volatile` as a generic fix, or introduce blocking in an ISR.

Run baseline and post-fix builds/tests plus relevant stress or target checks. Inspect the full diff; summarize relevant changes in the response.

## Phase 5: Verify

Repeat the same controlled interleaving or target schedule. Add relevant adjacent cases such as back-to-back interrupts, interrupt-before/after update, queue-full/empty, DMA-complete-before/after consumer, tick wrap, or maximum event burst. State reproduction counts before and after.

## Final report and task completion

Use `references/report-format.md` and shared workflow policy section 8.
