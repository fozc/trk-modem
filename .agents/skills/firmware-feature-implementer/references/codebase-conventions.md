# Learning the Codebase's Conventions

New code should look as if the existing team wrote it. Learn the conventions from the code itself before designing.

## Where to look

1. The module being extended: its header, source and tests.
2. One or two modules that solve the same kind of problem: another driver for a driver, another parser for a parser, another process for a process.
3. Shared infrastructure: the wrapper layer, `status_t` definition, logging module, ring buffers, timers, utility headers.
4. The project overview: "Source tree", "Project-specific rules" and "Project decisions".

Prefer recent, actively maintained modules over old or vendor code. Vendor and generated code (`Drivers/`, CubeMX output) is not a convention source.

## What to record

Keep the note short; it is a working aid, not a document.

| Topic | Questions |
|-------|-----------|
| Module layout | One `.c`/`.h` per module? Where do public types live? Is there a `*_types.h` or config header? |
| Lifecycle | `module_init()`, `module_process()` / `_poll()` / `_tick()`, `_deinit()`? Who calls them and from which context? |
| Errors | Which `status_t` values are used for which cases? Are parameters validated with early returns? How are errors logged? |
| State | Static module state struct or separate statics? How is it reset? |
| Buffers and ownership | Caller-provided buffers with length? Ring buffers? Who owns a buffer passed to a callback or DMA? |
| ISR sharing | Which protection pattern is already used (targeted IRQ critical section, atomics, flags)? |
| Hardware access | Which wrappers exist (`spi_read()`, `flash_write()`, ...)? Is there a missing wrapper the feature needs? |
| Logging | Which macro, which levels, what message style? |
| Naming vocabulary | Which words does the codebase already use for the same concepts (`frame` vs `packet`, `len` vs `size`, `rx`/`tx`)? |
| Tests | Test package location, file naming, fake/mock style, helper assertions. |

## How to apply

- Use the same structure, idioms and vocabulary unless the user says otherwise.
- When modules disagree, ask the user which approach to follow (show each with an example location); never pick one silently or invent a third style. Propose recording the decision in the project overview.
- A convention that breaks a mandatory rule (`AGENTS.md`) is not followed; use the compliant form and report it.
- Do not "improve" existing code while learning from it; note problems for the report.
