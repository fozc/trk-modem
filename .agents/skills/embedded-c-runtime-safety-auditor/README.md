# Embedded C Runtime Safety Auditor

Portable recurring-review Agent Skill for MCU embedded C runtime safety.

## Purpose

Reviews integer arithmetic, conversions, bounds, pointer/object lifetime, initialization, alignment, aliasing, bit operations, stack/heap usage, ABI assumptions, and undefined or implementation-defined behavior.

The default mode is review-only. Confirmed candidates can be passed to `proof-driven-bug-hunter` for reproduction, minimal patching, and before/after verification.

## Install

Place this entire directory in the platform's skill directory. Keep the directory name `embedded-c-runtime-safety-auditor` and the entry file `SKILL.md` unchanged.

## Validate

```sh
./scripts/validate-skill.sh .
```

## Example

```text
Use embedded-c-runtime-safety-auditor.
SCOPE: Src/protocol/frame_parser.c and Inc/protocol/frame_parser.h
Review only by default. Modify production code only when the current task authorizes an audit-and-fix workflow; that authorization does not require a separate turn.
```
