---
description: "Use when writing or reviewing C++ source/header files. Embedded C++20 with pool-backed allocation only, no system heap, RTTI or exceptions, and bounded firmware behavior."
applyTo: "**/*.{cpp,hpp,cxx,hxx}"
---

# Embedded C++20 Rules

## Compiler Configuration

```
-std=c++20 -pedantic -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion -Wformat=2
-fno-exceptions -fno-rtti -fno-threadsafe-statics
```

**Note on `-fno-threadsafe-statics`:** Disables C++ local static thread-safe initialization (Meyers' singleton guard). Safe only in single-threaded contexts or when all static locals are initialized before the RTOS scheduler starts.

**Formatting:** Brace placement follows `coding-standard.instructions.md` CS-1.3 (single-line body: `{` at the end of the controlling line; multi-line body: Allman). It also applies to class, namespace and member function bodies.

## Allowed C++ Features

| Feature | Status | Notes |
|---------|--------|-------|
| `constexpr` | **Use** | Compile-time computation preferred |
| `static_assert` | **Use** | Validate assumptions at compile time |
| Templates | **Use carefully** | Bounded instantiation, no deep recursion |
| `enum class` | **Use** | Type-safe enumerations |
| `std::array` | **Use** | Fixed-size, stack-allocated, no overhead |
| `std::optional` | **Use** | Stack-allocated nullable value (no heap). Use `has_value()` + `operator*` — never `.value()` (calls `std::terminate` with `-fno-exceptions`) |
| `std::string_view` | **Use** | Non-owning string reference. **Warning**: Not guaranteed to be null-terminated. Do not pass `.data()` directly to C-APIs expecting a null-terminated string. |
| Lambdas | **Use** | Non-capturing or with known capture set |
| References | **Use** | Prefer over raw pointers for non-nullable params |
| Placement `new` | **Use** | Constructs in caller-provided storage; include `<new>` and satisfy size/alignment/lifetime requirements. It does not allocate storage or establish pool routing. |
| Normal `new/delete`, including arrays | **Conditional** | All allocating forms route to the fixed-capacity pool; see allocation contract below |
| Allocating STL containers | **Conditional** | Pool-backed only; capacity and growth costs are bounded |
| `std::unique_ptr`, `std::shared_ptr`, `std::make_shared` | **Conditional** | Object, control-block and deleter allocation paths obey the pool contract |
| `std::function` | **Conditional** | Any allocation uses the pool; do not assume a particular small-object optimization |
| Namespaces | **Use** | Module isolation |
| `auto` | **Limited** | Only when type is obvious from initializer |
| `inline` variables | **Use** | For header-defined constants |
| Structured bindings | **Use** | When destructuring simple aggregates |
| `if constexpr` | **Use** | Compile-time branching — prefer Concepts for template constraints |
| `alignas` / `alignof` | **Use** | DMA buffers, peripheral registers, struct layout |
| `[[nodiscard]]` | **Use** | On `status_t` return types — prevents ignored errors |
| `[[maybe_unused]]` | **Use** | ISR parameters, debug-only variables |
| `[[fallthrough]]` | **Use** | Explicit switch-case fallthrough (MISRA compliance) |
| `noexcept` | **Use** | Document no-throw intent, aids compiler optimization |
| `consteval` | **Use** | Immediate functions — guaranteed compile-time evaluation |
| `std::span` | **Use** | Non-owning view of contiguous data — replaces raw pointer + size pairs |
| Concepts | **Use** | Template constraints — cleaner and more readable than SFINAE or `static_assert` |
| `std::variant` | **Use carefully** | Stack-allocated type-safe tagged union — useful for state machines. Avoid complex `std::visit` visitors (code bloat) |
| Designated initializers | **Use** | Aggregate initialization with named fields (standardized in C++20) |
| `[[likely]]` / `[[unlikely]]` | **Use** | Branch prediction hints for hot paths |

## Forbidden C++ Features

| Feature | Reason |
|---------|--------|
| System-heap allocation, directly or through C++ libraries | Only fixed-capacity, statically backed pools are allowed |
| Exceptions (`throw`, `try/catch`) | Non-deterministic, code bloat |
| RTTI (`dynamic_cast`, `typeid`) | Runtime overhead |
| Virtual functions | **Avoid unless justified** — prefer CRTP for compile-time polymorphism. Cost: vptr (4 bytes/object in RAM) + vtable (in Flash) per class |
| `std::iostream` | Code size explosion |
| Multiple inheritance | Complexity, diamond problem |

## Pool-Backed Allocation Contract

- Stack/static storage remains the default. Normal `new/delete` and allocating STL
  are permitted when needed, during initialization or runtime, only after their
  reachable allocation paths are proven to use a statically backed pool with
  compile-time capacity and fixed block-size classes. No system-heap fallback.
- Reuse existing pool infrastructure before adding an allocator. This policy is
  permission, not evidence that the repository already provides the required
  global operators or a suitable pool. Do not activate an unverified allocation path.
- Before using normal `new`, implement and verify the global scalar/array,
  nothrow and aligned allocation overloads and their matching ordinary, sized,
  aligned and constructor-failure deallocation forms supported by the toolchain.
  Record the selected C++ standard/library and alignment requirements; missing
  overloads must not silently route to the default runtime allocator.
- Pool storage must satisfy the requested size/alignment. Allocation/deallocation
  must have bounded work and protect actual competing contexts using the simplest
  adequate mechanism. Do not allocate or deallocate from ISR/fault context.
- A normal allocating `new` must not return null on exhaustion. With exceptions
  disabled, use the existing approved non-returning fault path. Where exhaustion
  is a recoverable condition, use `new (std::nothrow)` or a checked pool API and
  handle null without changing valid state or hiding failure. Do not add a new
  reset mechanism merely to support allocation.
- Allocating STL requires a bounded capacity/use model, including temporary
  growth buffers, node allocations and smart-pointer control blocks. Reserve or
  otherwise establish needed capacity before a time-critical path; do not grow
  or reallocate there. Pool backing does not make container operations constant-time.
- Exceptions and RTTI remain disabled. Check library preconditions and exhaustion
  paths; a container operation that cannot report failure must not be treated as
  recoverable merely because its allocator uses a pool.
- Verify routing through the real toolchain/library using applicable tests and
  map/symbol inspection, including any custom allocator or library C-allocation
  paths. Account for peak live blocks and exhaustion. A source-level operator
  override alone does not prove the absence of system-heap calls.

## Class Pattern

```cpp
namespace scp {

class PacketEncoder final
{
public:
    explicit PacketEncoder(uint8_t device_address) noexcept;
    ~PacketEncoder() = default;

    [[nodiscard]] status_t encode(const scp_packet_t& packet,
                                  std::array<uint8_t, SCP_FRAME_MAX_SIZE>& buffer,
                                  size_t& out_length) const noexcept;

    /* Kopyalama ve tasima islemlerini kapat. */
    PacketEncoder(const PacketEncoder&) = delete;
    PacketEncoder& operator=(const PacketEncoder&) = delete;
    PacketEncoder(PacketEncoder&&) = delete;
    PacketEncoder& operator=(PacketEncoder&&) = delete;

private:
    uint8_t device_address;
};

}  /* namespace scp */
```

## Key Rules

- No C-style casts — use `static_cast<>`, `reinterpret_cast<>` with documented rationale.
- Prefer `const` and `constexpr` everywhere possible.
- Mark classes `final` unless designed for inheritance.
- Use `= delete` to prevent unwanted implicit operations.
- New member variables use descriptive `snake_case` under the repo
  naming policy. Do not require storage/type prefixes; preserve existing
  class/API names without unrelated bulk renaming.
- Use `extern "C"` blocks for C-compatible interfaces (ISR handlers, HAL callbacks).
- Keep translation unit sizes small — one class per file.
- **ISR Integration:** For hardware interrupt integration with class methods, expose C-compatible wrapper functions via `extern "C"` blocks. Use static or singleton pointers to route the ISR call to the correct class instance method. First apply the access-path and protection checks in `cortex-m-atomic-isr.instructions.md` section 2.1. Use `std::atomic` with explicit memory orders for remaining atomic semantics; do not add redundant atomics to proven IRQ exclusion. `volatile` alone is not synchronization.

## CRTP — Zero-Cost Polymorphism

```cpp
/* Cok bicimlilik derleme aninda cozulebiliyorsa virtual yerine kullan. */
template <typename Derived>
class DriverBase
{
public:
    status_t init() noexcept {
        return static_cast<Derived*>(this)->do_init();
    }
};

class UartDriver final : public DriverBase<UartDriver>
{
    friend class DriverBase<UartDriver>;
    status_t do_init() noexcept
    {
        /* Surucuyu burada baslat. */
        return STATUS_OK;
    }
};
```

## Alignment

```cpp
/* Ornek hizalama; hedefin/cevrebirimin gercek gereksinimini kullan. */
struct alignas(32) DmaBuffer
{
    std::array<uint8_t, 256> bytes{};
};

/* Hizalanmis tipi kontrol et; std::array tipi bu hizalamayi tasimaz. */
static_assert(alignof(DmaBuffer) >= 32U, "DMA buffer alignment");
static DmaBuffer dma_buffer{};
```

## Template Constraints

```cpp
/* Template parametrelerini static_assert ile sinirla. */
template <size_t BufferSize>
class RingBuffer final
{
    static_assert(BufferSize > 0U, "BufferSize must be > 0");
    static_assert((BufferSize & (BufferSize - 1U)) == 0U,
                  "BufferSize must be a power of 2");

    std::array<uint8_t, BufferSize> data{};
    /* ... */
};
```

