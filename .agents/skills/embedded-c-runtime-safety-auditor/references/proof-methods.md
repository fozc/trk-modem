# Runtime Safety Proof Methods

## Evidence hierarchy

1. Existing repository test
2. Existing host/SIL framework
3. Minimal host C harness compiling real scoped source
4. Compiler, sanitizer, static analyzer, preprocessor, assembly, object, linker, or map evidence
5. Simulator/emulator
6. Target/HIL

## Range proof

Document input origin, declared type, validation, caller assumptions, configuration limits, arithmetic conversions, intermediate ranges, destination range, and exact trigger. Use mathematical reasoning together with an executable harness or compiler evidence.

## Host harness

Compile the real scoped `.c` implementation and stub only environment boundaries. Match relevant defines, packing, standard, include paths, and compiler options. Do not infer MCU alignment, timing, atomicity, or ABI from the host.

## Sanitizers

Sanitizers can provide strong evidence for language-level undefined behavior, bounds errors, and lifetime errors when the path is representative. Record compiler/version and flags. A clean sanitizer run is not proof of absence.

## Compiler and assembly evidence

Use target compiler output when a claim depends on integer width, ABI, optimization, alignment, aliasing, bit-fields, or generated access. Record the complete command, target flags, optimization, and relevant assembly/diagnostic lines.

## Stack evidence

Prefer existing stack-usage files, call-graph output, linker/map data, RTOS high-water marks, static stack analysis, or bounded target measurements. Include interrupt nesting and separate ISR/task stacks where applicable. Host stack use is not target evidence.

## Target/HIL

Record board/MCU, compiler, optimization, build ID, input, instrumentation, fault registers, reset reason, stack evidence, and raw logs/traces. Bound destructive tests and preserve recovery.

## Required output

For a confirmed defect, include:

```text
EXPECTED: ...
ACTUAL: ...
TRIGGER: ...
TARGET ASSUMPTIONS: ...
PROBLEM CONFIRMED
```

If evidence cannot establish applicability or reachability, classify the item as unverified rather than confirmed.
