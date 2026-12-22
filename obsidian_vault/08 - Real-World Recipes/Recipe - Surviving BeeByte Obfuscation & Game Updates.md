---
title: Recipe — Surviving BeeByte Obfuscation & Game Updates
tags:
  - recipe
  - obfuscation
  - beebyte
  - query-v2
  - bindings
  - profile
  - sx-cli
  - export-recovery
aliases:
  - Surviving BeeByte Obfuscation & Game Updates
  - Recipe Obfuscation
layer: recipes
header: include.h
namespace: Sx, Sx::Profile, Sx::Binary
toggle: SX_ENABLE_PROFILES=1 (optional cache/hotfix), SX_ENABLE_BINARY_ANALYSIS=1 (optional stripped exports)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Recipe — Surviving BeeByte Obfuscation & Game Updates

## Goal

BeeByte, Obfuz, and Unity build updates regularly scramble every C# class, field, and method name (`AABCDFEGHJK` / non-ASCII glyphs), shift field offsets, strip `il2cpp_*` exports, and shuffle members across Windows, Android, and iOS.

This recipe combines **five layers of SxIL2CPP_v2 resilience** so your mod survives game patches with **zero hardcoded offsets** and **zero rebuild hotfixes**:

1. **Bootstrap:** Handle obfuscated/stripped `il2cpp_*` exports (`allowObfuscatedExports = true` + [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) fallback).
2. **Structural Resolution:** Resolve obfuscated classes/fields/methods with [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md), [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md), and [ResolveChain](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) + `BindingSet`.
3. **Cold-Start Caching & Hotfix Overrides:** Speed up repeat launches and patch sudden breakages via [Sx::Profile](../02%20-%20Platform%20&%20Core/Profile.md) (`LoadCache`/`SaveCache` + metadata-validated `LoadOverrides`).
4. **Offline Patch-Day Diff:** Run [tools/sx_cli.py diff](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) to get confidence-scored rename maps & Broken Binding Reports.
5. **Cross-Platform `--matrix` Codegen:** Regenerate headers proven unique across Win64 + Android + iOS via `tools/sx_cli.py sdkgen --matrix`.

```mermaid
flowchart TD
    Boot["1. Sx::Init() (+ ExportRecovery if stripped)"] --> Cache["2. Profile::LoadCache(bindings, buildId)"]
    Cache -->|"Cache Hit (same buildId)"| Hotfix["4. Optional Profile::LoadOverrides(hotfix.json)"]
    Cache -->|"Miss / Stale (game updated!)"| Resolve["3. BindingSet::ResolveAll()<br/>(ClassQuery / FieldQuery / ResolveChain)"]
    Resolve -->|"AllOk()"| Save["Profile::SaveCache(bindings, buildId)"]
    Resolve -->|"Failures"| Diag["Log BindingHealthReport::Format()<br/>(Top-3 Candidate Suggestions!)"]
    Save --> Hotfix
    Diag --> Offline["5. Host: sx_cli.py diff old.json new.json<br/>+ sdkgen --matrix / hotfix.json"]
```

---

## Step 1 — Survive Obfuscated or Stripped `il2cpp_*` Exports

`Sx::Init()` automatically detects obfuscated export affixes (e.g., `game_il2cpp_domain_get_xyz`) when `InitOptions::allowObfuscatedExports == true` (the default). If the binary strips exports completely, fall back to [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md):

```cpp
#include "./SxIL2CPP_v2/include.h"

bool BootRuntimeResilient() {
    Sx::InitOptions opts{};
    opts.allowObfuscatedExports = true;
    if (Sx::Init(opts) == Sx::InitResult::Ok) {
        return true;
    }

#if SX_ENABLE_BINARY_ANALYSIS
    Sx::Binary::RecoveryOptions ropts{};
    ropts.targetModuleName = SX_GAME_ASSEMBLY_NAME;
    auto resolver = Sx::Binary::ExportRecovery::BuildResolver(ropts);
    if (resolver) {
        opts.customExportResolver = resolver;
        return Sx::Init(opts) == Sx::InitResult::Ok;
    }
#endif
    return false;
}
```

---

## Step 2 — Write Obfuscation-Proof `Query v2`, `Mirror` & `BindingSet` Declarations

