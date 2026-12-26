# Call & String Cross-Reference Engine (`Sx::Binary`)

`XRefEngine` decodes calls, jumps, and data references across x86_64, x86, and ARM64 binaries in a single pass with zero external disassembler libraries. Use it to find every caller of a function, list functions called inside a method, or locate obfuscated C# methods by a known log, error, or UI string.

- **Include:** `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Binary/XRefEngine.hpp`

## Quick Examples

### 1. Find C# methods referencing a known string

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void FindShopMethods() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    FunctionIndex      fnIdx = FunctionIndex::Build(view);
    XRefEngine         xrefs = XRefEngine::Build(view, &fnIdx);
    GlobalMetadataView meta  = GlobalMetadataView::FindInMemory();

    for (Sx::Method m : xrefs.FindMethodsReferencingString("Not enough gold", meta ? &meta : nullptr)) {
        SX_LOG_INFO("XRef", "%s::%.*s (VA=0x%llx)", m.DeclaringClass().FullName().c_str(),
                    (int)m.Name().size(), m.Name().data(), (unsigned long long)m.VA());
    }
}
#endif
```

### 2. List all callers and callees of a function

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void TraceCallGraph(const Sx::Binary::FunctionIndex& fnIdx,
                    const Sx::Binary::XRefEngine&    xrefs,
                    Sx::Method                       target) {
    auto callers = xrefs.FindCallersOf(target.VA());
    auto range   = fnIdx.FindContaining(target.VA());
    auto callees = range ? xrefs.FindCalleesOf(range) : std::vector<uintptr_t>{};

    SX_LOG_INFO("XRef", "callers=%zu callees=%zu (totalXRefs=%zu)",
                callers.size(), callees.size(), xrefs.TotalXRefCount());
}
#endif
```

### 3. Find code sites reading a specific data address or range

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void FindRefsToStringLiteral(const Sx::Binary::XRefEngine& xrefs) {
    for (uintptr_t strVa : xrefs.FindStringAddresses("PlayerHealth")) {
        for (const Sx::Binary::XRef& ref : xrefs.FindDataRefsTo(strVa)) {
            SX_LOG_INFO("XRef", "DataRef at 0x%llx (func 0x%llx) -> 0x%llx",
                        (unsigned long long)ref.fromVa, (unsigned long long)ref.fromFuncVa,
                        (unsigned long long)ref.targetVa);
        }
    }
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `XRefEngine::Build(view, fnIdx = nullptr)` | Decodes executable segments into sorted `O(log N)` code and data XRef tables |
| `FindCallersOf(targetVa)` | Returns all `XRef` entries (`Call` / `Jump`) targeting `targetVa` |
| `FindCalleesOf(FunctionRange range)` | Returns target VAs called or jumped to from inside `range` |
| `FindDataRefsTo(dataVa)` / `FindDataRefsInRange(startVa, endVa)` | Finds instructions referencing an exact data address or `[startVa, endVa)` range |
| `FindStringAddresses(utf8)` / `FindXRefsToString(utf8, meta = nullptr)` | Finds UTF-8 string addresses in data segments and returns code XRefs to them |
| `FindMethodsReferencingString(utf8, meta = nullptr)` | Resolves string XRefs straight to unique live `Sx::Method` handles |
| `XRef` / `XRefKind` | Holds `fromVa`, `fromFuncVa`, `targetVa`, and `kind` (`Call`, `Jump`, `DataRef`) |
| `Valid()` / `Arch()` / `CodeXRefCount()` / `DataXRefCount()` / `TotalXRefCount()` | Checks build state, architecture, and indexed cross-reference counts |

## Good to Know

- Keep the `FunctionIndex` passed to `Build(view, &fnIdx)` alive for the entire lifetime of `XRefEngine`, because `XRefEngine` holds a non-owning pointer to it.
- Pass `&meta` (`GlobalMetadataView`) to `FindXRefsToString` or `FindMethodsReferencingString` to also match C# string literals stored in `global-metadata.dat`.
- Supports x86_64 (`CALL`/`JMP`/RIP-relative `LEA`/`MOV`), x86, and ARM64 (`BL`/`B`/`ADRP+ADD`/`ADRP+LDR`/`ADR`/`LDR`); ARM32/Thumb decoding is not supported.

## See Also

- [ImageView](ImageView.md) — create `ImageView` and `FunctionIndex` inputs for `XRefEngine::Build`
- [GlobalMetadata](GlobalMetadata.md) — locate live `global-metadata.dat` for C# string-literal XRefs
- [ExportRecovery](ExportRecovery.md) — uses `XRefEngine` in Stage 3 to recover stripped `il2cpp_*` exports
- [Pattern](Pattern.md) — byte and ARM64 instruction scanning
- [Back to All Features](../../APIReference.md)
