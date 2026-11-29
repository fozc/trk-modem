# Firmware Test Coverage Review Checklist

## Functional behavior
- Nominal behavior and output assertions
- Boundary values and zero/max lengths
- Invalid/malformed input
- Error propagation and status codes
- Retry, timeout, abort, and recovery
- Reset and reinitialization
- State-machine transitions and forbidden transitions

## Embedded-specific behavior
- Tick wraparound and timing boundaries
- ISR/task/main interactions
- DMA start/complete/error/abort ownership
- Peripheral faults and busy states
- Flash/NVM power-loss and corruption
- Boot/update image acceptance and recovery
- Watchdog and fault-handler behavior
- Compile-time features and board variants

## Test quality
- Assertion detects the intended failure
- Test reaches claimed branch/state
- Stub matches the real contract
- Test does not duplicate production algorithm
- Deterministic time and event control
- No hidden test order or shared-state dependency
- Failure messages identify expected and actual values
- Target-only claims are not inferred from host tests

## Coverage interpretation
- Line coverage without branch behavior
- Branch coverage without boundary values
- Mock-heavy test bypassing integration contract
- Only unit tests where a computation or cross-module flow changed (missing algorithm or flow test)
- Edge-case categories skipped without a stated reason
- Untested error paths hidden behind high aggregate coverage
- Missing configuration/build variants
