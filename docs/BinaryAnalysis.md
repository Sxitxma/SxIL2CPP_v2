# Binary Analysis (`Sx::Binary`)

`Sx::Binary` is an in-process PE, ELF, and Mach-O binary toolkit with zero external disassembler dependencies. Use it to scan native byte or ARM64 patterns, trace call and string cross-references, dump decrypted `global-metadata.dat` from memory, and recover stripped `il2cpp_*` exports so `Sx::Init()` can boot on hardened games.

Included via `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Opt-in via `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (or `-DSX_ENABLE_BINARY_ANALYSIS=ON`; defaults to `0`, compiling to zero-cost no-op stubs).

> [!TIP]
> For normal C# classes, fields, and methods, use IL2CPP metadata queries ([ResolverAndPatterns.md](ResolverAndPatterns.md)) — they work across all 4 platforms and survive execute-only memory (XOM). For patching bytes or instructions, use `Sx::Memory::Patch` ([Hooking.md](Hooking.md)).

> **See also:** [All 80 Features Index](APIReference.md) · [Hooking.md](Hooking.md) · [Dumpers.md](Dumpers.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md)

## Feature Guides

Each binary analysis tool below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | Key types / functions | Main use |
| --- | --- | --- | --- |
| [ImageView & FunctionIndex](features/tooling/ImageView.md) | `Binary/ImageView.hpp` | `ImageView`, `FunctionIndex`, `SegmentView`, `FunctionRange` | Parse loaded PE/ELF/Mach-O segments safely and map addresses to `Sx::Method` |
| [Pattern Scanning](features/tooling/Pattern.md) | `Binary/Pattern.hpp` | `BytePattern`, `Arm64Pattern`, `ScanModule`, `ScanModuleArm64` | Fast SIMD IDA byte scans and register-independent ARM64 instruction scans |
| [XRefEngine](features/tooling/XRefEngine.md) | `Binary/XRefEngine.hpp` | `XRefEngine`, `XRef`, `XRefKind` | Find callers, callees, and C# methods referencing a string |
| [GlobalMetadata](features/tooling/GlobalMetadata.md) | `Binary/GlobalMetadata.hpp` | `GlobalMetadataView`, `GlobalMetadataHeader` | Find, search, and dump live decrypted `global-metadata.dat` |
| [ExportRecovery](features/tooling/ExportRecovery.md) | `Binary/ExportRecovery.hpp` | `ExportRecovery`, `ExportResolver`, `RecoveryOptions`, `StringAnchorRule` | Recover stripped/obfuscated `il2cpp_*` exports for `Sx::Init()` |

---

## 1. Module View & Function Index (`Binary/ImageView.hpp`)

`ImageView` reads a loaded binary's segments and unwind function tables using non-crashing reads (`SafeMem::ReadNoFault`), detecting Execute-Only Memory (**XOM**) safely. `FunctionIndex` indexes those function ranges plus all loaded IL2CPP methods for fast `O(log N)` address lookups. → Full guide: [ImageView & FunctionIndex](features/tooling/ImageView.md)

| API | What it does |
| --- | --- |
| `ImageView::FromModule(mod)` / `FromSegments(...)` | Parses live PE (`.pdata`), ELF (`eh_frame`/`.ARM.exidx`), or Mach-O (`LC_FUNCTION_STARTS`) |
| `FindSegment(name)` / `ExecutableSegments()` / `ReadableDataSegments()` | Lists or finds code and readable data segments |
| `ReadBytes(va, out, size)` / `IsXomProtected()` / `Base()` / `Arch()` | Safe memory read, XOM flag, base address, and `BinaryArch` |
| `FunctionIndex::Build(view, indexIl2CppMethods = true)` | Builds sorted VA → `FunctionRange` and VA → `Sx::Method` lookup tables |
| `FindContaining(va)` / `FindMethodContaining(va)` | Maps any native address (like a crash RVA or `Watch::WriteHit::faultingPc`) to its function or `Sx::Method` |
| `IsLikelyThunk(va)` / `IsLikelyInlined(method, &xrefs)` | Flags tiny jump thunks or leaf methods likely inlined by the compiler |

**Must know:**

- Always check `if (!view || view.IsXomProtected())` before scanning executable code on Android/iOS.
- Check `IsLikelyInlined(method, &xrefs)` before spending a hardware hook slot on a small getter.

```cpp
#if SX_ENABLE_BINARY_ANALYSIS
void InspectAddress(uintptr_t addr) {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    FunctionIndex fnIdx = FunctionIndex::Build(view, /*indexIl2CppMethods=*/true);
    if (Sx::Method m = fnIdx.FindMethodContaining(addr); m.Valid()) {
        SX_LOG_INFO("Bin", "0x%llx -> %s::%s (thunk=%d)", (unsigned long long)addr,
                    m.DeclaringClass().FullName().c_str(), std::string(m.Name()).c_str(), fnIdx.IsLikelyThunk(m.VA()));
    }
}
#endif
```

