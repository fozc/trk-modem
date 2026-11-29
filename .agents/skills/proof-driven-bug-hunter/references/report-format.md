# Report Evidence Guide

Use the fields below as a reference, not a mandatory long-form response. Match the conversation language and task size; omit inapplicable or repeated sections. Retain material findings with location, trigger, impact, actual verification and untested limits. A clean review may be a short scope/result/verification statement. Show full diffs when requested; otherwise summarize behavior and link changed files. No fixed closing phrase or new turn is required for authorized work.

```markdown
## Summary
<1-3 sentences: confirmed finding count, fixes applied, verification status, and overall risk>

## Scope and environment
- Scope:
- Target MCU / board:
- Compiler / toolchain:
- C standard / optimization:
- RTOS / bare metal:
- Relevant configuration:
- Evidence environment: Host | Simulator | Target/HIL | Compiler/Linker
- Limitations:

## Findings

### F1 - <Type> - <Severity> - <short title>
- Entry mode: Handoff | Symptom | Audit
- Domain:
- Location:
- Target context:
- Claim:
- Trigger:
- Impact:
- Severity basis:
- Root cause:
- Triage evidence and rejected hypotheses (Symptom mode):
- Proof before: `.temp_files/prove_F1_<slug>.c`
- Command:
- Key output:
- Fix:
- Proof after: `.temp_files/verify_F1_<slug>.c`
- Control case (before / after):
- Reproduction rate before / after (intermittent only):
- Verification edge cases:
- Sibling instances:
- Risk / behavior change:
- Hardware assumptions:

### F2 ...

### F3 ...

## Unverified risks
<Items that could not be executed or proven. State blockers and required evidence. Write `None` when empty.>

## Diff
<Change summary and file links; full diff when requested>

## Build / test / analysis results
- Baseline repository status:
- Before fix: `<command>` -> <result>
- After fix: `<command>` -> <result>
- Warnings / static analysis:
- Size / map impact:
- Target/HIL result:
- Checks not run and why:

## Files created in .temp_files/
<Complete list>

## Out of scope / not done
<Anything observed but not changed, with reason>

## Suggested next steps
<Optional, maximum 3 bullets>
```
