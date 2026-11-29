# Concurrency and ISR Audit Checklist

## Execution contexts
- ISR, nested ISR, main loop, RTOS task, timer service, callback, deferred handler
- Priority and preemption relationship
- Scheduler-disabled and interrupt-disabled regions
- ISR-safe versus task-only API calls
- RTOS `FromISR` calls from an IRQ whose priority is above the kernel's maximum syscall priority (BASEPRI ceiling); NVIC priority grouping

## Shared state
- Non-atomic read-modify-write
- Access wider than guaranteed atomic width
- Composite object updated inconsistently
- Flag clearing races and lost boolean events
- Counter overflow or non-atomic increment
- Check-then-act races
- Reentrant use of static or global scratch state
- 64-bit tick/timestamp or multi-word value read without a consistent snapshot (torn read)
- Non-reentrant libc use from ISR or several tasks (`strtok`, `printf` family, newlib `_reent`, `rand`)
- Vendor HAL handle shared between ISR and task context; HAL `__HAL_LOCK`-style macros are not atomic

## Synchronization
- In this repository, apply `.github/instructions/cortex-m-atomic-isr.instructions.md` section 2.1 before selecting protection. Inspect the configured HAL/CMSIS implementation; a helper's name is not evidence that it masks competing accesses.
- `volatile` mistaken for synchronization
- Missing or excessive critical section
- Incorrect interrupt-mask level
- Lock use from ISR
- Lock ordering and deadlock
- Semaphore/queue notification loss
- Priority inversion and starvation
- Memory barriers and cache maintenance where required
- Peripheral interrupt flag cleared as the last ISR write without a read-back or barrier, so the ISR re-enters spuriously (tail-chaining)
- Prior IRQ state not restored on every exit path, or unconditional enable after a nested critical section

## Contiki event delivery (when the project uses Contiki)
- Trace the repository's local Contiki `sys/process.c`, not a different Contiki/RTOS version: `process_post()` retains the data pointer, has a bounded queue and can return `PROCESS_ERR_FULL`; check caller handling and payload ownership until consumption.
- Distinguish queued delivery from `process_poll()`: repeated polls coalesce and do not count events. Verify that the existing data owner preserves every event or byte that the contract requires; do not prescribe a new ring buffer without a demonstrated loss.
- Check ISR callers of `process_post()`/`process_post_synch()` against the actual kernel protection. Cooperative scheduling does not exclude ISR access; synchronous delivery can also introduce nested calls and shared-scratch reentrancy.
- Do not assume `critical_enter()` masks IRQs; check the port and any caveat in `AGENTS.md` or `.agents/project/project-overview.md`. Verify prior IRQ-state restoration on success, error and abort paths, including calls entered with the IRQ already disabled.

## DMA ownership
- Producer/consumer ownership not explicit
- Buffer reused before completion
- Callback sees stale or partial data
- Cache clean/invalidate missing on cached MCUs (for example Cortex-M7 D-cache): clean before DMA reads memory, invalidate before the CPU reads DMA-written memory, buffers aligned and sized to whole cache lines, or the region is non-cacheable via MPU
- Descriptor lifetime/alignment errors
- Error/abort path fails to return ownership

## Timing
- Blocking or unbounded work in ISR
- Excessive critical-section duration
- Back-to-back interrupt loss
- Queue saturation under burst load
- Watchdog servicing hides stalled task