---

## 2. Byte & ARM64 Pattern Scanning (`Binary/Pattern.hpp`)

`Pattern.hpp` scans raw buffers or loaded `ImageView`s using SIMD-accelerated IDA byte patterns (`SSE2` on x86/x64, `NEON` on ARM64) and 32-bit masked ARM64 instruction patterns. Use `BytePattern` for fixed x86/x64 byte signatures and `Arm64Pattern` for ARM64 instruction sequences that survive register changes across game updates. → Full guide: [Pattern Scanning](features/tooling/Pattern.md)

| API | What it does |
| --- | --- |
| `ParseIdaPattern(str)` / `Scan(data, sz, pat)` / `ScanFirst(data, sz, pat)` | Parses `"48 89 5C 24 ? 57"` (`?`/`??` wildcards) and returns byte offsets (`kPatternNotFound` if missing) |
| `ScanModule(view, patOrStr, execOnly = true)` | XOM-safe chunked byte scan returning matching virtual addresses (`uintptr_t`) |
| `ParseArm64Pattern(str)` / `ScanArm64(data, sz, pat)` | Parses `"<hexVal>/<hexMask>"` and `"*"` tokens; matches 4-byte aligned `(insn & mask) == value` |
| `ScanModuleArm64(view, patOrStr, execOnly = true)` | XOM-safe chunked ARM64 instruction scan returning matching instruction VAs |

**Common ARM64 `value/mask` tokens:**

| Instruction | Token | What is ignored |
| --- | --- | --- |
| `ADRP Xd, #page` | `90000000/9F000000` | Destination register and page offset |
| `ADD Xd, Xn, #imm12` | `91000000/FF800000` | Registers, shift, and 12-bit offset |
| `BL #imm26` / `B #imm26` | `94000000/FC000000` / `14000000/FC000000` | Branch target offset |
| `LDR Xt, [Xn, #uimm]` | `F9400000/FFC00000` | Registers and scaled offset |
| `RET` / Any instruction | `D65F03C0/FFFFFFFF` / `*` | Exact `RET` / 32-bit wildcard |

**Must know:** Pass `execOnly = false` to search readable data segments as well.

```cpp
#if SX_ENABLE_BINARY_ANALYSIS
void ScanNativeCode() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    // IDA byte pattern (x64/x86/ARM)
    auto hits = ScanModule(view, "48 89 5C 24 ? 57 48 83 EC 20");

    // Register-independent ARM64: ADRP + ADD + any insn + BL
    auto armHits = ScanModuleArm64(view, "90000000/9F000000 91000000/FF800000 * 94000000/FC000000");
    SX_LOG_INFO("Scan", "byteHits=%zu arm64Hits=%zu", hits.size(), armHits.size());
}
#endif
```

---

## 3. Call & String Cross-References (`Binary/XRefEngine.hpp`)

`XRefEngine` decodes calls, jumps, and data references across x86_64, x86, and ARM64 (including 32-register `ADRP + ADD / LDR / STR` tracking) in a single pass with zero external libraries. Use it to find all callers of a function or locate obfuscated C# methods by a known log or UI string. → Full guide: [XRefEngine](features/tooling/XRefEngine.md)

| API (`Sx::Binary::XRefEngine`) | What it does |
| --- | --- |
| `Build(view, fnIdx = nullptr)` | Decodes executable segments into sorted `O(log N)` code & data XRef tables |
| `FindCallersOf(targetVa)` / `FindCalleesOf(range)` | Lists all `Call`/`Jump` `XRef`s hitting `targetVa`, or unique VAs called inside `range` |
| `FindDataRefsTo(dataVa)` / `FindDataRefsInRange(start, end)` | Finds instructions referencing a data address or address range |
| `FindStringAddresses(utf8)` / `FindXRefsToString(utf8, meta)` | Locates a UTF-8 string in `.rdata`/`.rodata` (and `meta` if supplied) and returns code XRefs |
| `FindMethodsReferencingString(utf8, meta)` | Maps string XRefs straight to unique live `Sx::Method` handles |

**Must know:**

- Keep `fnIdx` alive for the lifetime of `XRefEngine` (it stores a pointer to `fnIdx`).
- Pass `&meta` (`GlobalMetadataView`) to also match C# string literals from `global-metadata.dat`.
- ARM32/Thumb instruction decoding is not supported in `XRefEngine`.

```cpp
#if SX_ENABLE_BINARY_ANALYSIS
void FindShopMethods() {
    using namespace Sx::Binary;
    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) return;

    FunctionIndex      fnIdx = FunctionIndex::Build(view);
    XRefEngine         xrefs = XRefEngine::Build(view, &fnIdx);
    GlobalMetadataView meta  = GlobalMetadataView::FindInMemory();

    for (Sx::Method m : xrefs.FindMethodsReferencingString("Not enough gold", meta ? &meta : nullptr)) {
        auto callers = xrefs.FindCallersOf(m.VA());
        SX_LOG_INFO("XRef", "%s::%s (callers=%zu)", m.DeclaringClass().FullName().c_str(),
                    std::string(m.Name()).c_str(), callers.size());
    }
}
#endif
```

