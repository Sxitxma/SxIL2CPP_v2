---
title: Profile
tags:
  - api
  - layer/platform-core
  - core
  - profiles
  - opt-in
  - hotfix
aliases:
  - Profile.hpp
  - Sx::Profile
  - ProfileKey
  - ProfileLoadResult
layer: Platform & Core
header: include/SxIL2CPP/Core/Profile.hpp
namespace: Sx::Profile
toggle: SX_ENABLE_PROFILES
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Profile (`Core/Profile.hpp`)

## Plain-English Overview

On huge Unity games (30,000+ classes) with heavy BeeByte obfuscation, running dozens of structural `ClassQuery` scans on every launch can add cold-start latency — and when a minor game patch breaks a single obfuscated field, recompiling and redistributing a new native binary to every user is slow.

`Sx::Profile` is an **opt-in** (`SX_ENABLE_PROFILES`, default `0`), zero-external-dependency JSON profile store for [Sx::BindingSet](Bindings%20&%20BindingSet.md) providing two capabilities:
1. **Fast Cold-Start Binding Cache (`SaveCache` / `LoadCache`):** Serializes resolved `BindingSet` entries keyed by `ProfileKey` (`buildId`, `appVersion`, `platform`, `arch`). On subsequent launches against the **exact same binary** (`Env::ModuleBuildId(Sx::Module())`), `LoadCache` verifies the key + metadata tokens/offsets/ABI and seeds every binding directly — skipping expensive query scans! Any game update automatically marks the cache `stale = true` without mutating `BindingSet`.
2. **Metadata-Validated JSON Hotfix Overrides (`LoadOverrides` / `ApplyOverridesJson`):** Applies human-authored or `sx_cli.py diff`-generated JSON overrides on patch day, **validating every single overridden class, field offset, static flag, `TypeEnum`, method `argCount`, `RVA`, and C++ ABI against live IL2CPP metadata** before seeding! Malformed or ABI-mismatched JSON entries are safely rejected in `ProfileLoadResult::issues` so bad hotfix JSON can **never** crash the game.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Profile.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Profile`
> - **Toggle:** `SX_ENABLE_PROFILES` (**default `0`** — compiles out `src/Core/Profile.cpp` and replaces APIs with zero-overhead inline stubs returning `false` / `"SX_ENABLE_PROFILES is disabled"`). Enable via `-DSX_ENABLE_PROFILES=ON` or `#define SX_ENABLE_PROFILES 1`.
> - **4-Platform Support:** Uses a built-in zero-dependency RFC-8259 JSON parser/writer (8 MiB / 64-depth safety caps) and atomic temp-file-plus-rename writes across Windows, Linux, Android, and iOS.

---

## Complete Type & Function Reference (`namespace Sx::Profile`)

### 1. `struct ProfileKey` & `MakeKey`

```cpp
struct ProfileKey {
    std::string buildId;
    std::string appVersion;
    std::string platform;
    std::string arch;
};

[[nodiscard]] inline ProfileKey MakeKey(std::string_view buildId,
                                        std::string_view appVersion = {});
```

- `MakeKey` populates `platform` (`"Windows"`, `"Android"`, `"iOS"`, `"Linux"`) and `arch` (`"x64"`, `"arm64"`, `"arm32"`, `"x86"`) automatically from `config.h` macros.

### 2. `struct ProfileLoadIssue` & `struct ProfileLoadResult`

```cpp
struct ProfileLoadIssue {
    std::string label;
    std::string reason;
};

struct ProfileLoadResult {
    bool                          ok           = false; // True when parsed and (for cache) key matched
    bool                          stale        = false; // True when cache buildId/platform/arch mismatched
    size_t                        totalEntries = 0;     // Entries found in JSON
    size_t                        applied      = 0;     // Validated against IL2CPP metadata & seeded
    size_t                        rejected     = 0;     // Rejected due to missing/mismatched metadata or ABI
    size_t                        skipped      = 0;     // Label not registered in BindingSet
    std::string                   error;                // Top-level I/O, JSON parse, or key-mismatch message
    std::vector<ProfileLoadIssue> issues;               // Per-entry rejection diagnostics

    [[nodiscard]] explicit operator bool() const noexcept { return ok && !stale; }
    [[nodiscard]] std::string Format() const;
};
```

### 3. Functions

