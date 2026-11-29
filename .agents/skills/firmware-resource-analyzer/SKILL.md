---
name: firmware-resource-analyzer
description: Analyzes MCU firmware resource use against budgets - Flash and RAM per memory region, top contributors, unwanted library pulls (heap, printf), worst-case stack depth per context including ISR nesting, CPU load and ISR execution time. Use when asked how much memory or CPU the firmware uses, whether a change grows it, whether stacks are large enough, or before a release. Uses the build's map, ELF and stack-usage output, compares with the previous build for changes, and measures timing through the project's profiling module. Review-only; optimizations are handed to other skills.
compatibility: Requires repository access and the project's cross-toolchain build (map file, ELF, -fstack-usage output). Target stack high-water and timing measurements need the profiling module and authorized hardware access through hardware-test.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-resources
---

# Firmware Resource Analyzer

Tell the user, with evidence, how much Flash, RAM, stack and CPU time the firmware uses, how close each is to its limit, what consumes it, and how a change moved it.

Read `references/measurement-methods.md` before Phase 2.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. Review-only: size or speed optimizations are proposed and handed to `firmware-refactorer` (behavior-preserving) or `firmware-feature-implementer` (design changes). Optimize only what is measured to exceed a budget (`copilot-instructions.md`, "Performance Rules").

## Core rules

- Analyze the configuration that ships (usually Release); state which configuration and build options were measured.
- Budgets come from `.agents/project/project-overview.md` or requirements. When none is defined, use these defaults per memory region: **above 85 % used is a warning, above 95 % is a finding**. Timing budgets (deadlines, maximum ISR time, CPU load limit) have no default; ask.
- Never invent memory sizes, clock rates or cycle counts; take them from the linker script, reference manual, build output or measurement.
- Static results are `E2` (toolchain evidence); target measurements are `E3`. A value that could not be measured is reported as unknown with the reason, not estimated silently.
- Target measurements need the profiling module and `hardware-test` authorization.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Scope is either the whole firmware (current state) or a change (compare the build before and after it). For a change, build both versions with identical options.

## Phase 1: Facts and budgets

- Memory regions and sizes from the linker script; reserved areas (bootloader, configuration, persistent data, no-init RAM).
- Stack and heap sizes reserved in the linker script and startup code; task/process stack sizes if an RTOS is used.
- Interrupt priorities and preemption levels (for ISR nesting).
- Budgets per region and timing requirements, or the defaults above.

## Phase 2: Static memory

- Usage per region (`text`, `rodata`, `data`, `bss`, no-init, stack, heap reservation) against its size and budget.
- Top contributors by module and by symbol from the map file and ELF.
- Unwanted pulls: any of `malloc`, `free`, `_sbrk`, `realloc` linked in (forbidden heap, often pulled by `printf`/`sprintf`), floating-point `printf` support, C++ exception or RTTI support, unexpectedly large library objects. Each is a finding with the symbol and the reference chain from the map file.
- For a change: per-region and per-symbol differences between the two builds, with the largest increases explained by source.

## Phase 3: Stack

- Per-function stack from `-fstack-usage` (`.su` files); functions marked `dynamic` or `bounded` are listed separately.
- Worst-case depth per entry context (main/process loop, each task, each ISR) from the call graph.
- Interrupt nesting: the main stack must hold the worst main-context depth plus, for each preemption level, the deepest ISR at that level, plus an exception frame for each nesting level (larger when the FPU context is stacked).
- Places static analysis cannot resolve (function pointers, callbacks, assembly) are listed with the assumption made.
- Margin against the reserved stack for every context. If the profiling module and authorization exist, confirm with a target high-water measurement (stack painting); otherwise the static value is reported as `E2` only.

## Phase 4: CPU load and timing

- Use the project's profiling module (see `references/measurement-methods.md`) for: maximum and average execution time of each ISR, main loop or process period, CPU load (idle-time based) and the longest interrupt-disabled section where instrumented.
- Compare with the timing requirements obtained in Phase 1.
- If no profiling module exists, report the timing items as `Unverified risk` and propose the module: give its required features from the reference and hand the design to `firmware-feature-implementer`, which presents it for approval before writing it.

## Phase 5: Report

Report in the conversation language:

- configuration and build options measured; budgets and their source;
- memory table per region: size, used, percent, status (`OK`, `Warning`, `Finding`), and for a change the delta;
- top contributors and unwanted pulls with reference chains;
- stack table per context: reserved, worst-case static, measured high-water if available, margin, unresolved paths;
- CPU and ISR timing table with requirement, measured value and evidence level, or the reason it is unknown;
- findings with classification, severity and evidence level;
- proposed optimizations, each with expected gain and the skill it is handed to.

Then complete per shared workflow policy section 8.
