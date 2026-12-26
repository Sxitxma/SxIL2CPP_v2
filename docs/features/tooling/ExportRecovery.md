# Stripped Export Recovery (`Sx::Binary`)

`ExportRecovery` recovers stripped, hidden, or renamed `il2cpp_*` C-API functions through a 4-stage pipeline and returns a pluggable `ExportResolver` compatible with `Sx::InitOptions::customExportResolver`. Use it to boot `SxIL2CPP_v2` on hardened Unity games where normal export lookup fails.

- **Include:** `#include "./SxIL2CPP_v2/binary.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_BINARY_ANALYSIS 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Binary/ExportRecovery.hpp`

## Quick Examples

### 1. Fall back to `ExportRecovery` when normal `Sx::Init()` fails

```cpp
#include "./SxIL2CPP_v2/include.h"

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

### 2. Run recovery and inspect per-stage results

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_BINARY_ANALYSIS
void LogRecoveryStats() {
    Sx::Binary::RecoveryOptions ropts{};
    ropts.enableStage3StringXRef = true;
    ropts.allowObfuscatedAffixes = true;

    Sx::Binary::RecoveryReport rep = Sx::Binary::ExportRecovery::Recover(ropts);
    SX_LOG_INFO("Recovery", "total=%zu (s1=%zu s2=%zu s3=%zu) verified=%zu rejected=%zu ok=%d",
                rep.totalResolved, rep.stage1Count, rep.stage2Count, rep.stage3Count,
                rep.verifiedCount, rep.rejectedCount, rep.verified ? 1 : 0);
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `ExportRecovery::BuildResolver(opts)` | Runs enabled stages and returns a copyable `ExportResolver` ready for `Sx::InitOptions::customExportResolver` |
| `ExportRecovery::Recover(opts)` | Runs recovery and returns a `RecoveryReport` (`stage1..3Count`, `verifiedCount`, `rejectedCount`, `totalResolved`, `verified`, `exports`) |
| `Stage1_ExportTable(mod, allowAffixes, out)` | Enumerates module exports and learns obfuscated prefixes/suffixes (e.g. `pfx_il2cpp_domain_get_sfx`) |
| `Stage2_UnityEngineTable(targetView, playerView, out)` | Probes `UnityPlayer.dll` / `libunity.so` / `UnityFramework` for IL2CPP function pointer tables |
| `Stage3_StringAnchorXRef(targetView, fnIdx, xrefs, extraRules, out)` | Recovers missing exports by tracing string-anchor cross-references |
| `Stage4_VerifyResolved(targetView, inOutExports, outRejected)` | Verifies addresses lie inside executable segments, checks code sanity, and rejects bad aliases |
| `ExportResolver` | Ref-counted functor (`operator()`, `Resolve`, `Valid`, `ResolvedCount`, `Report`) convertible to `Sx::CustomExportResolver` |
| `RecoveryOptions` / `StringAnchorRule` | Sets target/player modules, optional `ImageView`s, custom `extraStringAnchors`, and per-stage toggles |

## Good to Know

- Always check `resolver && resolver.Report() && resolver.Report()->verified` before passing `resolver` into `Sx::Init()`.
- `ExportResolver` is lightweight and copyable (internally reference-counted) and converts directly to `Sx::CustomExportResolver`.
- You can supply custom `StringAnchorRule` entries (`resolveCallee = false` for the enclosing function, or `true` for the first direct callee after the string reference) when a game renames or strips standard strings.

## See Also

- [Initializer](../core/Initializer.md) — `Sx::Init` and `InitOptions::customExportResolver`
- [Exports](../core/Exports.md) — how `SxIL2CPP_v2` resolves and stores `il2cpp_*` function pointers
- [ImageView](ImageView.md) — module segment and unwind parsing used by Stages 2–4
- [XRefEngine](XRefEngine.md) — string-anchor cross-reference engine used in Stage 3
- [DynLib](../platform/DynLib.md) · [Back to All Features](../../APIReference.md)
