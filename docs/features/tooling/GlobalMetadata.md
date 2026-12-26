# Live Global Metadata (`Sx::Binary`)

`GlobalMetadataView` scans readable process memory safely to locate IL2CPP's loaded, decrypted `global-metadata.dat` (magic `0xFAB11BAF`, versions `24..31`). Use it to search C# string literals at runtime, feed C# strings into `XRefEngine`, or dump decrypted metadata to disk when the file on disk is encrypted or packed.

- **Include:** `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Binary/GlobalMetadata.hpp`

## Quick Examples

### 1. Find decrypted `global-metadata.dat` in RAM and dump it to disk

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void DumpLiveMetadata() {
    auto meta = Sx::Binary::GlobalMetadataView::FindInMemory();
    if (!meta) return;

    std::string out = Sx::Platform::Paths::Join(Sx::Platform::Paths::WritableDir(), "global-metadata.dat");
    if (meta.DumpToFile(out)) {
        SX_LOG_INFO("Meta", "Saved v%d (%zu bytes, %zu string literals) -> %s",
                    meta.Version(), meta.Size(), meta.StringLiteralCount(), out.c_str());
    }
}
#endif
```

### 2. Search C# string literals in memory

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void SearchManagedStrings(std::string_view needle) {
    auto meta = Sx::Binary::GlobalMetadataView::FindInMemory();
    if (!meta) return;

    for (size_t idx : meta.FindStringLiteralIndices(needle)) {
        SX_LOG_INFO("Meta", "Literal[%zu] = \"%s\"", idx, meta.GetStringLiteral(idx).c_str());
    }
}
#endif
```

### 3. Wrap a manually located or decrypted metadata buffer

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void InspectCustomBuffer(const uint8_t* ptr, size_t size) {
    auto meta = Sx::Binary::GlobalMetadataView::FromBuffer(ptr, size);
    if (!meta) return;

    std::string firstMetaName = meta.GetMetadataStringAtOffset(0);
    SX_LOG_INFO("Meta", "Buffer v%d at 0x%llx, string[0]=\"%s\"",
                meta.Version(), (unsigned long long)meta.BaseAddress(), firstMetaName.c_str());
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `GlobalMetadataView::FindInMemory()` | Scans readable process memory via `SafeMem::ReadNoFault` for live `global-metadata.dat` |
| `GlobalMetadataView::FromBuffer(ptr, size)` | Validates and wraps an existing metadata buffer you already located or decrypted |
| `StringLiteralCount()` / `GetStringLiteral(index)` | Returns total C# string literal count and reads a UTF-8 string literal by index |
| `FindStringLiteralIndices(substr)` | Returns indices of every C# string literal containing `substr` |
| `GetMetadataStringAtOffset(offset)` | Reads a null-terminated metadata table string (type/method/field names) at `offset` |
| `DumpToFile(outputPath)` | Writes the live decrypted metadata buffer to disk using portable `std::FILE*` |
| `Valid()` / `Data()` / `BaseAddress()` / `Size()` / `Version()` / `Header()` | Reads view status, raw pointer/address, byte size, format version (`24..31`), and `GlobalMetadataHeader` |

## Good to Know

- Call `FindInMemory()` after `il2cpp_init` has completed so the game has already loaded and decrypted metadata into memory.
- Supports metadata magic `kMagic` (`0xFAB11BAF`) and versions `kMinVersion` (`24`) through `kMaxVersion` (`31`, Unity 2018 through Unity 6+).
- If a game protector wipes or XORs the `0xFAB11BAF` header bytes in RAM, locate or restore the buffer first and wrap it with `FromBuffer(ptr, size)`.

## See Also

- [XRefEngine](XRefEngine.md) — pass `&meta` to `FindMethodsReferencingString` to locate C# callers of string literals
- [Dumper](Dumper.md) — dump live classes, offsets, and patterns directly from IL2CPP APIs
- [SafeMem](../platform/SafeMem.md) — non-crashing reads used during memory scans
- [Paths](../platform/Paths.md) — writable app folder for `DumpToFile`
- [Back to All Features](../../APIReference.md)
