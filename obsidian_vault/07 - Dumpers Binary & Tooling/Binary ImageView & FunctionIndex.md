---
title: Binary ImageView & FunctionIndex (Sx::Binary)
tags:
  - binary-analysis
  - imageview
  - function-index
  - xom-safe
  - pe
  - elf
  - mach-o
  - opt-in
aliases:
  - Sx::Binary::ImageView
  - Sx::Binary::FunctionIndex
  - SegmentView
  - FunctionRange
  - BinaryArch
layer: tooling
header: include/SxIL2CPP/Binary/ImageView.hpp
namespace: Sx::Binary
toggle: SX_ENABLE_BINARY_ANALYSIS (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Binary `ImageView` & `FunctionIndex` (`Sx::Binary`)

## Plain-English Overview

`ImageView` and `FunctionIndex` form the foundation of **SxIL2CPP_v2**'s opt-in, zero-Capstone binary analysis suite (`namespace Sx::Binary`):

- **`ImageView`** parses any loaded **PE**, **ELF**, or **Mach-O** binary in memory into normalized `SegmentView` descriptors and unwind `FunctionRange` tables — reading **every single byte strictly through [Platform::SafeMem::ReadNoFault](../02%20-%20Platform%20&%20Core/SafeMem.md)**. On modern Android (ARM64) and iOS devices where executable pages may be mapped Execute-Only Memory (**XOM**), `ImageView` probes readability safely and marks `IsXomProtected()` instead of faulting.
- **`FunctionIndex`** indexes those unwind function ranges alongside live IL2CPP `MethodInfo::methodPointer` addresses into sorted `O(log N)` lookup tables. Given **any raw native instruction pointer** (from [Watch::WriteHit::faultingPc](Watch%20&%20FieldWatcher.md), [CrashGuard](CrashGuard.md), or a stack trace), `FunctionIndex` maps it directly back to its enclosing `FunctionRange` or live **`Sx::Method`**, and provides fast thunk and inline heuristics.

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Binary/ImageView.hpp` (included by `binary.h` and `include.h`)
> - **CMake Target:** `SxIL2CPP_Binary` (enabled when `-DSX_ENABLE_BINARY_ANALYSIS=ON`)
> - **Toggle:** `SX_ENABLE_BINARY_ANALYSIS` — defaults to **`0`** (`OFF`). When disabled, every method compiles to zero-overhead inline stubs returning empty/default values.
> - **Windows (`x64`/`x86`):** Parses PE32 / PE32+ section headers (`IMAGE_SECTION_HEADER`) and `x64` `.pdata` (`RUNTIME_FUNCTION` table, batched via `SafeMem::ReadNoFault`).
> - **Linux & Android (`x64`/`x86`/`arm64`/`arm32`):** Parses ELF `PT_LOAD` segments via `dl_iterate_phdr` / ELF headers plus `PT_GNU_EH_FRAME` / `PT_ARM_EXIDX` unwind ranges.
> - **iOS (`arm64`/`arm64e`):** Parses Mach-O `LC_SEGMENT_64` sections plus `LC_FUNCTION_STARTS` (stripping PAC bits when matching `MethodInfo` pointers).

---

## Complete Enum, Struct & Class Reference

### `enum class BinaryArch : uint8_t`

```cpp
enum class BinaryArch : uint8_t {
    Unknown = 0,
    X86,
    X64,
    Arm32,
    Arm64,
};
```

### `struct SegmentView`

| Member | Type / Signature | Description |
|---|---|---|
| `name` | `std::string` | Section/segment name (e.g., `".text"`, `".rdata"`, `"__TEXT,__text"`, `"PT_LOAD[0]"`). |
| `base` | `uintptr_t` | Runtime virtual base address of the segment. |
| `size` | `size_t` | Byte size of the segment. |
| `readable` | `bool` | `true` if `SafeMem` verified the segment is readable (will be `false` on XOM code pages). |
| `writable` | `bool` | `true` if writable. |
| `executable` | `bool` | `true` if executable code segment. |
| `End()` | `[[nodiscard]] constexpr uintptr_t End() const noexcept` | Returns `base + size`. |
| `Empty()` | `[[nodiscard]] constexpr bool Empty() const noexcept` | Returns `base == 0u \|\| size == 0u`. |
| `Contains(va)` | `[[nodiscard]] constexpr bool Contains(uintptr_t va) const noexcept` | Overflow-safe half-open containment test `[base, base + size)`. |

### `struct FunctionRange`

| Member | Type / Signature | Description |
|---|---|---|
| `start` | `uintptr_t` | Function entry virtual address. |
| `end` | `uintptr_t` | Exclusive function end virtual address. |
| `Size()` | `[[nodiscard]] constexpr size_t Size() const noexcept` | Byte length (`end > start ? end - start : 0`). |
| `Valid()` / `operator bool()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `true` when `start != 0 && end > start`. |
| `Contains(va)` | `[[nodiscard]] constexpr bool Contains(uintptr_t va) const noexcept` | Half-open `[start, end)` check. |
| `operator==` | `constexpr bool operator==(const FunctionRange&) const noexcept = default` | Exact equality comparison. |

### `class ImageView`

| Method | Signature | Description |
|---|---|---|
| `FromModule` | `[[nodiscard]] static ImageView FromModule(Platform::ModuleHandle mod);` | Parses a live module (e.g., `Sx::Module()` or `DynLib::FindModule(...)`) into segments and unwind functions via `SafeMem::ReadNoFault`. |
| `FromSegments` | `[[nodiscard]] static ImageView FromSegments(uintptr_t base, std::vector<SegmentView> segments, BinaryArch arch = BinaryArch::Unknown, std::vector<FunctionRange> functions = {});` | Constructs an `ImageView` manually from synthetic or in-memory buffers (ideal for unit testing or offline dumps). |
| `FindSegment` | `[[nodiscard]] const SegmentView* FindSegment(std::string_view name) const noexcept;` | Looks up a segment by exact name, or `nullptr` if absent. |
| `FindSegmentContaining` | `[[nodiscard]] const SegmentView* FindSegmentContaining(uintptr_t va) const noexcept;` | Finds the segment containing virtual address `va`, or `nullptr`. |
| `ExecutableSegments` | `[[nodiscard]] std::vector<SegmentView> ExecutableSegments() const;` | Returns all executable segments. |
| `ReadableDataSegments` | `[[nodiscard]] std::vector<SegmentView> ReadableDataSegments() const;` | Returns all readable non-executable data segments (`.rdata`, `.data`, `__rodata`, etc.). |
| `Contains` | `[[nodiscard]] bool Contains(uintptr_t va) const noexcept;` | Returns `true` if `va` falls within any known segment of the image. |
| `ReadBytes` | `[[nodiscard]] bool ReadBytes(uintptr_t va, void* out, size_t size) const noexcept;` | Bounds-checked, `SafeMem::ReadNoFault`-backed read of `size` bytes at `va`. |
| `Valid` / `operator bool` | `[[nodiscard]] bool Valid() const noexcept;` | `true` when `base_ != 0 && !segments_.empty()`. |
| `Base` | `[[nodiscard]] uintptr_t Base() const noexcept;` | Image load base VA. |
| `ImageSize` | `[[nodiscard]] size_t ImageSize() const noexcept;` | Total virtual image span in bytes. |
| `Arch` | `[[nodiscard]] BinaryArch Arch() const noexcept;` | Detected binary architecture. |
| `IsXomProtected` | `[[nodiscard]] bool IsXomProtected() const noexcept;` | `true` if an executable segment failed `SafeMem` read probing (XOM active). |
| `Segments` | `[[nodiscard]] const std::vector<SegmentView>& Segments() const noexcept;` | All parsed segments. |
| `DiscoveredFunctions` | `[[nodiscard]] const std::vector<FunctionRange>& DiscoveredFunctions() const noexcept;` | Sorted, deduplicated unwind function ranges discovered from `.pdata` / `.eh_frame` / `LC_FUNCTION_STARTS`. |

### `class FunctionIndex`

Nested struct: `struct MethodEntry { uintptr_t va = 0; const MethodInfo* method = nullptr; };`.

| Method | Signature | Description |
|---|---|---|
| `Build` | `[[nodiscard]] static FunctionIndex Build(const ImageView& view, bool indexIl2CppMethods = true);` | Builds a sorted function index from `view.DiscoveredFunctions()` and optionally indexes every loaded IL2CPP method's `methodPointer` (`indexIl2CppMethods == true`). |
| `FromRanges` | `[[nodiscard]] static FunctionIndex FromRanges(std::vector<FunctionRange> ranges, BinaryArch arch = BinaryArch::Unknown);` | Builds an index directly from custom `FunctionRange` entries. |
| `IndexLoadedMethods` | `void IndexLoadedMethods();` | Walks all loaded `Sx::Image::All()` classes and populates `VA -> MethodInfo*` mappings (call after `Sx::Init()` if `Build()` ran early). |
| `AddMethodMapping` | `void AddMethodMapping(uintptr_t va, const MethodInfo* method);` | Inserts or updates a single `VA -> MethodInfo*` entry. |
| `SetXRefEngine` | `void SetXRefEngine(const XRefEngine* xrefs) noexcept;` | Attaches an `XRefEngine` used by `IsLikelyInlined()` to verify zero direct callers. |
| `FindContaining` | `[[nodiscard]] FunctionRange FindContaining(uintptr_t va) const noexcept;` | `O(log N)` lookup returning the `FunctionRange` containing `va` (invalid range if not found). |
| `FindMethodContaining` | `[[nodiscard]] Sx::Method FindMethodContaining(uintptr_t va) const noexcept;` | `O(log N)` lookup mapping `va` (either an exact entry VA or any PC inside the enclosing `FunctionRange`) back to its live `Sx::Method`! |
| `IsLikelyThunk` | `[[nodiscard]] bool IsLikelyThunk(uintptr_t va) const noexcept;` | Heuristic detector for small (`<= 16 B`) jump/branch/IAT/PLT forwarding thunks. |
| `IsLikelyInlined` | `[[nodiscard]] bool IsLikelyInlined(Sx::Method method, const XRefEngine* xrefs = nullptr) const noexcept;` | Heuristic checking whether a small leaf method has zero direct call XRefs (likely inlined by the IL2CPP C++ compiler — useful before wasting a hook slot!). |
| `Ranges` / `Count` / `MethodMappingCount` / `Empty` / `Arch` | Const accessors | Inspect index size, mappings, and architecture. |

---

## Real-World C++20 Example

```cpp
#include "./SxIL2CPP_v2/include.h"

void InspectBinaryAndResolvePc(uintptr_t mysteriousPc) {
#if SX_ENABLE_BINARY_ANALYSIS
    using namespace Sx::Binary;

    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view) {
        SX_LOG_ERROR("Binary", "Failed to build ImageView for IL2CPP module");
        return;
    }

    SX_LOG_INFO("Binary", "Base=0x%llx Size=0x%zx Segments=%zu UnwindFuncs=%zu XOM=%s",
                static_cast<unsigned long long>(view.Base()),
                view.ImageSize(),
                view.Segments().size(),
                view.DiscoveredFunctions().size(),
                view.IsXomProtected() ? "YES" : "NO");

    FunctionIndex fnIdx = FunctionIndex::Build(view, /*indexIl2CppMethods=*/true);

    if (FunctionRange range = fnIdx.FindContaining(mysteriousPc)) {
        SX_LOG_INFO("Binary", "PC 0x%llx lies inside [0x%llx, 0x%llx) (%zu bytes, thunk=%d)",
                    static_cast<unsigned long long>(mysteriousPc),
                    static_cast<unsigned long long>(range.start),
                    static_cast<unsigned long long>(range.end),
                    range.Size(),
                    fnIdx.IsLikelyThunk(range.start) ? 1 : 0);
    }

    if (Sx::Method m = fnIdx.FindMethodContaining(mysteriousPc); m.Valid()) {
        SX_LOG_INFO("Binary", "Enclosing managed method: %s::%s",
                    m.DeclaringClass().FullName().c_str(),
                    std::string(m.Name()).c_str());
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Always Check `IsXomProtected()` Before Scanning Executable Code on Mobile**
> If `view.IsXomProtected()` is `true` on an ARM64 Android/iOS device, executable `.text` pages cannot be read by user-mode code. `ImageView::ReadBytes()` will cleanly return `false` instead of crashing, while readable `.rdata`/`.rodata` segments and metadata tables remain fully accessible.

> [!TIP]
> **Check `IsLikelyInlined()` Before Hooking Small Property Getters**
> IL2CPP compiles trivial C# getters (like `get_Health()`) into 2–3 instructions that the C++ compiler frequently inlines into callers. Running `fnIdx.IsLikelyInlined(method, &xrefs)` reveals when a hook on the getter won't catch inlined call sites, saving you debugging time and Titanox HW hook slots.

---

## Cross-References (XRefs)

- **Downstream Binary Modules:** [Binary Pattern & Arm64Pattern](Binary%20Pattern%20&%20Arm64Pattern.md) · [Binary XRefEngine](Binary%20XRefEngine.md) · [Binary ExportRecovery](Binary%20ExportRecovery.md) · [Binary GlobalMetadata](Binary%20GlobalMetadata.md)
- **Consumers Across SxIL2CPP:** [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md) (`WriteHit::faultingPc` → `Sx::Method`) · [CrashGuard](CrashGuard.md)
- **Platform Foundations:** [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Recipes:** [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
