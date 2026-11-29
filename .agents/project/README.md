# Project context

Project-specific facts for AI agents. Skills and instruction files under
`.github/` and `.agents/skills/` are project-independent; anything that
depends on this product, this repository layout or this test bench lives
here.

| File | Contents | Read when |
|------|----------|-----------|
| [project-overview.md](project-overview.md) | Product, target, toolchain, source tree, test infrastructure, project decisions | Before any task in this repository |
| [hardware-test-environment.md](hardware-test-environment.md) | Console port, debug probe, programmer settings, toolchain paths, firmware update flow, on-device verification | Before building for, flashing or testing on the target device |

## Adapting to another project

1. Replace the contents of both files with the new project's facts.
2. Keep the section headings so skills and instruction files can refer to them.
3. Write `TODO` for every unknown value. Agents must ask instead of guessing
   a `TODO` value.
4. Update the project-specific rules in the root `AGENTS.md` if needed.
