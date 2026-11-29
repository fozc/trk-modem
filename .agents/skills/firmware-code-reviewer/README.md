# Firmware Code Reviewer

Complete review of embedded C/C++ code or a change: mechanical rule checks, build and configured analysis, behavioral review, and the concurrency, state-machine, runtime-safety and test-coverage auditors applied to every applicable area. Produces one report with a verdict and a check-coverage table.

## Validate

```sh
./scripts/validate-skill.sh .
```

## Rule checker

```sh
./scripts/check-rules.sh Src/module.c Inc/module.h
```

`ERROR` lines are rule violations, `WARN` lines need reviewer judgment, `INFO` lines route to a specialist auditor. Exit code 1 when any `ERROR` is found.

## Example

```text
Use firmware-code-reviewer.
SCOPE: changes in Src/protocol/ since the last release
```
