# Linux Setup Guide (`x86_64` & `aarch64`)

Build, load, and debug a `SxIL2CPP_v2` C++20 shared library (`.so`) for **native Linux Unity IL2CPP games** (`x86_64` and `aarch64`). Vendored static **Dobby** (`third_party/dobby/`) is built right in, and CMake links `-ldl` and `-lpthread` for you automatically.

> [!NOTE]
> **Other docs:** [Platforms Overview](../Platforms.md) · [Getting Started](../GettingStarted.md) · [Hooking](../Hooking.md) · [DevBridge & Tooling](../DevBridgeAndTooling.md) · **Other OS:** [Windows](Windows.md) · [Android](Android.md) · [iOS](iOS.md)

---

## 1. Check Native Linux vs Steam Proton First

Before building a `.so`, look inside your game's folder (`ls /path/to/game/`). Many Steam games on Linux/Steam Deck are actually Windows games running under Proton!

- **Native Linux IL2CPP game (use THIS guide):** Ships a Linux binary (like `Game.x86_64`) plus **`GameAssembly.so`** or **`libil2cpp.so`**.
- **Windows game under Steam Proton (use [Windows.md](Windows.md) instead!):** Ships `Game.exe` and **`GameAssembly.dll`**. A Linux `.so` cannot hook a Windows `.dll`.

