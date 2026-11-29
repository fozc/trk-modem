# Report Evidence Guide

Use the fields below as a reference, not a mandatory long-form response. Match the conversation language and task size; omit inapplicable or repeated sections. Retain material findings with location, trigger, impact, actual verification and untested limits. A clean review may be a short scope/result/verification statement. Show full diffs when requested; otherwise summarize behavior and link changed files. No fixed closing phrase or new turn is required for authorized work.

Classifications and severity follow `.agents/skills/_shared/workflow-policy.md` section 4.4.

```markdown
## Summary
<scope, number of confirmed findings/gaps, changes made, overall confidence>

## Scope and environment
- Scope:
- Target MCU / board:
- Toolchain / optimization:
- RTOS / bare metal:
- Build and test configuration:
- Evidence environment:
- Limitations:

## Model or inventory
<context-access matrix:>
| Shared object | Context (main/task/ISR/DMA) | Priority | Access (R/W/RMW) | Protection | Source (file:line) |
|---------------|-----------------------------|----------|------------------|------------|--------------------|

## Findings
### F1 - <Classification> - <Severity> - <title>
- Location:
- Claim:
- Trigger or missing scenario:
- Impact:
- Evidence before:
- Root cause or gap reason:
- Change or recommended test:
- Evidence after, if changed:
- Risk / assumptions:

## Unverified risks or uncertainties
<Write `None` when empty.>

## Diff
<Change summary and file links, or no changes; full diff when requested.>

## Build / test / analysis results
- Baseline:
- After change:
- Checks not run and why:

## Files created in .temp_files/
<Complete list>

## Out of scope / not done

## Suggested next steps
<Maximum 3 bullets>
```
