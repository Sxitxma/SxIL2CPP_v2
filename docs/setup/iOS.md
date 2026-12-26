# iOS Setup Guide (Non-Jailbroken Sideloaded & Jailbroken)

Build, deploy, and debug a pure **C++20** iOS (`arm64` / `arm64e`) mod with `SxIL2CPP_v2` — either as a sideloaded `.dylib` inside a decrypted `.ipa` on a **stock (Non-Jailbroken) iPhone**, or as a **Rootless / Rootful `.deb`** tweak on a **Jailbroken** device. Zero Objective-C or Foundation code is required (you only need `.mm` if *your* mod draws UIKit UI).

> [!NOTE]
> **Other docs:** [Platforms Overview](../Platforms.md) · [Getting Started](../GettingStarted.md) · [Hooking](../Hooking.md) · [DevBridge & Tooling](../DevBridgeAndTooling.md) · **Other OS:** [Windows](Windows.md) · [Linux](Linux.md) · [Android](Android.md)

---

## 1. Choose Your Mode First: Non-JB vs Jailbroken

Stock iPhones forbid changing executable code (`__TEXT`) at runtime, while jailbroken devices allow it. `SxIL2CPP_v2` handles both behind the **exact same C++20 API** — you only flip `SX_IOS_JAILBROKEN` in your `Makefile`.

| Feature | Non-Jailbroken (`SX_IOS_JAILBROKEN=0`, Default) | Jailbroken (`SX_IOS_JAILBROKEN=1`) |
| --- | --- | --- |
| **How You Install It** | `.dylib` injected into a decrypted `.ipa` (Sideloadly, AltStore, SideStore, Feather, TrollStore) | `.deb` tweak over SSH / Sileo (**Rootless** iOS 15–16+ or **Rootful** older JB) |
| **Hooking Engine** | Built-in static **Titanox** (`third_party/titanox/`): ARM64 HW breakpoints + NX page faults | Static **Dobby** (`SX_IOS_USE_SUBSTRATE=0`) **or** **ElleKit / Substrate** (`SX_IOS_USE_SUBSTRATE=1`) |
| **Native Hook Limit** | **Max 6 HW breakpoints** + up to **256** combined Titanox hooks (`PageFault`) + unlimited zero-slot hooks (`SmartRouter`, `VTableHook`, `ICallHook`, `HookHub`, `Lifecycle`) | **Unlimited** inline hooks |
| **`Sx::Memory::Patch` on `__TEXT`** | Safely returns `PatchStatus::CodesignForbidden` (writable data pages still work) | Supported (`vm_protect` + `mach_vm_remap` CoW bypass) |
| **Target Module / Data Dir** | `UnityFramework` (fallback: main binary) · `$HOME/Documents` via `Paths::WritableDir()` | Same |

**`arm64` vs `arm64e` (PAC) note:** Almost all App Store Unity games ship as **`arm64`**, so start with `ARCHS := arm64`. On `arm64e` (A12+), Apple signs function pointers with **Pointer Authentication Codes (PAC)** — `SxIL2CPP_v2` handles this automatically via `SX_STRIP_PAC` and `SX_SIGN_PAC_FN` ([`Platform.hpp`](../../include/SxIL2CPP/Platform/Platform.hpp)).

---

## 2. Prerequisites (macOS or Linux/WSL2 + Theos)

You can compile iOS mods on **macOS** or **Linux / Windows WSL2 (Ubuntu/Debian)** using **Theos**, **Clang 14+** (`-std=c++20`), **`ldid`**, and a patched **iOS 14+ SDK** in `$THEOS/sdks/`.

```bash
# macOS
xcode-select --install
brew install ldid libimobiledevice
bash -c "$(curl -fsSL https://raw.githubusercontent.com/theos/theos/master/bin/install-theos)"

# Linux / Windows WSL2 (Ubuntu / Debian)
sudo apt update && sudo apt install -y build-essential clang lld git curl perl fakeroot dpkg-dev xz-utils unzip zip python3 libusbmuxd-tools
bash -c "$(curl -fsSL https://raw.githubusercontent.com/theos/theos/master/bin/install-theos)"
```

