---
name: embedded-c-runtime-safety-auditor
description: Audits MCU embedded C/C++ code for runtime-safety defects involving integer and floating-point arithmetic, conversions, buffer and string bounds, pointer and object lifetime, initialization, alignment, aliasing, bit operations, stack usage, ABI assumptions, and undefined or implementation-defined behavior. Use when reviewing a new or changed module for undefined behavior, overflow, out-of-bounds or lifetime defects, before proof-driven bug fixing and regression-test analysis. Review-only by default.
compatibility: Requires repository access and a C/C++ build environment. Target-specific findings may require the project cross-toolchain, compiler map or assembly output, simulator, debugger, static-analysis configuration, or HIL setup. No network access or new dependencies are required.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-c
---

# Embedded C Runtime Safety Auditor

Audit MCU-based embedded C/C++ modules for runtime-safety defects originating from C/C++ language semantics, target representation, object lifetime, memory access, integer arithmetic, and bounded resource usage.

This is a recurring review skill. It identifies and classifies candidates and defines reproducible proof plans. By default it does not modify production code. Use `proof-driven-bug-hunter` afterward to prove and fix selected findings, unless the user explicitly requests an audit-and-fix cycle.

Read:

- `references/audit-checklist.md` during discovery
- `references/proof-methods.md` before confirming a finding
- `references/classification-model.md` for classification and severity
- `references/report-format.md` for the final response

Scope boundary with `concurrency-isr-auditor`: this skill owns object size, bounds and lifetime (including a buffer that outlives its owner while DMA or a callback still uses it); ordering, atomicity and ownership transfer between contexts belong to the concurrency auditor.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. It owns authorization and production-edit ownership, Phase 0 scope resolution, project facts and build/test commands, evidence levels and classifications, handoff bundles, temporary artifacts and mutations, implementation simplicity, source/test file rules and report completion. The sections below add only rules specific to this skill.

## Non-negotiable rules

- Zero confirmed findings is a valid result.
- Do not infer MCU behavior from host behavior without proving target applicability.
- Do not infer safety from clean compilation, successful testing, casts, `volatile`, assertions, or coding-standard compliance.
- Distinguish undefined, unspecified, implementation-defined, and hardware-dependent behavior.
- Do not classify a coding-standard violation as a runtime defect without a concrete failure mode.
- Do not fabricate compiler, sanitizer, analyzer, timing, stack, map, or target results.
- Add no third-party dependencies and perform no unrelated refactoring, formatting, renaming, or cleanup.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy.

## Phase 1: Establish the target model

Before judging code, identify when available:

- MCU/core and ABI
- compiler and version
- C standard and language extensions
- optimization, warning, packing, and aliasing options
- widths and representations of relevant integer, pointer, enum, and bit-field types
- alignment and unaligned-access behavior
- endianness
- stack arrangement and available stack evidence
- linker memory regions and special sections
- RTOS/bare-metal context where object lifetime or stack differs
- compile-time feature and board variants affecting the scope

Unknown properties must remain explicit assumptions. Do not silently use host defaults.

## Phase 2: Build the runtime-safety model

For the scoped module, inventory:

- external and internal inputs, including their reachable ranges
- buffers, arrays, strings, ring buffers, structures, and serialized objects
- object ownership, storage duration, and lifetime
- pointer derivation and length relationships
- arithmetic expressions controlling sizes, addresses, indexes, timing, masks, or allocation
- casts, narrowing assignments, signed/unsigned comparisons, shifts, and bit operations
- initialization paths and error paths
- local stack objects, recursion, VLAs, dynamic allocation, and large call chains
- target/ABI assumptions such as packing, padding, endianness, enum width, or alignment

Create compact range, buffer-contract, and object-lifetime notes. Use declared types, caller constraints, validation code, protocol limits, linker symbols, and configuration values as evidence. Do not invent input ranges.

## Phase 3: Discover candidates

Prioritize high-value candidates in manageable batches; do not manufacture a finding quota or stop authorized coverage after one batch. Prioritize:

1. reachable out-of-bounds, invalid lifetime, alignment fault, uninitialized read, or undefined behavior
2. reachable overflow, underflow, truncation, invalid shift, sign conversion, or size/address arithmetic defect
3. target/ABI assumption producing different behavior on the configured MCU/compiler
4. bounded-resource failure involving stack, heap, recursion, or uncontrolled growth
5. improvements only when no defect is confirmed

For each candidate record:

```text
ID: R1 | R2 | R3
Classification: Confirmed defect | Candidate | Unverified risk | Requirement ambiguity | Improvement
Domain: Integer | Floating point | Bounds | String | Pointer/Lifetime | Initialization | Alignment/Aliasing | Bit operations | Stack/Heap | ABI/Representation | C++ | Other
Location: path + line range + function/symbol
Target context: MCU/compiler/ABI/configuration
Claim: precise falsifiable sentence
Trigger: exact input, state, range, representation, or call sequence
C semantics: relevant undefined/unspecified/implementation-defined rule where applicable
Impact: observable or system-level consequence
Severity: Critical | High | Medium | Low
Confidence: Candidate until Phase 4 evidence succeeds
```

Deduplicate candidates sharing the same root cause. Do not pad the list.

## Phase 4: Prove or bound the problem

Follow `references/proof-methods.md`. Use the least synthetic applicable method:

1. existing repository test
2. existing host/SIL framework compiling the real scoped source
3. minimal C harness compiling the real scoped implementation
4. configured compiler warning, sanitizer, static analyzer, preprocessor, assembly, object, linker, or map evidence
5. simulator/emulator
6. target/HIL execution

A confirmed defect requires executed evidence showing `EXPECTED`, `ACTUAL`, trigger, exact command, and actual output. Compile the real implementation rather than rewriting its algorithm.

For range-based findings, show how the trigger reaches the expression from repository-defined inputs. A mathematical overflow outside all reachable input ranges is not a defect.

For target-specific claims, establish applicability of type widths, alignment, endianness, ABI, compiler options, and optimization. Host sanitizer evidence may demonstrate language-level undefined behavior but does not automatically prove target fault manifestation.

If execution is blocked by unavailable hardware, proprietary compiler, generated files, configuration, or requirements:

- classify as `Unverified risk` or `Requirement ambiguity`
- state the exact blocker and minimum evidence needed
- do not recommend a production patch as if the issue were confirmed

Drop candidates that fail to reproduce or cannot be reached under established constraints.

## Phase 5: Recommend the next action

For every confirmed finding, provide:

- root cause
- minimal correction concept
- exact affected file/function
- behavior and compatibility risks
- callers and configurations to check
- rejected alternatives, only when a real tradeoff exists
- recommended proof artifact for `proof-driven-bug-hunter`
- recommended permanent regression-test level

Default mode is review-only: do not edit production code.

If the user explicitly requests audit-and-fix behavior, apply only minimal in-scope changes after documenting the proposal. Run baseline and post-fix build/tests, relevant target/compiler checks, size/map impact where applicable, and summarize changed behavior and files; provide the full diff when requested.

Do not hide defects with casts, broader integer types used without range reasoning, `volatile`, warning suppression, analyzer suppression, disabled optimization, unchecked saturation, or silent truncation.

## Phase 6: Report and task completion

Use `references/report-format.md` and shared workflow policy section 8.
