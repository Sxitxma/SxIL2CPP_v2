# IL2CPP Runtime Exports (`Exports`)

`Exports.hpp` holds the resolved table of `il2cpp_*` C-API function pointers loaded from the game's runtime binary (`GameAssembly.dll`, `libil2cpp.so`, or `UnityFramework`). Most code uses higher-level `Sx::` wrappers, but `Sx::GetExports()` lets you call raw IL2CPP functions directly or plug in a custom resolver for stripped/obfuscated games.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Exports.hpp`

## Quick Examples

### 1. Call an optional GC export safely

```cpp
#include "./SxIL2CPP_v2/core.h"

int64_t ManagedHeapBytes() {
    const Sx::Exports& ex = Sx::GetExports();
    if (!ex.il2cpp_gc_get_used_size) {
        return -1; // Optional export not present in this Unity build
    }
    return ex.il2cpp_gc_get_used_size();
}
```

### 2. Supply a custom resolver for obfuscated or stripped exports

```cpp
#include "./SxIL2CPP_v2/core.h"

Sx::InitResult InitWithCustomResolver() {
    Sx::InitOptions opts{};
    opts.customExportResolver = [](std::string_view name) -> void* {
        if (name == "il2cpp_domain_get") {
            return reinterpret_cast<void*>(Sx::ModuleBase() + 0x123450);
        }
        return nullptr; // Fall back to default lookup for all other exports
    };
    return Sx::Init(opts);
}
```

### 3. Call a required IL2CPP C function directly

```cpp
#include "./SxIL2CPP_v2/core.h"

Il2CppClass* RawStringClass() {
    const Sx::Exports& ex = Sx::GetExports();
    const Il2CppImage* corlib = ex.il2cpp_get_corlib();
    return corlib ? ex.il2cpp_class_from_name(corlib, "System", "String") : nullptr;
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Exports` | Struct containing every `il2cpp_*` function pointer generated from `SX_IL2CPP_EXPORTS(REQ, OPT)`. |
| `Sx::GetExports()` | Returns a `const Exports&` populated during `Sx::Init()`. |
| `Sx::CustomExportResolver` | `std::function<void*(std::string_view symbolName)>` hook for supplying custom symbol addresses. |
| `SX_IL2CPP_EXPORTS(REQ, OPT)` | Master X-macro listing all required (`REQ`) and optional (`OPT`) IL2CPP C exports. |
| `Sx::ResolveExports(mod, customResolver, allowObfuscatedFallback)` | Internal helper called by `Sx::Init()` to resolve all exports from `mod`. |
| `Sx::ResetExports()` | Internal helper called by `Sx::Shutdown()` to zero all function pointers. |

## Good to Know

- Required (`REQ`) exports are guaranteed non-null when `Sx::Init()` returns `Sx::InitResult::Ok`; optional (`OPT`) exports can be `nullptr` on older or stripped Unity builds, so always null-check them before calling.
- When `InitOptions::allowObfuscatedExports` is `true` (default), `ResolveExports` can also match renamed exports via substring fallback.
- For binaries where `il2cpp_*` exports are completely stripped from the symbol table, pair `customExportResolver` with [`ExportRecovery`](../tooling/ExportRecovery.md).

## See Also

- [Initializer](../core/Initializer.md)
- [DynLib](../platform/DynLib.md)
- [Export Recovery](../tooling/ExportRecovery.md)
- [Back to All Features](../../APIReference.md)
