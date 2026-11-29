# Report Evidence Guide

Use the fields below as a reference, not a mandatory long-form response. Match the conversation language and task size; omit inapplicable or repeated sections. Retain material findings with location, trigger, impact, actual verification and untested limits. A clean review may be a short scope/result/verification statement. Show full diffs when requested; otherwise summarize behavior and link changed files. No fixed closing phrase or new turn is required for authorized work.

```markdown
## Summary
<scope, confirmed finding count, unverified-risk count, production-change status, overall confidence>

## Scope and target model
- Scope:
- Target MCU / core:
- Compiler / version:
- C standard / optimization:
- ABI / integer widths / endianness:
- Alignment behavior:
- RTOS / bare metal:
- Relevant configurations:
- Evidence environment:
- Limitations:

## Runtime-safety model
- Input and range assumptions:
- Buffer contracts:
- Object ownership and lifetime:
- Target/ABI assumptions:
- Stack/resource assumptions:

## Findings

### R1 - <Classification> - <Severity> - <short title>
- Domain:
- Location:
- Claim:
- Trigger and reachability:
- Applicable C/target semantics:
- Expected:
- Actual:
- Impact:
- Evidence command:
- Evidence output:
- Root cause:
- Minimal correction concept:
- Risk / compatibility considerations:
- Recommended proof-driven follow-up:
- Recommended regression-test level:

### R2 ...

### R3 ...

## Unverified risks and requirement ambiguities
<Write `None` when empty. Include blocker and minimum required evidence.>

## Production diff
<State review-only/no production change, or summarize the authorized change and link files. Full diff when requested.>

## Build / test / analysis results
- Baseline:
- Audit commands:
- After change, if applicable:
- Checks not run and why:

## Files created in .temp_files/
<Complete list>

## Out of scope / not done

## Suggested next steps
<Maximum 3 bullets>
```
