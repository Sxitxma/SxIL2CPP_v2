# Linux Setup Guide (`x86_64` & `aarch64`)

A complete, step-by-step guide to building, loading, and debugging your first **`SxIL2CPP_v2`** C++20 shared library (`.so`) for **native Linux Unity IL2CPP games** (`x86_64` and `aarch64`/ARM64) — including fast prebuilt Dobby caching, safe `LD_PRELOAD` initialization, Steam Runtime tips, and local `DevBridge` debugging.

> **Navigation:** [Platforms Overview](../Platforms.md) · [Getting Started & Core](../GettingStarted.md) · [Hooking Reference](../Hooking.md) · [API Reference](../APIReference.md) · [DevBridge & Tooling](../DevBridgeAndTooling.md) · **Other OS Guides:** [Windows](Windows.md) · [Android](Android.md) · [iOS](iOS.md)

---

## Table of Contents

1. [Overview & Supported Architectures (`x86_64` & `aarch64`/ARM64)](#1-overview--supported-architectures-x86_64--aarch64arm64)
2. [Prerequisites](#2-prerequisites)
3. [Step 1: Add `SxIL2CPP_v2` to Your Project Folder](#3-step-1-add-sxil2cpp_v2-to-your-project-folder)
4. [Step 2: CMake Setup (Full & Modular Targets)](#4-step-2-cmake-setup-full--modular-targets)
5. [Step 3: Speed Up Clean Rebuilds — Prebuilding Static `libdobby.a` Once](#5-step-3-speed-up-clean-rebuilds--prebuilding-static-libdobbya-once)
6. [Step 4: Manual Platform Override in `config.h` (Optional)](#6-step-4-manual-platform-override-in-configh-optional)
7. [Step 5: Complete Minimal Working `entry.cpp` (`__attribute__((constructor))`)](#7-step-5-complete-minimal-working-entrycpp-__attribute__constructor)
8. [Step 6: Loading & Testing Your `.so` in a Native Linux Unity Game](#8-step-6-loading--testing-your-so-in-a-native-linux-unity-game)
9. [Step 7: Optional Local Debugging (`DevBridge`, `Tracer`, `CrashGuard`)](#9-step-7-optional-local-debugging-devbridge-tracer-crashguard)
10. [Troubleshooting & Common Beginner Errors](#10-troubleshooting--common-beginner-errors)
11. [Next Steps & Cross-References](#11-next-steps--cross-references)

---

## 1. Overview & Supported Architectures (`x86_64` & `aarch64`/ARM64)

`SxIL2CPP_v2` builds cleanly as a static **C++20** archive that links directly into your Linux `.so` mod with **zero external runtime packages**:

- **Supported Architectures:** `x86_64` (standard Linux desktops, laptops, Steam Deck native builds) and `aarch64` / ARM64 (Raspberry Pi 64-bit, ARM Linux SBCs, ARM64 servers).
- **Static Vendored Hooking Backend:** **Dobby** (`third_party/dobby/`, target `dobby_static`) is vendored directly in the repository and linked statically into `SxIL2CPP::Hooks` — no `apt install` of any hooking library needed.
- **Language Standard:** **ISO C++20 (`-std=c++20`)** is required (GCC 11+ or Clang 14+).
- **Transitive System Libraries:** `SxIL2CPP::Core` automatically links `dl` and `pthread` (`PUBLIC`), and `SxIL2CPP::Dumper` links `dl`.

### Native Linux Unity Game vs. Windows Game on Steam Proton

> **STOP & CHECK FIRST!** Before building a Linux `.so`, inspect your target game's installation folder:
>
> - **Native Linux Unity IL2CPP Game (Use THIS guide):** Ships a Linux ELF executable (e.g., `Game.x86_64`) alongside **`GameAssembly.so`** (or `libil2cpp.so`).
> - **Windows Unity Game running under Steam Proton / Wine (Use [`Windows.md`](Windows.md) instead!):** Ships `Game.exe` and **`GameAssembly.dll`** (Windows PE binaries). Even though you are playing on Linux or Steam Deck, Proton runs Windows binaries — a Linux `.so` **cannot** hook `GameAssembly.dll`.

### Important Note on `GameAssembly.so` vs. `libil2cpp.so`

In [`config.h`](../../config.h), `SX_GAME_ASSEMBLY_NAME` defaults to **`"libil2cpp.so"`** on both Android and Linux, whereas most desktop Unity Linux Standalone IL2CPP builds name their runtime **`GameAssembly.so`**.

Check the exact filename in your game folder (`ls -la /path/to/game/`):
- If the game ships **`GameAssembly.so`**, pass `opts.moduleName = "GameAssembly.so"` to `Sx::InitAsync(...)` / `Sx::Init(...)` (shown in [Step 5](#7-step-5-complete-minimal-working-entrycpp-__attribute__constructor)), **or** define `-DSX_GAME_ASSEMBLY_NAME=\"GameAssembly.so\"` in your CMake target.
- If the game ships **`libil2cpp.so`**, the default `SX_GAME_ASSEMBLY_NAME` works out of the box.

---

## 2. Prerequisites

Install **GCC 11+** (or **Clang 14+**), **CMake 3.20+** (minimum `3.16` in `CMakeLists.txt`), **Ninja**, and **Python 3** (3.10+ if you want to use `tools/sx_cli.py`).

### Debian / Ubuntu (22.04+)

```bash
sudo apt update
sudo apt install -y build-essential g++ cmake ninja-build python3 file

# Optional: Only if cross-compiling aarch64 mods from an x86_64 PC
sudo apt install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
```

### Fedora / RHEL

```bash
sudo dnf install -y gcc gcc-c++ cmake ninja-build python3 file

# Optional: Clang alternative
sudo dnf install -y clang lld
```

### Arch Linux / Manjaro / SteamOS Dev

```bash
sudo pacman -S --needed base-devel gcc cmake ninja python file

# Optional: Only if cross-compiling aarch64 mods from an x86_64 PC
sudo pacman -S --needed aarch64-linux-gnu-gcc
```

### Verify Your Toolchain & Target Game Architecture

```bash
g++ --version        # Must be GCC 11.0+ (or clang++ --version >= 14.0)
cmake --version      # Recommended 3.20+
ninja --version
python3 --version

# Inspect your target Unity game's architecture and binary format
file /path/to/game/GameAssembly.so
```

Expected output examples:
- `ELF 64-bit LSB shared object, x86-64, ...` → build for **`x86_64`**.
- `ELF 64-bit LSB shared object, ARM aarch64, ...` → build for **`aarch64`**.
- `PE32+ executable (DLL) ... x86-64, for MS Windows` → that is a Windows game (under Proton); follow [`Windows.md`](Windows.md) instead!

---

## 3. Step 1: Add `SxIL2CPP_v2` to Your Project Folder

Place `SxIL2CPP_v2/` cleanly inside your project directory:

```text
MyLinuxMod/
├── CMakeLists.txt                # Build script (Step 2)
├── src/
│   └── entry.cpp                 # Constructor/destructor & hooks (Step 5)
└── SxIL2CPP_v2/
    ├── include.h                 # Single drop-in public header
    ├── core.h                    # Modular headers (core, api, system, unity, hooks, inspector, dumper)
    ├── config.h                  # Platform & feature toggles (SX_ENABLE_*)
    ├── CMakeLists.txt            # CMake build definition
    ├── scripts/
    │   └── prebuild_dobby.sh     # Prebuild libdobby.a cache helper (Step 3)
    ├── tools/
    │   └── sx_cli.py             # Zero-pip CLI (diff, sdkgen, export, connect)
    ├── include/SxIL2CPP/...
    ├── src/...
    └── third_party/dobby/...     # Vendored static Dobby
```

---

## 4. Step 2: CMake Setup (Full & Modular Targets)

Every `.o` linked into a Linux shared library (`.so`) **must** be compiled with Position-Independent Code (`-fPIC`). `SxIL2CPP_v2` already sets `POSITION_INDEPENDENT_CODE ON` on its own targets; setting `CMAKE_POSITION_INDEPENDENT_CODE ON` globally ensures your project and any helper libraries follow the same rule.

### Copy-Paste `MyLinuxMod/CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyLinuxMod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Required so static archives (SxIL2CPP + Dobby) link cleanly into a .so
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# --- Optional: Enable opt-in modules BEFORE add_subdirectory() ---
# (All opt-in modules default to OFF -> zero-overhead inline no-op stubs)
# set(SX_ENABLE_PROFILES        ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_CRASHGUARD      ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_BINARY_ANALYSIS ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_COROUTINES      ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_TRACER          ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_WATCH           ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_DEVBRIDGE       ON CACHE BOOL "" FORCE) # DEV ONLY - never ship in Release!

add_subdirectory(SxIL2CPP_v2)

add_library(MyLinuxMod SHARED
    src/entry.cpp
)

# Option 1 (Easiest): Link the full umbrella target
# (Transitively links -ldl and -lpthread on Linux!)
target_link_libraries(MyLinuxMod PRIVATE SxIL2CPP::SxIL2CPP_v2)

# Option 2 (Lean modular build): Link only the subsystems you need
# target_link_libraries(MyLinuxMod PRIVATE
#     SxIL2CPP::Core       # Platform + Core + API + System + Unity + VTableHook (+ dl, pthread)
#     SxIL2CPP::Hooks      # Quiescence + Hook + HookHub + SmartRouter + static Dobby
#     # SxIL2CPP::Inspector
#     # SxIL2CPP::Dumper   # 100% standalone dumper (links dl)
# )

# Symbol visibility hygiene: hide internal C++ symbols so they never collide with
# the game's or Steam Runtime's own symbols.
target_compile_options(MyLinuxMod PRIVATE
    -fPIC
    -fvisibility=hidden
    -fvisibility-inlines-hidden
)

# Optional: Uncomment if targeting older Steam Soldier/Sniper runtimes whose
# bundled libstdc++.so.6 is older than your host GCC's GLIBCXX version.
# target_link_options(MyLinuxMod PRIVATE -static-libstdc++ -static-libgcc)
```

### Configure & Build for Native `x86_64`

```bash
# Release build (with Ninja; omit -G Ninja to use GNU Make)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Output: build/libMyLinuxMod.so
```

### Configure & Cross-Compile for `aarch64` (from an `x86_64` PC)

```bash
cmake -S . -B build-aarch64 -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
    -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
    -DCMAKE_ASM_COMPILER=aarch64-linux-gnu-gcc

cmake --build build-aarch64 -j

# Output: build-aarch64/libMyLinuxMod.so
```

> **Tip — Verify Locally with Mock Tests:** You can also run `SxIL2CPP_v2`'s bundled 4-profile mock runtime test suite directly on Linux before touching a real game:
>
> ```bash
> cmake -S SxIL2CPP_v2 -B build_sx_tests -G Ninja \
>     -DCMAKE_BUILD_TYPE=Release \
>     -DSX_BUILD_TESTS=ON \
>     -DSX_HEADER_HYGIENE_TESTS=ON \
>     -DSX_WARNINGS_AS_ERRORS=ON
> cmake --build build_sx_tests -j
> ctest --test-dir build_sx_tests --output-on-failure
> ```

---

## 5. Step 3: Speed Up Clean Rebuilds — Prebuilding Static `libdobby.a` Once

Building vendored Dobby from source (`third_party/dobby/`) takes extra time whenever you wipe your `build/` folder. `SxIL2CPP_v2` includes [`scripts/prebuild_dobby.sh`](../../scripts/prebuild_dobby.sh) to compile static `libdobby.a` **once** per architecture and reuse it via **`-DSX_DOBBY_PREBUILT_DIR`**.

### 5.1 Prebuild `libdobby.a`

From your `MyLinuxMod/` directory:

```bash
# Host architecture only (e.g., x86_64)
./SxIL2CPP_v2/scripts/prebuild_dobby.sh \
    --target linux \
    --arches "x86_64" \
    --out ./dobby_prebuilt

# Or both x86_64 and aarch64 in one command (requires aarch64-linux-gnu-g++ installed)
./SxIL2CPP_v2/scripts/prebuild_dobby.sh \
    --target linux \
    --arches "x86_64 aarch64" \
    --out ./dobby_prebuilt
```

The script automatically enables `-DCMAKE_POSITION_INDEPENDENT_CODE=ON`, uses Ninja if installed, and writes:

```text
dobby_prebuilt/
├── x86_64/
│   └── libdobby.a
└── aarch64/
    └── libdobby.a
```

### 5.2 Pass `-DSX_DOBBY_PREBUILT_DIR` to CMake

```bash
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt"
cmake --build build -j
```

CMake automatically selects `${SX_DOBBY_PREBUILT_DIR}/${CMAKE_SYSTEM_PROCESSOR}/libdobby.a` (printing `[SxIL2CPP_v2] Using prebuilt Dobby: ...`) and completely skips compiling `third_party/dobby`.

---

## 6. Step 4: Manual Platform Override in `config.h` (Optional)

By default, [`config.h`](../../config.h) defines `#define SX_AUTO_DETECT_PLATFORM 1` and auto-detects Linux (`__linux__`) and CPU architecture (`__x86_64__` or `__aarch64__`).

If you ever need to pin the target manually (for example, in a custom cross-compilation environment), set `SX_AUTO_DETECT_PLATFORM 0` and define **exactly one** platform macro and **exactly one** architecture macro:

```cpp
// In SxIL2CPP_v2/config.h (or via -D flags):
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_LINUX       1
#define SX_ARCH_X64             1   // Or #define SX_ARCH_ARM64 1 for aarch64

// Optional: Change the default Linux module name from "libil2cpp.so" to "GameAssembly.so"
#define SX_GAME_ASSEMBLY_NAME   "GameAssembly.so"
```

> **Important Preprocessor Rule:** Always write `#if SX_PLATFORM_LINUX` or `if constexpr (Sx::Platform::IsLinux)` — **never** `#ifdef SX_PLATFORM_LINUX`, because `config.h` normalizes unset platform macros to `0`.

---

## 7. Step 5: Complete Minimal Working `entry.cpp` (`__attribute__((constructor))`)

### CRITICAL Linux Rule: NEVER Block Inside `__attribute__((constructor))`!

When your `.so` is loaded via `LD_PRELOAD` or `dlopen()`, glibc's dynamic linker (`ld.so`) executes `__attribute__((constructor))` functions **while holding the internal dynamic loader lock** — and **before** `main()` has even started or loaded `GameAssembly.so`!

If you call blocking `Sx::Init()` inside your constructor:
1. The game's `main()` never starts (so `GameAssembly.so` is never loaded).
2. Calling `dlopen` / `dl_iterate_phdr` while waiting can deadlock `ld.so`.

**The Safe Pattern:**
1. Inside `__attribute__((constructor))`, skip non-game wrapper processes (such as `/bin/sh` or `bash`, which inherit `LD_PRELOAD` when a game uses a shell launcher script!).
2. Call non-blocking **`Sx::InitAsync(opts, &OnInitComplete, nullptr)`** — `InitAsync` immediately spawns a background worker thread outside the dynamic loader lock, waits safely for `GameAssembly.so` via `Sx::Platform::WatchModule`, initializes exports & `RuntimeLayout`, and invokes `OnInitComplete` once IL2CPP is ready.
3. Inside `__attribute__((destructor))`, tear down your hooks, call **`Sx::Shutdown()`**, and close any log file sink.

### Copy-Paste `src/entry.cpp`

```cpp
#include "../SxIL2CPP_v2/include.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace {

Sx::Hook::SmartHookHandle g_takeDamageHook;
uint32_t                  g_fileSinkToken = 0;
FILE*                     g_logFile       = nullptr;

// Optional file sink (runs alongside the default Linux stderr sink)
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

// Guard against LD_PRELOAD leaking into shell/launcher wrapper scripts
bool IsShellOrWrapperProcess(std::string_view procName) noexcept {
    return procName == "sh" || procName == "bash" || procName == "dash" ||
           procName == "zsh" || procName == "env" || procName == "dirname" ||
           procName == "basename" || procName == "readlink" || procName == "tr";
}

// Example hook for C# instance method: void PlayerController.TakeDamage(float amount)
using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);

void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx,
                  Il2CppObject*                         self,
                  float                                 amount,
                  const MethodInfo*                     mi) {
    SX_LOG_INFO("MyLinuxMod", "TakeDamage intercepted (amount=%.2f -> halved to %.2f)",
                amount, amount * 0.5f);
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi);
}

// Runs on InitAsync's background worker thread (OUTSIDE ld.so dynamic loader locks)
void OnInitComplete(Sx::InitResult result, void* /*userData*/) {
    if (result != Sx::InitResult::Ok && result != Sx::InitResult::AlreadyInitialized) {
        SX_LOG_ERROR("MyLinuxMod", "Sx::InitAsync failed (code=%u). Check moduleName!",
                     static_cast<unsigned>(result));
        return;
    }

    // Attach this background worker thread to the IL2CPP GC domain
    Sx::ThreadGuard threadGuard;

    SX_LOG_INFO("MyLinuxMod", "Initialized! Base=0x%llx | buildId=%s | backend=%u",
                static_cast<unsigned long long>(Sx::ModuleBase()),
                Sx::Platform::Env::ModuleBuildId(Sx::Module()).c_str(),
                static_cast<unsigned>(Sx::Hook::ActiveBackend()));

    // Sample class lookup + SmartRouter hook
    // Replace "PlayerController" / "TakeDamage" with a real class/method from your game.
    Sx::Image gameImage = Sx::Image::AssemblyCSharp();
    if (gameImage) {
        SX_LOG_INFO("MyLinuxMod", "Assembly-CSharp loaded (%zu classes).", gameImage.ClassCount());

        if (Sx::Class playerCls = gameImage.Class("PlayerController")) {
            if (Sx::Method takeDmg = playerCls.Method("TakeDamage", /*argCount=*/1)) {
                g_takeDamageHook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(
                    takeDmg, &OnTakeDamage);

                if (g_takeDamageHook) {
                    SX_LOG_INFO("MyLinuxMod", "Hooked PlayerController.TakeDamage via tier '%s'.",
                                Sx::Hook::HookTierName(g_takeDamageHook.ActiveTier()));
                }
            }
        }
    }
}

__attribute__((constructor))
void ModOnLoad() {
    const std::string proc = Sx::Platform::Env::ProcessName();
    if (IsShellOrWrapperProcess(proc)) {
        return; // Do nothing when LD_PRELOAD fires inside a launcher script
    }

    Sx::Log::SetLevel(Sx::Log::Level::Debug);

    // Open a persistent log file under Sx::Platform::Paths::WritableDir()
    // ($XDG_DATA_HOME/SxIL2CPP -> fallback $HOME/.local/share/SxIL2CPP -> /tmp/SxIL2CPP)
    const std::string dataDir = Sx::Platform::Paths::WritableDir();
    if (Sx::Platform::Paths::EnsureDir(dataDir)) {
        const std::string logPath = Sx::Platform::Paths::Join(dataDir, "mylinuxmod.log");
        g_logFile = std::fopen(logPath.c_str(), "a");
        if (g_logFile) {
            g_fileSinkToken = Sx::Log::AddSink(&FileLogSink, g_logFile);
        }
    }

    SX_LOG_INFO("MyLinuxMod", "Loaded into '%s' | Env: %s",
                proc.c_str(), Sx::Platform::Env::Summary().c_str());
    SX_LOG_INFO("MyLinuxMod", "WritableDir: %s", dataDir.c_str());

    // Start non-blocking async initialization — safe inside __attribute__((constructor))!
    // Use "GameAssembly.so" for standard Linux Desktop Unity IL2CPP builds,
    // or "libil2cpp.so" if your target ships libil2cpp.so.
    Sx::InitOptions opts{};
    opts.moduleName = "GameAssembly.so";
    opts.timeoutMs  = 30000; // Wait up to 30s (or 0 to watch indefinitely)

    Sx::InitAsync(opts, &OnInitComplete, nullptr);
}

__attribute__((destructor))
void ModOnUnload() {
    g_takeDamageHook.Reset();
    Sx::Shutdown(); // Cancels any pending InitAsync & runs LIFO teardown hooks

    if (g_fileSinkToken != 0) {
        Sx::Log::RemoveSink(g_fileSinkToken);
        g_fileSinkToken = 0;
    }
    if (g_logFile) {
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
}

} // namespace
```

---

## 8. Step 6: Loading & Testing Your `.so` in a Native Linux Unity Game

### 8.1 Verify Architecture & Dependencies Before Launching

Always check your compiled `.so` first:

```bash
file build/libMyLinuxMod.so
ldd build/libMyLinuxMod.so
```

Make sure:
- `file` matches `file /path/to/game/GameAssembly.so` (`x86-64` vs. `ARM aarch64`).
- `ldd` shows **zero** `not found` entries and only standard system libraries (`libc.so.6`, `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libdl.so.2`, `libpthread.so.0`).

### 8.2 Direct Launch from Terminal (`LD_PRELOAD`)

Always pass an **absolute path** (or `$(pwd)/...`) to `LD_PRELOAD` so the path stays valid if the game changes its working directory:

```bash
cd /path/to/game
LD_PRELOAD="/path/to/MyLinuxMod/build/libMyLinuxMod.so" ./Game.x86_64
```

You will see `[SxIL2CPP][INFO][MyLinuxMod] ...` output directly in your terminal (`stderr`) and in `$HOME/.local/share/SxIL2CPP/mylinuxmod.log`.

### 8.3 Steam Launch Options (Native Linux Steam Games)

1. In Steam, right-click the game → **Properties → General → Launch Options**.
2. Set:

   ```bash
   LD_PRELOAD=/absolute/path/to/libMyLinuxMod.so %command%
   ```

3. **Steam Runtime (Soldier / Sniper `pressure-vessel`) & Wrapper Gotchas:**
   - **Path visibility:** Steam's Linux Runtime container (`pressure-vessel`) mounts your `$HOME` directory and the game's installation directory, but may **not** expose arbitrary custom mount points. Place `libMyLinuxMod.so` inside `$HOME` or inside the game folder itself.
   - **GLIBC / `libstdc++` mismatch:** Steam Runtime ships its own older `libstdc++.so.6`. If you see `version 'GLIBCXX_3.4.xx' not found`, link with `-static-libstdc++ -static-libgcc` in `CMakeLists.txt` (see [Step 2](#4-step-2-cmake-setup-full--modular-targets)).
   - **Wrapper shell scripts:** If a game launches through a `run.sh` script, `LD_PRELOAD` also loads your `.so` into `/bin/sh`. The `IsShellOrWrapperProcess()` guard in [Step 5](#7-step-5-complete-minimal-working-entrycpp-__attribute__constructor) prevents your mod from running inside helper shell processes.

### 8.4 Verify Your `.so` Is Mapped in the Live Process

While the game is running, open a second terminal and inspect `/proc/<pid>/maps`:

```bash
PID="$(pidof Game.x86_64)"
grep -E "MyLinuxMod|GameAssembly|libil2cpp" "/proc/${PID}/maps"
```

You should see executable (`r-xp`) and data (`rw-p`) mappings for both `libMyLinuxMod.so` and `GameAssembly.so`.

---

## 9. Step 7: Optional Local Debugging (`DevBridge`, `Tracer`, `CrashGuard`)

In **Debug** builds, you can enable `SxIL2CPP_v2`'s opt-in live debugging and profiling stack with zero extra dependencies:

### 9.1 Configure a Debug Build with Opt-In Tooling

```bash
cmake -S . -B build-debug -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt" \
    -DSX_ENABLE_DEVBRIDGE=ON \
    -DSX_ENABLE_TRACER=ON \
    -DSX_ENABLE_CRASHGUARD=ON
cmake --build build-debug -j
```

> **WARNING — Development Only:** Never ship `SX_ENABLE_DEVBRIDGE=ON` in Release builds (`DevBridge.hpp` emits a compile-time warning whenever `SX_ENABLE_DEVBRIDGE == 1` and `NDEBUG` is defined).

### 9.2 Enable in `OnInitComplete()`

```cpp
// 1. Last-chance crash report written to <WritableDir>/sx_last_crash.txt
Sx::CrashGuard::CrashGuardOptions cgOpts{};
cgOpts.outputDir = Sx::Platform::Paths::WritableDir();
(void)Sx::CrashGuard::Install(cgOpts);

// 2. Local HTTP/WebSocket live explorer on loopback 127.0.0.1:9229
Sx::DevBridge::Options dbOpts{};
dbOpts.bindAddress = "127.0.0.1";
dbOpts.port        = 9229;
if (Sx::DevBridge::Start(dbOpts)) {
    SX_LOG_INFO("MyLinuxMod", "DevBridge live at %s", Sx::DevBridge::EndpointUrl().c_str());
}

// 3. Zero-HW-slot managed call tracer (exports Chrome/Perfetto JSON timelines)
if (Sx::Class cls = Sx::Image::AssemblyCSharp().Class("PlayerController")) {
    const size_t traced = Sx::Tracer::TraceClass(cls);
    SX_LOG_INFO("MyLinuxMod", "Tracing %zu methods on PlayerController.", traced);
}
// Later, export timeline for https://ui.perfetto.dev:
// Sx::Tracer::ExportPerfettoJson(Sx::Platform::Paths::Join(Sx::Platform::Paths::WritableDir(), "trace.json"));
```

All three subsystems automatically register shutdown hooks (`Core/CacheRegistry.hpp`) and tear down cleanly during `Sx::Shutdown()`.

### 9.3 Connect Locally with `tools/sx_cli.py` or a Web Browser

While the game is running:

```bash
# Open the interactive REPL on 127.0.0.1:9229 (Python 3.10+, zero pip install!)
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229

# Single-shot RPC query
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd info

# Stream a live JSON runtime dump directly to disk
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --dump-out dump.json --dump-mode json
```

You can also open **`http://127.0.0.1:9229`** in Firefox or Chrome to browse classes, live objects, hooks, and logs in the built-in **SxExplorer** web UI.

---

## 10. Troubleshooting & Common Beginner Errors

| Symptom / Error | Root Cause | Exact Fix |
|---|---|---|
| **`relocation R_X86_64_PC32 against symbol ... can not be used when making a shared object; recompile with -fPIC`** | A static library or object file linked into your `.so` was compiled without `-fPIC`. | Set `set(CMAKE_POSITION_INDEPENDENT_CODE ON)` before `add_subdirectory(SxIL2CPP_v2)`. If using prebuilt Dobby, regenerate it with `scripts/prebuild_dobby.sh` (which sets `-DCMAKE_POSITION_INDEPENDENT_CODE=ON`). |
| **Compiler errors on `<span>`, `concept`, `__VA_OPT__`, or `<format>`** | Your Linux distro's default GCC is older than GCC 11 (e.g., Ubuntu 20.04 ships GCC 9). | Install GCC 11+ (`g++-11` or newer) or Clang 14+, then pass `-DCMAKE_CXX_COMPILER=g++-11` (or `clang++`) to CMake. |
| **`libstdc++.so.6: version 'GLIBCXX_3.4.30' not found` when launching via Steam** | Your `.so` was built with a newer host GCC than the `libstdc++.so.6` bundled inside the Steam Soldier/Sniper Runtime container. | Add `target_link_options(MyLinuxMod PRIVATE -static-libstdc++ -static-libgcc)` in `CMakeLists.txt`, or compile inside a container matching the Steam Runtime toolchain. |
| **`LD_PRELOAD` seems completely ignored (no logs at all)** | (1) The launcher script resets/strips `LD_PRELOAD`, (2) the target binary has `setuid`/capabilities (`ld.so` ignores `LD_PRELOAD` for security), (3) relative path broke after `chdir`, or (4) Steam `pressure-vessel` cannot see the directory where your `.so` lives. | Always use an **absolute path** inside `$HOME` or the game directory. Check if a shell launcher overrides `LD_PRELOAD` (edit or wrap the real binary directly). Verify with `grep MyLinuxMod /proc/<pid>/maps`. |
| **`Sx::InitAsync` returns `InitResult::ModuleNotFound`** | Either `opts.moduleName` defaulted to `"libil2cpp.so"` when the game actually ships `"GameAssembly.so"`, **or** `GameAssembly.so` is loaded lazily after the timeout. | Check the exact filename in the game folder (`ls`) and set `opts.moduleName = "GameAssembly.so"`. Use `Sx::InitAsync` with `opts.timeoutMs = 0` (watch indefinitely via `ModuleWatcher`) for slow/lazy module loads. |
| **`ERROR: ld.so: object '...libMyLinuxMod.so' cannot be preloaded (cannot open shared object file / failed to map segment)`** | Missing file read/execute permissions, or the `.so` sits on a `noexec` filesystem (e.g., some `/tmp`, NTFS, or exFAT mounts). | Run `chmod 755 build/libMyLinuxMod.so` and move the `.so` onto an executable Linux filesystem (`ext4`/`btrfs` under `$HOME`). |
| **Game is actually running under Steam Proton (no `GameAssembly.so`, only `GameAssembly.dll`)** | You built a Linux `.so` for a Windows Unity game running in Proton/Wine. | A Linux `.so` cannot hook a Windows PE `GameAssembly.dll`. Build a Windows `.dll` using [`Windows.md`](Windows.md) and load it via `WINEDLLOVERRIDES`. |

---

## 11. Next Steps & Cross-References

- **Sibling OS Setup Guides:** [Windows Setup Guide](Windows.md) · [Android Setup Guide](Android.md) · [iOS Setup Guide](iOS.md)
- **Core & Platform Docs:** [Platforms.md](../Platforms.md) · [GettingStarted.md](../GettingStarted.md) · [Hooking.md](../Hooking.md) · [APIReference.md](../APIReference.md) · [DevBridgeAndTooling.md](../DevBridgeAndTooling.md)
- **Architecture Deep-Dive:** [Cross-Platform Architecture](../../obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md)
