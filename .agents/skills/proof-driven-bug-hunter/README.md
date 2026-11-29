# Proof-Driven Bug Hunter

Portable Agent Skill for scoped, evidence-based MCU embedded-C auditing and minimal fixes.

## Package

```text
proof-driven-bug-hunter/
├── SKILL.md
├── README.md
├── assets/
│   └── report-template.md
├── references/
│   ├── embedded-c-checklist.md
│   ├── proof-methods.md
│   ├── report-format.md
│   └── severity-model.md
└── scripts/
    ├── init-audit.sh
    └── validate-skill.sh
```

## Installation

Place the complete `proof-driven-bug-hunter` directory in the skill directory supported by the agent platform. The parent directory name must remain `proof-driven-bug-hunter`, and the entry file must remain `SKILL.md`.

If a platform accepts uploaded skill archives, upload a ZIP with this directory as its single top-level folder.

## Manual use

For tools without automatic Agent Skill discovery, provide `SKILL.md` as the agent instruction and keep the `references/` and `assets/` paths available to the agent. If the tool supports repository instructions only, link to this `SKILL.md` from that instruction file.

## Validate the package

```sh
./proof-driven-bug-hunter/scripts/validate-skill.sh ./proof-driven-bug-hunter
```

## Initialize audit artifacts in a repository

From the target repository root:

```sh
/path/to/proof-driven-bug-hunter/scripts/init-audit.sh .
```

This creates `.temp_files/` only. It does not inspect or modify production code.

## Invocation examples

```text
Use proof-driven-bug-hunter.
SCOPE: Src/protocol/frame_parser.c and Inc/protocol/frame_parser.h
Audit the requested scope and fix proven findings when authorized, working in manageable batches without an arbitrary finding limit.
```

```text
Use proof-driven-bug-hunter.
SCOPE: <SCOPE>
```

Without an explicit scope, the skill infers the target from the conversation and repository (Phase 0) and asks only when materially different targets remain plausible.
