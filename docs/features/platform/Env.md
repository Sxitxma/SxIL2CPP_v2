# Runtime Environment Detection (`Env`)

`Sx::Platform::Env` inspects the live host environment to detect Wine/Proton, Steam Deck, Android emulators, ARM-to-x86 native bridges, jailbroken iOS runtimes, process names, and binary build IDs. Use it for startup diagnostics, ABI warnings, and build-aware cache keys.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/Env.hpp`

## Quick Examples

### 1. Log an environment summary and check for Android ABI mismatches

```cpp
#include "./SxIL2CPP_v2/core.h"

void LogEnvironment() {
    SX_LOG_INFO("Env", "%s", Sx::Platform::Env::Summary().c_str());

    if (std::string warn = Sx::Platform::Env::DiagnoseAbiMismatch(); !warn.empty()) {
        SX_LOG_WARN("Env", "%s", warn.c_str());
    }
}
```

### 2. Compute a stable build ID for cache invalidation

```cpp
#include "./SxIL2CPP_v2/core.h"

std::string CurrentGameBuildId() {
    // PE timestamp+size(+PDB GUID) on Windows, ELF GNU build-id on Linux/Android, Mach-O LC_UUID on iOS
    return Sx::Platform::Env::ModuleBuildId(Sx::Module());
}
```

### 3. Branch on runtime host flags

```cpp
#include "./SxIL2CPP_v2/core.h"

void AdjustForHost() {
    namespace Env = Sx::Platform::Env;
    if (Env::IsWineOrProton() || Env::IsSteamDeck()) {
        SX_LOG_INFO("Env", "Running under Proton / Steam Deck");
    }
    if (Env::IsAndroidEmulator() && Env::IsAndroidNativeBridge()) {
        SX_LOG_WARN("Env", "ARM binary running under emulator translation");
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Summary()` | Returns a single-line summary of OS, CPU arch, process name, and detected flags. |
| `ProcessName()` | Returns the host executable name or Android package basename. |
| `ModuleBuildId(mod)` | Returns a lowercase hex build ID for `mod` (empty string if unreadable). |
| `IsWineOrProton()` | Returns `true` under Wine or Steam Proton (Windows `ntdll` exports or Linux env vars). |
| `IsSteamDeck()` | Returns `true` on Steam Deck hardware or a SteamOS Deck session. |
| `IsAndroidEmulator()` | Returns `true` inside BlueStacks, MuMu, LDPlayer, Nox, AVD/QEMU, Genymotion, or MEmu. |
| `IsAndroidNativeBridge()` | Returns `true` on Android if `libhoudini` or `libndk_translation` is mapped. |
| `DiagnoseAbiMismatch()` | Returns an actionable warning string if an ARM binary runs under x86 translation, else empty. |
| `IsIosJailbrokenRuntime()` | Read-only check for jailbroken iOS tweak environments (always `false` off iOS). |

## Good to Know

- `IsIosJailbrokenRuntime()` performs read-only checks with zero `fork()`, zero file writes, and zero Objective-C calls.
- `ModuleBuildId(mod)` returns an empty string when `mod` is invalid or its binary header cannot be read; check `.empty()` before using it as a cache key.
- Functions for other OSes (such as `IsAndroidEmulator()` on Windows) safely return `false`.

## See Also

- [Platform Helpers](../platform/Platform.md)
- [Binding Profiles](../core/Profile.md)
- [Paths](../platform/Paths.md)
- [Back to All Features](../../APIReference.md)
