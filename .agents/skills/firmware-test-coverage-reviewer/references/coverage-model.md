# Coverage Model

## Coverage evidence strength

Ordered from strongest to weakest; this ordering is independent of the `E0`-`E3` evidence levels in the shared workflow policy.


1. Behavior-to-test traceability
2. Assertion adequacy
3. Branch/state/configuration reachability
4. Mutation or controlled fault detection
5. Target/HIL procedure and observability
6. Numeric line/branch/MC/DC metrics

Numeric coverage alone does not prove meaningful verification.

## Gap confirmation
A gap is confirmed when the relevant behavior has no valid test, or an existing test can be shown unable to detect a representative failure. Record exact repository searches and inspected test paths.

## Mutation discipline
Never edit production files in the working tree. Copy the scoped source to `.temp_files/`, apply the mutation there, point the existing test build at the copy, record the mutation, run the exact test and capture whether it fails. Verify that the repository diff is unchanged apart from pre-existing changes.

## Target-level selection
Use HIL when the behavior depends on electrical timing, real peripheral/DMA/interrupt behavior, watchdog/reset cause, secure hardware, cache coherency, or power interruption that host stubs cannot represent.
