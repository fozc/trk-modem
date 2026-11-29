# Proof Methods for Embedded C/C++

## Evidence hierarchy

Prefer the least synthetic available method:

1. Existing repository test reproducing the issue
2. Existing host or SIL framework
3. Minimal host C harness compiling the real scoped source
4. Simulator or emulator
5. Target/HIL reproduction
6. Compiler, linker, sanitizer, analyzer, preprocessor, assembly, or map-based deterministic evidence

The order is a default. When the defect is itself a build artifact (library call, section placement, map overflow, preprocessor branch), deterministic toolchain evidence is the most direct method and is used first.

A source-code explanation alone is not sufficient for a confirmed finding.

## Control case

Every proof runs at least one control case through the same harness, stubs and build: a nearby input, state or schedule that the production code handles correctly according to the same expected-behavior source. Report it next to the failing case. If the control case fails, fix the harness or stub first; the defect is not confirmed.

## Host C/C++ harness

- Compile the actual scoped `.c`/`.cpp` implementation.
- Stub only hardware/environment boundaries.
- Do not rewrite the algorithm under test.
- Match relevant defines, include order, C standard, packing, optimization, and ABI assumptions.
- Document every stub and its contract source.
- Use sanitizers only when their host behavior is applicable to the tested C behavior.
- Do not extrapolate host word size, alignment, endianness, atomicity, or timing to the MCU without justification.

## Compiling the real module on the host

Most firmware modules include vendor HAL/CMSIS or board headers that do not compile on the host. Keep the production source unchanged and isolate it at the include and link level:

1. **Reuse first.** If the repository already has host stubs, fake HAL headers, Ceedling support files or a host build configuration, use them.
2. **Shadow headers.** Put minimal replacement headers with the same file names in `.temp_files/stubs_F<ID>/include/` and place that directory first on the include path (`-I`), so the module's vendor includes resolve to the stubs. Declare only the types, macros and prototypes the module uses; copy signatures from the real headers so argument and return types match.
3. **Cut at the wrapper.** When the module calls the project hardware wrapper (`spi_read()`, `flash_write()`, ...), link a fake implementation of the wrapper instead of stubbing the vendor HAL beneath it.
4. **Replace weak and external symbols.** Provide strong definitions for `__weak` callbacks and other link-time dependencies in a stub source file; do not edit production files to remove `__weak`.
5. **Register access.** If the module dereferences peripheral registers directly, back the peripheral base macro with a host-side struct instance in the shadow header. Record that the register model is an assumption: reads and writes have no hardware side effects unless explicitly modeled.
6. **Match configuration.** Use the production defines that select the scoped code path (`-D` flags from the real build), the same language standard and, where relevant, `-fshort-enums`, `-funsigned-char` and packing options. Record every difference from the target build.
7. **Report the boundary.** List each stub/fake, the contract it models and its source. Behavior below that boundary is not proven by the host run.

If the module cannot be isolated without editing production code, use a simulator or target method, or report `Unverified risk` with the blocker.

## Compiler and linker proof

Useful for:

- reproducible diagnostics;
- compile-time assertions;
- object-size or type mismatches;
- section placement and overlap;
- code-size or RAM changes;
- generated assembly showing optimization-sensitive behavior;
- preprocessor expansion proving a configuration defect.

Record compiler identity/version, full command, defines, standard, optimization, linker script, map output, and relevant diagnostic lines.

## Hardware-document evidence

For a peripheral claim, record the exact part/known silicon revision, document identifier and revision, and section/table or applicable erratum. Distinguish recommended operating limits, absolute maximum ratings, typical observations and guaranteed bounds; include the conditions and units relevant to the trigger. A value copied from a similar MCU or an unqualified typical value cannot establish this target's failure threshold.

Compare the cited behavior with the local HAL/BSP version and real call sequence, including its timeout, error and recovery paths. Keep a document/code disagreement explicit; do not silently redefine protocol behavior or patch vendor code to make the evidence agree. Missing applicability remains an assumption or requirement ambiguity.

## Simulator or emulator proof

Record:

- simulator/emulator and version;
- emulated MCU/core and limitations;
- firmware configuration/build ID;
- startup and peripheral models used;
- exact steps and captured output.

Do not claim proof for behavior the simulator does not model.

## Target/HIL proof

Record:

- board and revision;
- MCU part number and silicon revision when known;
- firmware configuration and build identifier;
- toolchain and optimization;
- clock/peripheral setup;
- debugger, UART, SWO, RTT, ETM, trace, logic analyzer, or oscilloscope setup;
- exact reproduction procedure;
- raw captured output and timestamps where relevant.

For faults, capture available fault status registers, stacked PC/LR, reset reason, and relevant logs without altering fault behavior.

## Race and concurrency proof

Prefer controlled scheduling, explicit ISR injection, mocked interrupt points, RTOS test hooks, or repeated target stress with measurable reproduction count. State:

- participating contexts and priorities;
- shared object and access widths;
- required interleaving;
- atomicity/memory-order assumptions;
- reproduction count and iteration count.

Do not call a race confirmed merely because shared data lacks `volatile` or because `volatile` is present.

## Intermittent defects

For failures that appear only on some runs (races, timing windows, rare inputs, noise):

- Fix the harness, schedule and stress parameters, run `n` iterations and record the failure count `k`. Report `k/n`, not a single observation.
- Make the run reproducible where possible: fixed seed, deterministic interleaving hooks, recorded timing parameters.
- After the fix, run the same configuration for `N` iterations with zero failures. To reject the original failure rate `p = k/n` at about 95 % confidence, use `N >= 3 / p` (rule of three); for example `N >= 3000` when the baseline was 1 failure in 1000 runs.
- State the residual claim precisely: "0 failures in `N` runs; a failure rate at or above `3/N` is excluded at about 95 % confidence." Zero failures never proves absence.
- If the required `N` is impractical (long target runs), report the achieved `N`, the resulting bound and the reduced confidence. Prefer a deterministic interleaving proof that removes the dependence on chance.

## Timeout and hang proof

- Execute under a bounded external timeout.
- Record timeout duration and why it is sufficient.
- Capture last state/log/register evidence.
- Never permit the audit command to hang indefinitely.

## Performance proof

State:

- host or target environment;
- compiler and optimization;
- fixed input and repetition count;
- measured quantity and instrumentation;
- raw measurements;
- acceptable limit or baseline and its source;
- uncertainty and target representativeness.

Host timing can establish relative algorithmic differences, not target cycle/deadline compliance. Target timing should use cycles, trace, GPIO instrumentation, or an equivalent target-relevant method.

## Unverified risk

Use when execution is blocked by unavailable hardware, toolchain, generated files, credentials, or proprietary equipment.

Report:

- precise claim;
- why it remains plausible;
- exact blocker;
- minimum evidence required to confirm or reject it;
- why no production change was made.
