# Review Report Format

Write the report in the conversation language and scale it to the scope; omit empty sections except the verdict and the check-coverage table, which are always present. Show full diffs only when requested.

```markdown
## Review summary
- Scope type: Change | Code
- Scope: <diff/branch/PR or files>; excluded: <vendor/generated paths>
- Depth: full | quick
- Intent: <what the code does or what the change intends>
- Verdict: Approve | Approve with non-blocking comments | Changes required
- Counts: <n> blocking, <n> non-blocking, <n> style

## Blocking
### B1 - <Classification> - <Severity> - <title>
- Location: <file:line, symbol>
- Evidence level: E1 | E2 | E3
- Problem: <what is wrong>
- Trigger / reachability: <how it happens>
- Expected behavior and source: <rule, contract or requirement>
- Impact:
- Source of finding: rule checker | build | analyzer | review | <specialist skill> <its ID>
- Suggested direction: <minimal fix concept; handed to proof-driven-bug-hunter when fixes are requested>

## Non-blocking
### N1 - <Classification> - <Severity> - <title>
<same fields as Blocking>

## Style
- <file:line> <preference beyond written rules>

## Unverified risks
- <claim, why plausible, exact blocker, minimum evidence needed>

## Tool results
- Rule checker: `<command>` -> <ERROR/WARN counts>
- Build: `<command>` -> <result, warnings>
- Static analysis: `<command>` -> <result> | not configured
- Size / map / stack: <deltas> | not available

## Check-coverage table
| Layer | Status | Evidence or reason |
|-------|--------|--------------------|
| Intent and contracts | Checked | |
| Mechanical repository rules | Checked | check-rules.sh output |
| Repository rules needing judgment | Checked | |
| Build and compiler warnings | Checked / Not checked: <blocker> | |
| Static analysis / MISRA tool | Checked / Not checked: no configured analyzer | |
| Correctness and error paths | Checked | |
| Resources and bounded execution | Checked | |
| Layering and hardware access | Checked | |
| Concurrency / ISR / DMA | Checked / Not applicable: <triggers searched> | concurrency-isr-auditor |
| State machines | Checked / Not applicable: <triggers searched> | state-machine-auditor |
| Runtime safety (UB, bounds, lifetime) | Checked / Not applicable: <reason> | embedded-c-runtime-safety-auditor |
| Test coverage | Checked / Not applicable: <reason> | firmware-test-coverage-reviewer |
| Protocol conformance | Checked / Not applicable: <reason> / Not checked: no specification | protocol-conformance-auditor |
| Fault handling | Checked / Not applicable: <reason> | fault-handling-auditor |
| Persistent data | Checked / Not applicable: no stored-record change | persistent-data-change rules |
| Boot and update security | Checked / Not applicable: <reason> | bootloader-security-auditor |
| Stack, size and timing | Checked / Not checked: <blocker> | |
| Target / hardware behavior | Not checked: requires E3 evidence | |

## Handoffs
- proof-driven-bug-hunter: <finding IDs>
- ceedling-test-generator: <gap IDs>
```
