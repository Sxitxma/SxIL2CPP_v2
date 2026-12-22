# Dynamic Library Helpers (`DynLib`)

`DynLib` provides cross-platform module lookup, symbol resolution, export-table walking, ARM32 Thumb-bit helpers, and OS thread IDs. Use it whenever you need to find a loaded game binary, resolve native functions, or inspect PE/ELF/Mach-O exports directly.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/DynLib.hpp`

## Quick Examples

### 1. Look up a loaded module and resolve a symbol

```cpp
#include "./SxIL2CPP_v2/core.h"

void* ResolveDomainGet() {
    Sx::Platform::ModuleHandle mod = Sx::Platform::GetLoadedModule(SX_GAME_ASSEMBLY_NAME);
    if (!mod) {
        mod = Sx::Platform::WaitForModule(SX_GAME_ASSEMBLY_NAME, 5000);
    }
    if (!mod) return nullptr;

    uintptr_t base = Sx::Platform::GetModuleBase(mod);
    SX_LOG_INFO("DynLib", "Loaded at 0x%llX", static_cast<unsigned long long>(base));
    return Sx::Platform::GetSymbol(mod, "il2cpp_domain_get");
}
```

### 2. Walk exports or search by substring

```cpp
#include "./SxIL2CPP_v2/core.h"

void FindCustomExports(Sx::Platform::ModuleHandle mod) {
    // Quick substring lookup (handy for obfuscated or prefixed export names)
    void* addr = Sx::Platform::FindExportContaining(mod, "domain_get");

    // Full single-pass export walk; return false to stop early
    size_t count = 0;
    (void)Sx::Platform::EnumerateExports(mod, [](std::string_view name, void*, void* ud) {
        auto* n = static_cast<size_t*>(ud);
        if (name.starts_with("il2cpp_")) ++(*n);
        return true;
    }, &count);
}
```

### 3. Handle ARM32 Thumb addresses and thread IDs

```cpp
#include "./SxIL2CPP_v2/core.h"

uintptr_t CodeStartForDisasm(void* fnPtr) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(SX_STRIP_PAC(fnPtr));
    if (Sx::Platform::IsThumbAddress(addr)) {
        addr = Sx::Platform::StripThumbBit(addr);
    }
    return addr;
}

uint64_t tid = Sx::Platform::CurrentThreadId();
```

## Key APIs

| API | What it does |
|---|---|
| `ModuleHandle` | Lightweight handle (`native`, `base`) with `Valid()` and `operator bool()`. |
| `GetLoadedModule(name)` | Finds an already-loaded module by name without leaking OS reference counts. |
| `WaitForModule(name, timeoutMs)` | Polls until the module is loaded or `timeoutMs` (default `SX_INIT_TIMEOUT_MS`) expires. |
| `GetSymbol(mod, symbolName)` | Resolves an exact exported symbol address from `mod`. |
| `EnumerateExports(mod, cb, userData)` | Walks PE, ELF, or Mach-O exports in one pass; return `false` from `cb` to stop early. |
| `FindExportContaining(mod, substr)` | Returns the first exported symbol whose name contains `substr`. |
| `GetModuleBase(mod)` | Returns the runtime base address of `mod` as `uintptr_t`. |
| `IsThumbAddress(addr)` / `StripThumbBit(addr)` | Detects and clears ARM32 Thumb bit 0 (no-op on non-ARM32 targets). |
| `CurrentThreadId()` | Returns a unique OS thread ID (`uint64_t`) for the calling thread. |

## Good to Know

- Never call `WaitForModule` inside `DllMain`, `JNI_OnLoad`, or a static constructor (it can deadlock loader locks); use [`WatchModule`](../platform/ModuleWatcher.md) or `Sx::InitAsync` instead.
- Inside `ExportEnumCallback`, the `std::string_view name` is only valid during that callback; copy it into a `std::string` if you need to keep it.
- Strip both PAC (`SX_STRIP_PAC`) and ARM32 Thumb bit (`StripThumbBit`) before reading raw machine code bytes at a function address.

## See Also

- [Module Watcher](../platform/ModuleWatcher.md)
- [Exports](../core/Exports.md)
- [Platform Helpers](../platform/Platform.md)
- [Back to All Features](../../APIReference.md)
