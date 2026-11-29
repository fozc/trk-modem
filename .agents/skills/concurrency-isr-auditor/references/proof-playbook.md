# Concurrency Proof Playbook

Use controlled interleavings rather than probabilistic claims whenever possible.

## Host harness
Insert test-only hooks at existing hardware or OS boundaries without modifying production semantics. Coordinate two contexts explicitly and compile the real module. Record the exact schedule.

## Target stress
Record MCU, board, RTOS, priorities, clock, compiler, optimization, instrumentation, iteration count, failure count, and raw trace. GPIO or cycle-counter instrumentation may measure ISR and critical-section time.

## Atomicity proof
Target data width, alignment, bus behavior, compiler output, and MCU architecture must all be applicable. A host result does not establish MCU atomicity.

## Required proof output
Print or capture `EXPECTED`, `ACTUAL`, required interleaving, run count, failure count, and `PROBLEM CONFIRMED`. Use bounded timeouts for deadlock or starvation tests.
