# State Machine Proof Playbook

## Event-sequence harness
Compile the real state handler. Stub input/output boundaries, provide deterministic time, and log each state, event, guard, action, and return value.

## Required trace
For each step record sequence number, previous state, event, relevant inputs, guard result, action, next state, outputs, and expected values.

## Requirement discipline
A surprising transition is not automatically a bug. Tie expected behavior to an explicit requirement, existing test, safety invariant, API contract, or internally consistent state invariant. Otherwise report ambiguity.

## Target proof
When behavior depends on hardware timing or concurrent events, capture event timestamps and state/output trace through RTT, SWO, UART, debugger, or logic analyzer.
