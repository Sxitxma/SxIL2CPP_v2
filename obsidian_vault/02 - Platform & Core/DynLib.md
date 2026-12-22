---
title: DynLib
tags:
  - api
  - layer/platform-core
  - platform
  - loader
  - exports
aliases:
  - DynLib.hpp
  - ModuleHandle
  - EnumerateExports
layer: Platform & Core
header: include/SxIL2CPP/Platform/DynLib.hpp
namespace: Sx::Platform
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# DynLib (`Platform/DynLib.hpp`)

## Plain-English Overview

`DynLib.hpp` provides cross-platform dynamic module discovery, exact symbol lookup, single-pass `O(S)` export table enumeration (walking PE on Windows, ELF `PT_DYNAMIC` + `DT_SYMTAB`/`DT_HASH`/`DT_GNU_HASH` on Linux/Android, and Mach-O `LC_DYLD_EXPORTS_TRIE` + `LC_SYMTAB` fallback on iOS), ARM32 Thumb address helpers, and OS thread ID retrieval — all **without leaking `dlopen` / `HMODULE` refcounts**.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/DynLib.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** `GetModuleHandleA`, `GetProcAddress`, in-memory PE `IMAGE_EXPORT_DIRECTORY` walk (skips forwarded exports), `GetCurrentThreadId`.
>   - **Linux:** `dl_iterate_phdr`, balanced `dlopen(RTLD_NOLOAD)` + `dlclose`, direct ELF `DT_SYMTAB` / `DT_HASH` / `DT_GNU_HASH` walk, `syscall(SYS_gettid)`.
>   - **Android:** Same as Linux + preserves full split-APK `dlpi_name` (e.g. `.../split_config.arm64_v8a.apk!/lib/arm64-v8a/libil2cpp.so` for `extractNativeLibs="false"`), falls back to direct ELF table walk across Android 7+ linker namespaces, `gettid()`.
>   - **iOS:** `_dyld_image_count` / `_dyld_get_image_header` + automatic fallback to main executable (image `0`) when IL2CPP is statically linked instead of `UnityFramework`; walks `LC_DYLD_EXPORTS_TRIE` / `LC_DYLD_INFO_ONLY` (stripping leading `_`) with `LC_SYMTAB` fallback; `pthread_threadid_np`.

---

## Complete Type & Function Reference

### 1. `struct ModuleHandle`

```cpp
struct ModuleHandle {
    void*     native = nullptr;
    uintptr_t base   = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept;
    [[nodiscard]] constexpr explicit operator bool() const noexcept;
};
```

- **`native`**: OS native handle (`HMODULE` on Windows; `nullptr` on POSIX/iOS to avoid leaking `dlopen` refcounts).
- **`base`**: Runtime base load address of the module (`uintptr_t`).
- **`Valid()` / `operator bool()`**: Returns `true` if `native != nullptr || base != 0`.

### 2. `using ExportEnumCallback`

```cpp
using ExportEnumCallback = bool (*)(std::string_view name, void* addr, void* userData);
```

- Callback invoked once per exported symbol during `EnumerateExports()`.
- Return `true` to continue enumerating, or `false` to stop early.
- **Lifetime note:** `name` is only guaranteed valid for the duration of the callback invocation (Mach-O export trie reuses an internal stack buffer across calls).

### 3. Module Discovery & Symbol Resolution Functions

| Function | Signature | Description |
|---|---|---|
| `GetLoadedModule` | `ModuleHandle GetLoadedModule(std::string_view name) noexcept` | Looks up an already-loaded module by name or path suffix without leaking OS refcounts. Matches exact basename (so `"libil2cpp.so"` matches `.../apk!/lib/arm64-v8a/libil2cpp.so` but NOT `mylibil2cpp.so`). On iOS, automatically falls back to image `0` when IL2CPP is statically linked into the main binary. |
| `WaitForModule` | `ModuleHandle WaitForModule(std::string_view name, uint32_t timeoutMs = SX_INIT_TIMEOUT_MS) noexcept` | Polls `GetLoadedModule(name)` every 25 ms until loaded or `timeoutMs` elapses. Returns an invalid `ModuleHandle{}` on timeout. (For non-blocking event-driven startup, prefer [ModuleWatcher](ModuleWatcher.md) / `Sx::InitAsync`.) |
| `GetSymbol` | `void* GetSymbol(const ModuleHandle& mod, std::string_view symbolName) noexcept` | Resolves an exact exported symbol address. On Windows uses `GetProcAddress`. On iOS prefers Mach-O export trie / symtab before balanced `dlopen`/`dlsym`/`dlclose` and `RTLD_DEFAULT`. On Linux/Android uses balanced `dlopen` + direct ELF walk fallback (bypasses Android 7+ linker namespace restrictions). |
| `EnumerateExports` | `bool EnumerateExports(ModuleHandle mod, ExportEnumCallback cb, void* userData) noexcept` | Walks the module's export table in a single `O(S)` pass (PE / ELF / Mach-O). Returns `true` if the export metadata was successfully inspected (including early stop via `cb` returning `false`), `false` on invalid handle/callback or unreadable headers. |
| `FindExportContaining` | `void* FindExportContaining(const ModuleHandle& mod, std::string_view substr) noexcept` | Convenience wrapper over `EnumerateExports` returning the first exported symbol whose name contains `substr`, or `nullptr`. |
| `GetModuleBase` | `uintptr_t GetModuleBase(const ModuleHandle& mod) noexcept` | Returns `mod.base`. |

