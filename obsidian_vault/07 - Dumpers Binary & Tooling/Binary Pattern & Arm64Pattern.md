---
title: Binary Pattern & Arm64Pattern (Sx::Binary)
tags:
  - binary-analysis
  - pattern-scanning
  - simd
  - sse2
  - neon
  - arm64
  - opt-in
aliases:
  - Sx::Binary::BytePattern
  - Sx::Binary::Arm64Pattern
  - ParseIdaPattern
  - ScanModule
  - ParseArm64Pattern
  - ScanModuleArm64
layer: tooling
header: include/SxIL2CPP/Binary/Pattern.hpp
namespace: Sx::Binary
toggle: SX_ENABLE_BINARY_ANALYSIS (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Binary `Pattern` & `Arm64Pattern` (`Sx::Binary`)

## Plain-English Overview

`Binary/Pattern.hpp` provides two complementary, hardware-accelerated native code/data pattern scanners over raw buffers and XOM-safe [ImageView](Binary%20ImageView%20&%20FunctionIndex.md) segments:

1. **Unified IDA-Style Byte Scanner (`BytePattern`, `ParseIdaPattern`, `Scan`, `ScanFirst`, `ScanModule`):**
   - Accepts standard IDA syntax with `?` or `??` wildcards (e.g., `"48 89 5C 24 ? 57 48 83 EC 20"`).
   - Automatically selects an anchor byte and accelerates scanning with **SSE2** (`_mm_cmpeq_epi8` + `_mm_movemask_epi8` + bit-scan) on `x86`/`x64`, **NEON** on `ARM64`, and a portable fallback elsewhere.
2. **Register-Agnostic 32-Bit Masked ARM64 Instruction Scanner (`Arm64Pattern`, `ParseArm64Pattern`, `ScanArm64`, `ScanModuleArm64`):**
   - Plain byte patterns break constantly on ARM64 (Android & iOS) because Clang freely reassigns registers (`x0`→`x8`, `w1`→`w9`) and shifts PC-relative immediates between Unity builds.
   - `Arm64Pattern` scans **4-byte aligned 32-bit instructions** where **`(insn & mask) == value`**, using concise `"<hexValue>/<hexMask>"` tokens plus `"*"` wildcards (e.g., `"90000000/9F000000 91000000/FF800000 *"` matches *any* `ADRP` followed by *any* `ADD (imm)` regardless of registers or page offsets!).

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Binary/Pattern.hpp` (included by `include.h`)
> - **CMake Target:** `SxIL2CPP_Binary` (`-DSX_ENABLE_BINARY_ANALYSIS=ON`)
> - **Toggle:** `SX_ENABLE_BINARY_ANALYSIS` — defaults to **`0`** (`OFF`). When disabled, all scan functions compile to inline stubs returning empty vectors or `kPatternNotFound`.
> - **Windows & Linux (`x64`/`x86`):** SSE2 SIMD fast path (`_mm_cmpeq_epi8`).
> - **Android & iOS (`arm64`/`arm64e`):** NEON SIMD fast path + first-class 32-bit masked `Arm64Pattern`.
> - **XOM Safety:** `ScanModule` and `ScanModuleArm64` read segments in bounded chunks via `ImageView::ReadBytes()` (`SafeMem::ReadNoFault`) with pattern-length overlap across chunk boundaries, skipping unreadable XOM segments cleanly without ever faulting.

---

## Complete Constant, Struct & Function Reference

### Constants

```cpp
inline constexpr size_t kPatternNotFound = static_cast<size_t>(-1);
```

### `struct BytePattern`

| Member | Type / Signature | Description |
|---|---|---|
| `bytes` | `std::vector<uint8_t>` | Expected byte values (`0` at wildcard positions). |
| `mask` | `std::vector<uint8_t>` | `0xFF` = exact byte match, `0x00` = wildcard. |
| `anchorIndex` | `size_t` | Pre-selected non-wildcard anchor offset used by SIMD scan loop. |
| `hasAnchor` | `bool` | `false` only if every byte in the pattern is a wildcard. |
| `Empty()` / `Valid()` / `Size()` | Const accessors | Pattern validation and byte length. |

### `struct Arm64InsnRule` & `struct Arm64Pattern`

```cpp
struct Arm64InsnRule {
    uint32_t value = 0;
    uint32_t mask  = 0; // 0 = wildcard ("*")
};

struct Arm64Pattern {
    std::vector<Arm64InsnRule> rules;
    size_t                     anchorIndex = 0;
    bool                       hasAnchor   = false;

    [[nodiscard]] bool   Empty() const noexcept;
    [[nodiscard]] bool   Valid() const noexcept;
    [[nodiscard]] size_t Count() const noexcept;    // Number of 32-bit instructions
    [[nodiscard]] size_t ByteSize() const noexcept; // rules.size() * 4
};
```

### IDA Byte Scanning Functions

| Function | Signature | Description |
|---|---|---|
| `ParseIdaPattern` | `[[nodiscard]] BytePattern ParseIdaPattern(std::string_view pat);` | Parses space-separated hex bytes and `?` / `??` wildcards. Invalid tokens yield an empty/invalid `BytePattern`. |
| `Scan` | `[[nodiscard]] std::vector<size_t> Scan(const uint8_t* data, size_t size, const BytePattern& pat);` | SIMD-accelerated scan returning **all** matching byte offsets in `[0, size - pat.Size()]`. |
| `ScanFirst` | `[[nodiscard]] size_t ScanFirst(const uint8_t* data, size_t size, const BytePattern& pat) noexcept;` | SIMD-accelerated scan returning the **first** matching byte offset, or `kPatternNotFound`. |
| `ScanModule` | `[[nodiscard]] std::vector<uintptr_t> ScanModule(const ImageView& view, std::string_view pat, bool execOnly = true);` | Parses `pat` and performs XOM-safe chunked scan across `view`, returning virtual addresses (`uintptr_t`). Scans executable segments only when `execOnly == true`, or all readable segments when `false`. |
| `ScanModule` | `[[nodiscard]] std::vector<uintptr_t> ScanModule(const ImageView& view, const BytePattern& pat, bool execOnly = true);` | Overload accepting a pre-parsed `BytePattern`. |

### ARM64 Masked Instruction Scanning Functions

| Function | Signature | Description |
|---|---|---|
| `ParseArm64Pattern` | `[[nodiscard]] Arm64Pattern ParseArm64Pattern(std::string_view pat);` | Parses space-separated `<hexVal>/<hexMask>` (optional `0x` prefix) and `*` / `?` wildcard rules. |
| `ScanArm64` | `[[nodiscard]] std::vector<size_t> ScanArm64(const uint8_t* data, size_t size, const Arm64Pattern& pat);` | 4-byte aligned masked instruction scan returning byte offsets into `[data, data + size)`. |
| `ScanModuleArm64` | `[[nodiscard]] std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, std::string_view pat, bool execOnly = true);` | XOM-safe chunked ARM64 masked instruction scan across `view`, returning matching instruction VAs. |
| `ScanModuleArm64` | `[[nodiscard]] std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, const Arm64Pattern& pat, bool execOnly = true);` | Overload accepting a pre-parsed `Arm64Pattern`. |

---

## Common ARM64 Masked Instruction Cheat Sheet

| ARM64 Instruction | `value/mask` Token | What It Ignores |
|---|---|---|
| `ADRP Xd, #page` | `90000000/9F000000` | Destination register `Xd` and 21-bit page immediate |
| `ADD Xd, Xn, #imm12` | `91000000/FF800000` | `Xd`, `Xn`, shift bit, and 12-bit offset |
| `BL #imm26` | `94000000/FC000000` | 26-bit relative branch target |
| `B #imm26` | `14000000/FC000000` | 26-bit relative branch target |
| `LDR Xt, [Xn, #uimm]` | `F9400000/FFC00000` | `Xt`, `Xn`, and scaled unsigned offset |
| `RET` | `D65F03C0/FFFFFFFF` | Exact `RET x30` |
| Any single instruction | `*` | Wildcard (matches any 4-byte instruction) |

