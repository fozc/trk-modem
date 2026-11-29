---
name: bootloader-security-auditor
description: Audits the bootloader and firmware update path of MCU firmware - boot chain and handoff to the application, image format and validation, authenticity and integrity, anti-rollback, power-loss safety of updates, slot and metadata handling, key storage, write protection, debug lock and readout protection. Use when the product has a bootloader or any field update mechanism (OTA, serial, USB, DFU) and the user asks to review it, or when a review touches boot, update, image or key code. Detects when no bootloader or update path exists and stops. Review-only.
compatibility: Requires repository access to the bootloader and the application update code, linker scripts and image tooling. Handoff, write protection, readout protection and power-loss behavior on hardware need authorized target evidence through hardware-test; option-byte changes are never made by this skill.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-boot-security
---

# Bootloader Security Auditor

A device must boot only firmware it is meant to run, must never be left unbootable by an update, and must not give away its code or keys. This skill checks those properties along the real boot and update paths.

Read `references/boot-update-checklist.md` in Phases 2-5.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. Review-only: confirmed defects go to `proof-driven-bug-hunter`, transfer-protocol parsing depth to `protocol-conformance-auditor` and `embedded-c-runtime-safety-auditor`, persistent metadata changes to `persistent-data-change`.

## Core rules

- Security expectations come from the project's requirements and `.agents/project/project-overview.md`. Where they are silent, apply these decisions (user decisions 2026-11-24):
  - **Authenticity:** if a signature is required, a missing or bypassable signature check is a finding. If no requirement exists, integrity (CRC/hash) is accepted, the risk "an unauthorized image can be installed" is stated in the report, and the user is asked whether a signature is required.
  - **Anti-rollback:** a finding when required; otherwise the risk "an older image with known defects can be installed" is reported as a note.
  - **Power loss:** the device must never become unbootable. Any architecture is accepted (dual slot, recovery mode in the bootloader, ...) as long as a power loss at any moment of an update leaves the device booting the old image, the new image, or a recovery mode that can reinstall. Anything else is a finding.
  - **Debug lock:** the release/production flow must document how readout protection and debug lock are applied; undocumented is a finding. This skill only checks; it never changes option bytes or protection levels.
- Development keys follow `.agents/project/project-overview.md` "Project decisions". Keys tracked on purpose are not removed or rotated by this skill; report only whether they could end up in production images.
- Never invent memory addresses, protection levels or option-byte behavior; cite the reference manual or the linker script.

## Phase 0: Scope and applicability

Apply sections 2 and 3 of the shared workflow policy. Search for a bootloader or update path: a separate bootloader project or region in the linker scripts, an application start address other than the Flash base, VTOR relocation, a jump-to-application routine, image headers, update/OTA/DFU/serial download code, Flash writes reachable from a communication handler.

If none exists, report `Not applicable` with the evidence searched and stop.

## Phase 1: Architecture model

Record with locations:

- memory map: bootloader, application slot(s), metadata, configuration, key storage, recovery areas, and their write protection;
- boot flow: reset -> bootloader checks -> slot selection -> handoff;
- update flow: receive -> store -> verify -> activate -> first boot -> confirm or fall back;
- image format: header fields (magic, version, length, target/board identifier, hash or signature, flags) and what each check covers;
- keys: type, location, provisioning, who can change them;
- the applicable security expectations from Core rules.

## Phase 2: Boot chain and handoff

Walk the checklist sections "Boot validation" and "Handoff" against the boot flow.

## Phase 3: Update path

Walk "Image validation", "Update robustness" and "Transfer path" against the update flow. Every check that can be bypassed, skipped on an error path, or performed on data other than what is finally booted is a candidate.

## Phase 4: Keys, protection and debug

Walk "Keys and secrets" and "Protection and debug".

## Phase 5: Prove

- Host harness around the real header parser and verification functions, with crafted images: correct image (control case), bad signature or hash, change in the last byte, truncated, oversized length field, wrong target identifier, older version, header only, two concatenated images.
- Power-loss safety with a fake Flash wrapper that stops after the Nth erase or write, for every step of the update and activation sequence; the next simulated boot must reach a bootable state.
- Handoff state, write protection, readout protection and real power-loss behavior need target evidence (`E3`) through `hardware-test` with explicit authorization; otherwise they stay `Unverified risk` with the exact device test described.

## Phase 6: Report

Report in the conversation language:

- applicability result and architecture summary (memory map, boot and update flows, image format);
- expectations applied for authenticity, rollback, power loss and debug lock, and their source;
- property table: property, status (`Met`, `Not met`, `Unverified`, `Not required`), evidence level, location;
- findings with classification, severity and evidence level;
- requirement questions (for example whether a signature is required);
- unverified target items with proposed device tests; handoffs.

Then complete per shared workflow policy section 8.