### 4. ARM32 Thumb Interworking & Thread ID Helpers

| Function | Signature | Description |
|---|---|---|
| `IsThumbAddress` | `constexpr bool IsThumbAddress(uintptr_t addr) noexcept` | Returns `(addr & 1) != 0` when `SX_ARCH_ARM32 == 1`; always `false` on non-ARM32 targets. |
| `StripThumbBit` | `constexpr uintptr_t StripThumbBit(uintptr_t addr) noexcept` | Clears bit 0 (`addr & ~1`) when `SX_ARCH_ARM32 == 1`; returns `addr` unchanged elsewhere. |
| `CurrentThreadId` | `uint64_t CurrentThreadId() noexcept` | Returns an OS-unique numeric thread identifier (`GetCurrentThreadId`, `pthread_threadid_np`, `gettid`, `SYS_gettid`). Used by [UnityDispatcher](UnityDispatcher.md) and [ModuleWatcher](ModuleWatcher.md). |

---

## Real-World Game RE/Modding Examples

### Example 1: Finding & Inspecting `libil2cpp.so` / `GameAssembly.dll` Exports

```cpp
#include "./SxIL2CPP_v2/core.h"
#include <vector>
#include <string>

void DumpUnityExportsWithPrefix(std::string_view prefix) {
    auto mod = Sx::Platform::GetLoadedModule(SX_GAME_ASSEMBLY_NAME);
    if (!mod) {
        SX_LOG_WARN("DynLib", "IL2CPP module not loaded yet");
        return;
    }

    struct Ctx {
        std::string_view prefix;
        size_t           matched = 0;
    } ctx{prefix, 0};

    (void)Sx::Platform::EnumerateExports(
        mod,
        [](std::string_view name, void* addr, void* ud) noexcept -> bool {
            auto* c = static_cast<Ctx*>(ud);
            if (name.starts_with(c->prefix)) {
                ++c->matched;
                SX_LOG_INFO("DynLib", "  %.*s @ %p",
                            static_cast<int>(name.size()), name.data(), addr);
            }
            return c->matched < 10; // Stop after 10 hits
        },
        &ctx);
}
```

### Example 2: Reading First Instruction Bytes Safely on ARM32 / ARM64e

```cpp
#include "./SxIL2CPP_v2/core.h"

bool PeekPrologue(void* fnPtr, uint8_t (&outBytes)[8]) noexcept {
    uintptr_t raw = reinterpret_cast<uintptr_t>(fnPtr);
    uintptr_t codeAddr = Sx::Platform::StripThumbBit(SX_STRIP_PAC(raw));
    return Sx::Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(codeAddr), outBytes, sizeof(outBytes));
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Store `std::string_view name` Beyond `ExportEnumCallback`**
> On iOS, `EnumerateExportTrie` assembles symbol names inside a reused stack buffer `char nameBuf[1024]`. Copy `name` into a `std::string` if you need to keep it after the callback returns.

> [!WARNING]
> **Do Not Call `WaitForModule` Inside `DllMain` or `JNI_OnLoad`**
> `WaitForModule` sleeps in a polling loop. Blocking inside `DllMain` (while the Windows loader lock is held) permanently deadlocks the game! Use [WatchModule](ModuleWatcher.md) or [Sx::InitAsync](Initializer.md) instead.

---

## Cross-References (XRefs)

- **Built On:** [Platform & ABI](Platform%20&%20ABI.md)
- **Consumers in Platform & Core:** [Exports](Exports.md) · [ModuleWatcher](ModuleWatcher.md) · [Env](Env.md) · [Initializer](Initializer.md) · [UnityDispatcher](UnityDispatcher.md)
- **Consumers in Higher Layers:** [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) · [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md)
- **Concepts & Recipes:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