---

## Real-World C++20 Example

```cpp
#include "./SxIL2CPP_v2/include.h"

void FindNativeUnityInternalHelpers() {
#if SX_ENABLE_BINARY_ANALYSIS
    using namespace Sx::Binary;

    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    if (view.Arch() == BinaryArch::X64) {
        // Pre-parse once if scanning multiple buffers/modules
        const BytePattern pat = ParseIdaPattern("48 89 5C 24 ? 57 48 83 EC 20 48 8B D9");
        auto hits = ScanModule(view, pat, /*execOnly=*/true);
        SX_LOG_INFO("Pattern", "x64 signature matched %zu locations", hits.size());
    } else if (view.Arch() == BinaryArch::Arm64) {
        // Register-agnostic ADRP + ADD + wildcard + BL sequence
        const Arm64Pattern armPat = ParseArm64Pattern(
            "90000000/9F000000 91000000/FF800000 * 94000000/FC000000");
        auto hits = ScanModuleArm64(view, armPat, /*execOnly=*/true);
        SX_LOG_INFO("Pattern", "ARM64 masked sequence matched %zu locations", hits.size());
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Confuse Native Byte Patterns With IL2CPP Metadata Patterns**
> - **For C# classes, fields, and methods:** Always prefer IL2CPP metadata queries ([Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md), [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md), [Field::Pattern](../03%20-%20API%20&%20Reflection/Field.md)) — they work identically across all 4 platforms and survive XOM, compiler upgrades, and architecture switches.
> - **For native engine functions or stripped internal helpers:** Use `Sx::Binary::ScanModule` / `ScanModuleArm64`, ideally combined with [Binary XRefEngine](Binary%20XRefEngine.md) string anchors instead of fragile long byte sequences.

> [!TIP]
> **Prefer `Arm64Pattern` Over `BytePattern` on Android & iOS**
> On ARM64, a 4-instruction `Arm64Pattern` masking out register fields survives across Unity 2021 → 2022 → Unity 6 Clang upgrades, whereas a raw IDA byte pattern often breaks on the very first minor patch.

---

## Cross-References (XRefs)

- **Required Input:** [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) (`ImageView`)
- **Higher-Level Alternatives:** [Binary XRefEngine](Binary%20XRefEngine.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Native Patching Companion:** [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
