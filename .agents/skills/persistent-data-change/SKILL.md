---
name: persistent-data-change
description: Plans and implements changes to persistent data in MCU firmware (NVM, Flash, EEPROM records, settings, calibration, logs) safely. Use when adding, removing or changing fields of a stored record, changing its version, integrity check, copy scheme, sector layout or defaults, or when writing a migration. Models the current layout and its load/save paths, classifies compatibility, gets approval for the design, implements with layout asserts, migration and power-loss-safe ordering, and tests blank, corrupted, older-version and interrupted-write cases.
compatibility: Requires repository access and the project's build and Ceedling setup. Power-loss and Flash timing behavior on real hardware need bench or HIL evidence; host tests use a fake storage wrapper.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-persistent-data
---

# Persistent Data Change

A stored record outlives the firmware that wrote it. A layout change must keep every device loadable: after an update, after a downgrade where supported, after a power loss in the middle of a write, and with blank or corrupted storage.

Read `references/persistent-data-checklist.md` in Phases 1-2 and use its test matrix in Phase 4.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. Coding follows `firmware-feature-implementer` (codebase conventions, simple code, naming); tests follow `ceedling-test-generator`; the result is reviewed with `firmware-code-reviewer`.

## Core rules

- Every persistent layout change is a critical decision (`AGENTS.md`, data model changes). The design in Phase 2 is approved by the user before any code changes.
- Follow `.agents/project/project-overview.md` "Persistent-data layout" and "Project decisions". If they are `TODO`, ask how versioning, integrity, copies and field deployment are handled; do not assume.
- Migration is written from every record version that exists on devices in the field. During development, while no devices are in the field, no migration is written: an older image is rejected by the version/length check and defaults are loaded. Take the field status from the project overview; ask when it does not say.
- Downgrade behavior (what older firmware does with the new image) is decided by the user for every change; present the options in the design and never assume one.
- Storage is reached only through the project wrapper (`flash_read()`, `flash_write()`, `flash_erase_sector()`, ...).
- Never invent Flash characteristics (page size, write granularity, erase time, endurance); take them from the reference manual or project facts, or leave a `TODO` and ask.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Identify the record(s), their storage area, and the requested change.

## Phase 1: Model the current state

Record with code locations:

- record layout: fields, types, sizes, offsets, padding, byte order, existing `sizeof`/`offsetof` asserts;
- header: magic, version, length, sequence or counter, integrity check and what it covers;
- copy scheme: single, dual (A/B) or log-structured; how the valid copy is chosen;
- write path: order of erase, data write, header/commit write and verification; write granularity and alignment;
- load path: validation order, fallback to the other copy, fallback to defaults, and what is logged;
- defaults: where they come from and when they are written back;
- consumers: every module that reads or writes the record, including early boot and bootloader;
- Flash budget: sector size, current and new record size, erase cycles per day versus endurance.

## Phase 2: Design and approval

Classify the change:

| Class | Example | Requirement |
|-------|---------|-------------|
| Compatible extension | New field appended before the integrity check, older images still accepted | Length/version check that gives the new field its default when loading an older image |
| Incompatible change | Field removed, resized, reordered, type or unit changed | Version bump and a migration from every version still in the field, or an approved decision to reset to defaults |
| Scheme change | Copy scheme, integrity check, sector or address changed | Explicit design for the transition boot, including power loss during it |

Design content:

- new layout table with offsets and sizes, and the asserts that will lock it;
- version and length handling, defaults for new fields;
- migration steps per supported older version, written so a power loss at any point leaves at least one loadable copy;
- downgrade behavior, as a question to the user with the options: older firmware rejects the image and loads defaults, older firmware reads the part it knows and ignores the tail, or downgrade is not allowed;
- Flash budget and endurance effect;
- tests from the checklist matrix.

Present the design with a recommendation and wait for approval.

## Phase 3: Implement

- Apply the approved design with the smallest change; follow `firmware-feature-implementer` Phases 2-4 for conventions, naming and rule checks.
- Add or update `_Static_assert` for `sizeof` and each field `offsetof`, measured on the project toolchain.
- Keep write ordering power-loss safe: new data is complete and verified before the old valid copy is invalidated.
- Migration code is bounded, runs once per boot at most, and logs its outcome through the project logging module.

## Phase 4: Test

Apply `ceedling-test-generator` with a fake storage wrapper that can be preloaded with images and can stop after the Nth write or erase. Cover the matrix in `references/persistent-data-checklist.md`: blank, corrupted, wrong length, each supported older version, both copies invalid, interrupted write at every step, round trip, and defaults.

## Phase 5: Review

Apply `firmware-code-reviewer` (full depth, `Change` scope) and fix `Blocking` findings in the new code.

## Phase 6: Report

Report in the conversation language:

- before/after layout tables and version;
- compatibility class and the approved decisions;
- compatibility matrix: old firmware with new data, new firmware with each old data version, blank and corrupted storage;
- migration and power-loss ordering summary;
- tests and results; layout assert values;
- Flash budget and endurance figures with their sources;
- target-only items not verified (real power loss, Flash timing) and the bench test that would verify them.

Then complete per shared workflow policy section 8.
