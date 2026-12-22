# Binding Cache & Hotfix Profiles (`Profile`)

`Sx::Profile` saves resolved `BindingSet` entries to a build-keyed JSON cache for fast cold starts and lets you load validated JSON hotfix overrides when a game patch renames classes, fields, or methods. It is an opt-in feature that compiles to zero-overhead inline stubs unless `SX_ENABLE_PROFILES=1`.

```cpp
// Enable globally in compiler flags: -DSX_ENABLE_PROFILES=1
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Profile.hpp` (requires `SX_ENABLE_PROFILES=1`)

## Quick Examples

### 1. Save and reload a build-keyed binding cache at startup

```cpp
#include "./SxIL2CPP_v2/core.h"

void LoadOrResolveBindings(Sx::BindingSet& set) {
    namespace Paths = Sx::Platform::Paths;
    std::string dir   = Paths::CacheDir();
    (void)Paths::EnsureDir(dir);
    std::string file  = Paths::Join(dir, "bindings_cache.json");

    Sx::Profile::ProfileKey key = Sx::Profile::MakeKey(
        Sx::Platform::Env::ModuleBuildId(Sx::Module()), "1.4.2");

    auto loaded = Sx::Profile::LoadCache(set, file, key);
    if (!loaded) { // Miss or stale after a game update
        if (set.ResolveAll().AllOk()) {
            (void)Sx::Profile::SaveCache(set, file, key);
        }
    }
}
```

### 2. Apply a JSON hotfix override string or file safely

```cpp
#include "./SxIL2CPP_v2/core.h"

void ApplyPatchDayHotfix(Sx::BindingSet& set) {
    const char* hotfixJson = R"({
        "overrides": {
            "Player.Health": { "kind": "field", "name": "_hpNew" }
        }
    })";

    Sx::Profile::ProfileLoadResult res = Sx::Profile::ApplyOverridesJson(set, hotfixJson);
    SX_LOG_INFO("Profile", "%s", res.Format().c_str());

    // Or load overrides directly from a JSON file on disk:
    // auto fileRes = Sx::Profile::LoadOverrides(set, overrideFilePath);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Profile::ProfileKey` | Identifies a game build (`buildId`, `appVersion`, `platform`, `arch`). |
| `Sx::Profile::MakeKey(buildId, appVersion)` | Builds a `ProfileKey` automatically filling `platform` and `arch` from compile-time macros. |
| `Sx::Profile::SaveCache(set, filePath, key)` | Writes resolved `BindingSet` metadata to a JSON cache file atomically. |
| `Sx::Profile::LoadCache(set, filePath, expectedKey)` | Loads cached bindings only if `buildId`, `platform`, `arch` (and `appVersion`) match; sets `stale = true` otherwise. |
| `Sx::Profile::LoadOverrides(set, jsonPath)` | Reads a hotfix JSON file from disk and applies valid entries via `ApplyOverridesJson`. |
| `Sx::Profile::ApplyOverridesJson(set, jsonText)` | Parses and validates override entries against live IL2CPP metadata before seeding `set`. |
| `Sx::Profile::ProfileLoadResult` | Detailed outcome (`ok`, `stale`, `totalEntries`, `applied`, `rejected`, `skipped`, `error`, `issues`, `Format()`). |

## Good to Know

- `SX_ENABLE_PROFILES` defaults to `0`; when disabled, `SaveCache` returns `false` and `LoadCache`/`LoadOverrides`/`ApplyOverridesJson` return `ok = false` with `"SX_ENABLE_PROFILES is disabled"`.
- Every cached or overridden class, field, and method is checked against real IL2CPP metadata (`TypeEnum`, `sizeof`, static flag, arg count, ABI) — malformed or mismatched JSON entries are safely rejected in `issues` and never crash the game.
- Pair `MakeKey` with [`Sx::Platform::Env::ModuleBuildId(Sx::Module())`](../platform/Env.md) so game updates automatically invalidate stale caches.

## See Also

- [Bindings](../core/Bindings.md)
- [Environment Detection](../platform/Env.md)
- [Paths](../platform/Paths.md)
- [Back to All Features](../../APIReference.md)
