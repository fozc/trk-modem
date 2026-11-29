# Ceedling, Unity, and CMock Guidance

## Ceedling
- Use the existing `project.yml` and invocation convention.
- Detect the installed version before using version-specific features.
- Focused and full-suite commands must come from repository evidence or Ceedling's available task list.
- Do not add plugins or alter paths/defines without explicit approval.
- Version differences matter: Ceedling 1.x uses `TEST_SOURCE_FILE()` and `TEST_INCLUDE_PATH()` directives and a different `project.yml` layout than 0.31.x. Check `ceedling version` and existing tests before using either.

## Unity
- Match existing assertion style and project type configuration.
- Prefer type-appropriate assertions and include expected/actual context.
- Use helper assertions already present for project structures and domain types.

## CMock
- Mock headers only at established dependency boundaries.
- For hardware, mock or fake the project hardware access wrapper (`spi_read()`, `flash_write()`, ...), not the vendor HAL. If production code calls the vendor HAL directly, report it as a layering gap instead of mocking vendor headers.
- Do not mock the unit under test or reproduce its algorithm.
- In flow tests, link the real collaborating modules (include their headers without the `mock_` prefix) and mock only hardware, HAL, time and persistent-storage boundaries.
- Use callback or ignore plugins only when already enabled or explicitly approved.
- Verify output parameters, callback data, and pointer contents when they define behavior.
- Use strict ordering only when call order is a real contract.
- Generated mock behavior must not guarantee success regardless of production behavior.

## CMock limits
CMock generates mocks from function prototypes. It cannot directly mock:

- `static inline` functions defined in headers: use `:treat_inlines: :include` only if already configured or approved, otherwise fake the wrapper that contains them;
- function-like macros: mock the function the macro expands to, or the project wrapper above it;
- variadic functions (for example a logging API): provide a hand-written fake in the support path or exclude the logging header via existing configuration;
- vendor headers that access registers in inline code: do not mock them; mock the project hardware wrapper instead.

Compiler attributes and keywords that break prototype parsing are handled through existing `:strippables`/`:attributes` settings; changing them needs approval.

## Host versus target differences
- Host `int`, `long`, `size_t`, pointer and `enum` sizes, `char` signedness, struct padding and endianness can differ from the target. Tests that depend on them must use fixed-width types or `sizeof` checks, or be assigned to target testing.
- A host build that silently changes behavior through `#ifdef` (host stubs, `TEST` defines) only verifies the host variant; state this in the report.
- Host sanitizers (`-fsanitize=address,undefined`) may be used only if the existing `project.yml` already enables them or the user approves; their findings prove language-level undefined behavior, not target fault manifestation.

## Static or internal functions
Test through public behavior by default. Do not expose internals by changing production code. Use an existing repository-supported approach only when the version and project conventions support it and direct testing is justified.
