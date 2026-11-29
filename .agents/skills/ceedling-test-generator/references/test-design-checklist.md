# Evidence-Based Ceedling Test Design Checklist

## Contract and reachability
- Public entry point and real caller identified
- Input source and reachable range established
- Preconditions and state established
- Expected behavior has a repository or requirement source
- Existing validation on the path accounted for
- Scenario is not duplicated by an existing effective test

## Assertions
- Return/status value
- Output parameters and buffer contents
- State transition
- Callback and side effect
- Error propagation
- Dependency interaction only when contractual
- No assertion-free execution-only tests

## Test documentation
- Doxygen block above each test: behavior, preconditions, method, expected results, source
- Expected results in the block match the assertions one to one
- Body comments explain boundary choice, fake contract and key assertions only
- Turkish, ASCII only; no line-by-line narration

## Test levels
- Unit test for each changed module
- Algorithm test over input/event sequences when a computation or state machine changed
- Flow test with real collaborating modules when cross-module data or control changed
- Only hardware, HAL, time and persistent-storage boundaries mocked in flow tests
- Reference values from requirement, standard, test vectors or documented hand calculation

## Embedded boundaries
- Zero, minimum, exact maximum, and first rejected value when reachable
- Arithmetic conversion boundary
- Partial/malformed external frame
- Timeout boundary using deterministic time abstraction
- Retry/abort/reset/recovery flow
- State transition and forbidden transition
- Configuration/build variant when testable on host
- Threshold/hysteresis exactly at the boundary and one step on each side
- Wrap-around of indices, ticks and sequence numbers
- Repeated call, call before init, call after error, re-init
- Blank, corrupted and older-layout persistent data
- Skipped edge-case categories listed with a reason

## Resource and asynchronous error contracts
- For a reachable multi-step operation, inject failure after acquisition and assert that owned resources are released once while resources never acquired are not released.
- Follow failure/timeout/abort with the next valid request when reuse is part of the contract; verify observable completion and preserved valid state, not just the first error return.
- If a boundary retains a pointer or completes asynchronously, the fake must retain/use it at the corresponding completion or abort point. An immediate copy or callback must not hide a production lifetime/ownership defect.
- Exercise minimum frame length and the adjacent rejected length through the real parser entry before payload-length subtraction; do not bypass upstream validation just to create an unreachable case.

## Exclusions
- Real ISR timing and priority behavior
- DMA/cache coherency without applicable simulation
- MMIO register semantics without a model
- Watchdog/reset-cause behavior
- Physical power-loss behavior
- Target ABI/alignment behavior on a dissimilar host

Assign exclusions to SIL, simulator, or HIL instead of generating misleading host tests.
