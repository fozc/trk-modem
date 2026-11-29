# Report Format

Write the report in the conversation language and scale it to the scope. Classifications and severity follow `.agents/skills/_shared/workflow-policy.md` section 4.4.

```markdown
## Summary
- Protocol and specification: <name, document, version/revision, profile>
- Device role: <master/slave, client/server, ...>
- Code in scope: <files>
- Result: <counts per status; number of proven deviations>

## Conformance matrix
| ID | Clause | Requirement | Code location | Status | Evidence |
|----|--------|-------------|---------------|--------|----------|

## Proven deviations
### P1 - <Severity> - <title>
- Clause:
- Location:
- Specification says:
- Implementation does:
- Proof: <command, vectors, control case, output>
- Evidence level:
- Interoperability impact:
- Handoff: proof-driven-bug-hunter

## Documented deviations
- <clause, location, project decision reference>

## Extras
- <command or behavior not in the specification, its risk>

## Ambiguities and unverified risks
- <item, why undecided, question or evidence needed>

## Handoffs
- proof-driven-bug-hunter: <IDs>
- ceedling-test-generator: <missing specification-vector tests>
```
