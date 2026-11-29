# Report Evidence Guide

Use the fields below as a reference, not a mandatory long-form response. Match the conversation language and task size; omit inapplicable or repeated sections. Retain material findings with location, trigger, impact, actual verification and untested limits. A clean review may be a short scope/result/verification statement. Show full diffs when requested; otherwise summarize behavior and link changed files. No fixed closing phrase or new turn is required for authorized work.

```markdown
## Summary
<mode, scope, tests planned/created, focused/full-suite result, production-change status>

## Ceedling environment
- Ceedling version:
- Project file:
- Unity configuration:
- CMock configuration:
- Test paths:
- Focused command:
- Full-suite command:
- Coverage command:
- Host/target limitations:

## Production contract and reachable flow
<entry point -> calls/state/data -> expected behavior source>

## Tests
### CT-001 - <title>
- Production paths and symbols:
- Evidence level:
- Reachable flow:
- Preconditions:
- Input/event/fault sequence:
- Expected behavior and source:
- Mocks/fakes and contract basis:
- Assertions:
- Boundary cases:
- Test level:
- Test scope (Unit / Algorithm / Flow):
- Edge-case categories covered and skipped (with reason):
- Why necessary / non-duplicate:

## Files created or modified

## Test diff
<Test/support/config change summary and file links; full diff when requested>

## Focused test result
- Command:
- Result:
- Key output:

## Full-suite result
- Command:
- Passed / failed / ignored:
- Key output:

## Coverage result
<Actual result or `Not run`, with reason.>

## Production code changes
<Normally `None`.>

## Unverified target behavior / requirement ambiguities

## Files created in .temp_files/

## Suggested next steps
<Maximum 3 bullets>
```