Add `export THEOS=~/theos` and `export PATH="$THEOS/bin:$PATH"` to `~/.zshrc` or `~/.bashrc`. If `$THEOS/sdks/` is empty, extract a patched SDK (`iPhoneOS16.5.sdk.tar.xz` from `theos/sdks` releases) into `$THEOS/sdks/`, then verify:

```bash
echo "$THEOS" && ls "$THEOS/sdks" && clang --version && which ldid
```

> [!TIP]
> Always use `TARGET := iphone:clang:latest:14.0` (iOS 14.0+ minimum). Older iOS targets lack C++20 `libc++` symbols. **Clang 14+ and `iPhoneOS16.5.sdk` work out of the box** — `SxIL2CPP_v2` no longer requires `std::atomic_ref` (uses Clang/GCC `__atomic_*` fallbacks automatically) and Titanox uses standard `<mach/mach.h>` (no missing `<mach/mach_vm.h>` header).

Create a `MyIosMod/` folder containing `Makefile`, `control`, `src/Tweak.mm`, and `SxIL2CPP_v2/`. Theos also requires a minimal `control` file:

```text
Package: com.example.myiosmod
Name: MyIosMod
Version: 1.0.0
Architecture: iphoneos-arm
Description: iOS IL2CPP mod powered by SxIL2CPP_v2
Maintainer: Dev
Author: Dev
Section: Tweaks
```

---

## 3. Track A: Non-Jailbroken iOS (`SX_IOS_JAILBROKEN=0` — Titanox)

Use this track for **stock (non-jailbroken) iPhones**. [`build/SxIL2CPP_v2.theos.mk`](../../build/SxIL2CPP_v2.theos.mk) automatically compiles audited static Titanox (`hook.c` + `mach_excServer.c`) when `SX_IOS_JAILBROKEN := 0`, and includes `-std=c++20 -fexceptions` in `SXIL2CPP_CCFLAGS` by default (while the entire `SxIL2CPP_v2` library also compiles cleanly if you build with `-fno-exceptions` or `/EHs-c-`).

### A1. Copy-Paste Non-JB `Makefile`

