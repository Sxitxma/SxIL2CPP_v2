# Platforms & Platform Helpers

`SxIL2CPP_v2` works on **Windows**, **Linux**, **Android** (Root & Non-Root), and **iOS** (Jailbroken & Non-Jailbroken). Every hooking library (`minhook`, `dobby`, `titanox`) is built statically right inside your mod, so you ship one clean DLL / `.so` / `.dylib` with zero extra runtime files, zero JNI, and zero Objective-C.

> [!TIP]
> New to `SxIL2CPP_v2`? Pick your OS guide in the table below for copy-paste build configs and a starter file. Also see [GettingStarted.md](GettingStarted.md), [Hooking.md](Hooking.md), [All 80 Features Index](APIReference.md), [BinaryAnalysis.md](BinaryAnalysis.md), and [DevBridgeAndTooling.md](DevBridgeAndTooling.md).

## Feature Guides

Each platform helper below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | What it covers |
| --- | --- | --- |
| [Config and Umbrella Headers](features/platform/ConfigAndUmbrellas.md) | `config.h`, `include.h`..`devbridge.h` | OS/CPU detection macros and build feature toggles |
| [Platform & PAC Helpers](features/platform/Platform.md) | `Platform/Platform.hpp` | Compile-time OS/arch flags, inline hints, `arm64e` PAC |
| [DynLib](features/platform/DynLib.md) | `Platform/DynLib.hpp` | Find loaded modules, resolve/walk exports, ARM32 Thumb |
| [SafeMem](features/platform/SafeMem.md) | `Platform/SafeMem.hpp` | Crash-safe kernel/guarded memory reads and `SafeCall` |
| [Paths](features/platform/Paths.md) | `Platform/Paths.hpp` | Writable app data, cache, and binary folders (zero JNI/ObjC) |
| [ModuleWatcher](features/platform/ModuleWatcher.md) | `Platform/ModuleWatcher.hpp` | Async library-load callbacks outside OS loader locks |
| [Env](features/platform/Env.md) | `Platform/Env.hpp` | Wine/Proton, emulator ABI check, jailbreak check, build IDs |

---

## 1. Supported Platforms & Setup Guides

This table shows what each OS supports, which built-in hooking engine it uses, and where to find its beginner step-by-step setup guide.

