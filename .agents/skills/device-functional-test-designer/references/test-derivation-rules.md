# Device Test Derivation Rules

## Derive tests from real flows

For each reachable device flow, consider only applicable categories:

- nominal operation;
- exact physical/software limit;
- first rejected adjacent condition;
- active interlock;
- timeout or abort;
- communication interruption and restoration;
- fault detection, safe response, and recovery;
- reset/startup/power-cycle condition;
- persistence or calibration restoration;
- interaction with another active function.

Do not mechanically create every category for every function.

## High-value selection

Retain a test when it validates at least one of:

- user-visible feature;
- hazardous or safety-relevant output;
- explicit requirement or risk control;
- interlock or limit;
- externally exposed interface;
- confirmed defect regression;
- fault/recovery behavior;
- product-variant behavior;
- persistent configuration or calibration;
- behavior not adequately covered by an existing test.

## Deduplication

Treat tests as duplicates when they share:

- same applicable variant;
- same effective initial state;
- same stimulus;
- same guard/interlock path;
- same observable result;
- same acceptance criterion.

Merge variants using a parameter set only when the procedure and acceptance criteria remain genuinely identical.

## Step quality

- One action per numbered step where practical.
- State exactly which control, connector, message, fixture, or physical condition is used.
- Include a waiting condition only when its completion criterion is known.
- Add restoration steps for injected conditions and faults.
- Expected results must be observable and aligned with actions.
