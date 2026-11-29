# Refactoring Catalog

Only the transformations below are used. Each is behavior-preserving when its conditions hold. The embedded hazards list what can silently change behavior on an MCU even when host tests still pass.

## General hazards (check for every step)

- **Volatile and MMIO access:** the number, width and order of `volatile` reads and writes must not change. Reading a status register can clear flags; combining or reordering accesses changes hardware behavior.
- **ISR-shared data:** do not move an access into or out of a critical section, change its width, split one access into several or merge several into one.
- **Evaluation order and side effects:** macro arguments evaluated more or fewer times, `&&`/`||` short-circuit order, and function calls with side effects inside expressions.
- **Integer types:** changing a variable's type changes promotions, overflow and wraparound. Type changes are not part of refactoring unless the result is proven identical over the full value range.
- **Timing:** busy-wait loops, delay counts, code in timing-critical paths, and code placed in special sections (`__attribute__((section))`, RAM functions) keep their behavior and placement.
- **Linkage and symbols:** `__weak` definitions, vector handler names, symbols used by the linker script or startup code, and names referenced from assembly or other languages are not renamed.
- **Stack:** extracting functions or adding locals can raise stack use in ISRs and deep call chains; check `-fstack-usage` when available.
- **Compile-time variants:** apply the step to every `#if` branch and check that each configured variant still builds.

## Transformations

Rows marked **(touched-function)** are the only steps `firmware-feature-implementer` and `proof-driven-bug-hunter` may apply to a function they already change (shared workflow policy section 1).

| Transformation | Use when | Conditions |
|----------------|----------|-----------|
| Reduce nesting with guard clauses **(touched-function)** | Validation wraps the normal path in nested `if`s | Same checks in the same order; every early exit performs the same cleanup and returns the same status as before |
| Extract function | A block has its own clear purpose or is repeated | New `static` function, defined before first use; same evaluation order; no new shared state; check stack in ISR paths |
| Inline function | A one-use helper hides simple logic | Not a public API, callback, `__weak` or address-taken function |
| Rename **(touched-function, internal names only)** | A name is unclear, abbreviated or breaks the naming rules | Internal symbols freely; public API, protocol, linker-visible and vendor names only with approval |
| Name a magic number **(touched-function)** | A literal carries meaning | Constant has the same type and value (keep `U` suffix and width macro); defined in the module or its config header |
| Remove duplication | The same logic appears in two or more places | The copies are proven identical in behavior, including edge cases and types |
| Remove dead code | Code is unreachable or a variable is never read | Unreachability proven for every build configuration; `#if 0` blocks are not removed without an explicit request |
| Simplify a condition **(touched-function)** | A condition is long, negated twice or repeated | Truth table identical; no change to short-circuit evaluation of calls with side effects |
| Replace an if-else chain with a `switch` | One variable is compared against constants | Same default behavior; `break` and fall-through follow CS-8.3 |
| Narrow variable scope **(touched-function)** | A variable is declared far from its use or at file scope without need | Lifetime and initialization semantics unchanged; `static` locals keep their persistence |
| Split a long function | A function exceeds CS-6.2 limits or mixes several jobs | Each part has a clear name; combined behavior and order identical |
| Introduce a parameter struct | More than 5 parameters | Internal functions freely; public functions only with approval |
| Align with the coding standard | Formatting, comment language or header deviates | Only in files already in scope; a formatting-only step is its own step and diff |

## Not refactoring

These change behavior or design and are handled by other skills:

- fixing a defect, adding validation or changing an error code (`proof-driven-bug-hunter`);
- adding features or options (`firmware-feature-implementer`);
- changing protection of ISR-shared data, memory layout, persistent formats or protocol fields;
- replacing an algorithm with a different one, even if "equivalent" in theory.
