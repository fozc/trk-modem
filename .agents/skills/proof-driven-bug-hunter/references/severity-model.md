# Finding Classification and Severity

Severity combines demonstrated impact, reachability, frequency, controllability, and recovery. Domain criticality alone does not determine severity.

## Types

### Bug

Proven incorrect functional, safety, security, memory, concurrency, hardware, or protocol behavior.

### Performance

Proven violation of an identified timing, memory, throughput, stack, flash, RAM, or operation-count expectation.

### Improvement

No current bug or performance failure is proven, but an executable misuse or concrete fragile behavior is demonstrated and a bounded preventive change is justified.

### Unverified risk

A plausible concern that cannot be executed or proven in the available environment. It must not be described as confirmed and must not trigger a production change in this cycle.

## Severity and severity basis

Use the single severity scale and severity-basis rules in `.agents/skills/_shared/workflow-policy.md` section 4.4.

## Mapping to the shared classifications

`Bug` and `Performance` are kinds of `Confirmed defect`; `Improvement` and `Unverified risk` keep their shared meaning.
