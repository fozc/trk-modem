# Functional Flow Analysis

## Device-level sources

Identify real external stimuli:

- button, wired control, touchscreen, switch, pedal, encoder;
- communication message or service command;
- sensor, limit, feedback, calibration, or diagnostic input;
- startup, reset, power transition, timeout, or reconnect event.

## Trace structure

For each function record:

```text
External stimulus
-> ingress function / ISR / callback / task
-> parser or command router
-> validation and state guards
-> interlocks and limits
-> command/state transition
-> driver/actuator/output
-> feedback and completion
-> alarm/status/response
```

## Observable behavior

A device functional test requires one or more observable results:

- physical movement or non-movement;
- relay, valve, motor, light, buzzer, or output behavior;
- display/control indication;
- communication response or status;
- alarm activation/clearance;
- measurable position, time, voltage, current, pressure, flow, or other output;
- safe-state or recovery transition;
- stored setting after restart.

Internal function execution alone is insufficient.

## Expected behavior sources

Rank expected behavior sources:

1. approved system/software requirement;
2. risk control or safety requirement;
3. interface/protocol specification;
4. user/service manual;
5. existing approved test;
6. explicit API/state invariant;
7. consistent reachable code behavior, marked as code-derived and requiring product confirmation.