| Platform | Setup Guide | Supported ABIs | Default Module (`SX_GAME_ASSEMBLY_NAME`) | Built-In Hooking Backend | Key Thing to Know |
| --- | --- | --- | --- | --- | --- |
| **Windows** | [Windows Setup](setup/Windows.md) | `x64`, `Win32` (`x86`) | `GameAssembly.dll` | **MinHook** (`third_party/minhook/`) | Never block inside `DllMain`; use a worker thread or `Sx::InitAsync`. |
| **Linux** | [Linux Setup](setup/Linux.md) | `x86_64`, `aarch64` | `libil2cpp.so` *(pass `"GameAssembly.so"` if needed)* | **Dobby** (`third_party/dobby/`) | Native Linux ELF games only — Proton games need a Windows `.dll`. |
| **Android** | [Android Setup](setup/Android.md) | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` | `libil2cpp.so` | **Dobby** (`third_party/dobby/`) | Works Non-Root & Split-APK; match APK ABI on BlueStacks/emulators. |
| **iOS (Non-JB)** | [iOS Setup](setup/iOS.md) | `arm64`, `arm64e` (PAC) | `UnityFramework` *(or main binary)* | **Titanox** (`SX_IOS_JAILBROKEN=0`) | Max **6 hardware hooks**; use `SmartRouter` & zero-slot tools; don't attach LLDB. |
| **iOS (Jailbroken)** | [iOS Setup](setup/iOS.md) | `arm64`, `arm64e` (PAC) | `UnityFramework` *(or main binary)* | **Dobby** (`SX_IOS_JAILBROKEN=1`) or **ElleKit/Substrate** (`SX_IOS_USE_SUBSTRATE=1`) | Unlimited hooks + `__TEXT` patching; set `THEOS_PACKAGE_SCHEME = rootless` on iOS 15+. |

### Build Files & Helper Scripts in This Repo

All build integrations and prebuild helpers live in the repo root so you can drop `SxIL2CPP_v2/` straight into your project:

| File | Used On | What It Does |
| --- | --- | --- |
| [`CMakeLists.txt`](../CMakeLists.txt) | Windows, Linux, Android, iOS | Full (`SxIL2CPP::SxIL2CPP_v2`) and modular static targets (`Core`, `Hooks`, `Dumper`, etc.). |
| [`SxIL2CPP_v2.vcxproj`](../SxIL2CPP_v2.vcxproj) + [`SxIL2CPP_v2.props`](../SxIL2CPP_v2.props) | Windows (VS 2022) | Ready-made static library project + 1-click C++20 property sheet. |
| [`build/Android.mk`](../build/Android.mk) + [`build/Application.mk`](../build/Application.mk) | Android (`ndk-build`) | Standalone NDK static module exporting `-std=c++20` and all `SX_ENABLE_*` flags (`LOCAL_EXPORT_CPPFLAGS`). |
| [`build/SxIL2CPP_v2.theos.mk`](../build/SxIL2CPP_v2.theos.mk) | iOS (Theos) | Drop-in Makefile include for both Non-JB Titanox and JB Dobby/Substrate. |
| [`scripts/prebuild_dobby.sh`](../scripts/prebuild_dobby.sh) / [`.ps1`](../scripts/prebuild_dobby.ps1) | Linux & Android | Builds static `libdobby.a` once per arch/ABI for fast `-DSX_DOBBY_PREBUILT_DIR` rebuilds. |

---

## 2. Platform Macros in `config.h`

[`config.h`](../config.h) detects your OS and CPU automatically using compiler macros. You only need to turn off auto-detect if you use a custom cross-compiler that does not set standard target macros. → Full guide: [Config and Umbrella Headers](features/platform/ConfigAndUmbrellas.md)

```cpp
// Optional manual override (edit config.h or pass via -D flags)
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_IOS         1   // Pick ONE: WINDOWS, ANDROID, IOS, LINUX
#define SX_ARCH_ARM64           1   // Pick ONE: X64, ARM64, ARM32, X86
#define SX_IOS_JAILBROKEN       0   // iOS only: 0 = Non-JB Titanox, 1 = JB Dobby/Substrate
#define SX_IOS_USE_SUBSTRATE    0   // iOS JB only: 1 = ElleKit/Substrate instead of Dobby
```

`config.h` also creates three helper macros for everyday checks:

| Macro | What It Evaluates To |
| --- | --- |
| `SX_PLATFORM_POSIX` | `1` on Linux, Android, and iOS; `0` on Windows. |
| `SX_ARCH_64BIT` / `SX_ARCH_32BIT` | `1`/`0` on 64-bit (`x64`/`arm64`); `0`/`1` on 32-bit (`x86`/`arm32`). |
| `SX_GAME_ASSEMBLY_NAME` | `"GameAssembly.dll"` (Windows), `"libil2cpp.so"` (Linux/Android), `"UnityFramework"` (iOS). |

> [!IMPORTANT]
> Always write `#if SX_PLATFORM_ANDROID` — **never** `#ifdef SX_PLATFORM_ANDROID`. Unselected macros are set to `0`, so `#ifdef` is always true.

---

## 3. Platform Helper Headers (`include/SxIL2CPP/Platform/*.hpp`)

All **6** headers below are automatically included by [`core.h`](../core.h) and [`include.h`](../include.h). They live under `Sx::Platform` and never pull `<Windows.h>`, `<dlfcn.h>`, or Objective-C into your code.

### 3.1 `Platform/Platform.hpp` — OS, Compiler & `arm64e` PAC Helpers

Compile-time checks for the current OS, compiler, pointer size, and Apple `arm64e` Pointer Authentication (PAC). Mainly used for clean `if constexpr` branches and keeping function pointers safe on newer iPhones (`arm64e`). → Full guide: [Platform & PAC Helpers](features/platform/Platform.md)

```cpp
if constexpr (Sx::Platform::IsIOS && Sx::Platform::HasPac) {
    uintptr_t raw = SX_STRIP_PAC(reinterpret_cast<uintptr_t>(fnPtr)); // strip PAC bits before reading bytes
    void* callable = SX_SIGN_PAC_FN(reinterpret_cast<void*>(raw));    // re-sign before calling on arm64e
}
```

| Symbol | What It Gives You |
| --- | --- |
| `IsWindows`, `IsLinux`, `IsAndroid`, `IsIOS`, `IsPosix`, `Is64Bit`, `HasPac` | `constexpr bool` flags under `Sx::Platform` for `if constexpr`. |
| `PointerSize` / `SX_PTR_SIZE` | `8` on 64-bit builds, `4` on 32-bit builds. |
| `SX_COMPILER_MSVC` / `SX_COMPILER_CLANG` / `SX_COMPILER_GCC` | `1` for the active compiler, `0` otherwise. |
| `SX_FORCEINLINE` / `SX_NOINLINE` | Cross-compiler inline / no-inline attributes. |
| `SX_HAS_EXCEPTIONS`, `SX_TRY`, `SX_CATCH_ALL` | Portable exception macros (`1` + `try`/`catch (...)`, or `0` + `if constexpr (true)`/`else` under `-fno-exceptions` / `/EHs-c-`). |
| `SX_HAS_PAC`, `SX_STRIP_PAC(ptr)`, `SX_SIGN_PAC_FN(ptr)` | Strips or signs `arm64e` PAC pointers; zero-cost no-op on other CPUs. |

