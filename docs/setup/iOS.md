# iOS Setup Guide (Non-Jailbroken Sideloaded & Jailbroken)

This step-by-step guide walks you through setting up, compiling, deploying, and live-debugging an **iOS (`arm64` / `arm64e`)** IL2CPP mod with `SxIL2CPP_v2` — whether you are sideloading a `.dylib` into a decrypted `.ipa` on a **stock (non-jailbroken) iPhone** or building a **Rootless / Rootful `.deb` tweak** for a **jailbroken device**.

> **Zero Objective-C / Foundation bloat:** Every `SxIL2CPP_v2` subsystem — Core, `Platform/Paths` (`$HOME/Documents`), `Platform/Env`, `SafeMem`, `Dumper`, and the audited `Titanox` hooking engine — compiles as pure **C/C++20** with zero external runtime dependencies. You only need Objective-C++ (`.mm`) if *your own mod* adds UIKit menus or overlays.

---

## Table of Contents

1. [Overview: Choosing Non-Jailbroken vs. Jailbroken Mode First](#1-overview-choosing-non-jailbroken-vs-jailbroken-mode-first)
2. [Prerequisites (macOS or Linux/WSL2 + Theos)](#2-prerequisites-macos-or-linuxwsl2--theos)
3. [Step 1: Add `SxIL2CPP_v2` to Your Theos Project](#3-step-1-add-sxil2cpp_v2-to-your-theos-project)
4. [Setup Track A: Non-Jailbroken iOS (`SX_IOS_JAILBROKEN=0` — Titanox Engine)](#4-setup-track-a-non-jailbroken-ios-sx_ios_jailbroken0--titanox-engine)
5. [Setup Track B: Jailbroken iOS (`SX_IOS_JAILBROKEN=1` — Dobby or Substrate / ElleKit)](#5-setup-track-b-jailbroken-ios-sx_ios_jailbroken1--dobby-or-substrate--ellekit)
6. [Manual `config.h` Override (Optional)](#6-manual-configh-override-optional)
7. [Complete Minimal Working `src/Tweak.mm` Starter (Works for BOTH Non-JB & JB!)](#7-complete-minimal-working-srctweakmm-starter-works-for-both-non-jb--jb)
8. [Live Debugging on iPhone Over USB (`iproxy` + `DevBridge`)](#8-live-debugging-on-iphone-over-usb-iproxy--devbridge)
9. [Troubleshooting & Common Beginner Errors](#9-troubleshooting--common-beginner-errors)
10. [Next Steps & Cross-References](#10-next-steps--cross-references)

---

## 1. Overview: Choosing Non-Jailbroken vs. Jailbroken Mode First

Before creating your `Makefile`, decide which kind of iPhone you are targeting. On iOS, **stock (non-jailbroken)** devices and **jailbroken** devices enforce completely different code-signing rules, so `SxIL2CPP_v2` provides a dedicated hooking backend for each mode while keeping your C++20 mod code **identical** across both.

| Feature / Property | Non-Jailbroken (`SX_IOS_JAILBROKEN=0`, Default) | Jailbroken (`SX_IOS_JAILBROKEN=1`) |
| --- | --- | --- |
| **Target Device** | Any stock iPhone/iPad (no jailbreak needed) | Jailbroken iPhone/iPad (Dopamine, palera1n, checkra1n, unc0ver, Taurine) |
| **Deployment Format** | `.dylib` injected into a decrypted `.ipa` and sideloaded (AltStore, SideStore, Sideloadly, Feather, TrollStore) | `.deb` tweak installed via SSH / Sileo / Zebra (**Rootless** on iOS 15–16+ or **Rootful** on older jailbreaks) |
| **Native Hooking Backend** | Vendored static **Titanox** (`third_party/titanox/`): ARM64 hardware breakpoints (`DBGBVR0–5`) + NX page-fault engine (`EngineHint::Page`) | Static **Dobby** (`SX_IOS_USE_SUBSTRATE=0`, default) **or** dynamic **Cydia Substrate / ElleKit / Substitute** (`SX_IOS_USE_SUBSTRATE=1`) |
| **Native Hook Limit** | **Strict 6 hardware-breakpoint slot limit** (`Sx::Hook::MaxHooks()`), plus unlimited zero-slot hooks via `SmartRouter` / `VTableHook` / `ICallHook` / `HookHub` / `Unity::Lifecycle` | **Unlimited** inline hooks (`SIZE_MAX`) |
| **Original-Call Safety** | Audited 2-phase per-thread single-step pass-through (`arm_stack[8]`, zero `.text` writes, zero JIT). Always call originals via `HookContext::Original(...)`, `SmartHookHandle::CallOriginal<Ret>(...)`, or `ScopedHook::Original(...)`. | Standard inline trampoline (same `SmartRouter` / `HookHub` / `ScopedHook` API works unchanged) |
| **Executable `__TEXT` Patching (`Sx::Memory::Patch`)** | **Forbidden by Apple W^X / codesigning** — returns `PatchStatus::CodesignForbidden` cleanly instead of triggering `CS_KILL` (writable data pages still work) | **Supported** via `vm_protect(VM_PROT_COPY)` + `mach_vm_remap` Copy-on-Write bypass |
| **Default IL2CPP Module** | `UnityFramework` (with automatic main-binary fallback via `_dyld_get_image_header(0)`) | `UnityFramework` (with automatic main-binary fallback) |
| **Writable Data Directory** | `$HOME/Documents` via `Sx::Platform::Paths::WritableDir()` (sandboxed, zero ObjC) | `$HOME/Documents` via `Sx::Platform::Paths::WritableDir()` |

### A Quick Note on `arm64` vs. `arm64e` (Pointer Authentication / PAC)

- **`arm64`:** Standard 64-bit ARM slice used by almost all App Store Unity games and sideloaded `.ipa` binaries. Start with `ARCHS := arm64` unless you specifically need an `arm64e` slice.
- **`arm64e`:** Apple Silicon (A12 / iPhone XS and newer) ABI that signs function pointers with cryptographic **Pointer Authentication Codes (PAC)** in the upper unused bits of each 64-bit pointer. On `arm64e`, dereferencing a signed pointer as raw data or writing an unsigned function pointer into a vtable causes an immediate `EXC_BAD_ACCESS` crash.
- **Handled automatically by `SxIL2CPP_v2`:** [`Platform/Platform.hpp`](../../include/SxIL2CPP/Platform/Platform.hpp) detects `ptrauth_calls` (`SX_HAS_PAC` / `Sx::Platform::HasPac`) and provides `SX_STRIP_PAC(ptr)` and `SX_SIGN_PAC_FN(ptr)`. `VTableHook`, `SmartRouter`, and audited `Titanox` already normalize and sign pointers for you automatically.

---

## 2. Prerequisites (macOS or Linux/WSL2 + Theos)

You can compile iOS tweaks and `.dylib` files on **macOS** or on **Linux / Windows WSL2 (Ubuntu/Debian)** using **Theos**.

### Option 1: macOS Setup

1. **Install Xcode Command Line Tools:**

   ```bash
   xcode-select --install
   ```

2. **Install Homebrew utilities (`ldid` and `libimobiledevice` for USB debugging):**

   ```bash
   brew install ldid libimobiledevice
   ```

3. **Install Theos** (official installer sets up `$THEOS` and downloads a patched iOS SDK automatically):

   ```bash
   bash -c "$(curl -fsSL https://raw.githubusercontent.com/theos/theos/master/bin/install-theos)"
   ```

   If your shell profile does not export `$THEOS` yet, add to `~/.zshrc` (or `~/.bashrc`):

   ```bash
   export THEOS=~/theos
   export PATH="$THEOS/bin:$PATH"
   ```

### Option 2: Linux / Windows WSL2 (Ubuntu / Debian) Setup

1. **Install the required toolchain and packaging tools:**

   ```bash
   sudo apt update
   sudo apt install -y build-essential clang lld git curl perl fakeroot dpkg-dev xz-utils unzip zip python3
   ```

2. **Install Theos + Linux iOS cross-toolchain + `ldid`:**

   ```bash
   bash -c "$(curl -fsSL https://raw.githubusercontent.com/theos/theos/master/bin/install-theos)"
   ```

   Ensure your `~/.bashrc` exports:

   ```bash
   export THEOS=~/theos
   export PATH="$THEOS/bin:$PATH"
   ```

### Installing a Patched iOS SDK into `$THEOS/sdks/`

If `$THEOS/sdks/` is empty (or missing an iOS 14+ SDK), download a patched SDK archive (for example `iPhoneOS16.5.sdk.tar.xz` from the official `theos/sdks` repository releases) and extract it directly into `$THEOS/sdks/`:

```bash
mkdir -p "$THEOS/sdks"
curl -L -o /tmp/iPhoneOS16.5.sdk.tar.xz \
  https://github.com/theos/sdks/releases/latest/download/iPhoneOS16.5.sdk.tar.xz
tar -xJf /tmp/iPhoneOS16.5.sdk.tar.xz -C "$THEOS/sdks/"
```

### Verify Your Environment Before Continuing

Run these four commands and confirm each succeeds:

```bash
echo "$THEOS"          # Should print your Theos directory (e.g. /home/<user>/theos or /Users/<user>/theos)
ls "$THEOS/sdks"       # Should list at least one iPhoneOS*.sdk (e.g. iPhoneOS16.5.sdk)
clang --version        # Should report Clang 14+ (C++20 capable)
which ldid             # Should resolve to ldid (macOS Homebrew or $THEOS/toolchain/linux/iphone/bin/ldid)
```

On Linux/WSL2, also confirm `dpkg-deb --version` prints a valid Debian `dpkg-deb` version.

### Why `-std=c++20` and `TARGET := iphone:clang:latest:14.0` Matter

- **`-std=c++20`:** `SxIL2CPP_v2` uses C++20 concepts, `std::span`, `requires` clauses, and designated initializers. `build/SxIL2CPP_v2.theos.mk` automatically puts `-std=c++20` into `SXIL2CPP_CCFLAGS` so every `.cpp` and `.mm` file compiles in C++20 mode.
- **Minimum deployment target `14.0` (`TARGET := iphone:clang:latest:14.0`):** Apple's `libc++` on very old deployment targets (such as iOS 11/12) lacks several C++17/C++20 runtime symbols and availability guards. Setting the deployment target to **`14.0`** (or newer) guarantees clean compilation and linking across every modern iOS device.

---

## 3. Step 1: Add `SxIL2CPP_v2` to Your Theos Project

Create a clean project directory and copy (or `git submodule add`) the `SxIL2CPP_v2/` folder inside it:

```text
MyIosMod/
├── Makefile
├── control
├── MyIosMod.plist
├── SxIL2CPP_v2/
│   ├── config.h
│   ├── include.h
│   ├── build/
│   │   └── SxIL2CPP_v2.theos.mk
│   ├── include/
│   ├── src/
│   ├── third_party/
│   └── tools/
└── src/
    └── Tweak.mm
```

Create a minimal `MyIosMod/control` file (required by Theos even when you only want the `.dylib`):

```text
Package: com.example.myiosmod
Name: MyIosMod
Version: 1.0.0
Architecture: iphoneos-arm
Description: Cross-mode iOS IL2CPP mod powered by SxIL2CPP_v2
Maintainer: Developer
Author: Developer
Section: Tweaks
```

> **Rootless Note:** When you enable `THEOS_PACKAGE_SCHEME = rootless` in Track B below, Theos automatically converts the package architecture to `iphoneos-arm64` during `make package`.

Now follow **Track A** (Non-Jailbroken sideloaded `.ipa`) or **Track B** (Jailbroken `.deb` tweak).

---

## 4. Setup Track A: Non-Jailbroken iOS (`SX_IOS_JAILBROKEN=0` — Titanox Engine)

Use this track when your iPhone is **not jailbroken** and you are injecting a `.dylib` into a decrypted `.ipa`.

### A1. Complete Copy-Paste Theos `Makefile` (Non-Jailbroken)

Create `MyIosMod/Makefile`:

```makefile
TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyIosMod

# IMPORTANT: Set SxIL2CPP_v2 options BEFORE including SxIL2CPP_v2.theos.mk!
# Theos evaluates ifeq($(SX_IOS_JAILBROKEN),0) immediately on include to pull
# in the vendored Titanox C sources (hook.c + mach_excServer.c).
SXIL2CPP_DIR              := ./SxIL2CPP_v2
SX_IOS_JAILBROKEN         := 0
SX_IOS_USE_SUBSTRATE      := 0
SX_ENABLE_HOOKS           := 1
SX_ENABLE_DUMPER          := 1
SX_ENABLE_LOGGING         := 1
SX_ENABLE_PROFILES        := 0
SX_ENABLE_CRASHGUARD      := 1
SX_ENABLE_DEVBRIDGE       := 0   # Set to 1 in local debug builds only (see Section 8)
SX_ENABLE_BINARY_ANALYSIS := 0
SX_ENABLE_COROUTINES      := 0
SX_ENABLE_TRACER          := 0
SX_ENABLE_WATCH           := 0

include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

# Non-JB sideloaded builds must NOT link CydiaSubstrate!
MyIosMod_USE_SUBSTRATE := 0

MyIosMod_FILES   := src/Tweak.mm $(SXIL2CPP_SOURCES)
MyIosMod_CFLAGS  := $(SXIL2CPP_CFLAGS)
MyIosMod_CCFLAGS := $(SXIL2CPP_CCFLAGS)
MyIosMod_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

> **Why `MyIosMod_USE_SUBSTRATE := 0`?** By default, Theos's `tweak.mk` links `CydiaSubstrate.framework`, which does not exist on stock (non-jailbroken) iOS and causes an instant dyld crash on launch. Keeping `MyIosMod_USE_SUBSTRATE := 0` and avoiding `%hook` Logos syntax produces a 100% self-contained `.dylib` with zero jailbreak framework dependencies.

Compile your release `.dylib`:

```bash
make clean
make FINALPACKAGE=1
```

Or compile a debug `.dylib` (for example with `DevBridge` enabled for USB debugging):

```bash
make SX_ENABLE_DEVBRIDGE=1
```

You will see the expected compile-time reminder from `Hook.cpp`:

```text
SxIL2CPP [Hook]: Non-jailbroken iOS mode (SX_IOS_JAILBROKEN == 0) uses Titanox — HW engine has a 6-slot limit; use EngineHint::Page or VTableHook for extra hooks.
```

### A2. Understanding the 6-Hook Hardware Breakpoint Limit (Plain English)

On a stock iPhone, Apple's kernel enforces **W^X (Write XOR Execute)** and **code signing (`CS_KILL`)**: an app cannot modify its own executable `__TEXT` machine code at runtime. Traditional inline hookers (Dobby, Substrate, MinHook) work by overwriting the first bytes of a function with a jump instruction — which iOS immediately kills on a non-jailbroken phone.

To hook native functions **without writing a single byte to `__TEXT`**, `SxIL2CPP_v2` statically compiles an audited, zero-ObjC version of **Titanox** (`third_party/titanox/`). Titanox programs the Apple Silicon CPU's **hardware debug breakpoint registers** (`DBGBVR0–5` / `DBGBCR0–5`) and catches the resulting `EXC_BREAKPOINT` Mach exception to redirect execution to your detour.

- **Why 6 hooks?** Apple Silicon CPUs only physically implement **6 usable hardware breakpoint registers** per thread (queried read-only via `titanox_hw_slots()` / `Sx::Hook::MaxHooks()`). If you naively install 7 raw hardware hooks, the 7th returns `Sx::Hook::Status::LimitReached`.
- **How calling the original works safely without crashing:** Because Titanox never overwrites original instructions, there is no copied trampoline in memory. When you call the original function through **`HookContext::Original(...)`**, **`SmartHookHandle::CallOriginal<Ret>(...)`**, or **`ScopedHook::Original(...)`**, `SxIL2CPP_v2` evaluates all arguments first, then arms a per-thread one-shot single-step pass-through (`titanox_orig_arm()`, backed by an 8-deep per-thread `arm_stack` for nested calls). The CPU executes **1 original instruction**, automatically re-arms the breakpoint, and continues at `PC + 4`.
- **How to build a huge mod under the 6-slot budget:** Almost everything in a Unity game does **not** need a hardware breakpoint! `SxIL2CPP_v2` gives you **zero-slot mechanisms** so even a 30-feature mod typically spends only **0 to 2** of your 6 hardware slots:

| Mechanism in `SxIL2CPP_v2` | HW Breakpoint Slots Used | Best Used For |
| --- | --- | --- |
| **`Sx::Unity::Lifecycle`** (`Start`, `OnFrame`, `OnSceneLoaded`) | **0 HW slots** | Per-frame game loop ticks, `Dispatcher::Tick()` draining, and scene load/unload callbacks (hooks `UnitySynchronizationContext.ExecuteTasks()` via `VTableHook`). |
| **`Sx::System::ManagedCallback` & `EventSubscription`** | **0 HW slots** | Subscribing C++20 lambdas to C# events and Unity UI buttons (`UnityEvent`) using zero-JIT fabricated `MethodInfo` closures (100% W^X & PAC safe). |
| **`Sx::Hook::VTableHook`** (or `SmartRouter` → `HookTier::VTable`) | **0 HW slots** | Any **virtual** or **interface** C# method (patches writable `MethodInfo` + `Il2CppClass` vtable + subclasses, automatically PAC-signed). |
| **`Sx::Hook::ICallHook`** (or `SmartRouter::InstallICall` → `HookTier::ICall`) | **0 HW slots** | Unity engine `[MethodImpl(InternalCall)]` methods (`UnityEngine.Time`, `Transform`, `Camera`, `Physics`). |
| **`HookTier::PageFault`** (`EngineHint::Page` / `HookFreq::Cold` / `OneShot`) | **0 HW slots** | Cold or one-shot non-virtual functions (login, shop purchase, startup init) using Titanox's NX page-fault engine. *(Avoid on 60 FPS hot paths — iOS memory pages are 16 KB!)* |
| **`Sx::Hook::HookHub` + `Sx::Hook::SmartRouter`** | **0 extra slots** for subscribers #2..#N | Multiplexes multiple mod features onto the **same** target address with deterministic priority ordering (`kHookHubSlotsPerSignature = 32` compile-time stubs in `__TEXT`). Inspect live usage any time with `Sx::Hook::SmartRouter::BudgetSummary()`. |
| **`Sx::Tracer`** (`SX_ENABLE_TRACER=1`) | **0 HW slots** | Profiling hundreds of managed methods into Perfetto flamegraphs via writable `MethodInfo::invoker_method`. |

> **Golden Rule:** Reserve your 6 hardware breakpoint slots strictly for **hot, non-virtual, non-ICall** functions (such as a tight damage or weapon recoil calculation called every frame). Route everything else through `SmartRouter`, `Unity::Lifecycle`, and `ManagedCallback`.

### A3. Non-JB Rules You MUST Follow

1. **Never patch executable `__TEXT` code with `Sx::Memory::Patch`:** On Non-JB iOS (`SX_IOS_JAILBROKEN == 0`), Apple's kernel kills any jailed process that attempts unsigned `__TEXT` writes. `Sx::Memory::Patch` proactively checks `VM_PROT_EXECUTE` and safely returns `Sx::Memory::PatchStatus::CodesignForbidden` instead of crashing your app. Use `SmartRouter` / `VTableHook` for code interception, or edit managed C# fields directly. (Writable data pages can still be patched.)
2. **Never run under an attached Xcode / LLDB debugger while testing Titanox:** LLDB claims the process's `EXC_MASK_BREAKPOINT` Mach exception port, stealing breakpoint notifications from Titanox and causing freezes or crashes. Always **disconnect Xcode/LLDB and launch the sideloaded app by tapping its icon directly on your iPhone**. Use `Sx::DevBridge` over `iproxy` (Section 8) and `Sx::CrashGuard` for live debugging.
3. **Never call raw `Sx::Hook::Original(name)` directly as a function pointer:** Calling the raw target address without arming Titanox's single-step pass-through re-triggers your own breakpoint infinitely. Always invoke originals through `ctx.Original(...)`, `handle.CallOriginal<Ret>(...)`, or `scopedHook.Original(...)`.

### A4. Sideloading Your `.dylib` into a Decrypted `.ipa`

1. **Locate your compiled `.dylib`:**
   - Release build (`make FINALPACKAGE=1`): `.theos/obj/MyIosMod.dylib`
   - Debug build (`make`): `.theos/obj/debug/MyIosMod.dylib`

   Verify it has **no** jailbreak framework dependencies (`CydiaSubstrate` / `ellekit`):

   ```bash
   otool -L .theos/obj/MyIosMod.dylib
   ```

   You should only see standard Apple system libraries (`/usr/lib/libc++.1.dylib`, `/usr/lib/libSystem.B.dylib`, etc.).

2. **Inject your `.dylib` into a decrypted `.ipa`:**
   - **Beginner GUI option (easiest):** Many sideloading tools can inject a `.dylib` automatically during signing:
     - **Sideloadly:** Expand **Advanced Options → Inject dylibs/frameworks** → add `MyIosMod.dylib` → sign & install.
     - **Feather / ESign:** Import the decrypted `.ipa`, add `MyIosMod.dylib` in the dylib injection panel, sign, and install.
     - **TrollStore (iOS 14.0–17.0 compatible devices):** Patch the `.ipa` with a dylib injector (or the CLI method below) and install permanently via TrollStore.
   - **Manual CLI option (macOS / Linux with `insert_dylib` + `install_name_tool`):**

     ```bash
     # 1. Unpack the decrypted IPA
     mkdir -p ipa_work && unzip -q DecryptedGame.ipa -d ipa_work

     # 2. Identify the .app bundle and main executable (replace GameName with your app's bundle/binary name)
     APP_DIR="ipa_work/Payload/GameName.app"
     mkdir -p "$APP_DIR/Frameworks"
     cp .theos/obj/MyIosMod.dylib "$APP_DIR/Frameworks/MyIosMod.dylib"

     # 3. Set the dylib install name to load from inside the app bundle
     install_name_tool -id "@executable_path/Frameworks/MyIosMod.dylib" \
       "$APP_DIR/Frameworks/MyIosMod.dylib"

     # 4. Add an LC_LOAD_DYLIB command to the main app executable
     insert_dylib --inplace --all-yes \
       "@executable_path/Frameworks/MyIosMod.dylib" \
       "$APP_DIR/GameName"

     # 5. Re-pack the modified IPA
     (cd ipa_work && zip -qr ../GameName_Modded.ipa Payload)
     ```

3. **Sign and install `GameName_Modded.ipa` onto your iPhone** using **AltStore**, **SideStore**, **Sideloadly**, **Feather**, or **TrollStore**, then launch the app directly from the iPhone Home Screen.
4. **Access logs, dumps, and crash reports:**
   - Your mod writes files into `Sx::Platform::Paths::WritableDir()`, which resolves to the app sandbox's **`Documents/`** directory (`$HOME/Documents`).
   - To copy files from `Documents/` directly via **macOS Finder** or **Windows iTunes / Apple Devices**, ensure `UIFileSharingEnabled` (`Application supports iTunes file sharing`) is set to `true` in the app's `Info.plist` before signing — **or** stream live logs and dumps directly over USB with **`Sx::DevBridge` + `iproxy`** (Section 8) without touching `Info.plist` at all!

---

## 5. Setup Track B: Jailbroken iOS (`SX_IOS_JAILBROKEN=1` — Dobby or Substrate / ElleKit)

Use this track when your iPhone is **jailbroken** and you want unlimited inline hooks, executable `__TEXT` patching via `Sx::Memory::Patch`, and `.deb` deployment over SSH.

### B1. Rootless vs. Rootful Explained

| Jailbreak Type | Target iOS / Jailbreaks | Install Path on Device | Theos `Makefile` Setting |
| --- | --- | --- | --- |
| **Rootless (Modern Default)** | iOS 15.0–16.6+ (**Dopamine**, **palera1n rootless**) | `/var/jb/Library/MobileSubstrate/DynamicLibraries/` | Add **`THEOS_PACKAGE_SCHEME = rootless`** at the top of `Makefile` |
| **Rootful (Legacy)** | iOS 14 and earlier, or **palera1n rootful**, **checkra1n**, **unc0ver**, **Taurine** | `/Library/MobileSubstrate/DynamicLibraries/` | **Omit** `THEOS_PACKAGE_SCHEME` |

> **Rule of thumb:** If your jailbreak uses `/var/jb/` (Dopamine or palera1n rootless), you **must** set `THEOS_PACKAGE_SCHEME = rootless`, otherwise your tweak installs into the wrong path and will never load.

### B2. Complete Copy-Paste Theos `Makefile` (Dobby Static OR Substrate / ElleKit)

On jailbroken iOS (`SX_IOS_JAILBROKEN := 1`), `SxIL2CPP_v2` supports **two** hooking backends:

1. **ElleKit / Cydia Substrate (`SX_IOS_USE_SUBSTRATE := 1` — Easiest for Jailbroken Tweaks):** Resolves `MSHookFunction` dynamically via `dlsym(RTLD_DEFAULT, "MSHookFunction")`. Zero extra static archives to prebuild! *(Note: `Sx::Hook::Disable()` returns `Status::Unsupported` on Substrate because `MSHookFunction` does not provide an unhook API.)*
2. **Static Dobby (`SX_IOS_USE_SUBSTRATE := 0` — Full `Enable()` / `Disable()` / `Remove()` Support):** Links a prebuilt iOS `libdobby.a` static archive via `SX_DOBBY_LIB`.

#### Option B2-1: Building Static `libdobby.a` Once for iOS (Only Needed If `SX_IOS_USE_SUBSTRATE := 0`)

> **Script note:** `SxIL2CPP_v2/scripts/prebuild_dobby.sh` currently automates `--target android`, `--target linux`, and `--target all`. To prebuild `libdobby.a` once for **iOS `arm64`** (on macOS with Xcode installed), build the vendored `dobby_static` CMake target directly:

```bash
cmake -S ./SxIL2CPP_v2/third_party/dobby -B ./build_dobby_ios \
  -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DDOBBY_DEBUG=OFF \
  -DDOBBY_BUILD_EXAMPLE=OFF \
  -DDOBBY_BUILD_TEST=OFF

cmake --build ./build_dobby_ios --target dobby_static -j

mkdir -p ./dobby_prebuilt/ios/arm64
cp ./build_dobby_ios/libdobby.a ./dobby_prebuilt/ios/arm64/libdobby.a
```

*(If you are cross-compiling on Linux/WSL2 without macOS/Xcode, set `SX_IOS_USE_SUBSTRATE := 1` below to use ElleKit / Cydia Substrate directly with zero Dobby archive needed!)*

#### Complete Jailbroken Theos `Makefile`

Create `MyIosMod/Makefile`:

```makefile
# Uncomment for modern Rootless jailbreaks (Dopamine / palera1n rootless on iOS 15–16+):
THEOS_PACKAGE_SCHEME = rootless

TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyIosMod

# IMPORTANT: Set SxIL2CPP_v2 options BEFORE including SxIL2CPP_v2.theos.mk!
SXIL2CPP_DIR         := ./SxIL2CPP_v2
SX_IOS_JAILBROKEN    := 1

# Choose ONE jailbroken backend:
#   0 = Static Dobby (requires SX_DOBBY_LIB below; supports Disable/Remove)
#   1 = Dynamic ElleKit / Cydia Substrate MSHookFunction (no libdobby.a needed)
SX_IOS_USE_SUBSTRATE := 1

# Required ONLY when SX_IOS_USE_SUBSTRATE == 0:
# SX_DOBBY_LIB := ./dobby_prebuilt/ios/arm64/libdobby.a

SX_ENABLE_HOOKS      := 1
SX_ENABLE_DUMPER     := 1
SX_ENABLE_LOGGING    := 1
SX_ENABLE_CRASHGUARD := 1
SX_ENABLE_DEVBRIDGE  := 0   # Set to 1 in local debug builds only

include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

MyIosMod_FILES   := src/Tweak.mm $(SXIL2CPP_SOURCES)
MyIosMod_CFLAGS  := $(SXIL2CPP_CFLAGS)
MyIosMod_CCFLAGS := $(SXIL2CPP_CCFLAGS)
MyIosMod_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

> **Using CMake instead of Theos on macOS?** `SxIL2CPP_v2/CMakeLists.txt` also supports iOS directly: pass `-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DSX_IOS_JAILBROKEN=ON` (and optionally `-DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt"` or `-DSX_IOS_USE_SUBSTRATE=ON`) and link `SxIL2CPP::SxIL2CPP_v2`.

### B3. Bundle Filter `.plist` & Installing Over SSH

Create `MyIosMod/MyIosMod.plist` so the jailbreak tweak injector only loads your mod into the target Unity game (never into SpringBoard or system daemons):

```xml
{ Filter = { Bundles = ( "com.company.game" ); }; }
```

Replace `"com.company.game"` with the game's exact `CFBundleIdentifier` (found inside the game's `Info.plist`).

Build the `.deb` and install it onto your jailbroken iPhone over SSH:

```bash
# Replace <iphone-ip> with your iPhone's local Wi-Fi IP address
THEOS_DEVICE_IP=<iphone-ip> THEOS_DEVICE_PORT=22 make clean package install FINALPACKAGE=1
```

Then launch (or force-quit and relaunch) the game on your iPhone.

---

## 6. Manual `config.h` Override (Optional)

By default, [`config.h`](../../config.h) defines `SX_AUTO_DETECT_PLATFORM 1`, automatically detecting iOS (`__APPLE__` + `<TargetConditionals.h>` `TARGET_OS_IPHONE`) and ARM64 (`__aarch64__`), and reading `SX_IOS_JAILBROKEN` / `SX_IOS_USE_SUBSTRATE` from your compiler `-D` flags (which `SxIL2CPP_v2.theos.mk` sets for you).

If you ever use a custom build system without `-D` flags, you can override platform targeting manually in `SxIL2CPP_v2/config.h` (or via compiler `-D` flags):

```cpp
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_IOS         1
#define SX_ARCH_ARM64           1

// 0 = Non-Jailbroken iOS (Titanox, 6 HW slots + Page engine)
// 1 = Jailbroken iOS (Dobby or Substrate / ElleKit)
#define SX_IOS_JAILBROKEN       0

// 0 = Static Dobby (default when SX_IOS_JAILBROKEN == 1)
// 1 = ElleKit / Cydia Substrate MSHookFunction
#define SX_IOS_USE_SUBSTRATE    0
```

> **Macro Rule:** `config.h` normalizes every unset `SX_PLATFORM_*` and `SX_ARCH_*` macro to `0`. Always write `#if SX_PLATFORM_IOS` (never `#ifdef SX_PLATFORM_IOS`).

---

## 7. Complete Minimal Working `src/Tweak.mm` Starter (Works for BOTH Non-JB & JB!)

This exact starter compiles cleanly under **both Track A (Non-JB Titanox)** and **Track B (JB Dobby / Substrate)** without changing a single line of C++:

- Uses `__attribute__((constructor))` to start **non-blocking** `Sx::InitAsync(...)` — never stalling `dyld` while `UnityFramework` finishes loading.
- Logs environment diagnostics (`Sx::Platform::Env`), sandbox writable directory (`Sx::Platform::Paths::WritableDir()`), PAC status (`Sx::Platform::HasPac`), and live hook budget (`Sx::Hook::SmartRouter::BudgetSummary()`).
- Attaches a **0-HW-slot** per-frame loop and scene-load listener via `Sx::Unity::Lifecycle`.
- Installs a **portable** hook via `Sx::Hook::SmartRouter::HookMethod` / `SmartRouter::Install` whose `ctx.Original(...)` calls the original cleanly on both Titanox (auto-arming single-step after argument evaluation) and Dobby/Substrate!

Create `MyIosMod/src/Tweak.mm`:

```cpp
#include "../SxIL2CPP_v2/include.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace {

// Keep RAII handles alive for the lifetime of the mod.
Sx::Unity::Lifecycle::LifecycleToken g_frameTok;
Sx::Unity::Lifecycle::LifecycleToken g_sceneTok;
Sx::Hook::SmartHookHandle            g_methodHook;
Sx::Hook::SmartHookHandle            g_rawHook;
std::atomic<uint64_t>                g_frameCount{0};

// Example 1: Managed method hook callback via SmartRouter + HookHub.
// Works identically on Non-JB Titanox (auto-arms single-step) and JB Dobby/Substrate!
using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);

void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx,
                  Il2CppObject*                         self,
                  float                                 amount,
                  const MethodInfo*                     mi) {
    // Reduce incoming damage by 50% and forward cleanly to the original method.
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi);
}

// Example 2: Raw function address hook via SmartRouter::Install.
// Useful when hooking by resolved pointer / RVA (works on both Non-JB & JB).
using RawTickSig = void(Il2CppObject*, const MethodInfo*);

void OnRawTick(Sx::Hook::HookContext<RawTickSig>& ctx,
               Il2CppObject*                      self,
               const MethodInfo*                  mi) {
    // Let the original run automatically after this callback returns
    // (or call ctx.Original(self, mi); ctx.SkipOriginal(); for custom args).
    (void)ctx;
    (void)self;
    (void)mi;
}

void InstallModHooks() {
    using namespace Sx::Hook;

    // 1. Zero-HW-slot Unity frame loop & scene callbacks (0 Titanox slots!)
    const auto mode = Sx::Unity::Lifecycle::Start();
    SX_LOG_INFO("MyIosMod", "Unity::Lifecycle attached via %s",
                Sx::Unity::Lifecycle::AttachModeName(mode));

    g_frameTok = Sx::Unity::Lifecycle::OnFrame([](float /*deltaTime*/) {
        const uint64_t f = g_frameCount.fetch_add(1u, std::memory_order_relaxed);
        if (f == 0u) {
            SX_LOG_INFO("MyIosMod", "First Unity main-thread frame reached!");
        }
    });

    g_sceneTok = Sx::Unity::Lifecycle::OnSceneLoaded([](std::string_view sceneName, int loadMode) {
        SX_LOG_INFO("MyIosMod", "Scene loaded: %.*s (mode=%d)",
                    static_cast<int>(sceneName.size()), sceneName.data(), loadMode);
    });

    // 2. Method hook via SmartRouter (auto-picks ICall -> VTable -> PageFault -> Hardware/Inline)
    // Replace "PlayerHealth" / "TakeDamage" with a real class & method from your target game.
    if (Sx::Image asmCSharp = Sx::Image::AssemblyCSharp()) {
        if (Sx::Class playerCls = asmCSharp.Class("PlayerHealth")) {
            if (Sx::Method dmgMethod = playerCls.Method("TakeDamage", 1)) {
                g_methodHook = SmartRouter::HookMethod<TakeDamageSig>(dmgMethod, &OnTakeDamage);
                SX_LOG_INFO("MyIosMod", "TakeDamage hook active=%d tier=%s",
                            g_methodHook.IsActive() ? 1 : 0,
                            HookTierName(g_methodHook.ActiveTier()));
            }
            if (Sx::Method rawMethod = playerCls.Method("InternalTick", 0)) {
                if (void* ptr = reinterpret_cast<void*>(rawMethod.MethodPointer())) {
                    // Cold/infrequent targets can use HookFreq::Cold -> 0 HW slots via PageFault on Non-JB!
                    SmartHookOptions opts{};
                    opts.freq = HookFreq::Normal;
                    g_rawHook = SmartRouter::Install<RawTickSig>(ptr, &OnRawTick, nullptr, opts);
                    SX_LOG_INFO("MyIosMod", "Raw hook active=%d tier=%s",
                                g_rawHook.IsActive() ? 1 : 0,
                                HookTierName(g_rawHook.ActiveTier()));
                }
            }
        }
    }

    // 3. Log live slot budget so you always know how many HW slots remain on Non-JB iOS!
    const TierBudget b = SmartRouter::GetBudget();
    SX_LOG_INFO("MyIosMod", "Hook budget: %s (HW slots used: %zu / %zu)",
                SmartRouter::BudgetSummary().c_str(),
                b.activeHwSlots,
                b.maxHwSlots);
}

void OnIl2CppReady(Sx::InitResult result, void* /*userData*/) {
    if (result != Sx::InitResult::Ok && result != Sx::InitResult::AlreadyInitialized) {
        SX_LOG_ERROR("MyIosMod", "Sx::InitAsync failed (code=%u)", static_cast<unsigned>(result));
        return;
    }

    namespace Env   = Sx::Platform::Env;
    namespace Paths = Sx::Platform::Paths;

    const std::string writableDir = Paths::WritableDir();
    (void)Paths::EnsureDir(writableDir);

    SX_LOG_INFO("MyIosMod", "Env: %s", Env::Summary().c_str());
    SX_LOG_INFO("MyIosMod", "iOS build SX_IOS_JAILBROKEN=%d | runtime JB=%d | arm64e PAC=%d",
                SX_IOS_JAILBROKEN,
                Env::IsIosJailbrokenRuntime() ? 1 : 0,
                Sx::Platform::HasPac ? 1 : 0);
    SX_LOG_INFO("MyIosMod", "WritableDir (sandbox Documents): %s", writableDir.c_str());
    SX_LOG_INFO("MyIosMod", "Initial budget: %s", Sx::Hook::SmartRouter::BudgetSummary().c_str());

#if SX_ENABLE_CRASHGUARD
    (void)Sx::CrashGuard::Install({
        .outputDir            = writableDir,
        .captureManagedStack  = false,
        .chainPreviousHandler = true,
    });
#endif

    InstallModHooks();

#if SX_ENABLE_DEVBRIDGE
    // Development only! Forward port 9229 over USB with: iproxy 9229 9229
    Sx::DevBridge::Options db{};
    db.bindAddress = "127.0.0.1";
    db.port        = 9229;
    db.allowWrites = true;
    if (Sx::DevBridge::Start(db)) {
        SX_LOG_INFO("MyIosMod", "DevBridge listening on %s", Sx::DevBridge::EndpointUrl().c_str());
    }
#endif
}

} // namespace

__attribute__((constructor))
static void MyIosModEntry() {
    // Non-blocking async init: waits safely for UnityFramework (via _dyld_register_func_for_add_image)
    // without ever blocking dyld or main-thread startup!
    Sx::InitOptions opts{};
    opts.moduleName = SX_GAME_ASSEMBLY_NAME; // "UnityFramework" on iOS (with main-binary fallback)
    opts.timeoutMs  = 20000;
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
}

__attribute__((destructor))
static void MyIosModExit() {
    g_rawHook.Reset();
    g_methodHook.Reset();
    g_sceneTok.Reset();
    g_frameTok.Reset();
    Sx::Shutdown();
}
```

---

## 8. Live Debugging on iPhone Over USB (`iproxy` + `DevBridge`)

Because you must **not** attach Xcode/LLDB while testing Titanox hooks on a non-jailbroken iPhone, **`Sx::DevBridge` over USB (`iproxy`)** is the fastest way to inspect live logs, search classes, edit object fields on Unity's main thread, check Titanox telemetry, and stream a full `dump.json` straight to your PC or Mac — **with zero jailbreak required!**

### Step 1: Enable `DevBridge` in a Development Build

In your `Makefile` (or on the command line), build with `SX_ENABLE_DEVBRIDGE=1`:

```bash
make SX_ENABLE_DEVBRIDGE=1
```

> **Development only:** Never ship `SX_ENABLE_DEVBRIDGE=1` in public/Release builds (`DevBridge.hpp` emits a `#pragma message` reminder whenever `NDEBUG` is defined).

### Step 2: Forward the `DevBridge` Port Over USB with `iproxy`

Install `iproxy` once on your computer:
- **macOS:** `brew install libimobiledevice`
- **Ubuntu / WSL2:** `sudo apt install -y libusbmuxd-tools`

Connect your iPhone via USB, launch your modded game directly on the iPhone, and run:

```bash
# Forward local TCP port 9229 (DevBridge default) to the iPhone over USB
iproxy 9229 9229
```

*(If you changed `db.port` in `Tweak.mm`, substitute that port number on both sides of `iproxy`.)*

### Step 3: Explore Live via Browser or Zero-Pip CLI (`tools/sx_cli.py`)

- **Browser UI:** Open **`http://127.0.0.1:9229`** in Chrome, Safari, or Firefox to use the built-in **SxExplorer** web interface (Live Logs, Hooks & Telemetry, Class & Query Explorer, and 1-click Dump Download).
- **Zero-Pip Python CLI (`SxIL2CPP_v2/tools/sx_cli.py`, Python 3.10+ stdlib only):**

  ```bash
  # Launch an interactive REPL connected to your iPhone over USB
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229

  # Single-shot JSON-RPC checks (runtime info, recent logs, Titanox telemetry, loaded scenes)
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd info
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd logs.recent
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd hooks.telemetry
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --cmd scenes.list

  # Stream a live IL2CPP dump directly to your computer (zero files left on iPhone!)
  python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --dump-out ios_dump.json --dump-mode json
  ```

  *(If you set `db.authToken = "my-secret"` in `Tweak.mm`, pass `--token my-secret` to each `sx_cli.py connect` command.)*

---

## 9. Troubleshooting & Common Beginner Errors

| Symptom / Error | Root Cause | Fix |
| --- | --- | --- |
| **App crashes or freezes immediately on Non-JB iOS when launched from Xcode / LLDB** | LLDB claims the task's `EXC_MASK_BREAKPOINT` Mach exception port, conflicting with Titanox's `task_set_exception_ports`. | Disconnect Xcode/LLDB and launch the sideloaded app normally from the iPhone Home Screen. Use `DevBridge` + `iproxy` (Section 8) and `CrashGuard` for debugging. |
| **7th native hook returns `Sx::Hook::Status::LimitReached` on Non-JB iOS** | Apple Silicon CPUs only expose 6 hardware breakpoint registers (`DBGBVR0–5`). | Move frame loops to `Unity::Lifecycle` (0 slots), C# events/UI buttons to `ManagedCallback` / `EventSubscription` (0 slots), virtual & ICall methods to `SmartRouter::HookMethod` / `InstallICall` (0 slots), cold/one-shot methods to `HookFreq::Cold` / `OneShot` (0 slots), and shared targets to `HookHub`. Print `SmartRouter::BudgetSummary()` to audit slot usage. |
| **Detour freezes or loops infinitely when calling the original on Non-JB iOS** | Invoking a raw function pointer from `Hook::Original()` re-triggers Titanox's hardware breakpoint without arming single-step pass-through. | Always call originals through `ctx.Original(...)` (`HookContext`), `handle.CallOriginal<Ret>(...)` (`SmartHookHandle`), or `scopedHook.Original(...)` (`ScopedHook`). |
| **`Sx::Init` fails with `InitResult::ModuleNotFound` (cannot find `UnityFramework`)** | Calling synchronous `Sx::Init()` inside `__attribute__((constructor))` runs before `UnityFramework` has been mapped by `dyld` (and can deadlock loader locks). | Always call **`Sx::InitAsync(...)`** inside your constructor (as shown in Section 7), which watches image loads via `_dyld_register_func_for_add_image`. |
| **`EXC_BAD_ACCESS` / PAC crash on `arm64e` when reading or comparing function pointers** | `arm64e` function pointers carry PAC signature bits in their upper bits; reading raw bytes or doing pointer arithmetic without stripping PAC faults. | Strip PAC bits with `SX_STRIP_PAC(ptr)` before inspecting code bytes or comparing addresses, and sign callable function pointers with `SX_SIGN_PAC_FN(ptr)` — or let `Sx::Hook` / `VTableHook` handle it automatically. |
| **Build errors about missing SDK, C++20 features (`<span>`, `requires`), or missing `libc++` symbols** | `$THEOS/sdks/` has no iOS SDK, `-std=c++20` is missing, or deployment target is below iOS 14.0. | Extract a patched `iPhoneOS*.sdk` into `$THEOS/sdks/`, keep `$(SXIL2CPP_CCFLAGS)` on `MyIosMod_CCFLAGS`, and set `TARGET := iphone:clang:latest:14.0`. |
| **Rootless `.deb` installs cleanly but tweak never loads on Dopamine / iOS 15–16+** | Package was built in legacy Rootful layout (`/Library/...` instead of `/var/jb/Library/...`) or `MyIosMod.plist` has the wrong bundle ID. | Add `THEOS_PACKAGE_SCHEME = rootless` at the top of your `Makefile`, run `make clean package install`, and double-check `CFBundleIdentifier` in `MyIosMod.plist`. |
| **`Sx::Memory::Patch` fails with `PatchStatus::CodesignForbidden` on Non-JB iOS** | Expected by design — Apple's W^X enforcement forbids writing executable `__TEXT` pages on stock iOS. | On Non-JB iOS, replace `__TEXT` patches with `SmartRouter` / `VTableHook` hooks or C# field writes. Executable `__TEXT` patching is supported on jailbroken builds (`SX_IOS_JAILBROKEN := 1`). |
| **Sideloaded app crashes on startup with `Library not loaded: .../CydiaSubstrate.framework/...`** | Theos auto-linked `CydiaSubstrate` into your Non-JB `.dylib` (or Logos `%hook` syntax pulled it in). | Set `SX_IOS_JAILBROKEN := 0`, `SX_IOS_USE_SUBSTRATE := 0`, and `MyIosMod_USE_SUBSTRATE := 0` in your `Makefile`, avoid `%hook` macros, and verify with `otool -L .theos/obj/MyIosMod.dylib`. |

---

## 10. Next Steps & Cross-References

### Sibling Platform Setup Guides

- [Windows Setup Guide](Windows.md) — Visual Studio 2022 `.vcxproj` / `.props`, CMake, static MinHook, Wine/Proton & Steam Deck
- [Linux Setup Guide](Linux.md) — CMake, `prebuild_dobby.sh`, `LD_PRELOAD` / injection, `x86_64` & `aarch64`
- [Android Setup Guide](Android.md) — Gradle/CMake, `ndk-build`, Non-Root APK/Gadget/LSPatch & BlueStacks/emulators

### Core Documentation

- [GettingStarted.md](../GettingStarted.md) — Drop-in vs. modular headers, `config.h` toggles, and Core subsystem reference
- [Platforms.md](../Platforms.md) — 4-platform ABI matrix, `Platform/*.hpp` (`Platform`, `DynLib`, `SafeMem`, `Paths`, `ModuleWatcher`, `Env`)
- [Hooking.md](../Hooking.md) — Complete `SmartRouter`, `HookHub`, `VTableHook`, `Quiescence`, `ScopedHook`, `Memory::Patch`, and Titanox reference
- [DevBridgeAndTooling.md](../DevBridgeAndTooling.md) — `DevBridge` JSON-RPC 2.0 API, `CrashGuard`, `Tracer`, `Watch`, and `sx_cli.py`
- [APIReference.md](../APIReference.md) — Master symbol index across all `SxIL2CPP_v2` headers

### iOS Deep-Dive Vault Notes & Recipes

- [Non-JB iOS 6-Hook Budget Strategy](../../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
- [Titanox Non-JB iOS](../../obsidian_vault/06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md)
- [Recipe — Non-JB iOS Mod Under 6-Hook Limit](../../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