| Function | Signature | Behavior |
|---|---|---|
| `SaveCache` | `bool SaveCache(const BindingSet& set, std::string_view filePath, const ProfileKey& key)` | Serializes all resolved entries in `set` (classes with `image`/`namespace`/`name`/`fullName`/`token`; fields with owner info, `name`, `offset`, `isStatic`, `typeEnum`; methods with owner info, `name`, `argCount`, `isStatic`, `rva`, `token`) to `filePath` via atomic `.tmp` + rename. Returns `false` if disabled, uninitialized, or I/O fails. |
| `LoadCache` | `ProfileLoadResult LoadCache(BindingSet& set, std::string_view filePath, const ProfileKey& expectedKey)` | Parses JSON and strictly verifies `buildId`, `platform`, `arch` (plus `appVersion` when both non-empty). On mismatch, returns `stale = true, ok = false` without touching `set`. On match, validates tokens/offsets/RVAs/ABI against live IL2CPP metadata (Classes pass 1, Fields/Methods pass 2) and seeds `set`. |
| `LoadOverrides` | `ProfileLoadResult LoadOverrides(BindingSet& set, std::string_view jsonPath)` | Reads override JSON from disk and calls `ApplyOverridesJson`. |
| `ApplyOverridesJson` | `ProfileLoadResult ApplyOverridesJson(BindingSet& set, std::string_view jsonText)` | Applies `"bindings"` or `"overrides"` (accepts either a JSON array of objects with `"label"` **or** a JSON map keyed by label). Strictly validates every entry against real IL2CPP metadata (`FieldInfo*`, `MethodInfo*`, `TypeEnum`, `sizeof`, static flag, param count, return/param ABI). Supports field lookup by `name` or `offset`, and method lookup by `name` or `rva` (including cross-image RVA lookup when owner is omitted). |

### 4. Hotfix Override JSON Schema Example

Both `"overrides"` (object keyed by `BindingSet` label) and `"bindings"` (array with `"label"` field) are accepted:

```json
{
  "overrides": {
    "Player": {
      "kind": "class",
      "image": "Assembly-CSharp.dll",
      "fullName": "OBF_PKG.ABCDEFGHJKL"
    },
    "Player.Health": {
      "kind": "field",
      "ownerFullName": "OBF_PKG.ABCDEFGHJKL",
      "offset": "0x48",
      "type": "Single",
      "isStatic": false
    },
    "Player.TakeDamage": {
      "kind": "method",
      "ownerFullName": "OBF_PKG.ABCDEFGHJKL",
      "rva": "0x1a4f20",
      "argCount": 1,
      "isStatic": false
    }
  }
}
```

---

## Real-World Game RE/Modding Examples

### Example 1: Fast Cold-Start Cache + Optional Patch-Day Hotfix Pipeline

```cpp
#include "./SxIL2CPP_v2/include.h"

bool BootBindingsWithProfiles(Sx::BindingSet& set) {
    namespace Paths = Sx::Platform::Paths;
    const std::string cacheDir = Paths::CacheDir();
    (void)Paths::EnsureDir(cacheDir);

    const std::string cachePath    = Paths::Join(cacheDir, "bindings_cache.json");
    const std::string overridePath = Paths::Join(Paths::WritableDir(), "hotfix_overrides.json");
    const auto key = Sx::Profile::MakeKey(Sx::Platform::Env::ModuleBuildId(Sx::Module()));

    // 1. Try fast buildId-keyed cache first
    auto cacheRes = Sx::Profile::LoadCache(set, cachePath, key);
    if (cacheRes) {
        SX_LOG_INFO("Profile", "Warm-seeded %zu bindings from cache", cacheRes.applied);
    } else if (cacheRes.stale) {
        SX_LOG_INFO("Profile", "Game updated (cache stale) — running full resolution");
    }

    // 2. Apply any optional hotfix override JSON (bad entries safely rejected!)
    auto ovRes = Sx::Profile::LoadOverrides(set, overridePath);
    if (ovRes.ok) {
        SX_LOG_INFO("Profile", "Overrides: %s", ovRes.Format().c_str());
    }

    // 3. Resolve any remaining unseeded bindings & validate full health
    Sx::BindingHealthReport report = set.ResolveAll();
    if (!report) {
        SX_LOG_ERROR("Profile", "Binding health check failed:\n%s", report.Format().c_str());
        return false;
    }

    // 4. Refresh cache if it was missing/stale
    if (!cacheRes) {
        (void)Sx::Profile::SaveCache(set, cachePath, key);
    }
    return true;
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Always Give Every `BindingSet::Add(...)` Entry a Stable Explicit `label`**
> `Sx::Profile` matches JSON entries to your C++ bindings by their `BindingSet` label (e.g., `"Player"`, `"Player.Health"`). Explicit, stable labels keep hotfix JSON files clean and readable even when the underlying C# names are BeeByte-obfuscated!

> [!NOTE]
> **Safe Behavior When `SX_ENABLE_PROFILES == 0`**
> You can leave `LoadCache` / `SaveCache` / `LoadOverrides` in your startup path even when building with `SX_ENABLE_PROFILES=0`: the inline stubs compile cleanly and `BindingSet::ResolveAll()` simply performs standard resolution.

---

## Cross-References (XRefs)

- **Built On:** [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [Exports](Exports.md) · [Initializer](Initializer.md) · [CacheRegistry](CacheRegistry.md) · [Log](Log.md)
- **Paired With:** [Env](Env.md) (`ModuleBuildId`) · [Paths](Paths.md) (`CacheDir`, `WritableDir`) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) (`diff`)
- **Concepts & Recipes:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