---

## 4. Live Global Metadata (`Binary/GlobalMetadata.hpp`)

`GlobalMetadataView` scans readable process memory safely via `SafeMem::ReadNoFault` to locate IL2CPP's decrypted `global-metadata.dat` (magic `0xFAB11BAF`, versions `24..31` for Unity 2018–Unity 6+). Use it to search C# string literals at runtime or dump decrypted metadata to disk when the on-disk file is encrypted or packed. → Full guide: [GlobalMetadata](features/tooling/GlobalMetadata.md)

| API (`Sx::Binary::GlobalMetadataView`) | What it does |
| --- | --- |
| `FindInMemory()` / `FromBuffer(ptr, size)` | Locates live decrypted metadata in memory, or wraps a buffer you located/decrypted manually |
| `Version()` / `Size()` / `Data()` / `Header()` | Reads metadata version, inferred byte size, raw pointer, and `GlobalMetadataHeader` |
| `StringLiteralCount()` / `GetStringLiteral(i)` / `FindStringLiteralIndices(substr)` | Enumerates, reads, or searches C# string literals |
| `GetMetadataStringAtOffset(off)` / `DumpToFile(path)` | Reads a metadata table string or saves the decrypted metadata buffer to disk |

**Must know:** Call after `il2cpp_init` finishes so the game has already decrypted metadata into memory. If a protector zeroes or XORs the `0xFAB11BAF` magic bytes in RAM, locate the buffer yourself and pass it to `FromBuffer()`.

```cpp
#if SX_ENABLE_BINARY_ANALYSIS
void DumpDecryptedMetadata() {
    if (auto meta = Sx::Binary::GlobalMetadataView::FindInMemory()) {
        std::string out = Sx::Platform::Paths::Join(Sx::Platform::Paths::WritableDir(), "global-metadata.dat");
        if (meta.DumpToFile(out)) {
            SX_LOG_INFO("Meta", "Dumped v%d (%zu bytes, %zu strings) -> %s",
                        meta.Version(), meta.Size(), meta.StringLiteralCount(), out.c_str());
        }
    }
}
#endif
```

---

## 5. Stripped Export Recovery (`Binary/ExportRecovery.hpp`)

`ExportRecovery` recovers stripped, hidden, or renamed `il2cpp_*` symbols across 4 automated stages and builds a copyable `ExportResolver` you can plug straight into `Sx::InitOptions::customExportResolver`. Use it when normal `Sx::Init()` fails because the game stripped its export table. → Full guide: [ExportRecovery](features/tooling/ExportRecovery.md)

**4-stage pipeline:**
1. **`Stage1_ExportTable`:** Enumerates exports and handles obfuscated prefixes/suffixes (e.g. `pfx_il2cpp_domain_get_sfx`).
2. **`Stage2_UnityEngineTable`:** Scans `UnityPlayer.dll` / `libunity.so` / `UnityFramework` for IL2CPP function pointer tables.
3. **`Stage3_StringAnchorXRef`:** Recovers remaining functions via built-in or custom `StringAnchorRule` XRefs.
4. **`Stage4_VerifyResolved`:** Checks that every address is inside an executable segment, strips PAC/Thumb bits, and rejects padding or bad aliases.

| API | What it does |
| --- | --- |
| `ExportRecovery::BuildResolver(opts)` | Runs all enabled stages and returns a ready-to-use `ExportResolver` |
| `ExportRecovery::Recover(opts)` | Returns full `RecoveryReport` (`stage1..3Count`, `verifiedCount`, `rejectedCount`, `verified`, `exports`) |
| `Stage1_ExportTable` .. `Stage4_VerifyResolved` | Run individual stages manually if needed |
| `RecoveryOptions` | `targetModuleName`, `unityPlayerName` (empty = auto), `extraStringAnchors`, per-stage toggles |

**Must know:** Check `resolver && resolver.Report() && resolver.Report()->verified` before passing `resolver` to `Sx::Init()`.

```cpp
#if SX_ENABLE_BINARY_ANALYSIS
bool InitWithStrippedFallback() {
    Sx::InitOptions initOpts{};
    if (Sx::Init(initOpts) == Sx::InitResult::Ok) return true;

    Sx::Binary::RecoveryOptions ropts{};
    ropts.targetModuleName = SX_GAME_ASSEMBLY_NAME;
    ropts.extraStringAnchors.push_back({ .exportName = "il2cpp_domain_get", .anchorString = "il2cpp_domain_get" });

    Sx::Binary::ExportResolver resolver = Sx::Binary::ExportRecovery::BuildResolver(ropts);
    if (!resolver || !resolver.Report() || !resolver.Report()->verified) return false;

    initOpts.customExportResolver = resolver;
    return Sx::Init(initOpts) == Sx::InitResult::Ok;
}
#endif
```
