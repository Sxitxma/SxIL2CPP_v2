---
title: Paths
tags:
  - api
  - layer/platform-core
  - platform
  - filesystem
  - paths
aliases:
  - Paths.hpp
  - WritableDir
  - CacheDir
layer: Platform & Core
header: include/SxIL2CPP/Platform/Paths.hpp
namespace: Sx::Platform::Paths
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Paths (`Platform/Paths.hpp`)

## Plain-English Overview

Mobile sandboxes (non-root Android & jailed iOS) and locked-down Windows installations (`Program Files`) forbid writing dumps, crash logs, or binding caches to the current working directory (`./`).

`Sx::Platform::Paths` resolves guaranteed-writable data, cache, and executable directories across all 4 platforms with **zero JNI (`JNIEnv*`) on Android** and **zero Objective-C (`NSFileManager`) on iOS**, alongside portable path joining (`Join`) and recursive directory creation (`EnsureDir`).

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/Paths.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform::Paths`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** UTF-8 conversions over Wide Win32 APIs (`GetEnvironmentVariableW`, `GetTempPathW`, `GetModuleFileNameW`, `CreateDirectoryW`), supports drive letters, UNC paths, and `\\?\` long-path prefixes.
>   - **Linux:** Respects XDG Base Directory spec (`$XDG_DATA_HOME`, `$XDG_CACHE_HOME`), `$HOME`, `/proc/self/exe`, and `mkdir(0755)`.
>   - **Android:** Parses `/proc/self/cmdline` (stripping `:remote` process suffixes and validating against path traversal) to locate `/data/data/<pkg>/files` and `/data/data/<pkg>/cache` with **zero JNI**; falls back to `/data/local/tmp`.
>   - **iOS:** Uses `$HOME/Documents`, `$HOME/Library/Caches` (or `$HOME/tmp`), and `_dyld_get_image_name(0)` with **zero Objective-C**.

---

## Complete Function Reference

### Directory Resolution Table

| Function | Windows | Linux | Android | iOS |
|---|---|---|---|---|
| `WritableDir()` | `%LOCALAPPDATA%\SxIL2CPP` → `%TEMP%\SxIL2CPP` → `BinaryDir()` | `$XDG_DATA_HOME/SxIL2CPP` → `$HOME/.local/share/SxIL2CPP` → `/tmp/SxIL2CPP` | `/data/data/<pkg>/files` → `/data/local/tmp` | `$HOME/Documents` → `/tmp` |
| `CacheDir()` | `%TEMP%\SxIL2CPP` → `%LOCALAPPDATA%\SxIL2CPP\Cache` → `BinaryDir()` | `$XDG_CACHE_HOME/SxIL2CPP` → `$HOME/.cache/SxIL2CPP` → `/tmp/SxIL2CPP` | `/data/data/<pkg>/cache` → `/data/local/tmp` | `$HOME/Library/Caches` → `$HOME/tmp` → `/tmp` |
| `BinaryDir()` | Directory of `GetModuleFileNameW(nullptr)` | Directory of `readlink("/proc/self/exe")` → `/tmp` | Directory of `readlink("/proc/self/exe")` → `/data/local/tmp` | Directory of `_dyld_get_image_name(0)` → `$HOME` → `/tmp` |

### Function Signatures & Details

| Function | Signature | Description |
|---|---|---|
| `WritableDir` | `std::string WritableDir()` | Returns the per-application persistent writable data directory (UTF-8). Note: call `EnsureDir()` before creating files inside it! |
| `CacheDir` | `std::string CacheDir()` | Returns the per-application cache / temporary directory suitable for `Sx::Profile` binding caches or transient dumps. |
| `BinaryDir` | `std::string BinaryDir()` | Returns the directory containing the host game executable / primary image. |
| `Join` | `std::string Join(std::string_view a, std::string_view b)` | Joins two path segments using the native platform separator (`'\\'` on Windows, `'/'` on POSIX), stripping duplicate trailing/leading separators while preserving root paths (`"/"`, `"\\"`, `"C:\\"`). |
| `EnsureDir` | `bool EnsureDir(std::string_view path)` | Recursively creates every missing directory component along `path` (like `mkdir -p`). Returns `true` if `path` exists as a directory upon return, `false` on empty path, invalid prefix, or permission failure. |

---

## Real-World Game RE/Modding Examples

### Example 1: Writing Cross-Platform Runtime Dumps & Profile Caches

```cpp
#include "./SxIL2CPP_v2/include.h"

void SaveStartupArtifacts(Sx::BindingSet& bindings) {
    namespace Paths = Sx::Platform::Paths;

    // 1. Ensure writable output folder for dumps/reports
    std::string dumpDir = Paths::Join(Paths::WritableDir(), "dumps");
    if (Paths::EnsureDir(dumpDir)) {
        std::string jsonPath = Paths::Join(dumpDir, "dump.json");
        SX_LOG_INFO("Paths", "Dump target: %s", jsonPath.c_str());
    }

    // 2. Store buildId-keyed binding cache in platform CacheDir
    std::string cacheDir = Paths::CacheDir();
    if (Paths::EnsureDir(cacheDir)) {
        std::string cacheFile = Paths::Join(cacheDir, "bindings_cache.json");
        auto key = Sx::Profile::MakeKey(Sx::Platform::Env::ModuleBuildId(Sx::Module()));
        (void)Sx::Profile::SaveCache(bindings, cacheFile, key);
    }
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Always Call `EnsureDir` Before Opening Output Files**
> `WritableDir()` and `CacheDir()` compute the canonical path string without creating the directory on disk (for instance, `%LOCALAPPDATA%\SxIL2CPP` won't exist on first run). Always call `Sx::Platform::Paths::EnsureDir(dir)` before opening a file inside it.

> [!WARNING]
> **Never Write Mod Files to `BinaryDir()` on Mobile or `Program Files`**
> `BinaryDir()` is read-only inside iOS `.app` bundles, Android `/system` or APK directories, and non-elevated Windows `C:\Program Files\...` game installs. Use `BinaryDir()` strictly for locating adjacent read-only game assets, and use `WritableDir()` / `CacheDir()` for all writes.

---

## Cross-References (XRefs)

- **Built On:** [Platform & ABI](Platform%20&%20ABI.md)
- **Paired With:** [Env](Env.md) · [Profile](Profile.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md)
- **Concepts & Recipes:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
