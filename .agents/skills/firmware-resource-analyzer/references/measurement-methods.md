# Measurement Methods

Use the project's own toolchain binaries (the `arm-none-eabi-` prefix or the one recorded in the project overview). Commands below are examples; record the exact commands and versions used.

## Build prerequisites

- Map file generation (`-Wl,-Map=<file>.map`) and, for symbol references, `-Wl,--cref`.
- Per-function stack usage: `-fstack-usage` (writes `.su` files next to the objects).
- Call graph for stack depth: GCC 10 or later `-fcallgraph-info=su` (writes `.ci` files), or a disassembly-based call graph from `objdump -d` when that option is unavailable.
- These flags are added only to an analysis build, not to the production configuration, unless the project already uses them.

## Memory

| Question | Method |
|----------|--------|
| Usage per section | `arm-none-eabi-size -A <file>.elf` |
| Usage per region | Memory configuration table at the top of the map file |
| Largest symbols | `arm-none-eabi-nm --size-sort -S -C <file>.elf` |
| Why a library object is linked | "Archive member included to satisfy reference by file (symbol)" section of the map file; `--cref` table |
| Change delta | Run the same commands on both builds and compare per region and per symbol |

## Stack

- Read every `.su` file: `function  bytes  static|dynamic|bounded`.
- Build the call graph per entry point and sum frames along the deepest path.
- Main stack worst case = deepest main-context path + for each preemption level, the deepest ISR path at that level + one exception frame per nesting level (8 words without FPU context, 26 words with lazy FPU stacking; check the core and FPU configuration).
- Target high-water: fill the stack with a known pattern at startup (stack painting), run the worst-case scenarios, then find the deepest overwritten word through the profiling module or the debugger.

## Profiling module (required features)

When the project has no profiling module, `firmware-feature-implementer` designs one with these features and presents it for approval:

- enabled by a single compile-time switch; when disabled it compiles to nothing;
- cycle-accurate timestamps from the core cycle counter (DWT `CYCCNT` on Cortex-M cores that have it) behind a project wrapper;
- named measurement points for ISR entry/exit and code sections: count, minimum, maximum, last, total cycles;
- CPU load from idle time: cycles spent in the idle loop versus total over a fixed window;
- longest interrupt-disabled interval for instrumented critical sections;
- stack painting and high-water readout per stack;
- results readable through the existing console/shell command or log, without blocking time-critical code;
- measurement overhead documented so that results can be corrected.

## Timing evidence

- Convert cycles to time with the configured core clock taken from the clock configuration, not assumed.
- Report maximum values from the worst-case scenario, with the scenario described.
- GPIO toggling with a logic analyzer or oscilloscope is an alternative for single ISRs; record the setup.