### 3.2 `Platform/DynLib.hpp` — Loaded Libraries, Exports & ARM32 Thumb

Cross-platform tools to find a loaded game library, look up exported functions, walk export tables, and handle 32-bit ARM Thumb pointers. Mainly used to locate `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework` and inspect their exports safely (including Android Split APKs). → Full guide: [DynLib](features/platform/DynLib.md)

```cpp
namespace P = Sx::Platform;
if (P::ModuleHandle mod = P::GetLoadedModule(SX_GAME_ASSEMBLY_NAME)) {
    void* domainGet = P::GetSymbol(mod, "il2cpp_domain_get");
    uintptr_t code  = P::StripThumbBit(reinterpret_cast<uintptr_t>(domainGet)); // safe on armeabi-v7a
    SX_LOG_INFO("Mod", "base=0x%llx code=0x%llx", (unsigned long long)P::GetModuleBase(mod), (unsigned long long)code);
}
```

| Symbol (`Sx::Platform`) | Purpose |
| --- | --- |
| `ModuleHandle` | Holds `{ void* native, uintptr_t base }` with `Valid()` and `operator bool()`. |
| `GetLoadedModule(name)` | Finds an already-loaded library without leaking OS handles (Split-APK safe on Android). |
| `WaitForModule(name, timeoutMs)` | Polls until the library loads or `timeoutMs` (default `SX_INIT_TIMEOUT_MS`) runs out. |
| `GetSymbol(mod, symbolName)` | Looks up one exported symbol by exact name (`GetProcAddress` / `dlsym` / Mach-O). |
| `EnumerateExports(mod, cb, userData)` | Walks all exports in one pass (PE, ELF, or Mach-O). `name` is valid only inside `cb`. |
| `FindExportContaining(mod, substr)` | Returns the first export address whose name contains `substr`. |
| `IsThumbAddress(addr)` / `StripThumbBit(addr)` | Checks or clears bit 0 on `armeabi-v7a` Thumb function pointers (no-op elsewhere). |
| `GetModuleBase(mod)` / `CurrentThreadId()` | Returns the module's runtime load address or the calling thread's OS ID. |

### 3.3 `Platform/SafeMem.hpp` — Crash-Safe Memory Reads

Reads unknown or untrusted memory addresses without crashing the game. Mainly used when walking pointer chains, checking memory before scanning, or reading game buffers safely under debuggers and iOS Titanox. → Full guide: [SafeMem](features/platform/SafeMem.md)

```cpp
uint32_t value = 0;
if (Sx::Platform::SafeMem::IsReadable(ptr, sizeof(value)) &&
    Sx::Platform::SafeMem::ReadNoFault(ptr, value)) {
    SX_LOG_INFO("Mem", "Read 0x%x safely", value);
}
```

| Function (`Sx::Platform::SafeMem`) | How It Works & When to Use It |
| --- | --- |
| `ReadNoFault(addr, out, size)` / `ReadNoFault<T>(addr, out)` | **Safest choice.** Kernel-checked read (`ReadProcessMemory`, `process_vm_readv` + pipe fallback, `mach_vm_read_overwrite`). Never triggers signals or conflicts with debuggers/Titanox. |
| `TryReadBytes(addr, out, size)` / `TryRead<T>(addr, out)` | Fast trap-guarded read (MSVC SEH on Windows; chained `SIGSEGV`/`SIGBUS` on POSIX). |
| `SafeCall(fn, ctx)` | Runs a plain C leaf function inside a fault guard. **Never** use locks, heap allocations, C++ destructors, or exceptions inside `fn`. |
| `IsInSafeGuard()` | Async-signal-safe / VEH-safe query returning `true` while the calling thread is inside `TryRead*` or `SafeCall`. |
| `IsReadable(addr, size)` | Non-signaling check confirming every memory page in `[addr, addr + size)` is readable. |

### 3.4 `Platform/Paths.hpp` — App Data & Cache Folders (Zero JNI / Zero ObjC)

Finds safe folders where your mod is allowed to write logs, dumps, profiles, and crash reports on every OS. Mainly used so your mod saves files cleanly inside Android and iOS sandboxes without needing JNI, Objective-C, or extra storage permissions. → Full guide: [Paths](features/platform/Paths.md)

```cpp
namespace Paths = Sx::Platform::Paths;
std::string dumpDir = Paths::Join(Paths::WritableDir(), "dumps");
Paths::EnsureDir(dumpDir); // creates folders if missing
```

