# Firmware Refactorer

Behavior-preserving simplification of existing embedded C/C++ code: pins current behavior with tests, applies small catalog transformations with build, test and rule checks after each step, and reviews the result with firmware-code-reviewer.

## Validate

```sh
./scripts/validate-skill.sh .
```

## Example

```text
Use firmware-refactorer.
Simplify Src/protocol/frame_parser.c without changing its behavior.
```