```makefile
TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyIosMod

# Set ALL SxIL2CPP_v2 flags BEFORE including SxIL2CPP_v2.theos.mk!
SXIL2CPP_DIR         := ./SxIL2CPP_v2
SX_IOS_JAILBROKEN    := 0
SX_IOS_USE_SUBSTRATE := 0
SX_ENABLE_HOOKS      := 1
SX_ENABLE_DUMPER     := 1
SX_ENABLE_CRASHGUARD := 1
SX_ENABLE_DEVBRIDGE  := 0   # Set 1 for local USB debug builds only

include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

MyIosMod_USE_SUBSTRATE := 0 # REQUIRED on Non-JB so dyld never asks for CydiaSubstrate!
MyIosMod_FILES   := src/Tweak.mm $(SXIL2CPP_SOURCES)
MyIosMod_CFLAGS  := $(SXIL2CPP_CFLAGS)
MyIosMod_CCFLAGS := $(SXIL2CPP_CCFLAGS)
MyIosMod_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

Build with `make clean && make FINALPACKAGE=1` (output: `.theos/obj/MyIosMod.dylib`).

### A2. The 6-Hook Budget & 3 Mandatory Non-JB Rules

Apple Silicon only has **6 hardware breakpoint registers** (`DBGBVR0–5`). Save those 6 slots for **hot, non-virtual functions**, and let `SxIL2CPP_v2`'s zero-slot tools handle everything else:

| `SxIL2CPP_v2` Feature | HW Slots Used | Use It For |
| --- | --- | --- |
| `Sx::Unity::Lifecycle` (`OnFrame`, `OnSceneLoaded`) | **0** | Per-frame loops & scene events (uses `VTableHook`). |
| `ManagedCallback` / `EventSubscription` | **0** | C# events & Unity UI buttons (zero JIT). |
| `SmartRouter::HookMethod` (virtuals) / `VTableHook` | **0** | Virtual & interface C# methods (PAC-signed). |
| `SmartRouter::InstallICall` / `ICallHook` | **0** *(default)* | Unity engine `[InternalCall]` methods (`Time`, `Camera`, `Physics`) — tries 0-slot `il2cpp_add_internal_call` first even under `HookTier::Auto` (only falls back to `PageFault`/`Hardware` if `il2cpp_add_internal_call` is absent). |
| `HookTier::PageFault` (`HookFreq::Cold` / `OneShot`) | **0** | Infrequent non-virtual methods on **cold pages only** (up to 256 combined Titanox hooks; avoid on 60 FPS hot paths). |
| `HookHub` + `SmartRouter` / `Sx::Tracer` | **0 extra** | Sharing one target across multiple features / method profiling. |

> [!WARNING]
> **3 Non-JB Rules You MUST Follow:**
> 1. **Avoid attaching Xcode / LLDB while testing Titanox!** Although Titanox chains unknown breakpoints to saved exception ports, LLDB can still contend for `EXC_MASK_BREAKPOINT` and stall stepping. Disconnect Xcode, launch the app from your iPhone Home Screen, and debug via `iproxy` + `DevBridge`.
> 2. **Never call raw `Sx::Hook::Original()`, `*origOut`, `ScopedHook::OriginalFn()`, or `ICallHook::Original<Fn>()` directly!** Titanox needs token-based single-step arming so you don't re-trigger your own hook in an infinite loop. Always call **`ctx.Original(...)`**, **`handle.CallOriginal<Ret>(...)`**, **`scopedHook.Original(...)`**, **`icallHook.CallOriginal<Fn>(...)`**, **`Sx::Hook::CallOriginal<Fn>(...)`**, or guard manual calls with **`Sx::Hook::OriginalCallGuard`**.
> 3. **Never patch `__TEXT` with `Sx::Memory::Patch`:** It safely returns `PatchStatus::CodesignForbidden` on Non-JB iOS — use hooks or edit C# fields instead.

### A3. Sideloading Into a Decrypted `.ipa`

First verify zero jailbreak links: `otool -L .theos/obj/MyIosMod.dylib` (should list only Apple system libs).

- **GUI (easiest):** Add `MyIosMod.dylib` directly inside **Sideloadly** (*Advanced Options → Inject dylibs*), **Feather**, **ESign**, or patch for **TrollStore**.
- **CLI (`insert_dylib` + `install_name_tool`):**

```bash
mkdir -p ipa_work && unzip -q DecryptedGame.ipa -d ipa_work
APP_DIR="ipa_work/Payload/GameName.app"
mkdir -p "$APP_DIR/Frameworks" && cp .theos/obj/MyIosMod.dylib "$APP_DIR/Frameworks/"
install_name_tool -id "@executable_path/Frameworks/MyIosMod.dylib" "$APP_DIR/Frameworks/MyIosMod.dylib"
insert_dylib --inplace --all-yes "@executable_path/Frameworks/MyIosMod.dylib" "$APP_DIR/GameName"
(cd ipa_work && zip -qr ../GameName_Modded.ipa Payload)
```

Sign and install `GameName_Modded.ipa`, then launch it from the iPhone Home Screen.

---

## 4. Track B: Jailbroken iOS (`SX_IOS_JAILBROKEN=1` — Rootless & Rootful)

Use this track on jailbroken devices for **unlimited inline hooks**, `__TEXT` patching, and `.deb` deployment over SSH.

| Jailbreak Type | iOS / Jailbreaks | `Makefile` Setting |
| --- | --- | --- |
| **Rootless (Modern)** | iOS 15–16+ (**Dopamine**, **palera1n rootless**) | Add **`THEOS_PACKAGE_SCHEME = rootless`** at the top (installs to `/var/jb/...`). |
| **Rootful (Legacy)** | iOS 14 and earlier, **checkra1n**, **unc0ver**, **Taurine**, **palera1n rootful** | **Omit** `THEOS_PACKAGE_SCHEME` (installs to `/Library/...`). |

**Choose your JB backend:**
- **ElleKit / Cydia Substrate (`SX_IOS_USE_SUBSTRATE := 1` — easiest, works on Linux/WSL2 too):** Uses `MSHookFunction` via `dlsym` — zero prebuilding needed! *(Note: `Hook::Disable()` returns `Status::Unsupported` on Substrate.)*
- **Static Dobby (`SX_IOS_USE_SUBSTRATE := 0` — full `Enable`/`Disable`/`Remove`):** Prebuild `libdobby.a` once on macOS and **set `SX_DOBBY_LIB`** (required — `SxIL2CPP_v2.theos.mk` fails fast with an explicit error if `SX_IOS_JAILBROKEN=1 && SX_IOS_USE_SUBSTRATE=0` without `SX_DOBBY_LIB`):

```bash
cmake -S ./SxIL2CPP_v2/third_party/dobby -B ./build_dobby_ios \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DDOBBY_DEBUG=OFF -DDOBBY_BUILD_EXAMPLE=OFF -DDOBBY_BUILD_TEST=OFF
cmake --build ./build_dobby_ios --target dobby_static -j
mkdir -p ./dobby_prebuilt/ios/arm64 && cp ./build_dobby_ios/libdobby.a ./dobby_prebuilt/ios/arm64/
```

**Copy-Paste Jailbroken `Makefile`:**

```makefile
THEOS_PACKAGE_SCHEME = rootless    # Comment out for legacy Rootful jailbreaks
TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyIosMod

