# Byte & ARM64 Pattern Scanning (`Sx::Binary`)

`Pattern.hpp` searches raw buffers or loaded `ImageView` modules for IDA-style byte patterns (`"48 89 5C 24 ? 57"`) and register-independent 32-bit masked ARM64 instruction patterns. Use it when you need to find native C++ functions, data tables, or code sites that are not exposed through IL2CPP metadata.

- **Include:** `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Binary/Pattern.hpp`

## Quick Examples

### 1. Scan a loaded module with an IDA-style byte pattern

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void FindNativeFunction() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    auto hits = ScanModule(view, "48 89 5C 24 ? 57 48 83 EC 20", /*execOnly=*/true);
    for (uintptr_t va : hits) {
        SX_LOG_INFO("Pattern", "Matched byte pattern at 0x%llx", (unsigned long long)va);
    }
}
#endif
```

### 2. Scan ARM64 code using register-independent masked instructions

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void FindArm64Sequence() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    // Matches: ADRP + ADD + any 32-bit instruction (*) + BL
    auto hits = ScanModuleArm64(view, "90000000/9F000000 91000000/FF800000 * 94000000/FC000000");
    SX_LOG_INFO("Pattern", "ARM64 matches: %zu", hits.size());
}
#endif
```

### 3. Parse a pattern once and find the first match in a raw buffer

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
size_t FindHeaderInBuffer(const uint8_t* data, size_t size) {
    using namespace Sx::Binary;
    BytePattern pat = ParseIdaPattern("55 48 89 E5 ?? ??");
    if (!pat.Valid()) return kPatternNotFound;
    return ScanFirst(data, size, pat); // Returns kPatternNotFound if missing
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `ParseIdaPattern(std::string_view pat)` | Parses hex bytes with `?` or `??` wildcards into a reusable `BytePattern` |
| `Scan(data, size, pat)` / `ScanFirst(data, size, pat)` | SIMD-accelerated buffer scan returning all matching byte offsets, or the first offset (`kPatternNotFound` if none) |
| `ScanModule(view, patOrStr, execOnly = true)` | XOM-safe chunked scan across `ImageView` segments; returns matching virtual addresses (`std::vector<uintptr_t>`) |
| `ParseArm64Pattern(std::string_view pat)` | Parses `"<hexValue>/<hexMask>"` and `"*"` wildcard tokens into an `Arm64Pattern` |
| `ScanArm64(data, size, pat)` | 4-byte aligned instruction scan matching `(insn & mask) == value`; returns byte offsets |
| `ScanModuleArm64(view, patOrStr, execOnly = true)` | XOM-safe chunked ARM64 masked instruction scan across an `ImageView`; returns instruction VAs |
| `BytePattern` / `Arm64Pattern` / `kPatternNotFound` | Parsed pattern structs (`Valid()`, `Empty()`, `Size()` / `Count()` / `ByteSize()`) and not-found sentinel |

## Good to Know

- Uses SSE2 on x86/x64, NEON on ARM64, and a portable fallback elsewhere; pre-parse with `ParseIdaPattern` / `ParseArm64Pattern` if scanning in a loop.
- Pass `execOnly = false` to `ScanModule` or `ScanModuleArm64` when searching readable data segments too.
- For ordinary C# classes, fields, and methods, prefer IL2CPP metadata queries (`Sx::ClassQuery` / `FieldQuery` / `MethodQuery`) — they work across every OS and survive XOM.

## See Also

- [ImageView](ImageView.md) — build the `ImageView` required by `ScanModule` and check `IsXomProtected()`
- [XRefEngine](XRefEngine.md) — find callers and string references without brittle byte patterns
- [Patch](../hooking/Patch.md) — safely patch bytes at addresses found by pattern scans
- [Query](../api/Query.md) — metadata-based queries for C# symbols
- [Back to All Features](../../APIReference.md)
