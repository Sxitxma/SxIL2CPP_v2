# Windows Setup Guide (`x64` & `Win32`/`x86`)

Build and run your first `SxIL2CPP_v2` C++20 mod DLL on **Windows**. `SxIL2CPP_v2` includes **MinHook** statically (`third_party/minhook/`), targets `GameAssembly.dll`, and needs zero external DLLs or package managers.

> [!NOTE]
> **Other docs:** [Platforms Overview](../Platforms.md) · [Getting Started](../GettingStarted.md) · [Hooking](../Hooking.md) · [API Reference](../APIReference.md) · **Other OS:** [Linux](Linux.md) · [Android](Android.md) · [iOS](iOS.md)

---

## 1. Check Your Game First (`x64` vs `Win32`)

Windows cannot load a 32-bit DLL into a 64-bit game (or the reverse). Before setting up your project, check whether the game's **`GameAssembly.dll`** is `x64` or `Win32` (`x86`).

Open PowerShell in the game's folder and run:

```powershell
$b = [System.IO.File]::ReadAllBytes(".\GameAssembly.dll")
$m = [BitConverter]::ToUInt16($b, [BitConverter]::ToInt32($b, 0x3C) + 4)
switch ($m) { 0x8664 { "x64 (64-bit)" } 0x014C { "Win32 / x86 (32-bit)" } default { "0x{0:X4}" -f $m } }
```

Or in **Developer PowerShell for VS 2022**:

```powershell
dumpbin /headers "C:\Games\MyUnityGame\GameAssembly.dll" | findstr /i "machine"
```

- `8664 machine (x64)` → build **`x64`**.
- `14C machine (x86)` → build **`Win32`**.
- **No `GameAssembly.dll`?** If you only see `MonoBleedingEdge\EmbedRuntime\mono-2.0-bdwgc.dll`, the game uses Mono instead of IL2CPP.

---

## 2. Prerequisites & Folder Layout

Pick **Visual Studio 2022** (easiest GUI) or **CMake 3.20+** with MSVC v143 / Ninja. In the Visual Studio Installer, make sure **Desktop development with C++** (MSVC **v143** tools + Windows 10/11 SDK) is installed.

Put `SxIL2CPP_v2` right inside your mod folder:

```text
MyUnityMod/
├── CMakeLists.txt           # Only needed for Option B (CMake)
├── src/
│   └── DllMain.cpp          # Your mod code
└── SxIL2CPP_v2/             # Repo copy or git submodule
```

---

## 3. Option A: Visual Studio 2022 (`SxIL2CPP_v2.vcxproj` + `.props`)

This is the fastest click-through setup. Importing [`SxIL2CPP_v2.props`](../../SxIL2CPP_v2.props) automatically turns on `/std:c++20`, `ConformanceMode=true`, and include paths.