SXIL2CPP_DIR         := ./SxIL2CPP_v2
SX_IOS_JAILBROKEN    := 1
SX_IOS_USE_SUBSTRATE := 1          # 1 = ElleKit/Substrate | 0 = Static Dobby (set SX_DOBBY_LIB below)
# SX_DOBBY_LIB       := ./dobby_prebuilt/ios/arm64/libdobby.a
SX_ENABLE_HOOKS      := 1
SX_ENABLE_DUMPER     := 1
SX_ENABLE_CRASHGUARD := 1

include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

MyIosMod_FILES   := src/Tweak.mm $(SXIL2CPP_SOURCES)
MyIosMod_CFLAGS  := $(SXIL2CPP_CFLAGS)
MyIosMod_CCFLAGS := $(SXIL2CPP_CCFLAGS)
MyIosMod_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

Create `MyIosMod.plist` with the game's `CFBundleIdentifier` (`{ Filter = { Bundles = ( "com.company.game" ); }; }`), then install over SSH:

```bash
THEOS_DEVICE_IP=<iphone-ip> THEOS_DEVICE_PORT=22 make clean package install FINALPACKAGE=1
```

*(Prefer CMake on macOS? [`CMakeLists.txt`](../../CMakeLists.txt) also supports `-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DSX_IOS_JAILBROKEN=ON`.)*

---

## 5. Manual `config.h` Override (Optional)

[`config.h`](../../config.h) detects iOS + `arm64` automatically, and `SxIL2CPP_v2.theos.mk` passes `SX_IOS_JAILBROKEN` / `SX_IOS_USE_SUBSTRATE`. Only edit `config.h` for custom build systems:

```cpp
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_IOS         1
#define SX_ARCH_ARM64           1
#define SX_IOS_JAILBROKEN       0   // 0 = Non-JB Titanox, 1 = JB Dobby/Substrate
#define SX_IOS_USE_SUBSTRATE    0   // 1 = ElleKit / Substrate (when JB == 1)
```

---

## 6. Minimal Universal `src/Tweak.mm` Starter (Works on BOTH Non-JB & JB)

This exact file compiles unchanged for both Track A and Track B. Never block `__attribute__((constructor))` — use `Sx::InitAsync` so `dyld` finishes loading `UnityFramework`.

```cpp
#include "../SxIL2CPP_v2/include.h"

static Sx::Unity::Lifecycle::LifecycleToken g_frameTok;
static Sx::Hook::SmartHookHandle            g_hook;

using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);
void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, dmg * 0.5f, mi); // Titanox-safe & Dobby/Substrate-safe!
}

void OnIl2CppReady(Sx::InitResult res, void*) {
    if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) return;

    (void)Sx::Unity::Lifecycle::Start(); // 0 HW slots!
    g_frameTok = Sx::Unity::Lifecycle::OnFrame([](float) { /* per-frame main-thread code */ });

    if (auto cls = Sx::Image::AssemblyCSharp().Class("PlayerHealth")) {
        if (auto m = cls.Method("TakeDamage", 1))
            g_hook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(m, &OnTakeDamage);
    }
    SX_LOG_INFO("MyIosMod", "Budget: %s", Sx::Hook::SmartRouter::BudgetSummary().c_str());
#if SX_ENABLE_DEVBRIDGE
    (void)Sx::DevBridge::Start(); // 127.0.0.1:9229 over USB iproxy
#endif
}

__attribute__((constructor)) static void ModEntry() {
    Sx::InitOptions opts{};
    opts.timeoutMs = 20000; // waits for UnityFramework via dyld notifications
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
}

__attribute__((destructor)) static void ModExit() {
    g_hook.Reset(); g_frameTok.Reset(); Sx::Shutdown();
}
```

