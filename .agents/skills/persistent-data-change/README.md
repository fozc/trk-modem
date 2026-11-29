# Persistent Data Change

Safe changes to stored records: models the current layout, classifies compatibility, gets design approval, implements with layout asserts and power-loss-safe migration, and tests blank, corrupted, older-version and interrupted-write cases.

## Validate

```sh
./scripts/validate-skill.sh .
```

## Example

```text
Use persistent-data-change.
Add a calibration offset field to the settings record.
```
