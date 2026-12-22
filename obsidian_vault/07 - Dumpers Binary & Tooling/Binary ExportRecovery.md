---
title: Binary ExportRecovery (Sx::Binary::ExportRecovery)
tags:
  - binary-analysis
  - export-recovery
  - stripped-exports
  - obfuscation
  - init
  - opt-in
aliases:
  - Sx::Binary::ExportRecovery
  - Sx::Binary::ExportResolver
  - RecoveryOptions
  - RecoveryReport
  - RecoveryStage
  - RecoveredExport
  - StringAnchorRule
layer: tooling
header: include/SxIL2CPP/Binary/ExportRecovery.hpp
namespace: Sx::Binary
toggle: SX_ENABLE_BINARY_ANALYSIS (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Binary `ExportRecovery` (`Sx::Binary::ExportRecovery`)

## Plain-English Overview

Hardened Unity games sometimes strip `il2cpp_*` symbols from `GameAssembly.dll`, `libil2cpp.so`, or `UnityFramework`, or rename them with obfuscated prefixes/suffixes so `GetProcAddress` / `dlsym` fails during `Sx::Init()`.

`Sx::Binary::ExportRecovery` runs a **4-stage automated recovery pipeline** and returns a lightweight, copyable `ExportResolver` functor that plugs **directly into [Sx::InitOptions::customExportResolver](../02%20-%20Platform%20&%20Core/Initializer.md)** (without even pulling `<functional>` into `ExportRecovery.hpp`!).

```mermaid
flowchart LR
    S1["Stage 1: Export Table<br/>DynLib::EnumerateExports<br/>+ Obfuscated Affix Learner"] --> S2["Stage 2: UnityEngine Table<br/>Probe UnityPlayer.dll / libunity.so /<br/>UnityFramework API tables &amp; XRefs"]
    S2 --> S3["Stage 3: String Anchor XRefs<br/>Built-in + custom StringAnchorRule<br/>via XRefEngine &amp; FunctionIndex"]
    S3 --> S4["Stage 4: Self-Verification<br/>Executable bounds, non-padding,<br/>&amp; collision rejection"]
    S4 --> R["ExportResolver<br/>-> Sx::InitOptions::customExportResolver"]
```

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Binary/ExportRecovery.hpp` (included by `include.h`)
> - **CMake Target:** `SxIL2CPP_Binary` (`-DSX_ENABLE_BINARY_ANALYSIS=ON`)
> - **Toggle:** `SX_ENABLE_BINARY_ANALYSIS` — defaults to **`0`** (`OFF`). When disabled, every method compiles to zero-overhead inline stubs returning empty reports / `nullptr`.
> - **Windows (`x64`/`x86`):** Target default `GameAssembly.dll`, Stage 2 player default `UnityPlayer.dll`.
> - **Linux & Android (`x64`/`x86`/`arm64`/`arm32`):** Target default `libil2cpp.so`, Stage 2 player default `libunity.so` (handles split-APK mappings cleanly).
> - **iOS (`arm64`/`arm64e`):** Target & Stage 2 default `UnityFramework` (strips PAC & Thumb bits via `SX_STRIP_PAC` / `Platform::StripThumbBit` during Stage 4 executable-bounds validation).

---

## Complete Enum, Struct & Class Reference

### `enum class RecoveryStage : uint8_t`

```cpp
enum class RecoveryStage : uint8_t {
    None = 0,
    Stage1_ExportEnum,
    Stage2_UnityEngineTable,
    Stage3_StringAnchorXRef,
};
```

### `struct RecoveredExport`

| Field | Type | Default | Description |
|---|---|---|---|
| `name` | `std::string` | `{}` | Canonical `il2cpp_*` export name (e.g., `"il2cpp_domain_get"`). |
| `address` | `void*` | `nullptr` | Recovered runtime function pointer. |
| `stage` | `RecoveryStage` | `RecoveryStage::None` | Which pipeline stage recovered this symbol (priority order: Stage 1 > Stage 2 > Stage 3). |
| `verified` | `bool` | `false` | `true` after passing Stage 4 executable-bounds, code-sanity, and collision checks. |

### `struct StringAnchorRule`

Custom rule for Stage 3 string-anchor XRef recovery.

| Field | Type | Default | Description |
|---|---|---|---|
| `exportName` | `std::string` | `{}` | Target canonical `il2cpp_*` export name to associate with the recovered address. |
| `anchorString` | `std::string` | `{}` | Unique string literal referenced inside or immediately before the target export. |
| `resolveCallee` | `bool` | `false` | `false` = resolve the enclosing function referencing `anchorString`; `true` = resolve the first direct callee immediately after the string reference. |

### `struct RecoveryOptions`

| Field | Type | Default | Description |
|---|---|---|---|
| `targetModule` | `Platform::ModuleHandle` | `{}` | Optional pre-opened IL2CPP module handle (auto-resolved from `targetModuleName` if invalid). |
| `unityPlayerModule` | `Platform::ModuleHandle` | `{}` | Optional pre-opened Unity engine module handle (auto-resolved from `unityPlayerName` if invalid). |
| `targetModuleName` | `std::string_view` | `SX_GAME_ASSEMBLY_NAME` | IL2CPP module name (`GameAssembly.dll` / `libil2cpp.so` / `UnityFramework`). |
| `unityPlayerName` | `std::string_view` | `{}` | Unity player module name; empty auto-selects `UnityPlayer.dll` (Windows), `libunity.so` (Linux/Android), or `UnityFramework` (iOS). |
| `targetImageView` | `const ImageView*` | `nullptr` | Optional pre-built `ImageView` for `targetModule` (avoids re-parsing). |
| `playerImageView` | `const ImageView*` | `nullptr` | Optional pre-built `ImageView` for `unityPlayerModule`. |
| `extraStringAnchors` | `std::vector<StringAnchorRule>` | `{}` | Additional game-specific Stage 3 string anchor rules. |
| `enableStage1ExportEnum` | `bool` | `true` | Enable Stage 1 (`DynLib::EnumerateExports` + affix learner). |
| `enableStage2UnityTable` | `bool` | `true` | Enable Stage 2 (`UnityPlayer` / `libunity` API table & code-XRef probing). |
| `enableStage3StringXRef` | `bool` | `true` | Enable Stage 3 (`XRefEngine` string-anchor recovery). |
| `enableStage4Verify` | `bool` | `true` | Enable Stage 4 executable-bounds, non-padding, and alias verification. |
| `allowObfuscatedAffixes` | `bool` | `true` | Allow Stage 1 to learn obfuscated prefixes/suffixes (e.g., `game_il2cpp_*_obf`). |

### `struct RecoveryReport`

| Field | Type | Description |
|---|---|---|
| `stage1Count` | `size_t` | Exports recovered by Stage 1. |
| `stage2Count` | `size_t` | Additional exports recovered by Stage 2. |
| `stage3Count` | `size_t` | Additional exports recovered by Stage 3. |
| `verifiedCount` | `size_t` | Exports verified cleanly by Stage 4. |
| `rejectedCount` | `size_t` | Suspicious/invalid candidate addresses rejected by Stage 4. |
| `totalResolved` | `size_t` | Total resolved exports in `exports`. |
| `verified` | `bool` | `true` when Stage 4 succeeded and required core exports passed verification. |
| `exports` | `std::vector<RecoveredExport>` | Full list of recovered export records. |

### `class ExportResolver`

Lightweight, copyable, move-enabled, ref-counted callable functor directly assignable to `Sx::CustomExportResolver` (`std::function<void*(std::string_view)>`).

| Method | Signature | Description |
|---|---|---|
| `operator()` | `[[nodiscard]] void* operator()(std::string_view symbolName) const noexcept;` | O(1) transparent hash lookup of a recovered `il2cpp_*` export address (or `nullptr`). |
| `Resolve` | `[[nodiscard]] void* Resolve(std::string_view symbolName) const noexcept;` | Named equivalent of `operator()`. |
| `Valid` / `operator bool` | `[[nodiscard]] bool Valid() const noexcept;` | `true` when the resolver holds a non-empty recovered export table. |
| `ResolvedCount` | `[[nodiscard]] size_t ResolvedCount() const noexcept;` | Number of symbols in the lookup table. |
| `Report` | `[[nodiscard]] const RecoveryReport* Report() const noexcept;` | Pointer to the full `RecoveryReport` (valid for the lifetime of the `ExportResolver`), or `nullptr`. |

### `class ExportRecovery`

| Method | Signature | Description |
|---|---|---|
| `Stage1_ExportTable` | `static size_t Stage1_ExportTable(const Platform::ModuleHandle& mod, bool allowObfuscatedAffixes, std::vector<RecoveredExport>& outExports);` | Runs Stage 1 export enumeration & affix learning directly against `mod`. |
| `Stage2_UnityEngineTable` | `static size_t Stage2_UnityEngineTable(const ImageView& targetView, const ImageView& playerView, std::vector<RecoveredExport>& outExports);` | Probes Unity engine module for direct `{name, fnPtr}`, indirect `{name, &g_slot}`, and code-level `LEA "il2cpp_*" + MOV [slot]` tables pointing into `targetView`. |
| `Stage3_StringAnchorXRef` | `static size_t Stage3_StringAnchorXRef(const ImageView& targetView, const FunctionIndex* fnIdx, const XRefEngine* xrefs, const std::vector<StringAnchorRule>& extraRules, std::vector<RecoveredExport>& outExports);` | Runs Stage 3 string-anchor recovery over built-in and `extraRules`. |
| `Stage4_VerifyResolved` | `static bool Stage4_VerifyResolved(const ImageView& targetView, std::vector<RecoveredExport>& inOutExports, size_t* outRejected = nullptr);` | Verifies every recovered pointer lies inside an executable segment of `targetView`, is not padding (`0x00`/`0xCC`/`0x90`), and resolves aliases safely. |
| `Recover` | `[[nodiscard]] static RecoveryReport Recover(const RecoveryOptions& opts = {});` | Runs all enabled stages end-to-end and returns the complete `RecoveryReport`. |
| `BuildResolver` | `[[nodiscard]] static ExportResolver BuildResolver(const RecoveryOptions& opts = {});` | Runs `Recover(opts)` and packages the recovered symbols into an O(1) `ExportResolver` ready for `Sx::InitOptions::customExportResolver`. |

---

## Real-World C++20 Example

### Bootstrapping `Sx::Init()` on a Stripped / Hardened Unity Binary

```cpp
#include "./SxIL2CPP_v2/include.h"

bool InitWithStrippedExportFallback() {
    // Fast path: try standard Sx::Init() first (handles normal + obfuscated export affixes)
    Sx::InitOptions initOpts{};
    if (Sx::Init(initOpts) == Sx::InitResult::Ok) {
        return true;
    }

#if SX_ENABLE_BINARY_ANALYSIS
    SX_LOG_WARN("Boot", "Standard export lookup failed; running 4-stage ExportRecovery...");

    Sx::Binary::RecoveryOptions ropts{};
    ropts.targetModuleName = SX_GAME_ASSEMBLY_NAME;
    // Empty unityPlayerName auto-selects UnityPlayer.dll / libunity.so / UnityFramework
    ropts.extraStringAnchors.push_back({
        "il2cpp_domain_get",
        "il2cpp_domain_get", // optional game-specific anchor
        false
    });

    Sx::Binary::ExportResolver resolver = Sx::Binary::ExportRecovery::BuildResolver(ropts);
    if (!resolver || !resolver.Report()) {
        SX_LOG_ERROR("Boot", "ExportRecovery failed to recover required il2cpp_* symbols.");
        return false;
    }

    const auto& rep = *resolver.Report();
    SX_LOG_INFO("Boot", "Recovered %zu exports (S1=%zu S2=%zu S3=%zu verified=%zu rejected=%zu)",
                rep.totalResolved, rep.stage1Count, rep.stage2Count, rep.stage3Count,
                rep.verifiedCount, rep.rejectedCount);

    initOpts.customExportResolver = resolver; // Directly assignable!
    return Sx::Init(initOpts) == Sx::InitResult::Ok;
#else
    return false;
#endif
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Keep `enableStage4Verify = true`**
> Stage 4 automatically rejects false positives pointing into non-executable data segments or `INT3`/`NOP` padding before `Sx::Init()` ever calls a recovered function pointer. Never disable Stage 4 unless debugging Stage 2/3 candidate heuristics.

> [!WARNING]
> **Run `ExportRecovery` Only After Both Modules Are Loaded**
> Stage 2 inspects `UnityPlayer.dll` / `libunity.so` / `UnityFramework` **after** Unity has resolved and populated its internal `il2cpp_*` function pointer table. Use [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md) or [Sx::InitAsync](../02%20-%20Platform%20&%20Core/Initializer.md) so you don't probe before `GameAssembly.dll` / `libil2cpp.so` is mapped and initialized.

---

## Cross-References (XRefs)

- **Bootstrap Integration:** [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) (`Sx::InitOptions::customExportResolver`) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) · [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md)
- **Internal Binary Pipeline:** [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) · [Binary XRefEngine](Binary%20XRefEngine.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
