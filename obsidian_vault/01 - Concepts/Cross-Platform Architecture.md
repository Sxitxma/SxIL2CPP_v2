---
title: Cross-Platform Architecture
tags:
  - concept
  - cross-platform
  - windows
  - linux
  - android
  - ios
aliases:
  - Platform Matrix
  - 4-Platform Support
  - Cross-Platform Design
layer: Concepts
header: config.h
namespace: Sx::Platform
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Cross-Platform Architecture

`SxIL2CPP_v2` is built from the ground up to run **one C++20 codebase** cleanly across **Windows**, **Linux**, **Android** (Root & Non-Root, real devices & emulators), and **iOS** (Jailbroken & Non-Jailbroken) with **zero OS SDK leaks** in public headers and **zero external runtime library dependencies**.

---

## 1. The 4-Platform Matrix

| Dimension | Windows | Linux | Android (Root & Non-Root) | iOS (Non-JB & JB) |
|---|---|---|---|---|
| **Architectures** | `x64`, `x86` (`Win32`) | `x64`, `arm64` | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` | `arm64`, `arm64e` (PAC) |
| **Default IL2CPP Module** | `GameAssembly.dll` | `libil2cpp.so` | `libil2cpp.so` | `UnityFramework` (auto-fallback to image 0) |
| **Binary Format** | PE32 / PE32+ | ELF32 / ELF64 | ELF32 / ELF64 (incl. split-APK `apk!/lib/...`) | Mach-O 64 (`LC_DYLD_EXPORTS_TRIE` + `LC_SYMTAB`) |
| **Default Hook Backend** | Static **MinHook** (`hde64.c`/`hde32.c`) | Static **Dobby** (`dobby_static`) | Static **Dobby** (`dobby_static`) | Non-JB: Static **Titanox** (6 HW + NX Page)<br>JB: **Dobby** or **ElleKit/Substrate** |
| **Non-Signaling `SafeMem`** | `ReadProcessMemory` | `process_vm_readv` → pipe fallback | `process_vm_readv` → pipe fallback (seccomp-safe) | `mach_vm_read_overwrite` / `vm_read_overwrite` |
| **Trap-Guarded `SafeMem`** | SEH `__try`/`__except` | Chained `sigaction` + `sigsetjmp` | Chained `sigaction` (chains to `libsigchain`) | Chained `sigaction` (chains to Titanox) |
| **`ModuleWatcher`** | Event-driven `LdrRegisterDllNotification` | Adaptive backoff (5–50 ms) | Adaptive backoff (5–50 ms) | Event-driven `_dyld_register_func_for_add_image` |
| **Default `Log` Sink** | `OutputDebugStringA` + `stderr` | `stderr` | `__android_log_write` (1023B chunked) | `stderr` |
| **Writable Dir (`Paths`)** | `%LOCALAPPDATA%\SxIL2CPP` | `$XDG_DATA_HOME/SxIL2CPP` | `/data/data/<pkg>/files` (zero JNI!) | `$HOME/Documents` (zero ObjC!) |
| **`ModuleBuildId`** | PE `TimeDateStamp-SizeOfImage[-PDB70-Age]` | ELF `PT_NOTE` `NT_GNU_BUILD_ID` | ELF `PT_NOTE` `NT_GNU_BUILD_ID` | Mach-O `LC_UUID` |

---

## 2. Zero OS-SDK Leakage (Thin-Header Boundary)

A core engineering rule enforced in CI (`SX_HEADER_HYGIENE_TESTS=ON` in `CMakeLists.txt`) is that **no public header under `include/SxIL2CPP/` may ever include**:
- `<Windows.h>` or `<winsock2.h>` (no `min`/`max`/`GetObject`/`CreateEvent` macro pollution!)
- `<dlfcn.h>`, `<mach/mach.h>`, `<android/log.h>`, or `<TargetConditionals.h>` (except inside `config.h` on Apple)
- Any third-party hooking headers (`MinHook.h`, `dobby.h`, `titanox`)
- Heavy STL headers (`<iostream>`, `<fstream>`, `<sstream>`, `<regex>`, `<thread>`)

All OS-specific logic lives strictly inside `src/Platform/*.cpp` and `src/Core/*.cpp` behind clean C++20 interfaces (`ModuleHandle`, `SafeMem`, `Paths`, `ModuleWatcher`, `Env`, `Log`).

---

## 3. Architecture & ABI Subtleties Handled Automatically

### `arm64e` Pointer Authentication (PAC) on iOS
On modern iOS (`arm64e` with `__has_feature(ptrauth_calls)`), function pointers stored in `MethodInfo::methodPointer`, vtables, and hooks carry cryptographic authentication signatures in their upper bits.
- `SX_STRIP_PAC(ptr)` and `SX_SIGN_PAC_FN(ptr)` ([Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md)) strip PAC bits before RVA math or binary reading and re-sign function pointers with `ptrauth_key_function_pointer` before installing vtable/method detours.
- Zero-cost no-ops on every non-PAC platform.

### ARM32 Thumb Interworking (`armeabi-v7a`)
On 32-bit Android (`SX_ARCH_ARM32`), Thumb function pointers set bit 0 (`addr & 1`).
- `Sx::Platform::IsThumbAddress(addr)` and `Sx::Platform::StripThumbBit(addr)` ([DynLib](../02%20-%20Platform%20&%20Core/DynLib.md)) ensure code-byte readers, `Memory::Patch`, and `Binary::ImageView` never read 1 byte off-alignment.

### Android Split-APK (`extractNativeLibs="false"`) & Native Bridge Emulators
- Modern Play Store APKs map `libil2cpp.so` directly from inside a zip archive (`.../split_config.arm64_v8a.apk!/lib/arm64-v8a/libil2cpp.so`). `DynLib` caches the full `dlpi_name` from `dl_iterate_phdr` and falls back to direct ELF `PT_DYNAMIC` (`DT_SYMTAB` / `DT_GNU_HASH`) walking when Android 7+ linker namespaces deny `dlopen`.
- On BlueStacks, MuMu, LDPlayer, Nox, and AVD, `Sx::Platform::Env::IsAndroidEmulator()`, `IsAndroidNativeBridge()`, and `DiagnoseAbiMismatch()` detect `libhoudini` / `libndk_translation` immediately so you can warn users if an ARM mod is running under x86 translation.

### Non-Root Android & Jailed iOS File I/O
- `Sx::Platform::Paths::WritableDir()` and `CacheDir()` ([Paths](../02%20-%20Platform%20&%20Core/Paths.md)) never require `JNIEnv*` on Android (reads `/proc/self/cmdline`) and never require Objective-C `NSSearchPathForDirectoriesInDomains` on iOS (uses `$HOME/Documents` and `$HOME/Library/Caches`).

### Windows Wine / Proton & Steam Deck
- `Sx::Platform::Env::IsWineOrProton()` probes `ntdll!wine_get_version` / `wine_get_build_id` on Windows (or `WINEPREFIX`/`SteamAppId` on Linux), while `IsSteamDeck()` detects `SteamDeck=1` and Valve DMI product names (`Jupiter` / `Galileo`).

---

## 4. Build Systems Across All 4 Platforms

| Platform | First-Class Build Files | Notes |
|---|---|---|
| **Windows** | `SxIL2CPP_v2.sln`, `SxIL2CPP_v2.vcxproj`, `SxIL2CPP_v2.props`, `CMakeLists.txt` | 1-click `.props` import sets `/std:c++20` & include paths; `ws2_32.lib` auto-links when `SX_ENABLE_DEVBRIDGE=1` |
| **Linux** | `CMakeLists.txt` + `scripts/prebuild_dobby.sh` | Transitively links `dl` + `pthread`; optional `SX_DOBBY_PREBUILT_DIR` fast-path |
| **Android** | Gradle + `CMakeLists.txt` **or** `build/Android.mk` + `build/Application.mk` + `scripts/prebuild_dobby.ps1`/`.sh` | Transitively links `log` + `dl`; `Android.mk` supports prebuilt `libdobby.a` per ABI |
| **iOS** | `CMakeLists.txt` **or** `build/SxIL2CPP_v2.theos.mk` | Set `SX_IOS_JAILBROKEN=0` (default, Titanox) or `1` (Dobby / `SX_IOS_USE_SUBSTRATE=1` ElleKit) |

---

## Cross-References (XRefs)

- **Platform Layer Notes:** [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md) · [Env](../02%20-%20Platform%20&%20Core/Env.md)
- **Related Concepts:** [Non-JB iOS 6-Hook Budget Strategy](Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Compile-Time & Opt-In Policy](Compile-Time%20&%20Opt-In%20Policy.md)
- **Platform Recipes:** [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