1. **Create your DLL project:** **Create a new project → Dynamic-Link Library (DLL)** (`MyUnityMod`). Turn off precompiled headers (**Properties → All Configurations / All Platforms → C/C++ → Precompiled Headers → Not Using Precompiled Headers**).
2. **Add `SxIL2CPP_v2`:** Right-click the Solution → **Add → Existing Project...** → pick [`SxIL2CPP_v2/SxIL2CPP_v2.vcxproj`](../../SxIL2CPP_v2.vcxproj).
3. **Link it:** Right-click `MyUnityMod` → **Add → Reference...** → check **`SxIL2CPP_v2`** → **OK**.
4. **Import the property sheet:** Open **View → Other Windows → Property Manager** → right-click **`MyUnityMod`** → **Add Existing Property Sheet...** → select [`SxIL2CPP_v2/SxIL2CPP_v2.props`](../../SxIL2CPP_v2.props).
5. **Match platform & CRT:** Pick **`x64`** or **`Win32`** in the top toolbar to match `GameAssembly.dll`. Both projects default to `/MD` (Release) / `/MDd` (Debug). If you switch Release to static `/MT` (so players don't need VC++ Redistributable), change it on **both** `MyUnityMod` and `SxIL2CPP_v2`.
6. **Optional features:** All opt-in features (`SX_ENABLE_PROFILES`, `SX_ENABLE_CRASHGUARD`, `SX_ENABLE_DEVBRIDGE`, etc.) default to `0`. Edit [`SxIL2CPP_v2/config.h`](../../config.h) directly so both projects always see the exact same toggle values. (`DevBridge` automatically links `ws2_32.lib` on MSVC.)

---

## 4. Option B: CMake (Full & Modular Targets)

Use CMake ([`CMakeLists.txt`](../../CMakeLists.txt)) for command-line builds, VS Code, CLion, or linking only the modules you need.

| CMake Target | Built When | What It Includes |
| --- | --- | --- |
| `SxIL2CPP::SxIL2CPP_v2` | Always | Full bundle: `Core`, `Hooks`, `Inspector`, plus every enabled optional module. |
| `SxIL2CPP::Core` | Always | `Platform/*`, `Core/*`, `Memory/Patch`, `API/*`, `System/*`, `Unity/*`, `VTableHook`. |
| `SxIL2CPP::Hooks` | Always | `Quiescence`, `Hook`, `HookHub`, `SmartRouter` + static **MinHook** (`hde64.c`/`hde32.c`). |
| `SxIL2CPP::Inspector` | Always | `ObjectInspector`, `ObjectScanner`. |
| `SxIL2CPP::Dumper` | `SX_ENABLE_DUMPER=ON` | Standalone runtime dumpers (zero `Core`/`API` dependency). |
| `SxIL2CPP::Binary` / `Tracer` / `Watch` / `CrashGuard` / `DevBridge` | Corresponding `SX_ENABLE_*=ON` | Opt-in modules (`DevBridge` links `ws2_32` automatically; dev builds only). |

Copy-paste **`MyUnityMod/CMakeLists.txt`**:

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyUnityMod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Optional: turn on opt-in modules BEFORE add_subdirectory()
# set(SX_ENABLE_CRASHGUARD ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_DEVBRIDGE  ON CACHE BOOL "" FORCE) # DEV ONLY - never ship in Release!

add_subdirectory(SxIL2CPP_v2)

add_library(MyUnityMod SHARED src/DllMain.cpp)

# Full bundle (easiest):
target_link_libraries(MyUnityMod PRIVATE SxIL2CPP::SxIL2CPP_v2)

# Or slim modular build:
# target_link_libraries(MyUnityMod PRIVATE SxIL2CPP::Core SxIL2CPP::Hooks)
```

Build from your `MyUnityMod/` folder:

```powershell
# 64-bit game (x64) -> build-x64\Release\MyUnityMod.dll
cmake -S . -B build-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-x64 --config Release

# 32-bit game (Win32) -> build-x86\Release\MyUnityMod.dll
cmake -S . -B build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build-x86 --config Release
```

---

## 5. Manual `config.h` Override (Optional)

[`config.h`](../../config.h) detects Windows (`x64` / `x86`) automatically. Only override it if you use a custom cross-compiler:

```cpp
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_WINDOWS     1
#define SX_ARCH_X64             1   // Or #define SX_ARCH_X86 1 for Win32
```

Always check macros with `#if SX_PLATFORM_WINDOWS`, never `#ifdef`.

---

## 6. Minimal Loader-Lock-Safe `DllMain.cpp` Starter

While Windows runs `DllMain`, it holds the **OS Loader Lock**. Calling blocking `Sx::Init()` directly inside `DllMain` freezes the game permanently because Unity needs that same lock to load `GameAssembly.dll`. Always move initialization to a background thread (via `CreateThread` or `Sx::InitAsync`).

```cpp
#include "../SxIL2CPP_v2/include.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

static HMODULE                   g_mod = nullptr;
static Sx::Hook::SmartHookHandle g_hook;

using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);
void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, dmg * 0.5f, mi); // halve incoming damage
}

DWORD WINAPI ModThread(LPVOID) {
    Sx::InitOptions opts{};
    opts.timeoutMs = 30000; // waits for GameAssembly.dll outside Loader Lock
    const auto res = Sx::Init(opts);
    if (res == Sx::InitResult::Ok || res == Sx::InitResult::AlreadyInitialized) {
        Sx::ThreadGuard gcAttach; // attach worker thread to IL2CPP GC
        SX_LOG_INFO("MyMod", "Ready! base=0x%llx", (unsigned long long)Sx::ModuleBase());

        if (auto cls = Sx::Image::AssemblyCSharp().Class("PlayerController")) {
            if (auto m = cls.Method("TakeDamage", 1))
                g_hook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(m, &OnTakeDamage);
        }
        while (!(::GetAsyncKeyState(VK_END) & 1)) ::Sleep(100); // press END to unload
        g_hook.Reset();
        Sx::Shutdown();
    }
    ::FreeLibraryAndExitThread(g_mod, 0);
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_mod = hMod;
        ::DisableThreadLibraryCalls(hMod);
        if (HANDLE t = ::CreateThread(nullptr, 0, &ModThread, nullptr, 0, nullptr)) ::CloseHandle(t);
    }
    return TRUE;
}
```

> [!TIP]
> Want even less boilerplate? Call `Sx::InitAsync(opts, &OnReady, nullptr)` right inside `DllMain(DLL_PROCESS_ATTACH)`. It returns immediately and runs `OnReady` on a background thread once `GameAssembly.dll` finishes loading.

---

## 7. Run the Local Mock Tests

Verify your toolchain before injecting into any real game. `SxIL2CPP_v2` ships a mock IL2CPP runtime that tests 4 Unity ABI profiles (`default`, `unity2022_corefx`, `unity2019_mono`, `unity6_obfuscated`) plus a strict header-hygiene check.

Run from the **`SxIL2CPP_v2/`** folder:

```powershell
cmake -S . -B build_test -G "Visual Studio 17 2022" -A x64 `
    -DSX_BUILD_TESTS=ON -DSX_HEADER_HYGIENE_TESTS=ON -DSX_WARNINGS_AS_ERRORS=ON
cmake --build build_test --config Release
ctest --test-dir build_test -C Release --output-on-failure
```

*(Replace `-A x64` with `-A Win32` to test 32-bit builds.)*

---

## 8. Wine / Proton & Steam Deck Note

Playing a Steam game on Linux or Steam Deck? Check the game folder first:

- If you see **`GameAssembly.dll`**, Steam Proton is running the **Windows** build. Build a **Windows `.dll`** with this guide — **not** a Linux `.so`!
- Load your DLL via a proxy name (like `version.dll`) in the game folder and set this Steam Launch Option:

```text
WINEDLLOVERRIDES="version=n,b" %command%
```

- Detect Proton or Steam Deck at runtime with `Sx::Platform::Env::IsWineOrProton()` and `Sx::Platform::Env::IsSteamDeck()`. `Paths::WritableDir()` automatically points inside the game's Proton prefix (`AppData\Local\SxIL2CPP`).

---

## 9. Troubleshooting

| Problem / Error | Cause | Fix |
| --- | --- | --- |
| `LNK2019` / `LNK2001` unresolved external | Missing project reference, mismatched `SX_ENABLE_*` flag, or missing CMake module. | In VS, **Add → Reference → `SxIL2CPP_v2`** and edit [`config.h`](../../config.h) directly. In CMake, link `SxIL2CPP::SxIL2CPP_v2`. |
| Errors on `concept`, `requires`, `<span>`, `__VA_OPT__` | Compiler is on C++14 or C++17 instead of C++20. | Import `SxIL2CPP_v2.props` or set **C++ Language Standard → ISO C++20 (`/std:c++20`)**. |
| `LNK1112` or Injector Error `193` (`ERROR_BAD_EXE_FORMAT`) | `x64` vs `Win32` mismatch with `GameAssembly.dll`. | Re-check `GameAssembly.dll` in [Section 1](#1-check-your-game-first-x64-vs-win32) and build **both** projects for the same arch. |
| Game freezes / black screen right after injection | Called blocking `Sx::Init()` or `LoadLibrary` inside `DllMain` (Loader Lock deadlock). | Use `CreateThread` ([Section 6](#6-minimal-loader-lock-safe-dllmaincpp-starter)) or non-blocking `Sx::InitAsync(...)`. |
| `InitResult::ModuleNotFound` or `DomainUnavailable` | Injected before Unity finished loading `GameAssembly.dll`, or game is Mono. | Raise `opts.timeoutMs` (e.g. `30000`) or use `Sx::InitAsync`; verify `GameAssembly.dll` exists. |
| `LNK2038: mismatch detected for 'RuntimeLibrary'` | One project uses `/MD` and the other uses `/MT`. | Set **C/C++ → Code Generation → Runtime Library** to the exact same value on both projects. |
| Windows Defender removes your `.dll` | False positive on unsigned inline-hooking DLLs. | Add a Windows Security exclusion for your local `build\` output folder only. |