Never bind a BeeByte-obfuscated class by its randomized name. Instead, fingerprint its **invariant structural shape**: base class (`Inherits`), interfaces (`Implements`), field type multiset (`HasFieldMultiset`), ordered field sequence (`HasFieldSubsequence`), method signature (`HasMethod`), and relational edges (`ReferencedByFieldOf`).

### Option A — Declarative `Sx::Mirror` with Structural Queries

```cpp
struct WeaponMirror : Sx::Mirror<WeaponMirror, Sx::Unity::Behaviour> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", (
        Sx::ClassQuery{}
            .Inherits("MonoBehaviour")
            .HasFieldMultiset({{"Single", 4u}, {"Int32", 2u}})
            .HasMethod(Sx::MethodQuery{}.Returns("Void").Params({"Single", "Vector3"}).IsStatic(false))
            .Unique()
    ))

    // Disambiguate colliding float fields by anchoring between neighboring fields!
    SX_MIRROR_FIELD(float, Damage, (
        Sx::FieldQuery{}
            .Type("Single")
            .Between(Sx::FieldQuery{}.Type("String"), Sx::FieldQuery{}.Type("Int32"))
            .Unique()
    ))

    // Or match canonical unquoted pattern directly from dump-advanced.cs:
    SX_MIRROR_FIELD(int32_t, MagazineAmmo, (
        Sx::FieldQuery{}.Pattern("{private, Int32, nullptr}").Nth(0u)
    ))

    SX_MIRROR_METHOD(void, FireProjectile, (float spread, Sx::System::Vector3 dir), (
        Sx::MethodQuery{}.Returns("Void").Params({"Single", "Vector3"}).IsStatic(false).Unique()
    ))
};
```

### Option B — `BindingSet` + `ResolveChain` + `Profile` Cache & Hotfix Overrides

When you want startup health diagnostics (`BindingHealthReport` with top-3 closest candidates for every broken binding!), fast repeat launches, and JSON hotfix support:

```cpp
struct GameBindings {
    Sx::BoundClass clsCombat{
        Sx::ResolveChain<Il2CppClass*>{}
            .ThenName("Assembly-CSharp.dll", "Game.CombatSystem") // clean build fast path
            .Then([]() {
                const Sx::Image img = Sx::Image::Find("Assembly-CSharp.dll");
                // Structural fallback for BeeByte builds
                Sx::Class c = Sx::ClassQuery{}
                    .Inherits("MonoBehaviour")
                    .HasFieldSubsequence({"Single", "Single", "Int32"}, /*maxGap=*/2)
                    .HasMethod(Sx::MethodQuery{}.Returns("Void").Params({"Single"}).IsStatic(false))
                    .Find(img);
                if (c.Valid()) return c;
                // Weighted fuzzy fallback if a field was inserted in a patch
                auto best = Sx::ClassQuery{}
                    .PreferInherits("MonoBehaviour", 2.0f)
                    .PreferFieldType("Single", 1.0f)
                    .PreferFieldCountNear(12u, 1.0f)
                    .FindBest(img, /*minScore=*/0.55f, /*minMargin=*/0.10f);
                return best ? best.klass : Sx::Class{};
            })
    };

    Sx::BoundField<float> fldArmor{
        clsCombat,
        [](Il2CppClass* k) {
            return Sx::FieldQuery{}.Type("Single").IsStatic(false).Nth(1u).Find(Sx::Class(k));
        }
    };

    Sx::BoundMethod<void(float)> fnApplyDamage{
        clsCombat,
        [](Il2CppClass* k) {
            return Sx::MethodQuery{}.Returns("Void").Params({"Single"}).IsStatic(false).Find(Sx::Class(k));
        }
    };

    Sx::BindingSet set;

    void Register() {
        set.Clear();
        set.Add(clsCombat,     "CombatSystem")
           .Add(fldArmor,      "CombatSystem.armor",       Sx::ExpectedStatic::Instance)
           .Add(fnApplyDamage, "CombatSystem.ApplyDamage", Sx::ExpectedStatic::Instance);
    }
};

bool ResolveBindingsWithProfile(GameBindings& b, std::string_view hotfixJsonPath = {}) {
    b.Register();

#if SX_ENABLE_PROFILES
    const std::string buildId   = Sx::Platform::Env::ModuleBuildId(Sx::Module());
    const std::string appVer    = Sx::Unity::Application::Version();
    const auto        key       = Sx::Profile::MakeKey(buildId, appVer);
    const std::string cacheFile = Sx::Platform::Paths::Join(
        Sx::Platform::Paths::CacheDir(), "sx_bindings_cache.json");

    // 1. Try instant buildId-keyed cache (automatically rejects stale builds!)
    auto cached = Sx::Profile::LoadCache(b.set, cacheFile, key);
    if (!cached) {
        SX_LOG_INFO("Profile", "Cache miss/stale (%s); running structural resolvers...",
                    cached.error.c_str());
        auto health = b.set.ResolveAll();
        if (!health.AllOk()) {
            // Prints every failure + top-3 closest candidates for instant patch triage!
            SX_LOG_ERROR("Bindings", "\n%s", health.Format().c_str());
            return false;
        }
        (void)Sx::Profile::SaveCache(b.set, cacheFile, key);
    }

    // 2. Apply optional hotfix override JSON (every entry ABI-validated against IL2CPP metadata!)
    if (!hotfixJsonPath.empty()) {
        auto hf = Sx::Profile::LoadOverrides(b.set, hotfixJsonPath);
        if (hf.rejected > 0) {
            SX_LOG_WARN("Profile", "Hotfix rejected %zu unsafe entries:\n%s",
                        hf.rejected, hf.Format().c_str());
        }
    }
    return true;
#else
    auto health = b.set.ResolveAll();
    if (!health.AllOk()) {
        SX_LOG_ERROR("Bindings", "\n%s", health.Format().c_str());
        return false;
    }
    return true;
#endif
}
```

