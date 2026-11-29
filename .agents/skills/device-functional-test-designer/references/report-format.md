# Required Output Structure

Preserve the requested checklist's preconditions, actions, expected results, acceptance criteria and evidence fields. Use the conversation language and scale the surrounding summary to the task. Leave unexecuted tests marked Not Run. No fixed closing phrase or new turn is required for other authorized work.

```markdown
## Checklist Metadata
- Product / model:
- Hardware revision:
- Firmware version / configuration:
- Scope:
- Evidence sources:
- Checklist revision:
- Limitations:

## Global Preconditions
### GP-001
<condition>

## Feature-Group Preconditions
### Motion
#### FGP-MOTION-001
<condition>

## Device Functional Test Checklist

### DFT-<GROUP>-001 - <Test Title>
- Category:
- Applicable variant:
- Referenced preconditions:
- Overrides (only if needed):
- Test-specific preconditions:
- Required equipment:
- Execution type: Manual | Semi-automatic | Automatable | HIL required
- Safety classification: Standard | Controlled fault | Safety review required

#### Actions
1. ...
2. ...

#### Expected Results
1. ...
2. ...

#### Acceptance Criteria
- ...

#### Result
- [ ] Pass
- [ ] Fail
- [ ] Not Run
- [ ] Not Applicable

#### Evidence / Observation
- Observation:
- Measured value:
- Device log / communication log:
- Photo / record reference:
- Failure description:

#### Post-Test State
- ...

## Technical Traceability Appendix
### DFT-<GROUP>-001
- Source files and lines:
- Symbols:
- Entry point:
- Reachable flow:
- Guards and interlocks:
- Expected behavior source:
- Requirement / risk references:
- Evidence level:
- Assumptions / unknowns:
- Excluded scenarios:

## Coverage and Gaps
- Functional inventory coverage:
- Manual tests:
- Semi-automatic tests:
- Automatable tests:
- HIL-required tests:
- Safety-review-required tests:
- Requirement ambiguities:
- Product-variant ambiguities:
- Untestable or unobservable flows:
```
