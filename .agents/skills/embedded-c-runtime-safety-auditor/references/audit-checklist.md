# Embedded C/C++ Runtime Safety Checklist

A checklist item is not a finding until it has a reachable trigger and applicable evidence.

## Integer arithmetic and conversion

- Signed overflow and underflow
- Unsigned wraparound used unintentionally
- Multiplication before widening
- Address plus length and count times size overflow
- Integer promotions changing arithmetic width or signedness
- Narrowing assignment or cast
- Signed/unsigned comparison and sentinel conversion
- Negation of minimum signed value
- Division by zero and minimum divided by negative one
- Shift count negative or greater than/equal to promoted width
- Left shift of negative or overflowing signed value
- Unit conversion and intermediate precision loss
- Tick/time arithmetic and wrap-safe comparison
- Enum and bit-field representation assumptions

## Floating point

- Conversion of an out-of-range or NaN float to an integer type (undefined behavior)
- NaN/Inf propagation into control decisions, alarms or stored values; missing `isfinite()` check
- Equality or inequality comparison of floating-point values
- Implicit `float` to `double` promotion on a single-precision FPU (`-Wdouble-promotion`)
- Division by a value that can reach zero or a denormal
- Accumulated rounding in long-running sums, integrators or time bases

## Bounds and object size

- Off-by-one index or loop boundary
- Missing terminator capacity
- Pointer versus array `sizeof` confusion
- Element count versus byte count mismatch
- Source/destination length mismatch
- Overlapping `memcpy`
- Ring-buffer full/empty and wrap logic
- Parser length trusted before validation
- Header/minimum length checked before subtraction or pointer derivation; a later maximum-length check cannot undo an earlier unsigned underflow or invalid pointer operation
- Flexible-array or trailing-object bounds
- Structure serialization exceeding destination

## Strings and formatting

- `strncpy`/bounded copy leaving the destination without a terminator
- `snprintf` truncation return value ignored or used as a length without clamping
- Format string and argument type mismatch, including the project logger's own format set
- Externally supplied data used as a format string
- String length taken from an unterminated or untrusted buffer

## Pointer and lifetime

- Null, stale, dangling, or escaped stack pointer
- Pointer derived outside its array object
- One-past pointer dereferenced
- Lifetime ends while DMA/callback/consumer still uses object
- Temporary or local object retained by another module
- Invalid incompatible-pointer conversion
- Discarded `const` followed by write
- Function-pointer or callback signature mismatch

## Initialization and error paths

- Uninitialized scalar, pointer, structure field, padding-sensitive object, or output parameter
- Partial initialization after early return
- Stale state after failed operation
- Output consumed when producer reports failure
- Error path skips reset, release, or reinitialization
- For multi-step acquisition, account for each successfully acquired lock, bus, buffer or DMA transfer on every later failure; release only owned resources and do not report ready/success before the required hardware operation completes

## Alignment, aliasing, and representation

- Misaligned pointer conversion or dereference
- Packed member address passed to naturally aligned API
- Strict-aliasing violation
- Type punning not permitted by configured compiler contract
- Endianness assumption
- Structure padding copied to wire/storage
- Bit-field order or width assumption
- Enum size or signedness assumption
- Trap/invalid object representation
- ABI mismatch across modules or binary interfaces

## Bit operations

- Wrong mask width or literal suffix
- Sign extension during mask/shift
- Shift performed before cast/widening
- Clearing reserved or unrelated bits
- Boolean versus bit-mask confusion
- Width-dependent complement operation

## Stack, heap, and bounded resources

- Large automatic object or ISR-local buffer
- Recursion or cyclic call chain
- Variable-length array with unbounded size
- Stack usage dependent on untrusted length
- Allocation in ISR or real-time path
- Heap leak, fragmentation, double free, or use after free
- Unbounded container, queue, retry buffer, or logging growth
- Missing stack high-water or call-depth evidence for critical paths

## C++ specific (C++ sources only)

- Object used outside its lifetime after placement `new` or explicit destructor call; storage size/alignment not satisfied
- Allocation path that can reach the system heap, or exhaustion handling that violates the pool contract in `cpp.instructions.md`
- `std::optional::value()`, `std::vector::at()` or other APIs that call `std::terminate` with `-fno-exceptions`
- Function-local static initialized from ISR or before the scheduler with `-fno-threadsafe-statics`
- Static initialization order dependency across translation units
- `std::span`/`std::string_view` outliving the referenced storage; `string_view::data()` passed to a C API expecting a terminator
- Narrowing in brace initialization hidden by `static_cast`; `reinterpret_cast` violating aliasing or alignment