---

## Step 3 — Patch-Day Offline Workflow (`sx_cli.py diff` & `sdkgen --matrix`)

When a new game update drops, dump the new build (`Sx::Dumper::Json()` or `sx_cli.py connect --dump-out new.json`) and run:

```bash
# 1. Semantic obfuscated rename diff + Broken Binding Report
python tools/sx_cli.py diff dumps/game_v2.0.json dumps/game_v2.1.json \
    --bindings config/bindings_manifest.json \
    --out reports/v2.1_diff.json \
    --min-confidence 0.55

# 2. Cross-platform intersection SDK (proves every ClassQuery unique on ALL 3 OSes!)
python tools/sx_cli.py sdkgen dumps/win64_v2.1.json \
    --matrix dumps/android_arm64_v2.1.json dumps/ios_arm64_v2.1.json \
    --out include/GeneratedSDK/ \
    --filter "Assembly-CSharp" \
    --mode mirror \
    --include-header "./SxIL2CPP_v2/include.h" \
    --namespace GameSDK
```

If an obfuscated class couldn't be resolved via reflection metadata alone, fall back to [XRefEngine::FindMethodsReferencingString](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20XRefEngine.md) with a unique UI/log string literal (plus [Binary GlobalMetadata](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20GlobalMetadata.md) if literals are decrypted in RAM).

---

## Pitfalls & Best Practices

> [!WARNING]
> **Check Pattern Collisions Before Trusting `.Pattern(...)`**
> Always run `Sx::Dumper::Advanced` or `Json` with `LintPatterns = true`. Any line tagged `// [COLLISION xN]` (or `"unique": false` in JSON) shares its canonical pattern with sibling fields/methods in the same class — disambiguate it with `FieldQuery::Between()`, `FieldQuery::Nth()`, or `MethodQuery::Params()`.

> [!TIP]
> **Never Hardcode `Sx::Profile` Hotfix Offsets Without Validation**
> `Profile::LoadOverrides` / `ApplyOverridesJson` strictly validates `TypeEnum`, `sizeof`, static flags, and method parameter counts against live IL2CPP metadata before mutating any binding — so a typo in a remote hotfix JSON can never cause type-confusion crashes.

---

## Cross-References (XRefs)

- **Structural Querying:** [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [MetadataIndex](../03%20-%20API%20&%20Reflection/MetadataIndex.md) · [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)
- **Caching & Tooling:** [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) · [Env](../02%20-%20Platform%20&%20Core/Env.md)
- **Stripped Binary Fallbacks:** [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) · [Binary XRefEngine](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20XRefEngine.md) · [Binary GlobalMetadata](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20GlobalMetadata.md)
- **Concepts:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Layer MOC:** [_Recipes MOC](_Recipes%20MOC.md)
