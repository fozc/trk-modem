# Persistent Data Checklist

## Layout

- Every field has a fixed-width type; no `bool`, `enum` or pointer stored without a fixed representation.
- Byte order documented (CS-9.12); packed layout locked with `sizeof` and `offsetof` asserts (CS-5.5).
- Padding is explicit or excluded from the integrity check; reserved bytes have a defined value.
- New fields are added at the tail, before the integrity check, unless the design approved otherwise.
- Units and scaling stored with the field name (`temp_offset_centi_c`).

## Header and integrity

- Magic value distinguishes this record from blank (`0xFF...`) and from other records.
- Version identifies the layout; length allows reading older or newer images safely.
- Sequence or counter chooses the newest valid copy and handles wraparound.
- Integrity check covers header and data as designed; algorithm and parameters are documented.

## Write path

- Erase, write and commit order leaves at least one valid copy after a power loss at any step.
- Writes respect the Flash write granularity and alignment.
- Written data is read back and verified before it is treated as valid.
- Write frequency fits the Flash endurance over the product lifetime.
- Writes do not run from contexts where Flash operations stall time-critical code (check bank and interrupt constraints from the reference manual).

## Load path

- Validation order: magic, version, length, integrity, field ranges.
- Out-of-range field values are replaced with defaults or rejected as designed, never used as is.
- Fallback order: newest valid copy, older valid copy, defaults.
- The outcome (loaded, migrated, defaults) is logged and observable.

## Test matrix

| Case | Storage content | Expected result |
|------|-----------------|-----------------|
| Blank | Erased storage | Defaults loaded; written back only if the design says so |
| Current version | Valid image | All fields loaded unchanged |
| Each older version | Valid older image | Migrated values, new fields at defaults, version updated |
| Newer version | Image from newer firmware | Behavior from the downgrade design |
| Wrong magic | Other or garbage data | Treated as invalid |
| Wrong length | Length field too small or too large | Rejected without reading outside the record |
| Bad integrity check | Valid header, corrupted data | Rejected; other copy or defaults used |
| Both copies invalid | Two corrupted copies | Defaults loaded |
| Sequence wraparound | Copies around the wrap point | Newest copy chosen |
| Interrupted save | Power loss after each erase/write step | Next load returns the old or the new data, never a mix |
| Interrupted migration | Power loss during migration | Next boot completes or restarts migration correctly |
| Out-of-range field | Valid image with an invalid value | Field defaulted or record rejected as designed |
| Round trip | Save then load | Identical values |
