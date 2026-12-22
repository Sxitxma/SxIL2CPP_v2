# Binary Analysis Reference (`Sx::Binary`)

Complete reference for all **5 binary analysis headers** under `include/SxIL2CPP/Binary/*.hpp` (`ImageView.hpp`, `Pattern.hpp`, `XRefEngine.hpp`, `GlobalMetadata.hpp`, `ExportRecovery.hpp`), included via `./SxIL2CPP_v2/include.h` and enabled opt-in with **`SX_ENABLE_BINARY_ANALYSIS=1`** (`config.h` / `-DSX_ENABLE_BINARY_ANALYSIS=ON`, defaults to **`0`**).

`Sx::Binary` is a **zero-Capstone, XOM-safe** in-process binary analysis engine covering PE, ELF, and Mach-O across Windows, Linux, Android (Root & Non-Root / BlueStacks), and iOS (JB & Non-JB). When `SX_ENABLE_BINARY_ANALYSIS == 0`, every API compiles to zero-overhead inline no-op stubs.

> For always-on atomic code/data patching (`Sx::Memory::Patch`, `Memory/Patch.hpp`), see [Hooking.md](Hooking.md#8-atomic-cross-architecture-patch-memorypatchhpp).

> **See also:** [APIReference.md](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) · [Hooking.md](Hooking.md) · [Dumpers.md](Dumpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [Platforms.md](Platforms.md) · [Obsidian Vault — Dumpers & Tooling MOC](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md)

---

## Table of Contents

1. [Binary Analysis Cross-Reference Matrix](#1-binary-analysis-cross-reference-matrix)
2. [XOM-Safe `ImageView` & `FunctionIndex` (`Binary/ImageView.hpp`)](#2-xom-safe-imageview--functionindex-binaryimageviewhpp)
3. [SIMD IDA Byte & Masked ARM64 Pattern Scanning (`Binary/Pattern.hpp`)](#3-simd-ida-byte--masked-arm64-pattern-scanning-binarypatternhpp)
4. [Zero-Capstone `XRefEngine` (`Binary/XRefEngine.hpp`)](#4-zero-capstone-xrefengine-binaryxrefenginehpp)
5. [Live Decrypted `GlobalMetadataView` (`Binary/GlobalMetadata.hpp`)](#5-live-decrypted-globalmetadataview-binaryglobalmetadatahpp)
6. [4-Stage Stripped `ExportRecovery` (`Binary/ExportRecovery.hpp`)](#6-4-stage-stripped-exportrecovery-binaryexportrecoveryhpp)
7. [Real-World Stripped & Encrypted Binary Recovery Recipes](#7-real-world-stripped--encrypted-binary-recovery-recipes)

---

## 1. Binary Analysis Cross-Reference Matrix

| Component | Header | Primary Collaborators | Role in Reverse Engineering | Vault Deep-Dive |
| --- | --- | --- | --- | --- |
| `ImageView` & `FunctionIndex` | `Binary/ImageView.hpp` | `Platform::SafeMem`, `Platform::DynLib`, `Sx::Method`, `Watch::WriteHit::faultingPc`, `CrashGuard` | XOM-safe PE/ELF/Mach-O segment & unwind parsing + `O(log N)` VA → `FunctionRange` / `Sx::Method` resolution & thunk/inline heuristics | [Binary ImageView & FunctionIndex](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) |
| `BytePattern` & `Arm64Pattern` | `Binary/Pattern.hpp` | `ImageView`, `Memory::Patch`, `ResolverAndPatterns.md` | SSE2/NEON IDA byte scanning + register-agnostic 32-bit masked ARM64 instruction scanning | [Binary Pattern & Arm64Pattern](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20Pattern%20&%20Arm64Pattern.md) |
| `XRefEngine` | `Binary/XRefEngine.hpp` | `ImageView`, `FunctionIndex`, `GlobalMetadataView`, `ExportRecovery`, `Sx::Method` | Zero-Capstone x86_64/x86/ARM64 caller/callee/data/string XRef index correlating both native strings & decrypted metadata literals | [Binary XRefEngine](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20XRefEngine.md) |
| `GlobalMetadataView` | `Binary/GlobalMetadata.hpp` | `SafeMem`, `XRefEngine`, `Platform::Paths`, `Sx::Dumper` | Locates, inspects, searches, and dumps decrypted in-memory `global-metadata.dat` (`0xFAB11BAF`, v24–v31) | [Binary GlobalMetadata](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20GlobalMetadata.md) |
| `ExportRecovery` & `ExportResolver` | `Binary/ExportRecovery.hpp` | `ImageView`, `FunctionIndex`, `XRefEngine`, `Platform::DynLib`, `Sx::InitOptions::customExportResolver` | 4-stage recovery of stripped/hidden `il2cpp_*` exports producing a pluggable `ExportResolver` for `Sx::Init()` | [Binary ExportRecovery](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) · [Initializer](../obsidian_vault/02%20-%20Platform%20&%20Core/Initializer.md) |
| `Sx::Memory::Patch` *(Always On)* | `Memory/Patch.hpp` | `ImageView`, `Pattern`, `SafeMem` | Atomic cross-architecture byte/instruction patching with exact OS perm restore (see [Hooking.md](Hooking.md)) | [Memory Patch](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Memory%20Patch.md) |

---

## 2. XOM-Safe `ImageView` & `FunctionIndex` (`Binary/ImageView.hpp`)

`ImageView` parses loaded module sections/segments and unwind function tables strictly through `Platform::SafeMem::ReadNoFault` — safely detecting Execute-Only Memory (**XOM**) on modern Android/iOS devices (`IsXomProtected()`) instead of faulting:

- **Windows (`x64`/`x86`):** PE32 / PE32+ `IMAGE_SECTION_HEADER` sections + x64 `.pdata` (`RUNTIME_FUNCTION`) unwind table.
- **Linux & Android (`x64`/`x86`/`arm64`/`arm32`):** ELF `PT_LOAD` segments + `PT_GNU_EH_FRAME` / `PT_ARM_EXIDX` unwind ranges.
- **iOS (`arm64`/`arm64e`):** Mach-O `LC_SEGMENT_64` sections + `LC_FUNCTION_STARTS` (PAC-stripped when matching `MethodInfo` pointers).

### `BinaryArch`, `SegmentView` & `FunctionRange`

| Type | Members & Methods |
| --- | --- |
| `enum class BinaryArch : uint8_t` | `Unknown = 0`, `X86`, `X64`, `Arm32`, `Arm64`. |
| `struct SegmentView` | Fields: `std::string name`, `uintptr_t base`, `size_t size`, `bool readable`, `bool writable`, `bool executable`.<br>Methods: `constexpr uintptr_t End() const noexcept`, `constexpr bool Empty() const noexcept`, `constexpr bool Contains(uintptr_t va) const noexcept`. |
| `struct FunctionRange` | Fields: `uintptr_t start`, `uintptr_t end`.<br>Methods: `constexpr size_t Size() const noexcept`, `constexpr bool Valid() const noexcept`, `constexpr explicit operator bool() const noexcept`, `constexpr bool Contains(uintptr_t va) const noexcept`, `constexpr operator==` (`default`). |

### `class ImageView`

| Method | Signature | Description |
| --- | --- | --- |
| `FromModule` | `[[nodiscard]] static ImageView FromModule(Platform::ModuleHandle mod);` | Parses a live module (e.g., `Sx::Module()` or `DynLib::FindModule(...)`) via `SafeMem::ReadNoFault`. |
| `FromSegments` | `[[nodiscard]] static ImageView FromSegments(uintptr_t base, std::vector<SegmentView> segments, BinaryArch arch = BinaryArch::Unknown, std::vector<FunctionRange> functions = {});` | Builds a synthetic/offline `ImageView` from custom segment descriptors. |
| `FindSegment` / `FindSegmentContaining` | `const SegmentView* FindSegment(std::string_view name) const noexcept;`<br>`const SegmentView* FindSegmentContaining(uintptr_t va) const noexcept;` | Look up segment by exact name or containing VA (`nullptr` if not found). |
| `ExecutableSegments` / `ReadableDataSegments` | `std::vector<SegmentView> ExecutableSegments() const;`<br>`std::vector<SegmentView> ReadableDataSegments() const;` | Filtered segment lists (`ReadableDataSegments` returns readable non-executable data sections). |
| `Contains` / `ReadBytes` | `bool Contains(uintptr_t va) const noexcept;`<br>`bool ReadBytes(uintptr_t va, void* out, size_t size) const noexcept;` | Bounds-checked containment test and `SafeMem::ReadNoFault`-backed read (returns `false` on XOM pages). |
| State Accessors | `Valid()`, `explicit operator bool()`, `Base()`, `ImageSize()`, `Arch()`, `IsXomProtected()`, `Segments()`, `DiscoveredFunctions()` | Image bounds, architecture, XOM flag, segments, and sorted unwind function table. |

### `class FunctionIndex`

Nested struct: `struct MethodEntry { uintptr_t va = 0; const MethodInfo* method = nullptr; };`.

| Method | Signature | Description |
| --- | --- | --- |
| `Build` | `[[nodiscard]] static FunctionIndex Build(const ImageView& view, bool indexIl2CppMethods = true);` | Builds sorted `O(log N)` tables from `view.DiscoveredFunctions()` and (optionally) all loaded IL2CPP `MethodInfo::methodPointer` addresses. |
| `FromRanges` | `[[nodiscard]] static FunctionIndex FromRanges(std::vector<FunctionRange> ranges, BinaryArch arch = BinaryArch::Unknown);` | Builds index directly from custom `FunctionRange` entries. |
| `IndexLoadedMethods` / `AddMethodMapping` | `void IndexLoadedMethods();`<br>`void AddMethodMapping(uintptr_t va, const MethodInfo* method);` | Populates or inserts `VA -> MethodInfo*` mappings (useful if `Build()` ran prior to `Sx::Init()`). |
| `SetXRefEngine` | `void SetXRefEngine(const XRefEngine* xrefs) noexcept;` | Attaches an `XRefEngine` used by `IsLikelyInlined()`. |
| `FindContaining` | `[[nodiscard]] FunctionRange FindContaining(uintptr_t va) const noexcept;` | `O(log N)` native VA → enclosing `FunctionRange`. |
| `FindMethodContaining` | `[[nodiscard]] Sx::Method FindMethodContaining(uintptr_t va) const noexcept;` | `O(log N)` native VA → enclosing live **`Sx::Method`** (ideal for attributing `Watch::WriteHit::faultingPc` or `CrashGuard` RVAs). |
| `IsLikelyThunk` | `[[nodiscard]] bool IsLikelyThunk(uintptr_t va) const noexcept;` | Heuristic detector for small (`<= 16 B`) `jmp`/`b`/IAT/PLT forwarding thunks. |
| `IsLikelyInlined` | `[[nodiscard]] bool IsLikelyInlined(Sx::Method method, const XRefEngine* xrefs = nullptr) const noexcept;` | Heuristic identifying small leaf getters/methods with zero direct call XRefs (likely inlined by the IL2CPP C++ compiler — saves wasting a hook slot). |
| Accessors | `Ranges()`, `Count()`, `MethodMappingCount()`, `Empty()`, `Arch()` | Index inspection. |

---

## 3. SIMD IDA Byte & Masked ARM64 Pattern Scanning (`Binary/Pattern.hpp`)

Constant: `inline constexpr size_t kPatternNotFound = static_cast<size_t>(-1);`.

### Pattern Structs

| Struct | Members & Methods |
| --- | --- |
| `struct BytePattern` | `std::vector<uint8_t> bytes`, `std::vector<uint8_t> mask` (`0xFF` = exact, `0x00` = wildcard), `size_t anchorIndex`, `bool hasAnchor`; methods: `Empty()`, `Valid()`, `Size()`. |
| `struct Arm64InsnRule` | `uint32_t value = 0`, `uint32_t mask = 0` (`0` = wildcard `"*"`). Matches 4-byte aligned instruction iff `(insn & mask) == value`. |
| `struct Arm64Pattern` | `std::vector<Arm64InsnRule> rules`, `size_t anchorIndex`, `bool hasAnchor`; methods: `Empty()`, `Valid()`, `Count()` (instruction count), `ByteSize()` (`rules.size() * 4`). |

### Scanning Functions

| Function | Signature | Acceleration & Behavior |
| --- | --- | --- |
| `ParseIdaPattern` | `[[nodiscard]] BytePattern ParseIdaPattern(std::string_view pat);` | Parses IDA byte patterns with `?` / `??` wildcards (e.g., `"48 89 5C 24 ? 57"`). Selects optimal anchor byte automatically. |
| `Scan` / `ScanFirst` | `std::vector<size_t> Scan(const uint8_t* data, size_t size, const BytePattern& pat);`<br>`size_t ScanFirst(const uint8_t* data, size_t size, const BytePattern& pat) noexcept;` | **SSE2** (`_mm_cmpeq_epi8` + `_mm_movemask_epi8`) on x86/x64, **NEON** on ARM64, portable `memchr` fallback elsewhere. Returns byte offsets (`kPatternNotFound` if absent). |
| `ScanModule` | `std::vector<uintptr_t> ScanModule(const ImageView& view, std::string_view pat, bool execOnly = true);`<br>`std::vector<uintptr_t> ScanModule(const ImageView& view, const BytePattern& pat, bool execOnly = true);` | XOM-safe chunked scan across `view` with pattern-length overlap across chunk boundaries, returning matching virtual addresses. |
| `ParseArm64Pattern` | `[[nodiscard]] Arm64Pattern ParseArm64Pattern(std::string_view pat);` | Parses space-separated `"<hexValue>/<hexMask>"` (optional `0x`) and `"*"` / `"?"` wildcard tokens. |
| `ScanArm64` | `[[nodiscard]] std::vector<size_t> ScanArm64(const uint8_t* data, size_t size, const Arm64Pattern& pat);` | 4-byte aligned masked instruction scan returning byte offsets. |
| `ScanModuleArm64` | `std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, std::string_view pat, bool execOnly = true);`<br>`std::vector<uintptr_t> ScanModuleArm64(const ImageView& view, const Arm64Pattern& pat, bool execOnly = true);` | XOM-safe chunked ARM64 masked instruction scan across `view`, returning matching instruction VAs. |

### Register-Agnostic ARM64 Masked Instruction Reference

Survives Clang register reallocation (`x0` → `x8`) and PC-relative immediate shifts across Unity game updates:

| ARM64 Instruction | `value/mask` Token | Ignored Fields |
| --- | --- | --- |
| `ADRP Xd, #page` | `90000000/9F000000` | `Xd` and 21-bit page immediate |
| `ADD Xd, Xn, #imm12` | `91000000/FF800000` | `Xd`, `Xn`, shift, and 12-bit offset |
| `BL #imm26` | `94000000/FC000000` | 26-bit relative call offset |
| `B #imm26` | `14000000/FC000000` | 26-bit relative branch offset |
| `LDR Xt, [Xn, #uimm]` | `F9400000/FFC00000` | `Xt`, `Xn`, and scaled unsigned offset |
| `RET` | `D65F03C0/FFFFFFFF` | Exact `RET x30` |
| Any instruction | `*` | Wildcard (matches any 32-bit instruction) |

> **Managed vs. Native Pattern Rule:** For C# classes, fields, and methods, always prefer IL2CPP metadata queries ([ResolverAndPatterns.md](ResolverAndPatterns.md)) — they work identically across all 4 platforms and survive XOM. Reserve `Binary/Pattern.hpp` for native engine helpers or stripped runtime internals.

---

## 4. Zero-Capstone `XRefEngine` (`Binary/XRefEngine.hpp`)

Single-pass, zero-Capstone cross-reference decoder and `O(log N)` query engine supporting:
- **x86_64:** `E8 CALL rel32`, `E9 JMP rel32`, and ModR/M RIP-relative `LEA` / `MOV` data references.
- **x86:** `E8`/`E9` relative branches and ModR/M `disp32` absolute data references.
- **ARM64:** `BL imm26`, `B imm26`, `ADR`, `LDR (literal)`, and a **32-register `ADRP + ADD / LDR / STR` state tracker** resolving page-relative data and string addresses accurately.

*(Note: ARM32/Thumb instruction decoding is not currently expanded in `XRefEngine`; on ARM32 modules, rely on metadata queries and `GlobalMetadataView`.)*

### `XRefKind`, `XRef` & `XRefEngine` API

| Symbol | Members / Signature | Description |
| --- | --- | --- |
| `enum class XRefKind : uint8_t` | `Call = 0`, `Jump`, `DataRef` | Classifies each cross-reference. |
| `struct XRef` | `uintptr_t fromVa`, `uintptr_t fromFuncVa`, `uintptr_t targetVa`, `XRefKind kind`; `Valid()`, `operator==` | `fromFuncVa` is populated automatically when a `const FunctionIndex*` is passed to `Build()`. |
| `XRefEngine::Build` | `[[nodiscard]] static XRefEngine Build(const ImageView& view, const FunctionIndex* fnIdx = nullptr);` | Decodes executable segments into sorted `codeByTarget_`, `codeBySource_`, and `dataByTarget_` vectors. Keep `fnIdx` alive for the lifetime of `XRefEngine`. |
| `FindCallersOf` | `[[nodiscard]] std::vector<XRef> FindCallersOf(uintptr_t targetVa) const;` | `O(log N)` lookup of all `Call` / `Jump` XRefs targeting `targetVa`. |
| `FindCalleesOf` | `[[nodiscard]] std::vector<uintptr_t> FindCalleesOf(FunctionRange range) const;` | `O(log N)` range query returning all unique code VAs called/jumped from inside `range`. |
| `FindDataRefsTo` / `FindDataRefsInRange` | `std::vector<XRef> FindDataRefsTo(uintptr_t dataVa) const;`<br>`std::vector<XRef> FindDataRefsInRange(uintptr_t startVa, uintptr_t endVa) const;` | Exact or half-open `[startVa, endVa)` `DataRef` lookups. |
| `FindStringAddresses` | `[[nodiscard]] std::vector<uintptr_t> FindStringAddresses(std::string_view utf8) const;` | Scans readable data segments (`.rdata`/`.rodata`) for exact UTF-8 byte sequences. |
| `FindXRefsToString` | `[[nodiscard]] std::vector<XRef> FindXRefsToString(std::string_view utf8, const GlobalMetadataView* meta = nullptr) const;` | Locates code `DataRef` sites referencing `utf8` in native data segments AND (when `meta != nullptr`) correlates against decrypted `global-metadata.dat` string literals. |
| `FindMethodsReferencingString` | `[[nodiscard]] std::vector<Sx::Method> FindMethodsReferencingString(std::string_view utf8, const GlobalMetadataView* meta = nullptr) const;` | Maps string XRef sites through `fnIdx` directly to unique live **`Sx::Method`** handles (requires `fnIdx` passed to `Build()`). |
| State Accessors | `Valid()`, `explicit operator bool()`, `Arch()`, `CodeXRefCount()`, `DataXRefCount()`, `TotalXRefCount()` | Engine telemetry. |

---

## 5. Live Decrypted `GlobalMetadataView` (`Binary/GlobalMetadata.hpp`)

Locates and reads live decrypted in-memory `global-metadata.dat` (standard sanity magic **`0xFAB11BAF`**, metadata versions **24–31** covering Unity 2018 through Unity 6+) strictly via `SafeMem::ReadNoFault` — even when a game encrypts or compresses `global-metadata.dat` on disk and decrypts it at startup:

- **Windows:** `VirtualQuery` committed readable region walk.
- **Linux / Android (Root & Non-Root):** `/proc/self/maps` readable mapping walk.
- **iOS (JB & Non-JB):** `mach_vm_region` readable region walk.

### `GlobalMetadataHeader` & `GlobalMetadataView`

`struct GlobalMetadataHeader`: `uint32_t sanity`, `int32_t version`, `stringLiteralOffset`, `stringLiteralSize`, `stringLiteralDataOffset`, `stringLiteralDataSize`, `stringOffset`, `stringSize`.

**Constants:** `GlobalMetadataView::kMagic = 0xFAB11BAFu`, `kMinVersion = 24`, `kMaxVersion = 31`.

| Method | Signature | Description |
| --- | --- | --- |
| `FindInMemory` | `[[nodiscard]] static GlobalMetadataView FindInMemory();` | Walks process memory safely via `SafeMem::ReadNoFault`, validating `kMagic`, version `24..31`, 8-byte `Il2CppStringLiteralEntry` alignment, and extended header `(offset, size)` pairs to infer full metadata size. |
| `FromBuffer` | `[[nodiscard]] static GlobalMetadataView FromBuffer(const uint8_t* ptr, size_t size);` | Validates and wraps an existing buffer (use this if a custom protector zeroes/XORs the magic in memory and you locate or decrypt `s_GlobalMetadata` directly). |
| `StringLiteralCount` / `GetStringLiteral` | `size_t StringLiteralCount() const noexcept;`<br>`std::string GetStringLiteral(size_t index) const;` | Enumerates and safely reads UTF-8 string literals (`stringLiteralSize / 8` entries). |
| `FindStringLiteralIndices` | `[[nodiscard]] std::vector<size_t> FindStringLiteralIndices(std::string_view substr) const;` | Returns all string literal indices containing `substr`. |
| `GetMetadataStringAtOffset` | `[[nodiscard]] std::string GetMetadataStringAtOffset(uint32_t offset) const;` | Reads a null-terminated metadata string at `stringOffset + offset`. |
| `DumpToFile` | `[[nodiscard]] bool DumpToFile(std::string_view outputPath) const;` | Writes the live decrypted `[Data(), Data() + Size())` metadata image cleanly to disk via portable `std::FILE*`. |
| Accessors | `Valid()`, `explicit operator bool()`, `Data()`, `BaseAddress()`, `Size()`, `Version()`, `Header()` | Non-owning view accessors (call after `il2cpp_init` completes). |

---

## 6. 4-Stage Stripped `ExportRecovery` (`Binary/ExportRecovery.hpp`)

When a hardened game strips or hides `il2cpp_*` symbols from `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework` so `GetProcAddress` / `dlsym` fails during `Sx::Init()`, `ExportRecovery` executes a **4-stage automated pipeline** and returns a lightweight, copyable, ref-counted `ExportResolver` directly assignable to `Sx::InitOptions::customExportResolver`:

1. **`Stage1_ExportTable`:** Standard `DynLib::EnumerateExports` + obfuscated affix learner (handles renamed exports like `prefix_il2cpp_domain_get_suffix`).
2. **`Stage2_UnityEngineTable`:** Probes `UnityPlayer.dll` / `libunity.so` / `UnityFramework` for direct `{name, fnPtr}` tables, indirect `{name, &g_slot}` tables, and code-level XRef `LEA "il2cpp_*" + MOV [slot]` initializers pointing into the target IL2CPP module.
3. **`Stage3_StringAnchorXRef`:** Recovers remaining exports via built-in or user-supplied `StringAnchorRule` string cross-references (`XRefEngine` + `FunctionIndex`).
4. **`Stage4_VerifyResolved`:** Validates every recovered address lies inside an executable segment of `targetView` (stripping `arm64e` PAC & ARM32 Thumb bits), rejects padding (`0x00`/`0xCC`/`0x90`), and rejects alias collisions before `Sx::Init()` ever calls a pointer.

### Enums & Structs

| Symbol | Values / Fields |
| --- | --- |
| `enum class RecoveryStage : uint8_t` | `None = 0`, `Stage1_ExportEnum`, `Stage2_UnityEngineTable`, `Stage3_StringAnchorXRef`. |
| `struct RecoveredExport` | `std::string name`, `void* address`, `RecoveryStage stage`, `bool verified`. |
| `struct StringAnchorRule` | `std::string exportName`, `std::string anchorString`, `bool resolveCallee = false` (`false` = enclosing function; `true` = first direct callee after string ref). |
| `struct RecoveryOptions` | `Platform::ModuleHandle targetModule`, `unityPlayerModule`; `std::string_view targetModuleName = SX_GAME_ASSEMBLY_NAME`, `unityPlayerName = {}` (empty auto-selects `UnityPlayer.dll` / `libunity.so` / `UnityFramework`); `const ImageView* targetImageView`, `playerImageView`; `std::vector<StringAnchorRule> extraStringAnchors`; toggles `enableStage1ExportEnum = true`, `enableStage2UnityTable = true`, `enableStage3StringXRef = true`, `enableStage4Verify = true`, `allowObfuscatedAffixes = true`. |
| `struct RecoveryReport` | `size_t stage1Count`, `stage2Count`, `stage3Count`, `verifiedCount`, `rejectedCount`, `totalResolved`, `bool verified`, `std::vector<RecoveredExport> exports`. |

### `class ExportResolver` & `class ExportRecovery`

| Class | Method | Description |
| --- | --- | --- |
| `ExportResolver` | Copyable & movable ref-counted functor (zero `<functional>` in header); `void* operator()(std::string_view) const noexcept`, `void* Resolve(std::string_view) const noexcept`, `bool Valid() const noexcept`, `explicit operator bool() const noexcept`, `size_t ResolvedCount() const noexcept`, `const RecoveryReport* Report() const noexcept` | O(1) transparent hash lookup of recovered exports; directly assignable to `Sx::InitOptions::customExportResolver`. |
| `ExportRecovery` | `static size_t Stage1_ExportTable(const ModuleHandle& mod, bool allowObfuscatedAffixes, std::vector<RecoveredExport>& outExports);` | Runs Stage 1 directly. |
| `ExportRecovery` | `static size_t Stage2_UnityEngineTable(const ImageView& targetView, const ImageView& playerView, std::vector<RecoveredExport>& outExports);` | Runs Stage 2 directly. |
| `ExportRecovery` | `static size_t Stage3_StringAnchorXRef(const ImageView& targetView, const FunctionIndex* fnIdx, const XRefEngine* xrefs, const std::vector<StringAnchorRule>& extraRules, std::vector<RecoveredExport>& outExports);` | Runs Stage 3 directly. |
| `ExportRecovery` | `static bool Stage4_VerifyResolved(const ImageView& targetView, std::vector<RecoveredExport>& inOutExports, size_t* outRejected = nullptr);` | Runs Stage 4 verification directly. |
| `ExportRecovery` | `[[nodiscard]] static RecoveryReport Recover(const RecoveryOptions& opts = {});` | Runs all enabled stages end-to-end and returns `RecoveryReport`. |
| `ExportRecovery` | `[[nodiscard]] static ExportResolver BuildResolver(const RecoveryOptions& opts = {});` | Runs `Recover(opts)` and returns a ready-to-plug `ExportResolver`. |

---

## 7. Real-World Stripped & Encrypted Binary Recovery Recipes

### Recipe 1: Bootstrapping `Sx::Init()` on a Stripped Binary + Dumping Decrypted `global-metadata.dat`

```cpp
#include "./SxIL2CPP_v2/include.h"

bool BootstrapHardenedGameAndDumpMetadata() {
    Sx::InitOptions initOpts{};

    // 1. Try fast standard init first
    if (Sx::Init(initOpts) != Sx::InitResult::Ok) {
#if SX_ENABLE_BINARY_ANALYSIS
        SX_LOG_WARN("Boot", "Standard exports stripped/hidden; launching 4-stage ExportRecovery...");
        Sx::Binary::RecoveryOptions ropts{};
        ropts.targetModuleName = SX_GAME_ASSEMBLY_NAME;
        // Leaving unityPlayerName empty auto-selects UnityPlayer.dll / libunity.so / UnityFramework
        ropts.extraStringAnchors.push_back({
            .exportName    = "il2cpp_domain_get",
            .anchorString  = "il2cpp_domain_get",
            .resolveCallee = false,
        });

        Sx::Binary::ExportResolver resolver = Sx::Binary::ExportRecovery::BuildResolver(ropts);
        if (!resolver || !resolver.Report() || !resolver.Report()->verified) {
            SX_LOG_ERROR("Boot", "ExportRecovery failed to verify core il2cpp_* exports.");
            return false;
        }

        const auto& rep = *resolver.Report();
        SX_LOG_INFO("Boot", "Recovered %zu exports (S1=%zu S2=%zu S3=%zu verified=%zu rejected=%zu)",
                    rep.totalResolved, rep.stage1Count, rep.stage2Count, rep.stage3Count,
                    rep.verifiedCount, rep.rejectedCount);

        initOpts.customExportResolver = resolver; // Directly assignable!
        if (Sx::Init(initOpts) != Sx::InitResult::Ok) {
            return false;
        }
#else
        return false;
#endif
    }

#if SX_ENABLE_BINARY_ANALYSIS
    // 2. Locate and dump decrypted global-metadata.dat from live memory (post-il2cpp_init)
    if (auto meta = Sx::Binary::GlobalMetadataView::FindInMemory()) {
        const std::string outFile = Sx::Platform::Paths::Join(
            Sx::Platform::Paths::WritableDir(), "global-metadata-decrypted.dat");
        if (meta.DumpToFile(outFile)) {
            SX_LOG_INFO("Meta", "Dumped decrypted global-metadata v%d (%zu bytes, %zu literals) -> %s",
                        meta.Version(), meta.Size(), meta.StringLiteralCount(), outFile.c_str());
        }
    }
#endif
    return true;
}
```

### Recipe 2: Locating an Obfuscated Method via String XRefs & Guarding Against Inlining Before Hooking

```cpp
#include "./SxIL2CPP_v2/include.h"

void LocateAndInspectObfuscatedShopHandler() {
#if SX_ENABLE_BINARY_ANALYSIS
    using namespace Sx::Binary;

    ImageView view = ImageView::FromModule(Sx::Module());
    if (!view || view.IsXomProtected()) {
        SX_LOG_WARN("Binary", "ImageView unavailable or XOM-protected (XOM=%d)", view.IsXomProtected() ? 1 : 0);
        return;
    }

    FunctionIndex      fnIdx = FunctionIndex::Build(view, /*indexIl2CppMethods=*/true);
    XRefEngine         xrefs = XRefEngine::Build(view, &fnIdx);
    GlobalMetadataView meta  = GlobalMetadataView::FindInMemory();

    // Find every obfuscated C# method referencing an error string (checks native .rdata AND metadata literals)
    for (Sx::Method m : xrefs.FindMethodsReferencingString("Not enough gold", meta ? &meta : nullptr)) {
        const bool inlined = fnIdx.IsLikelyInlined(m, &xrefs);
        const bool thunk   = fnIdx.IsLikelyThunk(m.VA());
        SX_LOG_INFO("XRef", "Candidate %s::%s (RVA=0x%llx, thunk=%d, inlined=%d)",
                    m.DeclaringClass().FullName().c_str(),
                    std::string(m.Name()).c_str(),
                    static_cast<unsigned long long>(m.RVA()),
                    thunk ? 1 : 0,
                    inlined ? 1 : 0);

        // Inspect all direct callers of this method
        for (const XRef& caller : xrefs.FindCallersOf(m.VA())) {
            Sx::Method callerMethod = fnIdx.FindMethodContaining(caller.fromVa);
            SX_LOG_INFO("XRef", "  <- caller 0x%llx (%s)",
                        static_cast<unsigned long long>(caller.fromVa),
                        callerMethod.Valid() ? std::string(callerMethod.Name()).c_str() : "native");
        }
    }
#endif
}
```
