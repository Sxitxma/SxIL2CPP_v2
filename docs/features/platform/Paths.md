# Platform Paths (`Paths`)

`Sx::Platform::Paths` finds writable app data, cache, and executable directories on Windows, Linux, Android, and iOS without needing JNI or Objective-C. Use it to store logs, dumps, binding caches, and config files in a folder the host app is allowed to write to.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/Paths.hpp`

## Quick Examples

### 1. Build a writable output path and make sure its folder exists

```cpp
#include "./SxIL2CPP_v2/core.h"

std::string MakeDumpDir() {
    namespace Paths = Sx::Platform::Paths;
    std::string dir = Paths::Join(Paths::WritableDir(), "dumps");
    if (!Paths::EnsureDir(dir)) {
        SX_LOG_WARN("Paths", "Could not create directory: %s", dir.c_str());
    }
    return Paths::Join(dir, "dump.cs");
}
```

### 2. Locate cache and executable folders

```cpp
#include "./SxIL2CPP_v2/core.h"

void LogStandardPaths() {
    namespace Paths = Sx::Platform::Paths;
    std::string cacheFile = Paths::Join(Paths::CacheDir(), "bindings.json");
    std::string exeDir    = Paths::BinaryDir();

    SX_LOG_INFO("Paths", "Cache: %s | BinDir: %s", cacheFile.c_str(), exeDir.c_str());
}
```

## Key APIs

| API | What it does |
|---|---|
| `WritableDir()` | Per-app writable data folder (`%LOCALAPPDATA%\SxIL2CPP`, `$XDG_DATA_HOME/SxIL2CPP`, `/data/data/<pkg>/files`, or `$HOME/Documents`). |
| `CacheDir()` | Per-app temporary/cache folder (`%TEMP%\SxIL2CPP`, `$XDG_CACHE_HOME/SxIL2CPP`, `/data/data/<pkg>/cache`, or `$HOME/Library/Caches`). |
| `BinaryDir()` | Folder containing the host executable or primary binary image. |
| `Join(a, b)` | Joins two path parts with `\` on Windows or `/` on POSIX, removing duplicate separators. |
| `EnsureDir(path)` | Creates `path` and any missing parent folders; returns `true` if the directory exists afterward. |

## Good to Know

- `WritableDir()` and `CacheDir()` work without JNI or Objective-C, so you can call them early in a library constructor or background thread.
- Always call `EnsureDir()` on the parent directory before opening a file for writing — `WritableDir()` and `CacheDir()` return the path string without forcing folder creation.
- On sandboxed Android and iOS apps, prefer `WritableDir()` or `CacheDir()` over `BinaryDir()`, because the executable directory is typically read-only.

## See Also

- [Environment Detection](../platform/Env.md)
- [Binding Profiles](../core/Profile.md)
- [Runtime Dumper](../tooling/Dumper.md)
- [Back to All Features](../../APIReference.md)