---

## 7. Live USB Debugging (`iproxy` + `DevBridge` on Port `9229`)

Since Xcode/LLDB cannot be attached on Non-JB Titanox, `DevBridge` over USB `iproxy` lets you view live logs, browse classes, check Titanox telemetry, and download `dump.json` directly to your PC/Mac.

1. Build a **Debug** `.dylib` with `make SX_ENABLE_DEVBRIDGE=1` *(never ship `SX_ENABLE_DEVBRIDGE=1` in Release!)*.
2. Plug in your iPhone, launch the app from the Home Screen, and forward port `9229`:

```bash
iproxy 9229 9229
```

3. Open **`http://127.0.0.1:9229`** in your browser, or use [`tools/sx_cli.py`](../../tools/sx_cli.py) (zero pip install):

```bash
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd hooks.telemetry
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --dump-out ios_dump.json --dump-mode json
```

---

## 8. Troubleshooting

| Problem / Error | Cause | Fix |
| --- | --- | --- |
| App freezes/crashes on Non-JB when started from Xcode/LLDB | LLDB hijacks `EXC_MASK_BREAKPOINT` from Titanox. | Disconnect Xcode and launch the app directly on your iPhone; debug with `iproxy` + `DevBridge`. |
| 7th hook returns `Status::LimitReached` on Non-JB | Apple Silicon only has 6 HW breakpoint registers (`DBGBVR0–5`). | Use `Lifecycle`, `ManagedCallback`, `SmartRouter` (`VTable`/`ICall`/`HookFreq::Cold`), and `HookHub`. Print `BudgetSummary()`. |
| App hangs / infinite loop calling original on Non-JB | Called raw `Sx::Hook::Original()`, `*origOut`, or `ICallHook::Original<Fn>()` without arming single-step pass-through. | Always call `ctx.Original(...)`, `handle.CallOriginal<Ret>(...)`, `scopedHook.Original(...)`, `icallHook.CallOriginal<Fn>(...)`, or `Sx::Hook::CallOriginal<Fn>(...)`. |
| `InitResult::ModuleNotFound` (`UnityFramework`) | Called blocking `Sx::Init()` inside `__attribute__((constructor))`. | Use `Sx::InitAsync(...)` inside the constructor ([Section 6](#6-minimal-universal-srctweakmm-starter-works-on-both-non-jb--jb)). |
| `EXC_BAD_ACCESS` on `arm64e` function pointers | Upper bits hold PAC signature on `arm64e`. | Strip with `SX_STRIP_PAC(ptr)` before reading bytes; sign with `SX_SIGN_PAC_FN(ptr)` before calling. |
| Missing SDK, C++20 errors, or missing `libc++` symbols | Empty `$THEOS/sdks/`, missing `-std=c++20`, or iOS target `< 14.0`. | Put a patched `iPhoneOS*.sdk` in `$THEOS/sdks/`, keep `$(SXIL2CPP_CCFLAGS)`, set `TARGET := iphone:clang:latest:14.0`. |
| Rootless `.deb` installs but never loads on Dopamine | Built as legacy Rootful (`/Library/...`) or wrong bundle ID in `.plist`. | Add `THEOS_PACKAGE_SCHEME = rootless`, rebuild cleanly, and check `CFBundleIdentifier` in `MyIosMod.plist`. |
| `Sx::Memory::Patch` returns `CodesignForbidden` on Non-JB | Expected — Apple blocks runtime `__TEXT` edits on stock iOS. | Use hooks or edit C# fields on Non-JB; `__TEXT` patching works on JB (`SX_IOS_JAILBROKEN := 1`). |
| Sideloaded app crashes: `Library not loaded: CydiaSubstrate` | Theos auto-linked `CydiaSubstrate` into your Non-JB `.dylib`. | Set `SX_IOS_JAILBROKEN := 0`, `SX_IOS_USE_SUBSTRATE := 0`, `MyIosMod_USE_SUBSTRATE := 0`, avoid `%hook`, check `otool -L`. |
