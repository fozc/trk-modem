# Hierarchical Preconditions Model

## Purpose

Preconditions must guide setup without repeating the same statements across hundreds of checklist items.

## Level 1: Global Preconditions

IDs: `GP-001`, `GP-002`, ...

Use only when a condition:

- applies to most tests;
- remains true throughout a normal test session;
- does not invalidate negative or fault-focused scenarios;
- is not specific to one feature group.

Recommended ordering:

1. safety authorization and controlled test area;
2. product identity and hardware revision;
3. approved firmware/configuration;
4. required calibration or baseline configuration;
5. power and common connections;
6. common test equipment readiness;
7. initial device health and log/evidence setup.

Examples:

```text
GP-001: Confirm that the product model and hardware revision match the checklist applicability.
GP-002: Load and record the approved firmware version and configuration.
GP-003: Establish the approved power source and protective test setup.
GP-004: Ensure the physical operating area is clear and device movement can occur safely.
```

Do not define `no active alarm` as global if alarm tests need alarms active. Put it at feature-group or test level.

## Level 2: Feature-Group Preconditions

IDs: `FGP-MOTION-001`, `FGP-COMM-001`, `FGP-ALARM-001`, ...

Use for repeatable setup shared by one functional group.

Recommended feature groups:

- `STARTUP`
- `MOTION`
- `CONTROL`
- `COMM`
- `SENSOR`
- `ALARM`
- `FAULT`
- `RECOVERY`
- `POWER`
- `CAL`
- `SERVICE`
- `PERSIST`

Order within each group:

1. equipment/fixture connection;
2. device mode or state;
3. relevant sensor/actuator baseline;
4. group-specific clearance or safety condition;
5. communication/logging readiness.

## Level 3: Test-Specific Preconditions

IDs: `TP-DFT-MOTION-001-01`, ...

Use only when the condition belongs to one test. Include the safe method of establishing the condition when necessary.

Examples:

```text
TP-DFT-MOTION-004-01: Activate the upper-limit input using the approved test fixture.
TP-DFT-COMM-012-01: Confirm the device is idle before disconnecting the wired control.
```

## Referencing

Each test lists IDs in setup order:

```text
Preconditions:
GP-001, GP-002, GP-003,
FGP-MOTION-001, FGP-MOTION-002,
TP-DFT-MOTION-004-01
```

## Overrides and exceptions

When a test intentionally violates a common condition:

```text
Overrides:
GP-007 is not applicable because this test verifies startup with an active alarm.
```

Use overrides sparingly. If many tests override a global condition, the condition belongs at a lower level.

## Contradiction checks

Reject or revise combinations such as:

- `device has no active alarm` and `alarm input active`;
- `communication connected` and `verify disconnected startup`;
- `calibration complete` and `verify uncalibrated behavior`;
- `device idle` and `disconnect power during movement`;
- `upper limit inactive` and `verify upper-limit interlock`.
