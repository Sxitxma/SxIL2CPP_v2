---
title: Binary GlobalMetadata (Sx::Binary::GlobalMetadataView)
tags:
  - binary-analysis
  - global-metadata
  - il2cpp-metadata
  - decryption
  - string-literals
  - opt-in
aliases:
  - Sx::Binary::GlobalMetadataView
  - GlobalMetadataView
  - GlobalMetadataHeader
layer: tooling
header: include/SxIL2CPP/Binary/GlobalMetadata.hpp
namespace: Sx::Binary
toggle: SX_ENABLE_BINARY_ANALYSIS (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Binary `GlobalMetadataView` (`Sx::Binary::GlobalMetadataView`)

## Plain-English Overview

Many Unity IL2CPP games encrypt, compress, or obfuscate `global-metadata.dat` on disk and decrypt it into process memory during `il2cpp_init`. `GlobalMetadataView` locates and parses that **live decrypted `global-metadata.dat`** in memory (sanity magic **`0xFAB11BAF`**, metadata versions **24 through 31**, covering Unity 2018 through Unity 6+) using non-signaling [Platform::SafeMem::ReadNoFault](../02%20-%20Platform%20&%20Core/SafeMem.md) probes.

Once located (or wrapped around an in-memory buffer via `FromBuffer()`), `GlobalMetadataView` lets you:
- Inspect the metadata version and inferred total buffer size (up to a 512 MiB sanity cap),
- Enumerate and search decrypted IL2CPP **string literals** (correlating with [XRefEngine::FindMethodsReferencingString](Binary%20XRefEngine.md)),
- Read null-terminated metadata strings at arbitrary offsets (`GetMetadataStringAtOffset`), and
- **Dump the complete live decrypted `global-metadata.dat` cleanly to disk** (`DumpToFile`) via portable `std::FILE*` for offline analysis with tools like Il2CppDumper or Ghidra.

> [!NOTE]
> **Opt-In Toggle & 4-Platform Memory-Walk Support**
> - **Header:** `include/SxIL2CPP/Binary/GlobalMetadata.hpp` (included by `include.h`)
> - **CMake Target:** `SxIL2CPP_Binary` (`-DSX_ENABLE_BINARY_ANALYSIS=ON`)
> - **Toggle:** `SX_ENABLE_BINARY_ANALYSIS` — defaults to **`0`** (`OFF`). When disabled, every method compiles to zero-overhead inline stubs returning empty / `false` / `0`.
> - **Windows (`x64`/`x86`):** `FindInMemory()` walks committed readable regions via `VirtualQuery` and validates header + table ranges via `SafeMem::ReadNoFault`.
> - **Linux & Android (Root & Non-Root):** Walks readable mappings from `/proc/self/maps` safely (zero root required).
> - **iOS (JB & Non-JB):** Walks readable VM regions via `mach_vm_region` (zero Objective-C).

---

## Complete Struct, Constant & Class Reference

### `struct GlobalMetadataHeader`

```cpp
struct GlobalMetadataHeader {
    uint32_t sanity                  = 0;
    int32_t  version                 = 0;
    int32_t  stringLiteralOffset     = 0;
    int32_t  stringLiteralSize       = 0;
    int32_t  stringLiteralDataOffset = 0;
    int32_t  stringLiteralDataSize   = 0;
    int32_t  stringOffset            = 0;
    int32_t  stringSize              = 0;
};
```

### `class GlobalMetadataView`

#### Compile-Time Constants

| Constant | Value | Description |
|---|---|---|
| `kMagic` | `0xFAB11BAFu` | Standard IL2CPP `global-metadata.dat` sanity header word. |
| `kMinVersion` | `24` | Minimum validated metadata format version (Unity 2018.x). |
| `kMaxVersion` | `31` | Maximum validated metadata format version (Unity 6000+). |

#### Methods

| Method | Signature | Description |
|---|---|---|
| `FindInMemory` | `[[nodiscard]] static GlobalMetadataView FindInMemory();` | Walks readable process memory regions safely via `SafeMem::ReadNoFault`, validating `kMagic`, version `24..31`, 8-byte `Il2CppStringLiteralEntry` alignment, and extended header `(offset, size)` pairs to infer total metadata size. |
| `FromBuffer` | `[[nodiscard]] static GlobalMetadataView FromBuffer(const uint8_t* ptr, size_t size);` | Validates and wraps an existing metadata buffer (e.g., manually located or loaded from disk). |
| `StringLiteralCount` | `[[nodiscard]] size_t StringLiteralCount() const noexcept;` | Number of entries in the IL2CPP string literal table (`stringLiteralSize / 8`). |
| `GetStringLiteral` | `[[nodiscard]] std::string GetStringLiteral(size_t index) const;` | Safely reads UTF-8 string literal `index` via `SafeMem::ReadNoFault`. Returns empty string if out-of-range. |
| `FindStringLiteralIndices` | `[[nodiscard]] std::vector<size_t> FindStringLiteralIndices(std::string_view substr) const;` | Returns all string literal indices whose text contains `substr`. |
| `GetMetadataStringAtOffset` | `[[nodiscard]] std::string GetMetadataStringAtOffset(uint32_t offset) const;` | Reads a null-terminated metadata string from `stringOffset + offset`. |
| `DumpToFile` | `[[nodiscard]] bool DumpToFile(std::string_view outputPath) const;` | Streams the live decrypted `[Data(), Data() + Size())` metadata buffer to `outputPath` using portable `std::FILE*`. |
| `Valid` / `operator bool` | `[[nodiscard]] bool Valid() const noexcept;` | `true` when `data_ != nullptr && size_ > 0 && header_.sanity == kMagic`. |
| `Data` | `[[nodiscard]] const uint8_t* Data() const noexcept;` | Raw pointer to start of metadata header in memory. |
| `BaseAddress` | `[[nodiscard]] uintptr_t BaseAddress() const noexcept;` | Numeric virtual address of metadata base. |
| `Size` | `[[nodiscard]] size_t Size() const noexcept;` | Validated / inferred byte size of the metadata image. |
| `Version` | `[[nodiscard]] int32_t Version() const noexcept;` | Metadata format version (`24..31`). |
| `Header` | `[[nodiscard]] const GlobalMetadataHeader& Header() const noexcept;` | Parsed 32-byte header prefix. |

---

## Real-World C++20 Example

### Dumping Decrypted `global-metadata.dat` & Searching String Literals on Mobile

```cpp
#include "./SxIL2CPP_v2/include.h"

void DumpLiveDecryptedMetadata() {
#if SX_ENABLE_BINARY_ANALYSIS
    auto meta = Sx::Binary::GlobalMetadataView::FindInMemory();
    if (!meta) {
        SX_LOG_WARN("Metadata", "global-metadata.dat not found in memory (custom header magic?)");
        return;
    }

    SX_LOG_INFO("Metadata", "Located live global-metadata v%d @ 0x%llx (%zu bytes, %zu literals)",
                meta.Version(),
                static_cast<unsigned long long>(meta.BaseAddress()),
                meta.Size(),
                meta.StringLiteralCount());

    // Search for game-specific strings directly inside decrypted metadata
    for (size_t idx : meta.FindStringLiteralIndices("DamageMultiplier")) {
        SX_LOG_INFO("Metadata", "Literal[%zu] = \"%s\"", idx, meta.GetStringLiteral(idx).c_str());
    }

    // Write clean decrypted global-metadata.dat to sandbox-writable folder
    const std::string outPath = Sx::Platform::Paths::Join(
        Sx::Platform::Paths::WritableDir(), "global-metadata-decrypted.dat");
    if (meta.DumpToFile(outPath)) {
        SX_LOG_INFO("Metadata", "Dumped decrypted metadata -> %s", outPath.c_str());
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Custom-Magic Protectors Require `FromBuffer()`**
> Some games patch the first 4 bytes (`0xFAB11BAF`) in memory after loading or use a custom XOR key on the header sanity word. `FindInMemory()` intentionally checks `kMagic == 0xFAB11BAF` to eliminate false positives across gigabytes of process heap; if a target zeroes or alters the magic word, locate the metadata pointer via IL2CPP's `s_GlobalMetadata` global (e.g., via [Binary XRefEngine](Binary%20XRefEngine.md)) and pass it to `FromBuffer()`.

> [!WARNING]
> **`GlobalMetadataView` Does Not Own the Underlying Memory**
> `GlobalMetadataView` is a lightweight non-owning view over live process memory. Wait until after `il2cpp_init` completes (e.g., after `Sx::Init()` succeeds) before calling `FindInMemory()` so the runtime has finished mapping and decrypting the metadata buffer.

---

## Cross-References (XRefs)

- **String XRef Integration:** [Binary XRefEngine](Binary%20XRefEngine.md) (`FindXRefsToString`, `FindMethodsReferencingString`)
- **Runtime Metadata Alternatives:** [Dumper Pipeline](Dumper%20Pipeline.md) · [MetadataIndex](../03%20-%20API%20&%20Reflection/MetadataIndex.md)
- **Platform Foundations:** [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
