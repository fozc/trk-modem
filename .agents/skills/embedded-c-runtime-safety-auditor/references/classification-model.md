# Classification and Severity Model

Classifications (`Candidate`, `Confirmed defect`, `Unverified risk`, `Requirement ambiguity`, `Improvement`) and the severity scale are defined once in `.agents/skills/_shared/workflow-policy.md` section 4.4.

Runtime-safety specifics:

- `Confirmed defect`: a reachable runtime-safety failure demonstrated against the actual scoped implementation with applicable environment evidence.
- `Unverified risk`: typically blocked by a missing target, compiler, configuration, generated files or tools.
- `Requirement ambiguity`: correct bounds, ranges, ownership or representation cannot be determined from available contracts.
- `Improvement`: no current failure is proven, but a concrete misuse or fragile contract is demonstrated and a bounded preventive change is justified.
- Keep undefined, unspecified, implementation-defined and hardware-dependent behavior separate in every finding.
