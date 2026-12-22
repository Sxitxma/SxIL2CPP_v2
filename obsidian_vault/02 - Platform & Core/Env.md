---
title: Env
tags:
  - api
  - layer/platform-core
  - platform
  - environment
  - diagnostics
aliases:
  - Env.hpp
  - ModuleBuildId
  - DiagnoseAbiMismatch
layer: Platform & Core
header: include/SxIL2CPP/Platform/Env.hpp
namespace: Sx::Platform::Env
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Env (`Platform/Env.hpp`)

## Plain-English Overview

Mods deployed to real players encounter dozens of tricky runtime environments: Windows DLLs running inside Wine/Proton on Steam Deck, Android APKs running on BlueStacks/MuMu under `libhoudini` ARM→x86 binary translation, or iOS dylibs loaded on jailbroken vs. sideloaded devices.

`Sx::Platform::Env` provides non-intrusive runtime environment detectors, actionable Android native-bridge ABI diagnostics, process name resolution, and a deterministic, cross-platform **`ModuleBuildId(ModuleHandle)`** fingerprint used to key [Profile](Profile.md) binding caches and [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) reports.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/Env.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform::Env`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** `ntdll!wine_get_version`/`wine_get_build_id`, `SteamDeck`/`STEAM_DECK` env vars, `GetModuleFileNameW`, PE `TimeDateStamp-SizeOfImage[-PDB70GUID-Age]` via [ReadNoFault](SafeMem.md).
>   - **Linux:** `WINEPREFIX`/`SteamAppId`, DMI `product_name` (`Jupiter`/`Galileo`), `/proc/self/exe` + `/proc/self/comm`, ELF `PT_NOTE` `NT_GNU_BUILD_ID`.
>   - **Android:** `/proc/self/maps` (`libhoudini`/`libndk_translation`), `__system_property_get` (`ro.kernel.qemu`, `ro.hardware`, etc.), emulator device nodes (BlueStacks, MuMu, LDPlayer, Nox, QEMU/AVD), `/proc/cpuinfo`, `uname`, `/proc/self/cmdline`, ELF `NT_GNU_BUILD_ID`.
>   - **iOS:** `dlsym` (`MSHookFunction`/`LHHookFunctions`), `_dyld_get_image_name` tweak markers (`MobileSubstrate`, `ElleKit`, `libhooker`, `Substitute`), read-only `access()` checks (`/var/jb`, etc.; zero `fork`/write/ObjC), Mach-O `LC_UUID`.

---

## Complete Function Reference

| Function | Signature | Description |
|---|---|---|
| `IsWineOrProton` | `bool IsWineOrProton() noexcept` | Returns `true` when running under Wine or Steam Proton (Windows: `ntdll!wine_get_version`/`wine_get_build_id`; Linux: non-empty `WINEPREFIX` or `SteamAppId`). `false` on Android/iOS. |
| `IsSteamDeck` | `bool IsSteamDeck() noexcept` | Returns `true` on Steam Deck hardware or SteamOS Deck session (`SteamDeck=1` / `STEAM_DECK=1` on Windows/Linux, or DMI product name containing `"Jupiter"` or `"Galileo"` on Linux). |
| `IsAndroidEmulator` | `bool IsAndroidEmulator() noexcept` | Returns `true` inside BlueStacks, MuMu/Nemu, LDPlayer, Nox, AVD/QEMU (`goldfish`/`ranchu`), Genymotion, MEmu, or whenever `IsAndroidNativeBridge()` is true. Always `false` outside Android. |
| `IsAndroidNativeBridge` | `bool IsAndroidNativeBridge() noexcept` | Scans `/proc/self/maps` for `libhoudini` or `libndk_translation`. Always `false` outside Android. |
| `DiagnoseAbiMismatch` | `std::string DiagnoseAbiMismatch()` | On Android, returns a non-empty actionable warning if an ARM binary is executing under native-bridge translation or on an x86/x86_64 host (via `uname`); returns empty string otherwise. |
| `IsIosJailbrokenRuntime` | `bool IsIosJailbrokenRuntime() noexcept` | Non-intrusive runtime jailbreak detection (tweak symbols, loaded dylib names, and read-only path checks — zero `fork`, zero filesystem writes, zero Objective-C). Always `false` outside iOS. |
| `ProcessName` | `std::string ProcessName()` | Returns the host executable or Android package basename (UTF-8). |
| `ModuleBuildId` | `std::string ModuleBuildId(ModuleHandle mod)` | Returns a stable lowercase hex build fingerprint read via `SafeMem::ReadNoFault`, or empty string if unreadable:<br>• **Windows:** `<TimeDateStamp>-<SizeOfImage>` (+ `-<PDB70 GUID>-<Age>` if RSDS CodeView debug dir is present)<br>• **Linux/Android:** ELF `PT_NOTE` `NT_GNU_BUILD_ID` hex<br>• **iOS:** Mach-O `LC_UUID` 32-char hex |
| `Summary` | `std::string Summary()` | Returns a concise single-line diagnostic summary of OS, architecture, `ProcessName()`, and all active environment flags (e.g. `Windows/x64 proc=Game.exe [Wine/Proton]`). |

---

## Real-World Game RE/Modding Examples

### Example 1: Startup Environment Diagnostics & Cache Key Generation

```cpp
#include "./SxIL2CPP_v2/include.h"

void LogEnvironmentAndCheckAbi() {
    namespace Env = Sx::Platform::Env;

    SX_LOG_INFO("Boot", "Environment: %s", Env::Summary().c_str());

    if (std::string abiWarn = Env::DiagnoseAbiMismatch(); !abiWarn.empty()) {
        SX_LOG_WARN("Boot", "%s", abiWarn.c_str());
    }

    if (Env::IsWineOrProton() || Env::IsSteamDeck()) {
        SX_LOG_INFO("Boot", "Running under Proton/SteamDeck — adjusting overlay scaling.");
    }

    std::string buildId = Env::ModuleBuildId(Sx::Module());
    SX_LOG_INFO("Boot", "IL2CPP BuildId: %s", buildId.empty() ? "<unknown>" : buildId.c_str());
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Always Pair `ModuleBuildId(Sx::Module())` with `Sx::Profile::MakeKey`**
> When caching resolved bindings across runs with [Profile](Profile.md), pass `Env::ModuleBuildId(Sx::Module())` as the cache key's `buildId`. Any game patch changes the PE timestamp/PDB GUID, ELF GNU build-id, or Mach-O `LC_UUID`, automatically invalidating stale caches safely.

> [!NOTE]
> **`IsIosJailbrokenRuntime()` vs. Compile-Time `SX_IOS_JAILBROKEN`**
> `IsIosJailbrokenRuntime()` inspects the *host device at runtime* (for diagnostics or telemetry), whereas `SX_IOS_JAILBROKEN` in `config.h` selects the *compiled hooking backend* (Titanox vs. Dobby/Substrate). A Non-JB Titanox build runs cleanly even if sideloaded onto a jailbroken phone!

---

## Cross-References (XRefs)

- **Built On:** [DynLib](DynLib.md) · [SafeMem](SafeMem.md) · [Platform & ABI](Platform%20&%20ABI.md)
- **Consumers:** [Profile](Profile.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Initializer](Initializer.md)
- **Concepts & Recipes:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
