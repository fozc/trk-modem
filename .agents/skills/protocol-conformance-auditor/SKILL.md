---
name: protocol-conformance-auditor
description: Audits an embedded C/C++ communication protocol implementation against its specification (standard protocols such as Modbus RTU or IEC 60870-5-104, or the project's own protocol documents). Use when asked whether a protocol is implemented correctly, before interoperability tests, or after protocol changes. Builds a specification model and an implementation model, produces a clause-by-clause conformance matrix (framing, field encoding, addressing, commands, error responses, timing, session state, malformed input), and proves deviations with specification vectors. Review-only.
compatibility: Requires repository access and the protocol specification (standard, project document or interface description). Without a specification, only internal consistency is checked and deviations stay Requirement ambiguity. Executed proof uses the project's host test setup; bus timing needs bench or HIL evidence.
metadata:
  author: Fatih Ozcan
  version: "1.0.0"
  domain: embedded-protocols
---

# Protocol Conformance Auditor

Check that the firmware speaks the protocol exactly as specified: every frame it accepts, rejects, sends and times out on. The specification is the expected-behavior source; the code is never its own reference.

Read `references/conformance-checklist.md` in Phases 1-3 and `references/report-format.md` for the report.

## Shared workflow policy

Read and apply `.agents/skills/_shared/workflow-policy.md` first. Review-only: confirmed deviations go to `proof-driven-bug-hunter`; missing tests go to `ceedling-test-generator`.

## Core rules

- Identify the exact specification and version (document, clause numbers, revision). If several versions or profiles exist, ask which one the product claims.
- **No written specification:** derive a draft specification from the code (frame structure, commands, error responses, timing, state) using the Phase 1 headings, mark every item as derived, and present it to the user. Only the approved draft becomes the expected-behavior source; until then items stay `Requirement ambiguity`. Recommend saving the approved draft as a project protocol document.
- **Ambiguous clause:** present the possible interpretations and the one the code implements, and ask the user to decide. Record the decision as a proposed entry for `.agents/project/project-overview.md` "Project decisions" so that later audits do not ask again.
- Every conformance item cites a specification clause and a code location.
- An intentional deviation recorded in `.agents/project/project-overview.md` "Project decisions" or in a project interface document is reported as `Documented deviation`, not as a defect.
- Concurrency of the receive path and buffer arithmetic are traced only as far as conformance needs; deep analysis is handed to `concurrency-isr-auditor` and `embedded-c-runtime-safety-auditor`.
- Never invent protocol values (timeouts, codes, limits). Missing values are `Requirement ambiguity`.

## Phase 0: Resolve scope

Apply sections 2 and 3 of the shared workflow policy. Fix the protocol, its specification and version, the role of the device (master/slave, client/server, controlling/controlled station), and the code in scope (driver, framing, parser, encoder, dispatcher, application handlers).

## Phase 1: Specification model

Extract from the specification, with clause references:

- frame structure: fields, sizes, order, byte and bit order, value ranges, padding;
- integrity check: algorithm and all parameters (polynomial, initial value, reflection, final XOR, byte order of the check value) plus the specification's test vector;
- addressing: unicast, broadcast, group, reserved addresses and the required response to each;
- commands or function codes supported by the claimed profile, with request and response formats;
- error handling: exception/negative responses, which errors are answered and which are silently discarded;
- timing: inter-character and inter-frame gaps, response timeouts, retries, keep-alive, idle and session timeouts;
- session and state: connection setup, sequence numbers, windowing, acknowledgments, reset behavior;
- limits: maximum frame and payload length, number of registers/objects per request.

## Phase 2: Implementation model

Trace the real paths:

- receive: driver/ISR -> buffer -> frame detection -> integrity check -> address filter -> parser -> dispatcher -> handler;
- transmit: handler -> encoder -> integrity check -> driver;
- timers and state: which timer enforces each specification timing, where sequence and session state live, how errors reset state.

Record each element with its file and symbol.

## Phase 3: Conformance matrix

Build the matrix from Phase 1 items and Phase 2 locations. Status values:

| Status | Meaning |
|--------|---------|
| `Conforms` | Implementation matches the clause on the traced path |
| `Deviates` | Implementation behaves differently from the clause |
| `Missing` | Required by the claimed profile, not implemented |
| `Extra` | Implemented but not in the specification or profile (vendor extension, debug command) |
| `Documented deviation` | Differs, and the difference is recorded as a project decision |
| `Ambiguous` | Specification or code path does not allow a decision |

Use `references/conformance-checklist.md` so that malformed input, boundaries and timing are not skipped.

## Phase 4: Prove deviations

For each `Deviates` or `Missing` item with functional impact:

- build a host harness around the real parser/encoder (see `proof-driven-bug-hunter` proof methods, "Compiling the real module on the host");
- drive specification vectors: the specification's example frames, integrity-check test vectors, maximum-length frame, length plus one, wrong integrity check, unknown command, broadcast, reserved address, truncated and concatenated frames;
- include a control case that the code handles correctly;
- for timing items, host evidence can show the configured values and state handling only; actual bus timing needs a bench capture or protocol analyzer (`E3`), otherwise the item stays `Unverified risk`.

## Phase 5: Report

Use `references/report-format.md`. Include the full matrix, proven deviations with evidence level, documented deviations, extras with their risk, ambiguities with the question to resolve them, and handoffs.

Then complete per shared workflow policy section 8.
