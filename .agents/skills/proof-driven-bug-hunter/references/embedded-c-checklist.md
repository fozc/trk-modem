# Embedded C/C++ Audit Checklist

Use only the sections relevant to the confirmed scope. A checklist item is not a finding until Phase 2 proves a concrete failure.

## C language and memory

- Out-of-bounds access, incorrect buffer length, and terminator errors
- Null, stale, invalid, or escaped pointers
- Uninitialized reads and object lifetime violations
- Invalid pointer arithmetic or incompatible pointer conversion
- Alignment faults, strict-aliasing violations, and packed-structure assumptions
- Incorrect `sizeof`, overlapping `memcpy`, or unsafe string operations
- Stack exhaustion, uncontrolled recursion, or oversized automatic objects
- Signed overflow, negative/oversized shifts, division edge cases
- Integer promotion, narrowing, sign conversion, and truncation
- Enum-width, bit-field, endian, wire-format, and ABI assumptions
- Undefined, unspecified, or implementation-defined behavior affecting the configured target

## C++ specific (C++ sources only)

- Object used outside its lifetime after placement `new` or an explicit destructor call; storage too small or misaligned
- Allocation path reaching the system heap, or pool-exhaustion handling that violates `cpp.instructions.md`
- `std::optional::value()`, `.at()` or other calls that reach `std::terminate` with exceptions disabled
- Function-local statics first initialized from ISR context with `-fno-threadsafe-statics`; static initialization order across translation units
- `std::span` or `std::string_view` outliving its storage; `string_view::data()` passed where a terminator is required
- Virtual call, `std::function` or lambda capture with lifetime or allocation cost on an ISR or real-time path

## ISR, concurrency, DMA, and RTOS

- ISR/main, ISR/task, or task/task races
- Non-atomic read-modify-write and torn multiword access
- Incorrect critical-section boundaries or interrupt-priority assumptions
- Lost events caused by boolean flags
- Reentrancy violations and static/shared scratch buffers
- Invalid ISR-safe RTOS API usage
- Deadlock, starvation, priority inversion, queue overflow, missed notifications
- DMA buffer ownership, lifetime, alignment, cache coherency, and completion races
- Incorrect reliance on `volatile`
- Required compiler/CPU memory ordering or barriers

## MMIO and peripherals

- Incorrect masks, shifts, field widths, or reserved-bit handling
- Unsafe read-modify-write on W1C, read-clear, self-clearing, write-only, or mixed-semantic registers
- Missing ordering, barriers, stabilization delay, or readiness/fault checks
- Clock, reset, power-state, or initialization-order defects
- Peripheral/GPIO ownership and alternate-function errors
- Infinite polling or missing timeout
- Incorrect interrupt/fault flag acknowledgement
- Watchdog servicing that hides deadlock or violates the intended supervision window

## Timing and state

- Tick wraparound and incorrect timeout arithmetic
- Unit conversion overflow, precision loss, or wrong clock source
- Off-by-one counters, ring buffers, and retry limits
- Missing, invalid, or unreachable state transitions
- Stale state after reset, abort, timeout, or communication loss
- Non-idempotent retries and duplicated side effects
- Unbounded loops, retries, or blocking in ISR/critical sections

## Protocol and parsing

- Length, framing, escaping, CRC/checksum, sequence, and partial-frame errors
- Malformed input causing desynchronization or out-of-bounds access
- Timeout/retry interactions and duplicate-frame handling
- Endianness, packing, alignment, and serialization mismatches
- Error paths falsely reporting success

## Bootloader and firmware update

- Image-boundary and slot-size errors
- Validation performed after unsafe use or installation
- Vector-table/MSP/reset-handler validation errors
- Incorrect handoff, interrupt state, cache state, or peripheral state
- Interrupted update, power-loss, rollback, retry, and recovery defects
- Signature/hash/authenticity bypasses or fail-open paths
- Anti-rollback and metadata consistency failures

## Flash, EEPROM, and NVM

- Erase/write bounds and alignment
- Interrupted-write and power-loss integrity
- Missing validity/version/CRC handling
- Wear/endurance and repeated-write hot spots
- Stale calibration/configuration data after migration
- Atomicity of metadata and payload updates

## Safety and security

- Failure to enter or maintain a defined safe state
- Faults silently reported as success
- Missing plausibility/range checks at trust boundaries
- Bypassable authentication, image validation, or debug/manufacturing controls
- Secret/key leakage in logs, buffers, crash dumps, or diagnostics
- Unsafe default or fail-open behavior

## Performance and resource behavior

Only report when measured or deterministically counted.

- Excessive ISR or critical-section duration
- Deadline misses, latency spikes, throughput loss
- Redundant polling, I/O, copying, serialization, or computation
- Unbounded data growth, stack growth, or heap fragmentation
- Flash/RAM growth significant against an identified budget
- O(n^2) or worse behavior on reachable bounded MCU inputs