> [!IMPORTANT]
> `SX_GAME_ASSEMBLY_NAME` in [`config.h`](../../config.h) defaults to `"libil2cpp.so"`, while most desktop Linux Unity games ship **`GameAssembly.so`**. Pass `opts.moduleName = "GameAssembly.so"` (shown in [Section 6](#6-minimal-non-blocking-entrycpp-starter)) or `-DSX_GAME_ASSEMBLY_NAME=\"GameAssembly.so\"` if your game uses `GameAssembly.so`.

---

## 2. Prerequisites (`x86_64` & `aarch64`)

You need **GCC 11+** (or **Clang 14+**), **CMake 3.20+**, **Ninja**, and **Python 3.10+** (optional, for `tools/sx_cli.py`).

```bash
# Debian / Ubuntu 22.04+
sudo apt update && sudo apt install -y build-essential g++ cmake ninja-build python3 file
# Optional aarch64 cross-compiler: sudo apt install -y gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

# Fedora / RHEL
sudo dnf install -y gcc gcc-c++ cmake ninja-build python3 file

# Arch / Manjaro / SteamOS Dev
sudo pacman -S --needed base-devel gcc cmake ninja python file
```

Verify your compiler and check the game's CPU architecture:

```bash
g++ --version                     # must be 11+ (or clang++ 14+)
file /path/to/game/GameAssembly.so
# "x86-64" -> build x86_64 | "ARM aarch64" -> build aarch64 | "PE32+" -> Proton (use Windows.md!)
```

---

## 3. CMake Setup for Your `.so`

Place `SxIL2CPP_v2/` inside your `MyLinuxMod/` folder (next to `CMakeLists.txt` and `src/entry.cpp`). Every static archive linked into a Linux `.so` **must** use `-fPIC`, so turn on `CMAKE_POSITION_INDEPENDENT_CODE`.

Copy-paste **`MyLinuxMod/CMakeLists.txt`**:

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyLinuxMod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON) # required for linking static libs into a .so

# Optional opt-in modules (set BEFORE add_subdirectory):
# set(SX_ENABLE_CRASHGUARD ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_DEVBRIDGE  ON CACHE BOOL "" FORCE) # DEV ONLY - never ship in Release!

add_subdirectory(SxIL2CPP_v2)

add_library(MyLinuxMod SHARED src/entry.cpp)
target_link_libraries(MyLinuxMod PRIVATE SxIL2CPP::SxIL2CPP_v2) # links -ldl and -lpthread
# Or lean build: target_link_libraries(MyLinuxMod PRIVATE SxIL2CPP::Core SxIL2CPP::Hooks)

target_compile_options(MyLinuxMod PRIVATE -fPIC -fvisibility=hidden -fvisibility-inlines-hidden)

# Steam Runtime tip: uncomment if Steam's bundled libstdc++.so.6 is older than your host GCC
# target_link_options(MyLinuxMod PRIVATE -static-libstdc++ -static-libgcc)
```

Build commands:

```bash
# Native x86_64 -> build/libMyLinuxMod.so
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Cross-compile aarch64 from x86_64 -> build-aarch64/libMyLinuxMod.so
cmake -S . -B build-aarch64 -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
    -DCMAKE_ASM_COMPILER=aarch64-linux-gnu-gcc
cmake --build build-aarch64 -j
```

*(Tip: Run local mock tests anytime from `SxIL2CPP_v2/` with `cmake -S . -B build_test -DSX_BUILD_TESTS=ON -DSX_HEADER_HYGIENE_TESTS=ON && cmake --build build_test -j && ctest --test-dir build_test --output-on-failure`.)*

---

## 4. Fast Rebuilds: Prebuild Static `libdobby.a` Once

Compiling vendored Dobby from scratch on every clean build takes extra time. Use [`scripts/prebuild_dobby.sh`](../../scripts/prebuild_dobby.sh) once to cache `libdobby.a` per architecture (automatically built with `-fPIC`):

```bash
# Build once (host arch, or both "x86_64 aarch64")
./SxIL2CPP_v2/scripts/prebuild_dobby.sh --target linux --arches "x86_64" --out ./dobby_prebuilt

# Pass cached directory to CMake to skip building third_party/dobby
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt"
cmake --build build -j
```

---

## 5. Manual `config.h` Override (Optional)

[`config.h`](../../config.h) detects Linux (`x64` / `arm64`) automatically. Override only for custom toolchains:

```cpp
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_LINUX       1
#define SX_ARCH_X64             1          // Or #define SX_ARCH_ARM64 1 for aarch64
#define SX_GAME_ASSEMBLY_NAME   "GameAssembly.so"
```

Always check macros with `#if SX_PLATFORM_LINUX`, never `#ifdef`.

---

## 6. Minimal Non-Blocking `entry.cpp` Starter

When `LD_PRELOAD` loads your `.so`, Linux's dynamic linker (`ld.so`) runs `__attribute__((constructor))` **before `main()` starts** and while holding loader locks. Never call blocking `Sx::Init()` here — use non-blocking `Sx::InitAsync` and ignore wrapper shell processes (`sh`, `bash`).

```cpp
#include "../SxIL2CPP_v2/include.h"
#include <string>

static Sx::Hook::SmartHookHandle g_hook;

using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);
void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, dmg * 0.5f, mi);
}

void OnInitReady(Sx::InitResult res, void*) {
    if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) return;
    Sx::ThreadGuard gcAttach;
    SX_LOG_INFO("MyMod", "Ready! base=0x%llx", (unsigned long long)Sx::ModuleBase());

    if (auto cls = Sx::Image::AssemblyCSharp().Class("PlayerController")) {
        if (auto m = cls.Method("TakeDamage", 1))
            g_hook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(m, &OnTakeDamage);
    }
}

__attribute__((constructor)) void ModOnLoad() {
    std::string proc = Sx::Platform::Env::ProcessName();
    if (proc == "sh" || proc == "bash" || proc == "dash" || proc == "env") return; // skip launcher scripts

    Sx::InitOptions opts{};
    opts.moduleName = "GameAssembly.so"; // change to "libil2cpp.so" if your game ships that
    opts.timeoutMs  = 30000;
    Sx::InitAsync(opts, &OnInitReady, nullptr);
}

__attribute__((destructor)) void ModOnUnload() {
    g_hook.Reset();
    Sx::Shutdown();
}
```

---

## 7. Loading via `LD_PRELOAD` & Steam Launch Options

Always pass an **absolute path** to `LD_PRELOAD` so it still works if the game changes directories.

```bash
# 1. Verify arch and zero missing libs
file build/libMyLinuxMod.so && ldd build/libMyLinuxMod.so

# 2. Direct terminal launch (logs print to stderr)
cd /path/to/game
LD_PRELOAD="/absolute/path/to/build/libMyLinuxMod.so" ./Game.x86_64

# 3. Verify it mapped into the running game
grep -E "MyLinuxMod|GameAssembly|libil2cpp" "/proc/$(pidof Game.x86_64)/maps"
```

**Steam Native Linux Launch Options** (Game → Properties → General → Launch Options):

```bash
LD_PRELOAD=/home/<you>/mods/libMyLinuxMod.so %command%
```

- Keep your `.so` inside `$HOME` or the game folder so Steam's `pressure-vessel` container can see it.
- If Steam complains about `GLIBCXX_3.4.xx not found`, uncomment `-static-libstdc++ -static-libgcc` in `CMakeLists.txt`.

---

## 8. Live Debugging with `DevBridge` (`127.0.0.1:9229`)

`DevBridge` is a built-in browser explorer + CLI for **Debug** builds only (never enable it in Release builds).

```bash
cmake -S . -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt" -DSX_ENABLE_DEVBRIDGE=ON
cmake --build build-debug -j
```

Start it inside `OnInitReady()`:

```cpp
Sx::DevBridge::Options db{};
db.bindAddress = "127.0.0.1";
db.port        = 9229;
(void)Sx::DevBridge::Start(db);
```

While the game runs, open **`http://127.0.0.1:9229`** in your browser, or use the zero-pip Python CLI ([`tools/sx_cli.py`](../../tools/sx_cli.py)):

```bash
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --dump-out dump.json --dump-mode json
```

---

## 9. Troubleshooting

| Problem / Error | Cause | Fix |
| --- | --- | --- |
| `relocation R_X86_64_PC32 ... recompile with -fPIC` | A static lib or object file was compiled without `-fPIC`. | Set `CMAKE_POSITION_INDEPENDENT_CODE ON` before `add_subdirectory`; rebuild prebuilt Dobby via `scripts/prebuild_dobby.sh`. |
| Errors on `<span>`, `concept`, `__VA_OPT__` | Host GCC is older than GCC 11 (e.g., Ubuntu 20.04 GCC 9). | Install GCC 11+ or Clang 14+ and pass `-DCMAKE_CXX_COMPILER=g++-11` (or `clang++`). |
| `libstdc++.so.6: version 'GLIBCXX_3.4.xx' not found` | Host GCC is newer than Steam Runtime's `libstdc++`. | Add `target_link_options(MyLinuxMod PRIVATE -static-libstdc++ -static-libgcc)`. |
| `LD_PRELOAD` does nothing (no logs) | Relative path broke, `pressure-vessel` can't see path, or launcher strips `LD_PRELOAD`. | Use an absolute path inside `$HOME` or game dir; check `/proc/<pid>/maps`. |
| `Sx::InitAsync` returns `InitResult::ModuleNotFound` | Game ships `GameAssembly.so` instead of default `libil2cpp.so`, or loads lazily. | Set `opts.moduleName = "GameAssembly.so"` (check `ls`) and try `opts.timeoutMs = 0`. |
| `ld.so: cannot open shared object / failed to map segment` | Missing execute permission or `.so` is on a `noexec` mount (NTFS/exFAT/`/tmp`). | Run `chmod 755 libMyLinuxMod.so` and place it on an executable Linux filesystem under `$HOME`. |
| Game only has `GameAssembly.dll` (no `.so`) | It's a Windows game running under Steam Proton. | Build a Windows `.dll` with [Windows.md](Windows.md) and load via `WINEDLLOVERRIDES`. |
