# Fault Handling Checklist

## Exception handlers

- Every fault exception has a handler; configurable faults (MemManage, BusFault, UsageFault) are enabled if the design expects them, otherwise they escalate to HardFault knowingly.
- The handler determines the active stack (MSP/PSP from `EXC_RETURN`) before reading the stacked frame.
- The handler works when the fault was caused by a stack overflow: it does not need much stack, or it switches to a reserved stack.
- Fault status registers (CFSR, HFSR, MMFAR, BFAR and their valid bits) are captured before anything can overwrite them.
- The handler does not call code that can fault again (logging through a faulted peripheral, Flash writes in a faulted state) without protection against recursion.
- The default handler for unused vectors leads to the same fault path, not to a silent infinite loop.
- The handler ends in a defined action (reset or safe halt) and does not return to the faulting code unless the design explicitly allows recovery.

## Assert and error propagation

- The project assert calls a `_Noreturn` handler that records file/line or an identifier and enters the fault path.
- Asserts check internal invariants only; external input errors are returned as `status_t`.
- Errors that a module cannot handle are propagated to a level that can, not discarded or only logged.
- Every `status_t` error path leaves state and outputs consistent.

## Safe state

- The safe state of every actuator and output is defined and documented.
- The fault path drives outputs to the safe state early, using minimal, independent code (direct GPIO through the wrapper, no dependence on the faulted subsystem).
- Peripherals that keep running without the CPU (PWM timers, DMA) are stopped or forced safe.
- Safe state is kept during and after the reset until normal initialization decides otherwise.

## Watchdog

- The watchdog is started early enough and cannot be disabled by application code after start.
- Refresh happens in one place that proves overall health (all required tasks or processes reported progress), not in an interrupt or a busy loop that runs even when the system is stuck.
- Timeout is longer than the longest legitimate blocking operation (Flash erase, long startup) and short enough for the safety requirement; both bounds have a source.
- Window watchdog limits match the refresh period with margin.
- Debug freeze behavior is known so bench results are not misread.

## Reset cause and crash record

- Reset cause is read once at startup, stored, and the hardware flags are cleared afterwards.
- Crash information (cause, PC, LR, fault registers, assert location, uptime) is kept in a no-init RAM section or written to persistent storage, protected by a magic value and integrity check.
- The record is reported after the reset (log, diagnostic command) and then cleared.
- Linker script places the no-init section outside the startup zero/copy regions.

## Recovery and boot loops

- Recovery choice per fault (reset, retry, degraded mode, latch) is defined.
- Retries are bounded and spaced.
- A boot or fault counter detects repeated resets and enters a safe degraded or latched mode instead of looping.
- Counters survive resets as designed and are cleared after a stable run period.

## Resources and power

- Stack overflow is detectable (MPU guard region, stack limit register on ARMv8-M, canary checked periodically) and handled through the fault path.
- Pool, queue and buffer exhaustion return errors and are counted or logged.
- Brown-out level is configured for the supply and the Flash write requirements; writes are not started below safe voltage.
- Clock failure (CSS) has a handler that moves to a safe clock and state.
