# Device Functional Test Designer

Portable Agent Skill that derives real-device functional test checklists from reachable embedded-firmware flows.

The primary checklist uses hierarchical preconditions:

- Global Preconditions (`GP-xxx`)
- Feature-Group Preconditions (`FGP-<GROUP>-xxx`)
- Test-Specific Preconditions (`TP-<TEST-ID>-xx`)

Each test includes numbered actions, aligned expected results, explicit acceptance criteria, result status, evidence fields, post-test state, execution type, and separate technical traceability.
