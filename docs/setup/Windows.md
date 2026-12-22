# Windows Setup Guide (`x64` & `Win32`/`x86`)

A complete, step-by-step guide to building and running your first **`SxIL2CPP_v2`** C++20 mod DLL on **Windows** — from checking whether your target Unity game is 64-bit or 32-bit, through Visual Studio 2022 or CMake setup, to a safe `DllMain.cpp` starter, local mock testing, and Steam Proton / Steam Deck notes.

> **Navigation:** [Platforms Overview](../Platforms.md) · [Getting Started & Core](../GettingStarted.md) · [Hooking Reference](../Hooking.md) · [API Reference](../APIReference.md) · **Other OS Guides:** [Linux](Linux.md) · [Android](Android.md) · [iOS](iOS.md)

---

## Table of Contents

1. [Overview & Supported Architectures (`x64` vs. `Win32`/`x86`)](#1-overview--supported-architectures-x64-vs-win32x86)
2. [Prerequisites](#2-prerequisites)
3. [Step 1: Add `SxIL2CPP_v2` to Your Project Folder](#3-step-1-add-sxil2cpp_v2-to-your-project-folder)
4. [Step 2A: Visual Studio 2022 Setup (Step-by-Step GUI Walkthrough)](#4-step-2a-visual-studio-2022-setup-step-by-step-gui-walkthrough)
5. [Step 2B: CMake Setup (Full & Modular Targets)](#5-step-2b-cmake-setup-full--modular-targets)
6. [Step 3: Manual Platform Override in `config.h` (Optional)](#6-step-3-manual-platform-override-in-configh-optional)
7. [Step 4: Complete Minimal Working `DllMain.cpp` Starter](#7-step-4-complete-minimal-working-dllmaincpp-starter)
8. [Step 5: Verifying Your Build Locally (Mock Runtime Tests)](#8-step-5-verifying-your-build-locally-mock-runtime-tests)
9. [Step 6: Wine / Proton & Steam Deck Note](#9-step-6-wine--proton--steam-deck-note)
10. [Troubleshooting & Common Beginner Errors](#10-troubleshooting--common-beginner-errors)
11. [Next Steps & Cross-References](#11-next-steps--cross-references)

---

## 1. Overview & Supported Architectures (`x64` vs. `Win32`/`x86`)

`SxIL2CPP_v2` compiles directly into your mod DLL as a **static C++20 library** with **zero external runtime dependencies**:

- **Supported Architectures:** `x64` (64-bit, modern standard for almost all PC Unity games) and `Win32` / `x86` (32-bit, older Unity games).
- **Static Vendored Hooking Backend:** **MinHook** is vendored directly inside `third_party/minhook/` (`buffer.c`, `hook.c`, `trampoline.c`, plus `hde64.c` on `x64` or `hde32.c` on `Win32`). You do **not** need vcpkg, NuGet, or any external hooking DLL.
- **Language Standard:** **ISO C++20 (`/std:c++20`)** is required.
- **Default IL2CPP Binary (`SX_GAME_ASSEMBLY_NAME`):** `"GameAssembly.dll"`.
- **Clean Public Headers:** Including `SxIL2CPP_v2/include.h` (or any modular header such as `core.h`, `hooks.h`, `dumper.h`) **never** leaks `<Windows.h>`, `<winsock2.h>`, or MinHook headers into your translation units.

### Why Your Architecture MUST Match the Game 1:1

Windows strictly forbids loading a 32-bit DLL into a 64-bit process, or a 64-bit DLL into a 32-bit process. In addition, pointer sizes (`8` bytes vs. `4` bytes), IL2CPP struct layouts, and calling conventions differ completely between `x64` and `Win32`.

Before configuring Visual Studio or CMake, check the architecture of your target game's **`GameAssembly.dll`** (located in the game's root folder next to `<GameName>.exe`):

#### Method 1: Quick PowerShell Check (No Tools Required)

Open PowerShell in the game's installation folder and run:

```powershell
$bytes = [System.IO.File]::ReadAllBytes(".\GameAssembly.dll")
$peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
$machine  = [BitConverter]::ToUInt16($bytes, $peOffset + 4)
switch ($machine) {
    0x8664 { "x64 (64-bit) -> Build SxIL2CPP_v2 & your mod as x64" }
    0x014C { "Win32 / x86 (32-bit) -> Build SxIL2CPP_v2 & your mod as Win32" }
    default { "Other PE Machine: 0x{0:X4}" -f $machine }
}
```

#### Method 2: `dumpbin` (Developer Command Prompt / Developer PowerShell for VS 2022)

```powershell
dumpbin /headers "C:\Games\MyUnityGame\GameAssembly.dll" | findstr /i "machine"
```

- `8664 machine (x64)` → choose **`x64`** in Visual Studio or `-A x64` in CMake.
- `14C machine (x86)` → choose **`Win32`** in Visual Studio or `-A Win32` in CMake.

#### Method 3: Task Manager or Process Explorer (While the Game Is Running)

- **Windows Task Manager:** Open the **Details** tab → right-click the column header → **Select columns** → enable **Platform**. Look for your game's `.exe`: it will show `64-bit` (`x64`) or `32-bit` (`Win32`).
- **Sysinternals Process Explorer:** Hover over the game process or enable the **Image Type** column (`64-bit` vs. `32-bit`).

> **Note:** If your game folder contains `GameAssembly.dll`, it uses **IL2CPP** (supported by `SxIL2CPP_v2`). If it contains `MonoBleedingEdge\EmbedRuntime\mono-2.0-bdwgc.dll` with **no** `GameAssembly.dll`, the game uses Mono rather than IL2CPP.

---

## 2. Prerequisites

Choose **either** Visual Studio 2022 (easiest for beginners) **or** CMake + Ninja on the command line:

| Toolchain Option | Required Components | Notes |
|---|---|---|
| **Visual Studio 2022** (Recommended GUI) | **Desktop development with C++** workload<br>- MSVC **v143** C++ x64/x86 build tools<br>- Windows 10 or Windows 11 SDK (`10.0`) | Matches [`SxIL2CPP_v2.vcxproj`](../../SxIL2CPP_v2.vcxproj) (`PlatformToolset=v143`, `WindowsTargetPlatformVersion=10.0`). |
| **CMake + Ninja / MSBuild** (CLI / VS Code / CLion) | **CMake 3.20+** (minimum `3.16` in `CMakeLists.txt`), **Ninja** (optional, faster builds), and MSVC v143 Build Tools (or Visual Studio 2022) | Enables modular targets (`SxIL2CPP::Core`, `SxIL2CPP::Hooks`, etc.) and running the bundled CTest mock suite. |

### Quick Toolchain Verification

Open **Developer PowerShell for VS 2022** (from the Start Menu) and verify your tools are on `PATH`:

```powershell
cl
cmake --version
ninja --version   # optional, only needed if using -G Ninja
```

You should see `Microsoft (R) C/C++ Optimizing Compiler Version 19.3x+` (MSVC v143) and `cmake version 3.20+` (or newer).

---

## 3. Step 1: Add `SxIL2CPP_v2` to Your Project Folder

Clone or copy `SxIL2CPP_v2` directly inside your mod project directory so relative includes and project references stay portable across machines:

```text
MyUnityMod/
├── CMakeLists.txt                # Needed only if using Step 2B (CMake)
├── MyUnityMod.sln                # Created in Step 2A (Visual Studio)
├── src/
│   └── DllMain.cpp               # Your mod entry point & hooks
└── SxIL2CPP_v2/
    ├── include.h                 # Single drop-in public header
    ├── core.h                    # Modular headers (core, api, system, unity, hooks, inspector, dumper)
    ├── config.h                  # Platform & feature toggles (SX_ENABLE_*)
    ├── CMakeLists.txt            # CMake build definition
    ├── SxIL2CPP_v2.vcxproj       # Visual Studio 2022 static library project
    ├── SxIL2CPP_v2.props         # 1-click consumer property sheet
    ├── include/SxIL2CPP/...
    ├── src/...
    └── third_party/minhook/...   # Vendored static MinHook
```

Because every `SxIL2CPP_v2` public header uses relative includes only, `#include "../SxIL2CPP_v2/include.h"` (from `src/DllMain.cpp`) works even with **zero** extra `-I` include directories.

---

## 4. Step 2A: Visual Studio 2022 Setup (Step-by-Step GUI Walkthrough)

Follow these exact clicks in Visual Studio 2022 — no manual `.lib` paths required:

### 4.1 Create Your Mod DLL Project

1. Open Visual Studio 2022 → **Create a new project** → select **Dynamic-Link Library (DLL)** (C++, Windows) → click **Next**.
2. Set **Project name** to `MyUnityMod` and **Location** to your `MyUnityMod/` folder → click **Create**.
3. Copy the `SxIL2CPP_v2/` folder into your solution directory (next to `MyUnityMod.sln`).
4. *(Optional but recommended)* Disable Precompiled Headers on `MyUnityMod` so you don't need `#include "pch.h"` in every file:
   - Right-click `MyUnityMod` → **Properties** → set **Configuration** to **All Configurations** and **Platform** to **All Platforms**.
   - Go to **C/C++ → Precompiled Headers → Precompiled Header** → select **Not Using Precompiled Headers** → click **Apply**.

### 4.2 Add `SxIL2CPP_v2.vcxproj` to Your Solution

1. In **Solution Explorer**, right-click the top **Solution 'MyUnityMod'** node → **Add → Existing Project...**
2. Browse to `SxIL2CPP_v2\SxIL2CPP_v2.vcxproj` and click **Open**.
3. `SxIL2CPP_v2` now appears in your solution as a `StaticLibrary` project supporting `Debug|x64`, `Release|x64`, `Debug|Win32`, and `Release|Win32` (automatically compiling `hde64.c` on `x64` and `hde32.c` on `Win32`).

### 4.3 Link Your DLL to `SxIL2CPP_v2` via Project Reference

1. In **Solution Explorer**, right-click **`MyUnityMod`** → **Add → Reference...**
2. Check the box next to **`SxIL2CPP_v2`** and click **OK**.
3. Visual Studio now builds `SxIL2CPP_v2.lib` automatically before `MyUnityMod.dll` and links it for every matching configuration/platform.

### 4.4 Import the 1-Click `SxIL2CPP_v2.props` Property Sheet

Instead of manually typing include directories and C++20 flags, import the bundled property sheet:

1. In the top menu, open **View → Other Windows → Property Manager**.
2. Expand **`MyUnityMod`** → select **all four** configuration folders (`Debug | x64`, `Release | x64`, `Debug | Win32`, `Release | Win32`) — or right-click **`MyUnityMod`** itself to apply to all configurations at once.
3. Right-click → **Add Existing Property Sheet...** → select `SxIL2CPP_v2\SxIL2CPP_v2.props` → click **Open**.

Importing [`SxIL2CPP_v2.props`](../../SxIL2CPP_v2.props) configures all of the following automatically on your consumer project:

| Property Set by `SxIL2CPP_v2.props` | Value | Effect |
|---|---|---|
| `<LanguageStandard>` | `stdcpp20` | Enables **ISO C++20 (`/std:c++20`)**. |
| `<ConformanceMode>` | `true` | Enables strict standards conformance (`/permissive-`). |
| `<AdditionalIncludeDirectories>` | `$(MSBuildThisFileDirectory);$(MSBuildThisFileDirectory)include;...` | Allows `#include "include.h"` or `#include <SxIL2CPP/Core/Initializer.hpp>` in addition to relative paths. |
| User Macro `$(SxIL2CPPDir)` | Path to `SxIL2CPP_v2\` | Reusable MSBuild macro if you need scripts or custom steps. |

### 4.5 Verify Language Standard, Platform & Runtime Library (`/MT` vs. `/MD`)

1. **Match the Platform Toolbar:** In Visual Studio's top toolbar, select **`x64`** (for 64-bit games) or **`Win32`** (for 32-bit games), and **`Debug`** or **`Release`**.
2. **Verify C++20:** Right-click `MyUnityMod` → **Properties** → **C/C++ → Language → C++ Language Standard** should read **ISO C++20 Standard (`/std:c++20`)**.
3. **Runtime Library (`/MD` vs. `/MT`):**
   - By default, Visual Studio DLLs and `SxIL2CPP_v2.vcxproj` both use the **Multi-threaded DLL** CRT (**`/MDd`** in Debug, **`/MD`** in Release). Keep them matching!
   - If you distribute your Release mod DLL to players who might not have the latest Microsoft Visual C++ Redistributable installed, switch **C/C++ → Code Generation → Runtime Library** to **Multi-threaded (`/MT`)** in Release — **you MUST apply the exact same change to BOTH `MyUnityMod` AND `SxIL2CPP_v2`**, otherwise MSVC will emit `LNK2038`.

### 4.6 Enabling Opt-In Features (`SX_ENABLE_*`) in Visual Studio

All opt-in subsystems (`SX_ENABLE_DEVBRIDGE`, `SX_ENABLE_PROFILES`, `SX_ENABLE_CRASHGUARD`, `SX_ENABLE_BINARY_ANALYSIS`, `SX_ENABLE_COROUTINES`, `SX_ENABLE_TRACER`, `SX_ENABLE_WATCH`) default to `0` in [`config.h`](../../config.h) and compile to zero-overhead no-op stubs.

In Visual Studio, `SxIL2CPP_v2.vcxproj` already includes all `.cpp` files for those subsystems guarded by `#if SX_ENABLE_*`. To turn one on:

- **Recommended (Zero Mismatch Risk):** Edit `SxIL2CPP_v2/config.h` directly (e.g., change `#define SX_ENABLE_PROFILES 0` to `1`). Both `SxIL2CPP_v2` and `MyUnityMod` immediately see the identical macro value.
- **Alternative (Preprocessor Definitions):** If you add `SX_ENABLE_CRASHGUARD=1` under **C/C++ → Preprocessor → Preprocessor Definitions**, add it to **both** `SxIL2CPP_v2` and `MyUnityMod`.

> **Winsock Auto-Link:** When `SX_ENABLE_DEVBRIDGE == 1`, `src/DevBridge/DevBridge.cpp` automatically links `ws2_32.lib` on MSVC via `#pragma comment(lib, "ws2_32.lib")` — no manual linker entry needed.

---

## 5. Step 2B: CMake Setup (Full & Modular Targets)

CMake is ideal if you prefer command-line builds, VS Code, CLion, CI pipelines, or **lean modular linking**.

### Available CMake Targets in `SxIL2CPP_v2`

| CMake Target | Built When | What It Contains |
|---|---|---|
| `SxIL2CPP::SxIL2CPP_v2` *(alias for `SxIL2CPP_v2`)* | Always | **Full umbrella library** — links `Core`, `Hooks`, `Inspector`, plus every enabled optional/opt-in target below. |
| `SxIL2CPP::Core` | Always | `Platform/*`, `Core/*` (+ `Profile` if `SX_ENABLE_PROFILES=ON`), `Memory/Patch`, `API/*`, `System/*`, `Unity/*` (+ `Coroutine` if `SX_ENABLE_COROUTINES=ON`), and zero-dep `VTableHook`. |
| `SxIL2CPP::Hooks` | Always (`SX_ENABLE_HOOKS` controls MinHook) | `Quiescence`, `Hook`, `HookHub`, `SmartRouter` + vendored static **MinHook** (`hde64.c` or `hde32.c`). |
| `SxIL2CPP::Inspector` | Always | `ObjectInspector`, `ObjectScanner`. |
| `SxIL2CPP::Dumper` | `SX_ENABLE_DUMPER=ON` (default) | **100% standalone** runtime dumpers (`Normal`, `Advanced`, `Json`, `DumperPipeline`) — zero dependency on `Core` or `API`! |
| `SxIL2CPP::Binary` | `SX_ENABLE_BINARY_ANALYSIS=ON` | `ImageView`, `Pattern`, `XRefEngine`, `GlobalMetadata`, `ExportRecovery`. |
| `SxIL2CPP::Tracer` | `SX_ENABLE_TRACER=ON` | Zero-HW-slot managed call tracer & Perfetto exporter. |
| `SxIL2CPP::Watch` | `SX_ENABLE_WATCH=ON` | Field diff watcher & write-trap attribution. |
| `SxIL2CPP::CrashGuard` | `SX_ENABLE_CRASHGUARD=ON` | Crash diagnostics handler & report generator. |
| `SxIL2CPP::DevBridge` | `SX_ENABLE_DEVBRIDGE=ON` | Dev-only HTTP/WebSocket live explorer (transitively links `ws2_32`). |

### Copy-Paste `MyUnityMod/CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyUnityMod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- Optional: Enable opt-in SxIL2CPP_v2 modules BEFORE add_subdirectory() ---
# (All opt-in modules default to OFF -> zero-overhead inline no-op stubs)
# set(SX_ENABLE_PROFILES        ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_CRASHGUARD      ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_BINARY_ANALYSIS ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_COROUTINES      ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_TRACER          ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_WATCH           ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_DEVBRIDGE       ON CACHE BOOL "" FORCE) # DEV ONLY - never ship in Release!

add_subdirectory(SxIL2CPP_v2)

add_library(MyUnityMod SHARED
    src/DllMain.cpp
)

# Option 1 (Easiest): Link the full umbrella target
target_link_libraries(MyUnityMod PRIVATE SxIL2CPP::SxIL2CPP_v2)

# Option 2 (Lean modular build): Link only the subsystems you use
# target_link_libraries(MyUnityMod PRIVATE
#     SxIL2CPP::Core
#     SxIL2CPP::Hooks
#     # SxIL2CPP::Inspector
#     # SxIL2CPP::Dumper
# )
```

### Configure & Build Commands (`x64` vs. `Win32`)

Run from your `MyUnityMod/` folder:

```powershell
# --- 64-bit Unity game (x64) ---
cmake -S . -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release
# Output: build-x64\Release\MyUnityMod.dll

# --- 32-bit Unity game (Win32 / x86) ---
cmake -S . -B build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build-x86 --config Release
# Output: build-x86\Release\MyUnityMod.dll
```

Enabling opt-in modules directly from the command line (great for Debug builds):

```powershell
cmake -S . -B build-x64-dev -G "Visual Studio 17 2022" -A x64 `
    -DSX_ENABLE_DEVBRIDGE=ON `
    -DSX_ENABLE_CRASHGUARD=ON `
    -DSX_ENABLE_PROFILES=ON `
    -DSX_ENABLE_TRACER=ON `
    -DSX_ENABLE_WATCH=ON
cmake --build build-x64-dev --config Debug
```

*(Using Ninja from **x64 Native Tools Command Prompt for VS 2022**):*

```powershell
cmake -S . -B build-ninja -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-ninja
```

---

## 6. Step 3: Manual Platform Override in `config.h` (Optional)

By default, [`config.h`](../../config.h) sets `#define SX_AUTO_DETECT_PLATFORM 1` and detects Windows + CPU architecture automatically from MSVC/Clang-cl predefined macros (`_WIN32` / `_WIN64` and `_M_X64` / `_M_AMD64` / `_M_IX86`). **You normally do not need to touch these macros.**

If you use a custom cross-compiler or want to pin the target explicitly, set `SX_AUTO_DETECT_PLATFORM` to `0` and define **exactly one** `SX_PLATFORM_*` macro and **exactly one** `SX_ARCH_*` macro (either in `config.h` or via compiler `/D` flags):

```cpp
// In SxIL2CPP_v2/config.h (or via /D compiler flags):
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_WINDOWS     1
#define SX_ARCH_X64             1   // Or use #define SX_ARCH_X86 1 for 32-bit Win32 builds
```

> **Important Preprocessor Rule:** `config.h` normalizes every unset `SX_PLATFORM_*` and `SX_ARCH_*` macro to `0`. Always write `#if SX_PLATFORM_WINDOWS` or `if constexpr (Sx::Platform::IsWindows)` — **never** `#ifdef SX_PLATFORM_WINDOWS` (which is always true!).

---

## 7. Step 4: Complete Minimal Working `DllMain.cpp` Starter

### CRITICAL Windows Rule: NEVER Call `Sx::Init()` Directly Inside `DllMain`!

While Windows is executing your `DllMain`, `ntdll.dll` holds a process-wide mutex called the **OS Loader Lock**. While you are inside `DllMain`:

- Calling blocking `Sx::Init()` (which polls or waits for `GameAssembly.dll` to load and initialize) **deadlocks the game permanently** because the game's main thread needs the same Loader Lock to load `GameAssembly.dll`!
- Calling `LoadLibrary`, `std::thread::join()`, or waiting on synchronization primitives inside `DllMain` also risks Loader Lock deadlocks.

**The Safe Pattern:**

1. Inside `DllMain(DLL_PROCESS_ATTACH)`, call `DisableThreadLibraryCalls(hModule)` and immediately launch a background worker thread with `CreateThread` (or use `Sx::InitAsync`, which uses Windows's event-driven `LdrRegisterDllNotification` and executes your callback on a worker thread **outside** the Loader Lock).
2. Inside the worker thread, run `Sx::Init(...)`, inspect classes/fields/methods, install hooks via `Sx::Hook::SmartRouter`, and cleanly call `Sx::Shutdown()` before unloading with `FreeLibraryAndExitThread`.

### Copy-Paste `src/DllMain.cpp`

```cpp
// Include SxIL2CPP_v2 BEFORE or AFTER <Windows.h> — SxIL2CPP_v2 never leaks OS headers.
#include "../SxIL2CPP_v2/include.h"

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif
#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace {

HMODULE                        g_selfModule   = nullptr;
std::atomic<bool>              g_stopFlag{false};
Sx::Hook::SmartHookHandle      g_takeDamageHook;
uint32_t                       g_fileSinkToken = 0;
FILE*                          g_logFile       = nullptr;

// Optional file log sink (runs alongside default OutputDebugStringA + stderr sink)
void FileLogSink(Sx::Log::Level   level,
                 std::string_view tag,
                 std::string_view message,
                 void*            userData) {
    auto* f = static_cast<FILE*>(userData);
    if (!f) return;
    std::fprintf(f, "[L%u][%.*s] %.*s\n",
                 static_cast<unsigned>(level),
                 static_cast<int>(tag.size()), tag.data() ? tag.data() : "",
                 static_cast<int>(message.size()), message.data() ? message.data() : "");
    std::fflush(f);
}

// Example hook signature for an instance C# method:
//   void PlayerController.TakeDamage(float amount)
// Note: Every IL2CPP managed method receives a hidden trailing `const MethodInfo*`.
using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);

void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx,
                  Il2CppObject*                         self,
                  float                                 amount,
                  const MethodInfo*                     mi) {
    SX_LOG_INFO("MyMod", "TakeDamage intercepted (amount=%.2f -> halved to %.2f)",
                amount, amount * 0.5f);

    // Replace the default call with our modified argument
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi);
}

DWORD WINAPI ModMainThread(LPVOID /*param*/) {
    // 1. Optional: Attach a live debug console window so stderr logs are visible immediately.
    //    Default Sx::Log on Windows writes to both OutputDebugStringA (DebugView/VS) AND stderr.
    FILE* conOut = nullptr;
    FILE* conErr = nullptr;
    const bool hasConsole = (::AllocConsole() != FALSE);
    if (hasConsole) {
        ::SetConsoleTitleA("MyUnityMod — SxIL2CPP_v2 Console");
        freopen_s(&conOut, "CONOUT$", "w", stdout);
        freopen_s(&conErr, "CONOUT$", "w", stderr);
    }

    Sx::Log::SetLevel(Sx::Log::Level::Debug);

    // 2. Open a persistent log file under Sx::Platform::Paths::WritableDir()
    //    (%LOCALAPPDATA%\SxIL2CPP on Windows)
    const std::string dataDir = Sx::Platform::Paths::WritableDir();
    if (Sx::Platform::Paths::EnsureDir(dataDir)) {
        const std::string logPath = Sx::Platform::Paths::Join(dataDir, "mymod.log");
        if (fopen_s(&g_logFile, logPath.c_str(), "a") == 0 && g_logFile) {
            g_fileSinkToken = Sx::Log::AddSink(&FileLogSink, g_logFile);
        }
    }

    SX_LOG_INFO("MyMod", "Environment: %s", Sx::Platform::Env::Summary().c_str());
    SX_LOG_INFO("MyMod", "WritableDir: %s", dataDir.c_str());
    if (Sx::Platform::Env::IsWineOrProton()) {
        SX_LOG_INFO("MyMod", "Running under Wine/Proton (SteamDeck=%d)",
                    Sx::Platform::Env::IsSteamDeck() ? 1 : 0);
    }

    // 3. Safely wait for GameAssembly.dll & il2cpp_domain_get() OUTSIDE DllMain's Loader Lock.
    //    (Alternatively, call Sx::InitAsync(opts, callback) directly from DllMain for
    //    event-driven LdrRegisterDllNotification startup.)
    Sx::InitOptions opts{};
    opts.moduleName = "GameAssembly.dll"; // Default on Windows (SX_GAME_ASSEMBLY_NAME)
    opts.timeoutMs  = 30000;              // Wait up to 30 seconds for slow game startups

    const Sx::InitResult initRes = Sx::Init(opts);
    if (initRes != Sx::InitResult::Ok && initRes != Sx::InitResult::AlreadyInitialized) {
        SX_LOG_ERROR("MyMod", "Sx::Init failed (code=%u).", static_cast<unsigned>(initRes));
    } else {
        // Ensure this native worker thread is attached to the IL2CPP GC domain
        Sx::ThreadGuard threadGuard;

        SX_LOG_INFO("MyMod", "Initialized! GameAssembly base=0x%llx | buildId=%s | backend=%u",
                    static_cast<unsigned long long>(Sx::ModuleBase()),
                    Sx::Platform::Env::ModuleBuildId(Sx::Module()).c_str(),
                    static_cast<unsigned>(Sx::Hook::ActiveBackend()));

        // 4. Sample class lookup & SmartRouter hook
        //    Replace "PlayerController" / "TakeDamage" with a real class/method from your game!
        Sx::Image gameImage = Sx::Image::AssemblyCSharp();
        if (gameImage) {
            SX_LOG_INFO("MyMod", "Assembly-CSharp loaded (%zu classes).", gameImage.ClassCount());

            if (Sx::Class playerCls = gameImage.Class("PlayerController")) {
                if (Sx::Method takeDmg = playerCls.Method("TakeDamage", /*argCount=*/1)) {
                    g_takeDamageHook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(
                        takeDmg, &OnTakeDamage);

                    if (g_takeDamageHook) {
                        SX_LOG_INFO("MyMod", "Hooked PlayerController.TakeDamage via tier '%s'.",
                                    Sx::Hook::HookTierName(g_takeDamageHook.ActiveTier()));
                    } else {
                        SX_LOG_WARN("MyMod", "Hook install failed (status=%u).",
                                    static_cast<unsigned>(g_takeDamageHook.GetStatus()));
                    }
                }
            }
        }

        // 5. Stay alive until the user presses END (for hot-unload during development)
        SX_LOG_INFO("MyMod", "Mod active! Press [END] to unhook and unload cleanly.");
        while (!g_stopFlag.load(std::memory_order_acquire)) {
            if (::GetAsyncKeyState(VK_END) & 1) {
                break;
            }
            ::Sleep(100);
        }

        // 6. Clean teardown: remove hooks (drains Quiescence safely) and shut down SxIL2CPP
        g_takeDamageHook.Reset();
        Sx::Shutdown();
    }

    if (g_fileSinkToken != 0) {
        Sx::Log::RemoveSink(g_fileSinkToken);
        g_fileSinkToken = 0;
    }
    if (g_logFile) {
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    if (hasConsole) {
        if (conOut) std::fclose(conOut);
        if (conErr) std::fclose(conErr);
        ::FreeConsole();
    }

    // Safely detach and exit this thread without racing DllMain
    ::FreeLibraryAndExitThread(g_selfModule, 0);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ulReasonForCall, LPVOID /*lpReserved*/) {
    if (ulReasonForCall == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        ::DisableThreadLibraryCalls(hModule);

        HANDLE hThread = ::CreateThread(nullptr, 0, &ModMainThread, nullptr, 0, nullptr);
        if (hThread) {
            ::CloseHandle(hThread);
        }
    } else if (ulReasonForCall == DLL_PROCESS_DETACH) {
        g_stopFlag.store(true, std::memory_order_release);
        // NOTE: Never block or join threads inside DllMain(DLL_PROCESS_DETACH).
    }
    return TRUE;
}
```

> **Tip — Event-Driven `Sx::InitAsync` Alternative:** If you don't want to manage your own startup thread at all, you can call `Sx::InitAsync(opts, &OnSxReady, nullptr)` directly from `DllMain(DLL_PROCESS_ATTACH)`. `InitAsync` registers `LdrRegisterDllNotification`, returns immediately without blocking the Loader Lock, and invokes `OnSxReady(Sx::InitResult, void*)` on a background thread once `GameAssembly.dll` and its IL2CPP domain are ready.

---

## 8. Step 5: Verifying Your Build Locally (Mock Runtime Tests)

Before injecting into a real Unity game, verify your Windows toolchain and `SxIL2CPP_v2` build against the bundled portable mock IL2CPP runtime (**`MockGameAssembly`**, **`MockGameAssemblyObf`**, and **`SxIL2CPP_v2_Tests`**).

Run from the **`SxIL2CPP_v2/`** directory:

```powershell
# Configure with mock tests, header-hygiene gate, and warnings-as-errors
cmake -S . -B build_test -G "Visual Studio 17 2022" -A x64 `
    -DSX_BUILD_TESTS=ON `
    -DSX_HEADER_HYGIENE_TESTS=ON `
    -DSX_WARNINGS_AS_ERRORS=ON

# Build MockGameAssembly, MockGameAssemblyObf, SxIL2CPP_v2_Tests, and header-hygiene TUs
cmake --build build_test --config Release

# Run all 4 Unity ABI test profiles via CTest
ctest --test-dir build_test -C Release --output-on-failure
```

CTest executes `SxIL2CPP_v2_Tests` across four simulated Unity runtimes:

| CTest Case (`SX_MOCK_PROFILE`) | What It Verifies |
|---|---|
| `SxIL2CPP_v2_Tests_default` | Modern Unity 2021.2+ IL2CPP exports, CoreFX `Nullable`, `SmartRouter`, MinHook, `Dumper`, `Inspector`. |
| `SxIL2CPP_v2_Tests_unity2022_corefx` | Unity 2022.x CoreFX `List`/`Dictionary`/`Delegate` runtime layouts. |
| `SxIL2CPP_v2_Tests_unity2019_mono` | Unity 2019 Mono 4-word `MethodInfo`, static method dummy `this`, Mono `Nullable`/`Dictionary`. |
| `SxIL2CPP_v2_Tests_unity6_obfuscated` | Unity 6 96-byte `MethodInfo` slab, `FindObjectsByType`, and obfuscated `game_il2cpp_*_wasting_your_life` exports (`MockGameAssemblyObf`). |

> You can also test 32-bit builds by replacing `-A x64` with `-A Win32` and `-B build_test_x86`.

---

## 9. Step 6: Wine / Proton & Steam Deck Note

A very common beginner mistake on Linux desktops and **Steam Deck** is compiling a Linux `.so` for a Steam game that is actually a **Windows game running under Steam Proton**.

- **Rule of Thumb:** Check the game's folder. If it contains **`GameAssembly.dll`** (a Windows PE file), Proton is running the Windows build inside Wine. You **MUST** compile a **Windows `.dll`** using this Windows guide — **NOT** a Linux `.so`! (Only use [Linux.md](Linux.md) when the game ships native Linux ELF binaries like `<Game>.x86_64` and `GameAssembly.so`.)
- **Loading Your Windows DLL Under Steam / Proton:** The cleanest non-injector way under Wine/Proton is a **proxy DLL** (for example, naming your loader/proxy `version.dll`, `winhttp.dll`, or `dxgi.dll` in the game folder) and adding a Steam Launch Option so Wine prefers your local DLL before falling back to its builtin copy:

  ```text
  WINEDLLOVERRIDES="version=n,b" %command%
  ```

  (`n,b` = load **n**ative local DLL first, then **b**uiltin Wine fallback.)
- **Runtime Detection & Writable Paths:** `SxIL2CPP_v2` detects Wine/Proton (`ntdll!wine_get_version` / `wine_get_build_id`) and Steam Deck (`SteamDeck=1`) automatically via `Sx::Platform::Env::IsWineOrProton()` and `Sx::Platform::Env::IsSteamDeck()`. `Sx::Platform::Paths::WritableDir()` resolves cleanly inside the game's Proton prefix (`...\pfx\drive_c\users\steamuser\AppData\Local\SxIL2CPP`).

---

## 10. Troubleshooting & Common Beginner Errors

| Symptom / Error | Root Cause | Exact Fix |
|---|---|---|
| **`LNK2019` / `LNK2001: unresolved external symbol`** | Your DLL project is not linked to `SxIL2CPP_v2`, or an opt-in macro (`SX_ENABLE_PROFILES`, `SX_ENABLE_DEVBRIDGE`, etc.) was defined on your DLL but **not** on `SxIL2CPP_v2` (or you linked `SxIL2CPP::Core` without `SxIL2CPP::Hooks` / `SxIL2CPP::Dumper`). | In VS: **Add → Reference → `SxIL2CPP_v2`**, and edit `config.h` directly so both projects share identical `SX_ENABLE_*` values. In CMake: link `SxIL2CPP::SxIL2CPP_v2` or add the missing modular target (`SxIL2CPP::Hooks`, etc.). |
| **Syntax errors on `concept`, `requires`, `<span>`, or `__VA_OPT__`** | Compiler is still on C++14 or C++17 instead of C++20. | Import `SxIL2CPP_v2.props`, or set **C/C++ → Language → C++ Language Standard → ISO C++20 (`/std:c++20`)**. In CMake, set `CMAKE_CXX_STANDARD 20`. |
| **`LNK1112: module machine type 'x64' conflicts with target machine type 'x86'`** OR injector fails with **Error `193` (`ERROR_BAD_EXE_FORMAT`)** | `x64` vs. `Win32` architecture mismatch between `SxIL2CPP_v2`, your mod DLL, and `GameAssembly.dll`. | Check `GameAssembly.dll` using [Section 1](#1-overview--supported-architectures-x64-vs-win32x86), then build **both** `SxIL2CPP_v2` and `MyUnityMod` for the exact same platform (`x64` or `Win32`). |
| **Game freezes / black-screens immediately on injection (Loader Lock deadlock)** | You called `Sx::Init()`, `WaitForModule()`, `LoadLibrary`, or `thread::join()` directly inside `DllMain`. | Never block inside `DllMain`. Spawn a worker thread with `CreateThread` (as shown in [Step 4](#7-step-4-complete-minimal-working-dllmaincpp-starter)) or call non-blocking `Sx::InitAsync(...)`. |
| **`Sx::Init()` returns `InitResult::ModuleNotFound` or `DomainUnavailable`** | You injected very early before Unity loaded `GameAssembly.dll` (or before `il2cpp_init` finished), and `timeoutMs` expired — or the game is Mono, not IL2CPP. | Increase `opts.timeoutMs` (e.g., `30000` ms) or use `Sx::InitAsync` (`timeoutMs = 0` watches indefinitely via `LdrRegisterDllNotification`). Verify `GameAssembly.dll` exists in the game folder. |
| **`LNK2038: mismatch detected for 'RuntimeLibrary'`** | One project uses `/MD` (or `/MDd`) while the other uses `/MT` (or `/MTd`). | Set **C/C++ → Code Generation → Runtime Library** to the exact same value on **both** `SxIL2CPP_v2` and `MyUnityMod` (for the active Debug/Release configuration). |
| **Windows Defender / Anti-Virus quarantines your newly built `.dll`** | Unsigned DLLs containing inline-hooking code (MinHook) or injection helpers frequently trigger heuristic false positives during local development. | Add an exclusion in **Windows Security → Virus & threat protection → Exclusions** for your local development `build\` folder only. Never disable real-time protection globally. |

---

## 11. Next Steps & Cross-References

- **Sibling OS Setup Guides:** [Linux Setup Guide](Linux.md) · [Android Setup Guide](Android.md) · [iOS Setup Guide](iOS.md)
- **Core & Platform Docs:** [Platforms.md](../Platforms.md) · [GettingStarted.md](../GettingStarted.md) · [Hooking.md](../Hooking.md) · [APIReference.md](../APIReference.md)
- **Architecture Deep-Dive:** [Cross-Platform Architecture](../../obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md)
