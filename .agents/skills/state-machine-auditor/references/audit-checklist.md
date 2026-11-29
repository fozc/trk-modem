# State Machine Audit Checklist

## Model extraction
- Initial state and initialization order
- All state write sites
- Events and event sources
- Guards and guard side effects
- Entry, exit, and transition actions
- Nested/orthogonal states
- Timers, retries, and counters
- Persistent state across reset

## Contiki continuation and timer context (when the project uses Contiki)
- Inspect the local `process.h`/protothread macro expansion: automatic values needed across a wait/yield must have valid persistent storage or be recomputed before use. Adding `static` is not automatically correct when instances share the function.
- Code before `PROCESS_BEGIN()` runs on subsequent invocations too; check whether it unintentionally resets state or repeats a side effect.
- A nested `switch` containing wait/yield macros can bind continuation `case` labels to the wrong switch. Check actual macro expansion and reachable resume paths before classifying it.
- A timer wait must distinguish the intended timer from other events where the transition requires that identity. Verify `etimer` ownership and callback context against local `etimer.c`/`ctimer.c`, rather than assuming every callback is an ISR.
- On process exit/restart, inspect what the kernel already removes and what remains owned by the module; check stale callback data and duplicate timer setup without adding redundant cleanup.

## Transition defects
- Event ignored in a reachable state
- Missing default/error path
- Invalid transition accepted
- Transition action occurs before guard/validation
- State updated before action succeeds
- Partial transition leaves stale outputs
- Re-entry repeats non-idempotent action
- Timeout boundary and tick wrap issues
- Reset/abort/fault path missing
- Recovery bypasses required initialization

## Reachability and safety
- Unreachable or dead state
- Livelock/oscillation between states
- State with no exit
- Safe state not reachable on fault
- Alarm/status disagrees with actual state
- Multiple contexts write state without ownership
