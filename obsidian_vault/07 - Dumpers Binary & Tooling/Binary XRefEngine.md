---
title: Binary XRefEngine (Sx::Binary::XRefEngine)
tags:
  - binary-analysis
  - xrefs
  - zero-capstone
  - reverse-engineering
  - string-xrefs
  - opt-in
aliases:
  - Sx::Binary::XRefEngine
  - XRefEngine
  - XRefKind
  - XRef
layer: tooling
header: include/SxIL2CPP/Binary/XRefEngine.hpp
namespace: Sx::Binary
toggle: SX_ENABLE_BINARY_ANALYSIS (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Binary `XRefEngine` (`Sx::Binary::XRefEngine`)

## Plain-English Overview

`Sx::Binary::XRefEngine` is a **zero-Capstone**, lightweight cross-reference decoder and `O(log N)` query engine for **x86_64**, **x86**, and **ARM64** binaries. In a single linear pass over an [ImageView](Binary%20ImageView%20&%20FunctionIndex.md)'s executable segments, it decodes direct calls, tail jumps, and PC-relative data references into sorted indices so you can answer reverse-engineering queries live inside the running game:

- **Who calls this function?** (`FindCallersOf`)
- **What functions does this method call?** (`FindCalleesOf`)
- **Which functions reference a global variable or C-string?** (`FindDataRefsTo`, `FindXRefsToString`)
- **Which obfuscated C# `Sx::Method` references the string literal `"Not enough gold"`?** (`FindMethodsReferencingString` — checks **both** native `.rdata`/`.rodata` C-strings **and** live [GlobalMetadataView](Binary%20GlobalMetadata.md) string literals!)

> [!NOTE]
> **Opt-In Toggle & 4-Platform Architecture Support**
> - **Header:** `include/SxIL2CPP/Binary/XRefEngine.hpp` (included by `include.h`)
> - **CMake Target:** `SxIL2CPP_Binary` (`-DSX_ENABLE_BINARY_ANALYSIS=ON`)
> - **Toggle:** `SX_ENABLE_BINARY_ANALYSIS` — defaults to **`0`** (`OFF`). When disabled, compiles to zero-overhead inline stubs returning empty vectors.
> - **x86_64 (Windows / Linux / Android Emulator):** Decodes `E8 CALL rel32`, `E9 JMP rel32`, and ModR/M RIP-relative `LEA` / `MOV` data references (~200 LOC zero-dependency decoder).
> - **x86 (Windows `Win32` / Android `x86`):** Decodes `E8`/`E9` relative branches and ModR/M `disp32` absolute data references.
> - **ARM64 (Android `arm64-v8a` / Linux `arm64` / iOS `arm64`/`arm64e`):** Decodes `BL imm26`, `B imm26`, `ADR`, `LDR (literal)`, and tracks a 32-register **`ADRP + ADD / LDR / STR`** state window to resolve page-relative data and string references accurately.

---

## Complete Enum, Struct & Class Reference

### `enum class XRefKind : uint8_t`

```cpp
enum class XRefKind : uint8_t {
    Call    = 0, // x86_64 CALL rel32, ARM64 BL imm26
    Jump,        // x86_64 JMP rel32, ARM64 B imm26
    DataRef,     // x86_64 RIP-relative LEA/MOV, ARM64 ADRP+ADD / ADRP+LDR / ADR / LDR literal
};
```

### `struct XRef`

| Member | Type / Signature | Description |
|---|---|---|
| `fromVa` | `uintptr_t` | Exact virtual address of the call, jump, or data-reference instruction. |
| `fromFuncVa` | `uintptr_t` | Enclosing function start VA (populated automatically when a `const FunctionIndex*` was supplied to `Build()`). |
| `targetVa` | `uintptr_t` | Resolved target code or data virtual address. |
| `kind` | `XRefKind` | Classification (`Call`, `Jump`, or `DataRef`). |
| `Valid()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `true` when `fromVa != 0 && targetVa != 0`. |
| `operator==` | `constexpr bool operator==(const XRef&) const noexcept = default` | Exact equality comparison. |

### `class XRefEngine`

| Method | Signature | Description |
|---|---|---|
| `Build` | `[[nodiscard]] static XRefEngine Build(const ImageView& view, const FunctionIndex* fnIdx = nullptr);` | Decodes executable segments of `view` and builds sorted `(targetVa, fromVa)` and `(fromVa, targetVa)` code & data indices. Supply `fnIdx` to populate `XRef::fromFuncVa` and enable `FindMethodsReferencingString()`. |
| `FindCallersOf` | `[[nodiscard]] std::vector<XRef> FindCallersOf(uintptr_t targetVa) const;` | `O(log N)` lookup returning all `Call` and `Jump` XRefs targeting `targetVa`. |
| `FindCalleesOf` | `[[nodiscard]] std::vector<uintptr_t> FindCalleesOf(FunctionRange range) const;` | `O(log N)` range query returning all unique code target VAs called/jumped to from instructions inside `range`. |
| `FindDataRefsTo` | `[[nodiscard]] std::vector<XRef> FindDataRefsTo(uintptr_t dataVa) const;` | `O(log N)` lookup returning all `DataRef` instructions pointing to exact address `dataVa`. |
| `FindDataRefsInRange` | `[[nodiscard]] std::vector<XRef> FindDataRefsInRange(uintptr_t startVa, uintptr_t endVa) const;` | Returns all `DataRef` entries targeting addresses in `[startVa, endVa)`. |
| `FindStringAddresses` | `[[nodiscard]] std::vector<uintptr_t> FindStringAddresses(std::string_view utf8) const;` | Scans readable data segments of `view` for occurrences of `utf8`. |
| `FindXRefsToString` | `[[nodiscard]] std::vector<XRef> FindXRefsToString(std::string_view utf8, const GlobalMetadataView* meta = nullptr) const;` | Finds code `DataRef` sites referencing `utf8` in native data segments (and, when `meta` is supplied, also correlates against decrypted `global-metadata.dat` string literals). |
| `FindMethodsReferencingString` | `[[nodiscard]] std::vector<Sx::Method> FindMethodsReferencingString(std::string_view utf8, const GlobalMetadataView* meta = nullptr) const;` | Maps string XRef sites through `fnIdx` directly to unique live **`Sx::Method`** handles! Requires `fnIdx` passed to `Build()`. |
| `Valid` / `operator bool` | `[[nodiscard]] bool Valid() const noexcept;` | `true` after a successful `Build()`. |
| `Arch` | `[[nodiscard]] BinaryArch Arch() const noexcept;` | Architecture decoded by this engine. |
| `CodeXRefCount` | `[[nodiscard]] size_t CodeXRefCount() const noexcept;` | Number of indexed call/jump XRefs. |
| `DataXRefCount` | `[[nodiscard]] size_t DataXRefCount() const noexcept;` | Number of indexed data/string XRefs. |
| `TotalXRefCount` | `[[nodiscard]] size_t TotalXRefCount() const noexcept;` | `CodeXRefCount() + DataXRefCount()`. |

---

## Real-World C++20 Example

### Finding an Obfuscated Purchase / Damage Method by Error String XRef

```cpp
#include "./SxIL2CPP_v2/include.h"

void LocateObfuscatedShopMethods() {
#if SX_ENABLE_BINARY_ANALYSIS
    using namespace Sx::Binary;

    ImageView     view  = ImageView::FromModule(Sx::Module());
    FunctionIndex fnIdx = FunctionIndex::Build(view, /*indexIl2CppMethods=*/true);
    XRefEngine    xrefs = XRefEngine::Build(view, &fnIdx);

    // Optional: attach live decrypted global-metadata.dat for IL2CPP string literals
    GlobalMetadataView meta = GlobalMetadataView::FindInMemory();

    SX_LOG_INFO("XRef", "Indexed %zu code XRefs and %zu data XRefs",
                xrefs.CodeXRefCount(), xrefs.DataXRefCount());

    // 1. Find C# methods referencing an error/log string even if class & method names are BeeByte-obfuscated!
    for (Sx::Method m : xrefs.FindMethodsReferencingString("Not enough gold", meta ? &meta : nullptr)) {
        SX_LOG_INFO("XRef", "String hit -> %s::%s (RVA=0x%llx)",
                    m.DeclaringClass().FullName().c_str(),
                    std::string(m.Name()).c_str(),
                    static_cast<unsigned long long>(m.RVA()));

        // 2. Inspect who calls this method!
        for (const XRef& caller : xrefs.FindCallersOf(m.VA())) {
            Sx::Method callerM = fnIdx.FindMethodContaining(caller.fromVa);
            SX_LOG_INFO("XRef", "  called from 0x%llx (%s)",
                        static_cast<unsigned long long>(caller.fromVa),
                        callerM.Valid() ? std::string(callerM.Name()).c_str() : "native");
        }
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Build `XRefEngine` Once and Cache It — Never Per Frame**
> Decoding an entire 60–150 MiB `GameAssembly.dll` / `libil2cpp.so` takes a few hundred milliseconds and allocates sorted XRef vectors. Build `ImageView`, `FunctionIndex`, and `XRefEngine` once on a worker thread (or on demand during RE), then reuse the `O(log N)` query methods freely.

> [!WARNING]
> **Pass `&fnIdx` to `XRefEngine::Build()` for `FindMethodsReferencingString()`**
> If `fnIdx` is `nullptr`, `XRef::fromFuncVa` stays `0` and `FindMethodsReferencingString()` cannot map raw code addresses back to `Sx::Method`. Always pass a populated `FunctionIndex` whose lifetime outlives the `XRefEngine`!

> [!TIP]
> **Combine `XRefEngine` with `ExportRecovery` for Stripped Binaries**
> [Binary ExportRecovery](Binary%20ExportRecovery.md) automatically uses `XRefEngine` internally during Stage 2 (`UnityPlayer` table code-XRef scan) and Stage 3 (`StringAnchorRule` recovery) to recover stripped `il2cpp_*` exports.

---

## Cross-References (XRefs)

- **Required Foundation:** [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) (`ImageView`, `FunctionIndex`, `FunctionRange`)
- **String Literal Companion:** [Binary GlobalMetadata](Binary%20GlobalMetadata.md) (`GlobalMetadataView`)
- **Consumers:** [Binary ExportRecovery](Binary%20ExportRecovery.md) · [Binary Pattern & Arm64Pattern](Binary%20Pattern%20&%20Arm64Pattern.md)
- **Managed Reflection:** [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
- **Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
