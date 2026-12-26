# Binary Image View & Function Index (`Sx::Binary`)

`ImageView` parses the segments and unwind function tables of a loaded PE, ELF, or Mach-O module using fault-safe memory reads, while `FunctionIndex` indexes those function ranges and live IL2CPP methods for fast `O(log N)` address lookups. Use them to check Execute-Only Memory (**XOM**), read binary bytes safely, and map raw instruction addresses (from crashes or watchpoints) back to a C# `Sx::Method`.

- **Include:** `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Binary/ImageView.hpp`

## Quick Examples

### 1. Open the IL2CPP module safely and check for XOM

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void InspectLoadedBinary() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) {
        SX_LOG_WARN("Bin", "Binary unavailable or execute-only (XOM)");
        return;
    }

    for (const SegmentView& seg : view.ExecutableSegments()) {
        SX_LOG_INFO("Bin", "Exec segment %s: 0x%llx (%zu bytes)",
                    seg.name.c_str(), (unsigned long long)seg.base, seg.size);
    }
}
#endif
```

### 2. Map a native PC or crash address back to a C# method

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void ResolveAddressToMethod(uintptr_t pc) {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view) return;

    FunctionIndex fnIdx = FunctionIndex::Build(view, /*indexIl2CppMethods=*/true);
    if (Sx::Method m = fnIdx.FindMethodContaining(pc); m.Valid()) {
        SX_LOG_INFO("Bin", "0x%llx -> %s::%.*s", (unsigned long long)pc,
                    m.DeclaringClass().FullName().c_str(), (int)m.Name().size(), m.Name().data());
    }
}
#endif
```

### 3. Check if a method looks like a thunk or inlined leaf before hooking

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
bool ShouldAvoidHooking(const Sx::Binary::FunctionIndex& fnIdx,
                        const Sx::Binary::XRefEngine&    xrefs,
                        Sx::Method                       method) {
    return fnIdx.IsLikelyThunk(method.VA()) || fnIdx.IsLikelyInlined(method, &xrefs);
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `ImageView::FromModule(mod)` / `FromSegments(base, segs, arch, fns)` | Parses a live PE/ELF/Mach-O module (including unwind function tables) or wraps manual segments |
| `FindSegment(name)` / `FindSegmentContaining(va)` | Looks up a `SegmentView` by name or virtual address |
| `ExecutableSegments()` / `ReadableDataSegments()` | Returns all executable code segments or readable data segments |
| `Contains(va)` / `ReadBytes(va, out, size)` / `IsXomProtected()` | Checks bounds, reads bytes via `SafeMem::ReadNoFault`, and reports Execute-Only Memory protection |
| `Base()` / `ImageSize()` / `Arch()` / `Segments()` / `DiscoveredFunctions()` | Reads module base, size, `BinaryArch`, segments, and parsed `FunctionRange` table |
| `FunctionIndex::Build(view, indexIl2CppMethods = true)` / `FromRanges(...)` | Builds sorted `O(log N)` tables mapping VAs to `FunctionRange` and `Sx::Method` |
| `IndexLoadedMethods()` / `AddMethodMapping(va, mi)` / `SetXRefEngine(&xr)` | Adds live IL2CPP method mappings or links an `XRefEngine` for inline detection |
| `FindContaining(va)` / `FindMethodContaining(va)` | Maps any native address to its enclosing `FunctionRange` or `Sx::Method` |
| `IsLikelyThunk(va)` / `IsLikelyInlined(method, &xrefs)` | Flags tiny jump thunks or leaf methods that the compiler likely inlined |

## Good to Know

- Always check `if (!view || view.IsXomProtected())` before scanning or reading executable pages on Android and iOS.
- Check `IsLikelyInlined(method, &xrefs)` before spending a scarce Non-JB iOS hardware hook slot on a small getter or wrapper method.
- `ImageView` reads binary headers through `SafeMem::ReadNoFault`, so unmapped or protected pages fail cleanly instead of crashing.

## See Also

- [Pattern](Pattern.md) — scan `ImageView` segments with IDA byte or ARM64 instruction patterns
- [XRefEngine](XRefEngine.md) — decode calls, jumps, and string references over an `ImageView`
- [Watch](Watch.md) — resolve `WriteHit::faultingPc` with `FunctionIndex::FindMethodContaining`
- [DynLib](../platform/DynLib.md) · [SafeMem](../platform/SafeMem.md) · [Back to All Features](../../APIReference.md)