| Function (`Sx::Platform::Paths`) | Where It Points |
| --- | --- |
| `WritableDir()` | **Win:** `%LOCALAPPDATA%\SxIL2CPP` · **Linux:** `$XDG_DATA_HOME/SxIL2CPP` · **Android:** `/data/data/<pkg>/files` (via `/proc/self/cmdline`) · **iOS:** `$HOME/Documents`. |
| `CacheDir()` | **Win:** `%TEMP%\SxIL2CPP` · **Linux:** `$XDG_CACHE_HOME/SxIL2CPP` · **Android:** `/data/data/<pkg>/cache` · **iOS:** `$HOME/Library/Caches`. |
| `BinaryDir()` | Folder containing the running game executable. |
| `Join(a, b)` / `EnsureDir(path)` | Joins path parts using `\` (Win) or `/` (POSIX), and recursively creates missing folders. |

### 3.5 `Platform/ModuleWatcher.hpp` — Wait for a Library Without Freezing

Watches for a game library to finish loading in the background and calls your function once it appears. Mainly used behind `Sx::InitAsync` so your startup code never blocks `DllMain`, `JNI_OnLoad`, or `__attribute__((constructor))`. → Full guide: [ModuleWatcher](features/platform/ModuleWatcher.md)

```cpp
auto h = Sx::Platform::WatchModule(SX_GAME_ASSEMBLY_NAME, [](Sx::Platform::ModuleHandle mod, void*) {
    if (mod) SX_LOG_INFO("Watch", "Loaded at 0x%llx", (unsigned long long)mod.base);
}, nullptr, /*timeoutMs=*/0);
// On teardown: blocks if callback is currently running, then cancels safely
Sx::Platform::CancelModuleWatch(h);
```

| Symbol (`Sx::Platform`) | Purpose |
| --- | --- |
| `ModuleWatchHandle` | Active watch token (`operator bool()` is true when active). |
| `ModuleLoadedCallback` | `void (*)(ModuleHandle mod, void* userData)` — always runs **outside** OS loader locks. |
| `WatchModule(name, cb, userData, timeoutMs)` | Calls `cb` right away if already loaded; else watches via OS notifications (Win/iOS) or adaptive worker (Linux/Android). `timeoutMs == 0` waits forever. |
| `CancelModuleWatch(handle)` | Stops watching; waits for any in-progress callback to finish before returning. |

### 3.6 `Platform/Env.hpp` — Detect Wine, Emulators, Jailbreak & Build IDs

Inspects where your mod is running and grabs a unique build ID from the game binary. Mainly used to log startup diagnostics, catch Android emulator ABI mixups early, adapt to Proton/Steam Deck, and invalidate cached offsets when a game updates. → Full guide: [Env](features/platform/Env.md)

```cpp
namespace Env = Sx::Platform::Env;
SX_LOG_INFO("Env", "%s", Env::Summary().c_str());
if (std::string warn = Env::DiagnoseAbiMismatch(); !warn.empty()) {
    SX_LOG_WARN("Env", "%s", warn.c_str()); // catches ARM-under-libhoudini on emulators
}
std::string id = Env::ModuleBuildId(Sx::Module()); // PE GUID / ELF Build-ID / Mach-O UUID
```

| Function (`Sx::Platform::Env`) | What It Tells You |
| --- | --- |
| `IsWineOrProton()` / `IsSteamDeck()` | Detects Wine/Proton (`ntdll!wine_get_version` or `WINEPREFIX`/`SteamAppId`) and Steam Deck hardware. |
| `IsAndroidEmulator()` / `IsAndroidNativeBridge()` | Detects BlueStacks, MuMu, LDPlayer, Nox, AVD, Genymotion, MEmu, and `libhoudini`/`libndk_translation`. |
| `DiagnoseAbiMismatch()` | Returns a clear warning string on Android if an ARM build is running under x86 native bridge; empty otherwise. |
| `IsIosJailbrokenRuntime()` | Read-only check for jailbreak tweaks/paths on iOS (no `fork`, no ObjC). |
| `ProcessName()` / `Summary()` | Host executable/package name, or a one-line summary of OS, CPU, process, and runtime flags. |
| `ModuleBuildId(mod)` | Unique lowercase hex ID per binary build (PE timestamp/PDB GUID, ELF `NT_GNU_BUILD_ID`, or Mach-O `LC_UUID`). |

---

## 4. Next Steps

- **OS Setup Guides:** [Windows](setup/Windows.md) · [Linux](setup/Linux.md) · [Android](setup/Android.md) · [iOS](setup/iOS.md)
- **Core & Reference Docs:** [GettingStarted.md](GettingStarted.md) · [Hooking.md](Hooking.md) · [APIReference.md](APIReference.md) · [Dumpers.md](Dumpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md)
