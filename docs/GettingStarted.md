# Getting Started & Core Subsystem Reference

`SxIL2CPP_v2` is a modular, cross-platform **C++20** IL2CPP runtime toolkit for **Windows**, **Linux**, **Android** (Root & Non-Root), and **iOS** (Jailbroken & Non-Jailbroken) across **Unity 2018 through Unity 6+**.

This guide is both the onboarding manual and the complete **Core Subsystem API Reference** covering drop-in vs. modular headers, [`config.h`](../config.h) compile-time toggles, and every public symbol across all **15 headers** in `include/SxIL2CPP/Core/*.hpp`.

> **See also:** [APIReference.md](APIReference.md) (master symbol index) · [Platforms.md](Platforms.md) (OS build guides & `Platform/*.hpp` reference) · [ResolverAndPatterns.md](ResolverAndPatterns.md) (`API/*.hpp`, `Mirror`, `Bindings` v2, `Query` v2) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`System/*.hpp` & GC safety) · [UnityHelpers.md](UnityHelpers.md) · [Hooking.md](Hooking.md) · [Platform & Core MOC](../obsidian_vault/02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md)
>
> **First-time OS build setup?** Follow a step-by-step beginner guide for your target platform: [Windows (`setup/Windows.md`)](setup/Windows.md) · [Linux (`setup/Linux.md`)](setup/Linux.md) · [Android (`setup/Android.md`)](setup/Android.md) · [iOS (`setup/iOS.md`)](setup/iOS.md)

---

## 1. Drop-In vs. Modular Umbrella Headers

Place `SxIL2CPP_v2/` anywhere inside your project tree. Every public header uses relative includes only, requires **C++20** (`/std:c++20` on MSVC, `-std=c++20` on Clang/GCC), and passes the strict zero-`-I` header hygiene gate (`SX_HEADER_HYGIENE_TESTS=ON`) with **zero OS SDK leakage** (`<Windows.h>`, `<winsock2.h>`, `<dlfcn.h>`), **zero third-party hooking header leakage** (MinHook/Dobby/Titanox), and **zero heavy STL leakage** (`<iostream>`, `<sstream>`, `<fstream>`, `<regex>`, `<thread>`, and `<coroutine>` unless `SX_ENABLE_COROUTINES == 1`).

```cpp
// Option 1: Single drop-in header (full toolkit + ergonomic namespace Sx aliases)
#include "./SxIL2CPP_v2/include.h"

// Option 2: Modular headers for faster incremental builds (zero -I flags required)
#include "./SxIL2CPP_v2/core.h"      // Platform + Core + Memory/Patch
#include "./SxIL2CPP_v2/api.h"       // core.h + API reflection + Query v2 + Mirror
#include "./SxIL2CPP_v2/system.h"    // api.h + System BCL & Math
#include "./SxIL2CPP_v2/unity.h"     // system.h + UnityEngine facades & Lifecycle
#include "./SxIL2CPP_v2/hooks.h"     // core.h + Quiescence/Hook/VTableHook/HookHub/SmartRouter
#include "./SxIL2CPP_v2/inspector.h" // api.h + ObjectInspector & ObjectScanner
#include "./SxIL2CPP_v2/dumper.h"    // 100% standalone runtime dumpers (zero Core/API dep)
```

### Umbrella Header Dependency Map

| Umbrella Header | Pulls In | CMake Target | Purpose |
|---|---|---|---|
| [`core.h`](../core.h) | [`config.h`](../config.h), `Platform/*.hpp` (6), `Core/*.hpp` (15), `Memory/Patch.hpp` | `SxIL2CPP::Core` | Platform abstraction, IL2CPP exports, init/shutdown, dynamic `RuntimeLayout`, `CacheRegistry`, `ThreadGuard`, GC handles, marshaling, `Bindings` v2, `ICall`, `Log`, `Result`, `DebugChecks`, `Dispatcher`, `Profile`, atomic `Memory::Patch`. |
| [`api.h`](../api.h) | `core.h`, `API/*.hpp` (15) | `SxIL2CPP::Core` | Metadata handles (`Domain`..`Object`, `Exception`), `NameClassifier`, `<4 MiB` `MetadataIndex`, `Query` v2, declarative `Sx::Mirror`. |
| [`system.h`](../system.h) | `api.h`, `System/*.hpp` (13) | `SxIL2CPP::Core` | `Math`, `Nullable`/`Span`/`KeyValuePair`, `String`/`SmallCStr`, `TypeMap`, `Array`/`ByteArray`, `List`, `Dictionary`, `ManagedArg`, `HashSet`/`Queue`/`Stack`, `ModernTypes`, `Delegate`/`ManagedCallback`/`EventSubscription`, `Enum`, `Diagnostics`. |
| [`unity.h`](../unity.h) | `system.h`, `Unity/*.hpp` (9) | `SxIL2CPP::Core` | `UnityObject`/`UnityObjectPtr`, `TripleSnapshot`/`UnityObjectCache`, `Screen`/`CameraProjection`, `Engine`, `Lifecycle`, `Coroutine` (opt-in), `Physics`, `Rendering`, `Services`. |
| [`hooks.h`](../hooks.h) | `core.h`, `Hooking/*.hpp` (5) | `SxIL2CPP::Hooks` | `Quiescence`, `Hook`/`ScopedHook`, `VTableHook` (also in `Core`), `HookHub`, `SmartRouter`/`ICallHook`. |
| [`inspector.h`](../inspector.h) | `api.h`, `Inspector/*.hpp` (2) | `SxIL2CPP::Inspector` | Cycle-safe `ObjectInspector` and GC-safe `ObjectScanner`. |
| [`dumper.h`](../dumper.h) | `config.h`, `Dumper/{DumperCommon,Dumper}.hpp` | `SxIL2CPP::Dumper` | **100% standalone** runtime dumpers (`Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, `RunPipeline`) with **zero** `Core`, `API`, or `Sx::Init()` dependency. |
| [`include.h`](../include.h) | All above + `Binary/*.hpp` (5), `Diagnostics/{CrashGuard,Tracer,Watch}.hpp`, `DevBridge/DevBridge.hpp`, and 22 `namespace Sx` aliases | `SxIL2CPP::SxIL2CPP_v2` | Single drop-in header exposing the entire toolkit plus ergonomic C#-style `Sx::*` aliases (`Sx::byte`, `Sx::String`, `Sx::Array`, `Sx::ByteArray`, `Sx::List`, `Sx::Dictionary`, `Sx::HashSet`, `Sx::Queue`, `Sx::Stack`, `Sx::DateTime`, `Sx::TimeSpan`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple`, `Sx::NativeArray`, `Sx::Task`, `Sx::AsyncOperation`, `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::ManagedCallback`, `Sx::EventSubscription`, `Sx::ManagedArg`). |

> **Modular vs. `include.h` Namespaces:** If you include `system.h` instead of `include.h`, use the canonical `Sx::System::*` names (note that `Sx::ToIl2CppClass<T>` is hoisted into `namespace Sx` by `System/TypeMap.hpp` directly). See [ManagedTypesAndGC.md](ManagedTypesAndGC.md) and [Config & Umbrellas](../obsidian_vault/02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md).

---

## 2. Configuring `config.h`

All build-time switches live in [`config.h`](../config.h). Every macro is guarded with `#ifndef`, so you can either edit `config.h` directly or override any macro via compiler `-D` flags, CMake `-DSX_*=...`, `Android.mk`, or Theos `Makefile`.

### Platform & Architecture Auto-Detection

`SX_AUTO_DETECT_PLATFORM` defaults to `1` and inspects standard compiler macros automatically. Unset macros are normalized to `0`, and `config.h` emits a compile-time `#error` if zero or multiple OS/architecture macros are active.

| Macro | Values | Auto-Detected From | Notes |
|---|---|---|---|
| `SX_AUTO_DETECT_PLATFORM` | `1` (default) / `0` | — | Set to `0` to specify OS and CPU manually. |
| `SX_PLATFORM_WINDOWS` | `0` / `1` | `_WIN32`, `_WIN64` | Windows MSVC/Clang-cl (`x64` or `x86`). |
| `SX_PLATFORM_ANDROID` | `0` / `1` | `__ANDROID__` | Android NDK (Root & Non-Root). |
| `SX_PLATFORM_IOS` | `0` / `1` | `__APPLE__` + `<TargetConditionals.h>` `TARGET_OS_IPHONE` | iOS `arm64` / `arm64e`. |
| `SX_PLATFORM_LINUX` | `0` / `1` | `__linux__` (when not Android) | Linux `x86_64` / `aarch64`. |
| `SX_ARCH_X64` | `0` / `1` | `__x86_64__`, `_M_X64`, `_M_AMD64` | 64-bit x86-64. |
| `SX_ARCH_ARM64` | `0` / `1` | `__aarch64__`, `_M_ARM64` | 64-bit ARM64 / ARM64e. |
| `SX_ARCH_ARM32` | `0` / `1` | `__arm__`, `_M_ARM` | 32-bit ARM (`armeabi-v7a`, Thumb-aware). |
| `SX_ARCH_X86` | `0` / `1` | `__i386__`, `_M_IX86` | 32-bit x86 (`Win32` / Android `x86`). |
| `SX_PLATFORM_POSIX` | `0` / `1` | Derived (`ANDROID \|\| IOS \|\| LINUX`) | Convenience family flag. |
| `SX_ARCH_64BIT` / `SX_ARCH_32BIT` | `0` / `1` | Derived (`X64 \|\| ARM64`) | Convenience pointer-width flags. |

> **Critical Preprocessor Rule:** Always test platform and feature macros with `#if SX_PLATFORM_WINDOWS` (testing numeric value `0` vs `1`), **never** `#ifdef SX_PLATFORM_WINDOWS`, because `config.h` defines every unset macro to `0`.

```cpp
// Manual cross-compilation override (pass via -D flags or edit config.h)
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_ANDROID     1
#define SX_ARCH_ARM64           1
```

### Feature Toggles, iOS Hooking Mode & Runtime Defaults

Opt-in diagnostics and analysis modules default to `0` and compile down to **zero-overhead inline no-op stubs** (zero `.cpp` objects linked, zero binary bloat, zero runtime threads or sockets). See [Compile-Time & Opt-In Policy](../obsidian_vault/01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md).

| Macro | Default | Subsystem / Behavior | Reference |
|---|---|---|---|
| `SX_IOS_JAILBROKEN` | `0` | `0` = Non-JB iOS (Titanox HW breakpoints, **max 6 active HW hooks** + NX page fallback). `1` = Jailbroken iOS (Dobby inline hooks). | [Platforms.md](Platforms.md), [Hooking.md](Hooking.md) |
| `SX_IOS_USE_SUBSTRATE` | `0` | When `SX_IOS_JAILBROKEN == 1`, set `1` to dynamically resolve ElleKit / Cydia Substrate `MSHookFunction` (skips building Dobby). | [Platforms.md](Platforms.md) |
| `SX_ENABLE_LOGGING` | `1` | `0` compiles all `SX_LOG_*` macros out to `((void)0)`. | [Section 3.11](#311-thread-safe-multi-sink-logging-coreloghpp) |
| `SX_ENABLE_HOOKS` | `1` | `0` omits native hooking backends (`VTableHook` remains available in `SxIL2CPP::Core`). | [Hooking.md](Hooking.md) |
| `SX_ENABLE_DUMPER` | `1` | `0` omits standalone runtime dumpers (`SxIL2CPP::Dumper`). | [Dumpers.md](Dumpers.md) |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Release | Enables one-shot `SX_CHECK_*` assertions and `MirrorMethod`/`MirrorProperty` bind-time ABI diagnostics; compiles to `((void)0)` when `0`. | [Section 3.13](#313-debug-checks--bind-time-abi-verification-coredebugcheckshpp) |
| `SX_ENABLE_DEVBRIDGE` | `0` | Opt-in HTTP/WebSocket live explorer (`Sx::DevBridge`). **Dev only** — emits a compile-time warning in Release builds. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `SX_ENABLE_PROFILES` | `0` | Opt-in `buildId`-keyed `BindingSet` cache & metadata-validated JSON hotfix overrides (`Sx::Profile`). | [Section 3.15](#315-binding-cache--hotfix-profiles-coreprofilehpp) |
| `SX_ENABLE_CRASHGUARD` | `0` | Opt-in crash diagnostics handler & JSON report generator (`Sx::CrashGuard`). | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | Opt-in `Sx::Binary::*` (`ImageView`, `FunctionIndex`, SIMD `Pattern`/`Arm64Pattern`, `XRefEngine`, `GlobalMetadataView`, `ExportRecovery`). | [BinaryAnalysis.md](BinaryAnalysis.md) |
| `SX_ENABLE_COROUTINES` | `0` | Opt-in C++20 frame-paced `Sx::Unity::Coro<T>` (zero `<coroutine>` header inclusion when `0`). | [UnityHelpers.md](UnityHelpers.md) |
| `SX_ENABLE_TRACER` | `0` | Opt-in zero-HW-slot `MethodInfo::invoker_method` call tracer & Perfetto exporter (`Sx::Tracer`). | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `SX_ENABLE_WATCH` | `0` | Opt-in field diff watcher & 4-platform write-trap attribution (`Sx::Watch`). | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `SX_INIT_TIMEOUT_MS` | `15000` | Default `Sx::Init()` wait timeout in milliseconds. | [Section 3.3](#33-runtime-initialization--shutdown-coreinitializerhpp) |
| `SX_GAME_ASSEMBLY_NAME` | Per-OS | `"GameAssembly.dll"` (Windows), `"libil2cpp.so"` (Android/Linux), `"UnityFramework"` (iOS). | [Platforms.md](Platforms.md) |

---

## 3. Core Subsystem API Reference (`include/SxIL2CPP/Core/*.hpp`)

All 15 Core headers are pulled in by [`core.h`](../core.h) (alongside `Platform/*.hpp` documented in [Platforms.md](Platforms.md) and `Memory/Patch.hpp` documented in [BinaryAnalysis.md](BinaryAnalysis.md)).

### 3.1 Opaque VM Types, `ManagedHandle` Concept & ECMA-335 Attributes (`Core/Types.hpp`)

> **See also:** [Types & Handles](../obsidian_vault/02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md)

`Core/Types.hpp` defines the global opaque C-ABI IL2CPP struct forward declarations, the `Sx::ManagedHandle` C++20 concept, `Sx::TypeEnum`, and ECMA-335 metadata attribute constants — with zero dependency on Unity's `il2cpp-api-types.h`.

**Global C-ABI Forward Declarations & Aliases:**

- **Opaque Structs (21):** `Il2CppDomain`, `Il2CppAssembly`, `Il2CppImage`, `Il2CppClass`, `Il2CppType`, `FieldInfo`, `MethodInfo`, `PropertyInfo`, `EventInfo`, `Il2CppObject`, `Il2CppString`, `Il2CppArray`, `Il2CppThread`, `Il2CppException`, `Il2CppReflectionType`, `Il2CppReflectionMethod`, `Il2CppCustomAttrInfo`, `Il2CppManagedMemorySnapshot`, `Il2CppGenericClass`, `Il2CppGenericInst`, `Il2CppGenericContext`.
- **Typedefs:** `using Il2CppChar = char16_t;`, `using Il2CppArraySize = uintptr_t;`, `using Il2CppMethodPointer = void (*)();`.

**`Sx::ManagedHandleTag` & `Sx::ManagedHandle<T>` Concept:**

```cpp
namespace Sx {

struct ManagedHandleTag {
    constexpr bool operator==(const ManagedHandleTag&) const noexcept = default;
};

template <typename T>
concept ManagedHandle =
    std::is_base_of_v<ManagedHandleTag, std::remove_cvref_t<T>> &&
    std::is_trivially_copyable_v<std::remove_cvref_t<T>> &&
    sizeof(std::remove_cvref_t<T>) == sizeof(void*) &&
    requires(const std::remove_cvref_t<T>& h) { h.Raw(); };

} // namespace Sx
```

Every non-owning managed heap wrapper (`Sx::Object`, `Sx::Exception`, `Sx::Mirror<Derived, Base>`, `Sx::String`, `Sx::Array<T>`, `Sx::List<T>`, `Sx::Dictionary<K, V>`, `Sx::HashSet<T>`, `Sx::Queue<T>`, `Sx::Stack<T>`, `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::Task<T>`, `Sx::AsyncOperation`, and `Sx::Unity::*` handles) inherits `ManagedHandleTag`, is strictly `sizeof(void*)`, and is trivially copyable. Reflection, marshaling, write barriers, and ABI verification detect `ManagedHandle<T>` automatically at compile time.

**`Sx::TypeEnum` (`uint8_t`, ECMA-335 `ELEMENT_TYPE_*` + IL2CPP extensions):**

| Value | Enumerator | Value | Enumerator | Value | Enumerator |
|---|---|---|---|---|---|
| `0x00` | `End` | `0x0C` | `R4` (`float`) | `0x19` | `U` (`UIntPtr`) |
| `0x01` | `Void` | `0x0D` | `R8` (`double`) | `0x1B` | `FnPtr` |
| `0x02` | `Boolean` | `0x0E` | `String` | `0x1C` | `Object` |
| `0x03` | `Char` (`char16_t`) | `0x0F` | `Ptr` | `0x1D` | `SzArray` (`T[]`) |
| `0x04` | `I1` (`int8_t`) | `0x10` | `ByRef` (`ref`/`out`) | `0x1E` | `MVar` (method generic param) |
| `0x05` | `U1` (`uint8_t`) | `0x11` | `ValueType` | `0x1F` | `CModReqd` |
| `0x06` | `I2` (`int16_t`) | `0x12` | `Class` | `0x20` | `CModOpt` |
| `0x07` | `U2` (`uint16_t`) | `0x13` | `Var` (type generic param) | `0x21` | `Internal` |
| `0x08` | `I4` (`int32_t`) | `0x14` | `Array` (multi-dim `T[,]`) | `0x40` | `Modifier` |
| `0x09` | `U4` (`uint32_t`) | `0x15` | `GenericInst` | `0x41` | `Sentinel` |
| `0x0A` | `I8` (`int64_t`) | `0x16` | `TypedByRef` | `0x45` | `Pinned` |
| `0x0B` | `U8` (`uint64_t`) | `0x18` | `I` (`IntPtr`) | `0x55` / `0xFF` | `Enum` / `Il2CppTypeIndex` |

**ECMA-335 Bitmask Namespaces (`uint32_t` constants):**

- `Sx::FieldAttr`: `AccessMask` (`0x0007`), `PrivateScope`, `Private`, `FamAndAssem`, `Assembly`, `Family`, `FamOrAssem`, `Public`, `Static`, `InitOnly`, `Literal`, `NotSerialized`, `HasFieldRVA`, `SpecialName`, `RTSpecialName`, `HasFieldMarshal`, `PinvokeImpl`, `HasDefault`.
- `Sx::MethodAttr`: `AccessMask` (`0x0007`), `PrivateScope`, `Private`, `FamAndAssem`, `Assem`, `Family`, `FamOrAssem`, `Public`, `UnmanagedExport`, `Static`, `Final`, `Virtual`, `HideBySig`, `VtableLayoutMask` (`ReuseSlot` / `NewSlot`), `Strict`, `Abstract`, `SpecialName`, `RTSpecialName`, `PinvokeImpl`, `HasSecurity`, `RequireSecObject`.
- `Sx::TypeAttr`: `VisibilityMask` (`0x0007`: `NotPublic`, `Public`, `NestedPublic`, `NestedPrivate`, `NestedFamily`, `NestedAssembly`, `NestedFamAndAssem`, `NestedFamOrAssem`), `LayoutMask` (`AutoLayout`, `SequentialLayout`, `ExplicitLayout`), `ClassSemanticsMask` (`Class`, `Interface`), `Abstract`, `Sealed`, `SpecialName`, `RTSpecialName`, `Import`, `Serializable`, `HasSecurity`, `BeforeFieldInit`.
- `Sx::ParamAttr`: `In`, `Out`, `Lcid`, `Retval`, `Optional`, `HasDefault`, `HasFieldMarshal`.

---

### 3.2 Runtime Exports & Single-Pass `O(S)` Affix Recovery (`Core/Exports.hpp`)

> **See also:** [Exports](../obsidian_vault/02%20-%20Platform%20&%20Core/Exports.md) · [Platforms.md](Platforms.md) (`DynLib`) · [BinaryAnalysis.md](BinaryAnalysis.md) (`ExportRecovery`)

`Core/Exports.hpp` declares the master X-macro table `SX_IL2CPP_EXPORTS(REQ, OPT)` covering **166 IL2CPP C-API exports** (**76 required** + **90 optional**) across 13 categories: Domain & Assemblies, Image, Class, Type, Field, Method, Property, Object & Runtime Invoke, String, Array, Thread, GC & GCHandle, VM Header Size/Offset Helpers, Custom Attributes, Exceptions, Internal Calls & Allocator, and Memory Snapshot.

| Symbol | Signature / Description |
|---|---|
| `SX_IL2CPP_EXPORTS(REQ, OPT)` | Master X-macro generating function-pointer fields for all 76 `REQ` and 90 `OPT` exports. Callers must always null-check `OPT` pointers before invoking. |
| `Sx::CustomExportResolver` | `std::function<void*(std::string_view symbolName)>` — optional user or `Sx::Binary::ExportRecovery::BuildResolver()` hook invoked before OS symbol lookup. |
| `Sx::Exports` | Flat struct containing one typed function pointer field per `il2cpp_*` export (all initialized to `nullptr`). |
| `Sx::GetExports()` | `const Exports& GetExports() noexcept` — returns the global resolved export table populated by `Sx::Init()`. |
| `Sx::ResolveExports(...)` | `bool ResolveExports(const Platform::ModuleHandle& mod, const CustomExportResolver& customResolver, bool allowObfuscatedFallback) noexcept` — lifecycle helper called by `Sx::Init()`. |
| `Sx::ResetExports()` | `void ResetExports() noexcept` — zeroes the export table during `Sx::Shutdown()`. |

**Two-Pass Resolution Algorithm:**

1. **Pass 1 (Fast Direct Lookup):** For each of the 166 canonical names, invokes `customResolver(name)` (if provided), then falls back to `Platform::GetSymbol(mod, name)`. Zero export-table scanning when exports are unobfuscated.
2. **Pass 2 (Single-Pass `O(S)` Affix Learner — triggered only if any required export is missing):** Walks the PE/ELF/Mach-O export table **once** via `Platform::EnumerateExports()`. Exact matches resolve in `O(1)` via a 512-bucket FNV-1a table. When `allowObfuscatedFallback == true`, symbols containing `"il2cpp_"` vote on arbitrary `(prefix, suffix)` pairs against 11 longest-first canonical anchors (e.g., `il2cpp_property_get_get_method`, `il2cpp_domain_get_assemblies`, `il2cpp_class_from_name`). Once two votes agree on a unique anchor, the affix locks (e.g., `game_il2cpp_*_wasting_your_life`), pre-lock candidates replay from a bounded buffer, and every remaining export resolves in `O(1)`. For **completely stripped** export tables, supply `opts.customExportResolver = Sx::Binary::ExportRecovery::BuildResolver(...)` (see [BinaryAnalysis.md](BinaryAnalysis.md)).

---

### 3.3 Runtime Initialization & Shutdown (`Core/Initializer.hpp`)

> **See also:** [Initializer](../obsidian_vault/02%20-%20Platform%20&%20Core/Initializer.md) · [Platforms.md](Platforms.md) (`ModuleWatcher`) · [CacheRegistry](#35-lifo-shutdown--cache-teardown-registry-corecacheregistryhpp)

| Symbol | Signature / Fields | Behavior |
|---|---|---|
| `Sx::InitOptions` | `moduleName = SX_GAME_ASSEMBLY_NAME`, `timeoutMs = SX_INIT_TIMEOUT_MS`, `customExportResolver = nullptr`, `allowObfuscatedExports = true`, `attachThread = true`, `probeLayout = true` | Configures synchronous or asynchronous bootstrap. |
| `Sx::InitResult` | `Ok`, `AlreadyInitialized`, `ModuleNotFound`, `MissingRequiredExports`, `DomainUnavailable` | `enum class : uint8_t` status returned by `Init` and delivered to `InitCallback`. |
| `Sx::InitCallback` | `void (*)(InitResult result, void* userData)` | Callback invoked by `InitAsync` on a background worker thread (**outside OS loader locks**). |
| `Sx::Init(options)` | `InitResult Init(const InitOptions& options = {}) noexcept` | Blocking bootstrap: waits for module up to `timeoutMs`, resolves exports, polls `il2cpp_domain_get()` until ready or deadline, optionally attaches calling thread, and runs `ProbeRuntimeLayout()`. **Never call inside `DllMain` or `JNI_OnLoad`.** |
| `Sx::InitAsync(options, cb, ud)` | `void InitAsync(const InitOptions& options, InitCallback callback, void* userData = nullptr) noexcept` | Non-blocking bootstrap backed by `Platform::WatchModule` (`LdrRegisterDllNotification` on Windows, `_dyld_register_func_for_add_image` on iOS, adaptive backoff on Linux/Android). Safe inside `DllMain`, `JNI_OnLoad`, and `__attribute__((constructor))`. Cancels any prior pending async init first. |
| `Sx::CancelInitAsync()` | `void CancelInitAsync() noexcept` | Synchronously cancels and joins an active `InitAsync` worker (safe to destroy `userData` immediately after return; self-call from inside `InitCallback` detaches safely to avoid self-join deadlock). |
| `Sx::Shutdown()` | `void Shutdown() noexcept` | Exact teardown order: (1) `CancelInitAsync()`, (2) `Dispatcher::Shutdown()` (wakes blocked `RunSync` callers), (3) `RunShutdownHooks()` in **LIFO order** while `IsInitialized()` is still `true` (so hooks, `Unity::Lifecycle`, `GcRoot`s, `Bindings`, `Mirror`, `MetadataIndex`, `String::Intern`, and tooling tear down cleanly), (4) clears `g_initialized`/`g_domain`/`g_moduleBase`/`g_module`, (5) `ResetRuntimeLayout()`, (6) `ResetExports()`. |
| `Sx::IsInitialized()` | `bool IsInitialized() noexcept` | Acquire-load check whether the runtime is currently initialized. |
| `Sx::ModuleBase()` | `uintptr_t ModuleBase() noexcept` | Runtime base address of the initialized IL2CPP binary (used for RVA calculations). |
| `Sx::Module()` | `const Platform::ModuleHandle& Module() noexcept` | Handle to the initialized IL2CPP module (e.g., for `Env::ModuleBuildId(Sx::Module())`). |
| `Sx::RawDomain()` | `Il2CppDomain* RawDomain() noexcept` | Cached root `Il2CppDomain*` pointer (or `nullptr` if uninitialized). |

---

### 3.4 3-Tier Dynamic Struct & ABI Probing (`Core/RuntimeLayout.hpp`)

> **See also:** [RuntimeLayout](../obsidian_vault/02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md)

`SxIL2CPP_v2` never hardcodes Mono vs. CoreFX vs. Unity 6 struct offsets. During `Sx::Init()` (when `opts.probeLayout == true`), `ProbeRuntimeLayout()` runs a **3-tier cascade**:

1. **Tier 1 (`LayoutSource::Name`):** Probes known Mono/.NET 4.x, CoreFX, and Unity 6 metadata field names.
2. **Tier 2 (`LayoutSource::Structural`):** If BCL/UnityEngine field names are obfuscated, identifies fields by exact IL2CPP type signatures (for example, discriminating `Dictionary<K,V>`'s `SZARRAY(I4)` `_buckets` vs. `SZARRAY(ValueType)` `_entries`).
3. **Tier 3 (`LayoutSource::Fallback`):** Architecture-verified safe defaults if metadata is stripped.

| Symbol | Members / Signature | Description |
|---|---|---|
| `Sx::LayoutSource` | `Fallback = 0`, `Name = 1`, `Structural = 2` | `enum class : uint8_t` reporting which tier resolved each struct layout. |
| `Sx::LayoutSourceName(src)` | `constexpr const char* LayoutSourceName(LayoutSource src) noexcept` | Returns `"Name"`, `"Structural"`, or `"Fallback"`. |
| `Sx::RuntimeLayout` | `kInvalidOffset = size_t(-1)`, VM headers (`objectHeaderSize`, `arrayHeaderSize`, `arrayBoundsOffset`, `arrayLengthOffset`, `stringLengthOffset`, `stringCharsOffset`), nested structs `list`, `dictionary`, `delegate`, `multicastDelegate`, `parameterInfo`, `stackFrame`, `unityObject`, ABI probes (`staticMethodHasDummyThis`, `nullableHasValueFirst`, `nullableSource`, `methodInfoSize`), Unity 6 probes (`hasFindObjectsByType`, `unity6MarshalledICalls`), `probed`, `std::string Summary() const` | Complete dynamically probed runtime layout & ABI table. |
| `Sx::Layout()` | `const RuntimeLayout& Layout() noexcept` | Returns the global read-only `RuntimeLayout`. |
| `Sx::ProbeRuntimeLayout()` / `ResetRuntimeLayout()` | `void ProbeRuntimeLayout() noexcept` / `void ResetRuntimeLayout() noexcept` | Lifecycle helpers invoked automatically by `Sx::Init()` / `Sx::Shutdown()`. |

**Probed Sub-Layouts in `Sx::RuntimeLayout`:**

| Sub-Struct | Tracked Offsets & Provenance | Primary Consumers |
|---|---|---|
| `list` (`ListLayout`) | `items`, `size`, `version`, `source` | `Sx::System::List<T>` (`AsSpan`, `Pin`, `Set` `_version` bump) |
| `dictionary` (`DictionaryLayout`) | `buckets`, `entries`, `count`, `freeList`, `freeCount`, `version`, `comparer`, `keys`, `values`, `source` | `Sx::System::Dictionary<K, V>` (`Count`, `ForEach`) |
| `delegate` (`DelegateLayout`) | `methodPtr`, `invokeImpl`, `target`, `method`, `delegateTrampoline`, `extraArg`, `methodCode`, `interpMethod`, `interpInvokeImpl`, `methodInfo`, `originalMethodInfo`, `data`, `methodIsVirtual`, `source` | `Sx::System::Delegate`, `ManagedCallback` |
| `multicastDelegate` | `delegates`, `source` | `Sx::System::MulticastDelegate::InvocationList` |
| `parameterInfo` | `defaultValueImpl`, `nameImpl`, `positionImpl`, `attrsImpl`, `classImpl`, `memberImpl` | Reflection / Dumper metadata |
| `stackFrame` | `ilOffset`, `nativeOffset`, `methodAddress`, `methodIndex`, `methodBase`, `fileName`, `lineNumber`, `columnNumber`, `internalMethodName` | `Sx::System::StackTrace::Capture` |
| `unityObject` | `cachedPtr`, `source` | `Sx::Unity::UnityObject` / `UnityObjectPtr<T>` liveness check |
| ABI & Unity 6 Flags | `staticMethodHasDummyThis` (Unity `<2021.2`), `nullableHasValueFirst` (Mono vs. CoreFX), `methodInfoSize` (88B/48B default, probed up to Unity 6 96B slab), `hasFindObjectsByType`, `unity6MarshalledICalls` | `Method::Invoke`, `BoundMethod`, `MirrorMethod`, `ManagedCallback`, `NullableLayout<T>`, `Unity::Engine` |

---

### 3.5 LIFO Shutdown & Cache Teardown Registry (`Core/CacheRegistry.hpp`)

> **See also:** [CacheRegistry](../obsidian_vault/02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Initializer](#33-runtime-initialization--shutdown-coreinitializerhpp)

Every internal cache (`Image`, `Class` `FlatClassTable`, `Method::Inflate`, `MetadataIndex`, `NameClassifier`, `Bindings`, `Mirror`, `String::Intern`, `List`/`Dict`/`Collections`/`Async` method caches) and subsystem (`Hook`, `HookHub`, `Unity::Lifecycle`, `Coro`, `DevBridge`, `CrashGuard`, `Tracer`, `Watch`) registers a teardown hook here so `Sx::Shutdown()` cleanly resets the entire library in **LIFO order** while `Sx::IsInitialized()` is still `true`.

| Function / Type | Signature | Description |
|---|---|---|
| `Sx::ShutdownHookFn` | `using ShutdownHookFn = void (*)();` | Lightweight C-style shutdown callback. |
| `Sx::RegisterShutdownHook(fn)` | `void RegisterShutdownHook(ShutdownHookFn fn) noexcept` | Registers a persistent function-pointer hook (automatically deduplicated by pointer identity). |
| `Sx::RegisterShutdownHook(cb, oneShot)` | `uint64_t RegisterShutdownHook(std::function<void()> callback, bool oneShot = false)` | Registers a stateful callable hook; returns a non-zero removal token. When `oneShot == true`, removes itself after running once. |
| `Sx::UnregisterShutdownHook(token)` | `void UnregisterShutdownHook(uint64_t token) noexcept` | Unregisters a previously registered callable hook by token. |
| `Sx::RunShutdownHooks()` | `void RunShutdownHooks() noexcept` | Executes all registered hooks in LIFO order (called by `Sx::Shutdown()`). |

---

### 3.6 RAII Thread Attachment (`Core/ThreadGuard.hpp`)

> **See also:** [ThreadGuard](../obsidian_vault/02%20-%20Platform%20&%20Core/ThreadGuard.md) · [Threading & Main-Thread Dispatch](../obsidian_vault/01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)

Every non-Unity native thread (worker threads, ImGui/render hooks, DevBridge sockets, `InitAsync` callbacks) **must** attach to the IL2CPP domain before invoking IL2CPP exports, allocating managed objects, or manipulating GC handles.

| Symbol | Signature | Behavior |
|---|---|---|
| `Sx::ThreadGuard::ThreadGuard()` | `ThreadGuard() noexcept` | Calls `il2cpp_thread_current()`; only calls `il2cpp_thread_attach(RawDomain())` if the thread is not already attached. Non-copyable and non-movable. |
| `Sx::ThreadGuard::~ThreadGuard()` | `~ThreadGuard() noexcept` | Calls `il2cpp_thread_detach(thread_)` **only if** this guard performed the attach AND `Sx::IsInitialized()` is still `true` (never detaches Unity's main thread or an outer scope's thread). |
| `AttachedByGuard()` | `bool AttachedByGuard() const noexcept` | `true` if this guard performed the attach (and will detach on exit). |
| `Thread()` | `Il2CppThread* Thread() const noexcept` | Underlying `Il2CppThread*` (or `nullptr` if attach failed / runtime uninitialized). |
| `operator bool()` | `explicit operator bool() const noexcept` | `true` when `Thread() != nullptr`. |
| `Sx::IsThreadAttached()` | `bool IsThreadAttached() noexcept` | Returns `true` when `il2cpp_thread_current() != nullptr`. |

> **Important:** Attaching a background thread makes IL2CPP metadata and GC operations safe, **not** UnityEngine main-thread APIs (`Transform`, `Camera`, `GameObject::Find`, `Physics`). Marshal UnityEngine calls onto Unity's main thread using [`Sx::Dispatcher`](#314-main-thread-dispatcher-coreunitydispatcherhpp) or [`Sx::Unity::Lifecycle`](UnityHelpers.md).

---

### 3.7 GC Handles & Write Barriers Overview (`Core/GcHandle.hpp`)

> **See also:** [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (complete reference & examples) · [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)

`Core/GcHandle.hpp` provides the four foundational GC primitives used across the entire library:

- **`Sx::GcWriteField(void* obj, void** fieldSlot, void* value) noexcept`** — Incremental/generational GC write barrier invoking `il2cpp_gc_wbarrier_set_field` when exported (fallback: direct store). Used automatically by `Field::Set`, `BoundField::Set`, `MirrorField::Set`, `Array::Set`, and `List::Set`.
- **`Sx::GcRoot<T = Il2CppObject>`** — Move-only RAII **strong root** preventing garbage collection until destruction or `.Reset()`.
- **`Sx::GcPinned<T = Il2CppObject>`** — Move-only RAII **pinned root** preventing collection and relocation while native code accesses raw managed buffers.
- **`Sx::GcWeakRef<T = Il2CppObject>`** — Move-only RAII **weak handle** (`Lock()` atomically promotes to `GcRoot<T>`).

For every method, constructor, lifetime rule, and `UnityObjectPtr<T>` comparison, see [ManagedTypesAndGC.md](ManagedTypesAndGC.md).

---

### 3.8 Call-Scoped Marshaling (`Core/Marshal.hpp`)

> **See also:** [Marshal](../obsidian_vault/02%20-%20Platform%20&%20Core/Marshal.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md)

`Core/Marshal.hpp` (`namespace Sx::Detail`) powers transparent C++↔IL2CPP argument and return marshaling inside `Field`, `Method`, `BoundField`, `BoundMethod`, `MirrorField`, and `MirrorMethod`:

| Helper (`Sx::Detail`) | Purpose |
|---|---|
| `IsGcRoot<T>`, `IsGcPinned<T>`, `IsGcSmartHandleV<T>`, `IsStringLikeArgV<T>` | Compile-time traits identifying `GcRoot<T>`, `GcPinned<T>`, and C++ string-like arguments (`const char*`, `char*`, `std::string_view`, `std::string`). |
| `ToRawHandle(h)` / `FromRawHandle<H>(p)` / `UnwrapObject(obj)` | Zero-overhead conversion between raw `Il2CppObject*`, `ManagedHandle`, `GcRoot`/`GcPinned`, and `nullptr`. |
| `ManagedStringToUtf8(Il2CppString*)` / `AllocManagedString(data, len)` | Full UTF-16 (including 4-byte surrogate pairs) ↔ UTF-8 conversion helpers. |
| `MarshalScope<Capacity = 16>` & `MarshalScope<0>` | Stack-allocated `std::array<GcRoot<Il2CppString>, Capacity>` keeping temporary C++ string arguments GC-rooted for the exact duration of a managed call. When a call has zero string-like arguments, `MarshalScope<0>` is a **zero-overhead empty struct**. |
| `MarshalRuntimeArg(arg, scope)` / `MarshalDirectArg(arg, scope)` | Marshals handles, GC roots, `nullptr`, string literals/`string_view`/`string`, raw pointers, and by-value primitives/structs for `il2cpp_runtime_invoke` (`void** params`) or direct `MethodInfo::methodPointer` calls. |
| `DirectReturnTypeT<R>`, `UnwrapDirectReturn<R>(rawRet)`, `UnwrapRuntimeReturn<R>(retObj)` | Unwraps native or boxed return values into `void`, `ManagedHandle`, `std::string`, raw pointers, or trivially copyable value types (via `il2cpp_object_unbox`). |

---

### 3.9 Lock-Free Bindings, `ResolveChain` & `BindingSet` Overview (`Core/Bindings.hpp`)

> **See also:** [ResolverAndPatterns.md](ResolverAndPatterns.md) (complete API reference) · [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)

`Core/Bindings.hpp` provides lock-free, 3-state atomic metadata bindings (`BindState::{Unresolved, Resolved, Failed}`) with zero `<functional>` overhead (`Detail::TinyResolver<R>`, 32-byte inline SBO), automatic intrusive teardown on `Sx::Shutdown()`, fallback chains (`ResolveChain<PtrT>`, `.Or(...)`), and patch-day startup diagnostics (`BindingSet`, `BindingHealthReport` with top-3 closest candidates):

- **`Sx::BoundClass`** — Atomic cached `Il2CppClass*` binding.
- **`Sx::BoundField<T>`** — Atomic cached field offset & GC-safe `Ptr`/`Get`/`Set`/`GetStatic`/`SetStatic` (logs error and blocks `Ptr`/`Get`/`Set` on static fields).
- **`Sx::BoundMethod<Ret(Args...)>`** — Dual-path method binding supporting zero-boxing `CallDirect` / `CallDirectStatic` / `CallVirtual` AND exception-safe `TryInvoke` / `TryInvokeStatic` / `Invoke` / `InvokeEx` / `InvokeStatic`.
- **`Sx::BindingSet`** — Batch resolver, bind-time ABI/static validator, and `Sx::Profile` cache/override target.

See [ResolverAndPatterns.md](ResolverAndPatterns.md) for every constructor, method, overload, and patch-day example.

---

### 3.10 Internal Calls (`Core/ICall.hpp`)

> **See also:** [ICall](../obsidian_vault/02%20-%20Platform%20&%20Core/ICall.md) · [Hooking.md](Hooking.md) (`ICallHook` / `SmartRouter`) · [UnityHelpers.md](UnityHelpers.md)

Unity's engine methods marked `[MethodImpl(MethodImplOptions.InternalCall)]` bypass managed bytecode and map directly to native C++ engine entry points via `il2cpp_resolve_icall`.

| Symbol | Signature | Behavior |
|---|---|---|
| `Sx::ResolveICallRaw(name)` | `void* ResolveICallRaw(const char* name) noexcept` | Calls `GetExports().il2cpp_resolve_icall(name)` (null-safe). |
| `Sx::ResolveICall<FnPtr>(name)` | `template <typename FnPtr> FnPtr ResolveICall(const char* name) noexcept` | Typed wrapper casting `ResolveICallRaw(name)` to `FnPtr`. |
| `Sx::CachedICall<Ret(Args...)>` | `constexpr explicit CachedICall(const char* name) noexcept` | Lock-free acquire/release lazily cached internal call wrapper. |
| `CachedICall::FnPtr` | `using FnPtr = Ret (*)(Args...);` | Underlying native function pointer type. |
| `CachedICall::Resolve()` | `FnPtr Resolve() const noexcept` | Returns cached pointer on fast path, otherwise resolves once and stores with release semantics. |
| `CachedICall::Valid()` / `operator bool()` | `bool Valid() const noexcept` | Triggers lazy resolve and returns `true` if non-null. |
| `CachedICall::operator()(Args...)` | `Ret operator()(Args... args) const` | Calls the resolved ICall directly (returns `Ret{}` / `void` safely if unresolved). |
| `CachedICall::Reset()` / `Name()` | `void Reset() noexcept` / `const char* Name() const noexcept` | Clears cached pointer / returns registered ICall signature string. |

```cpp
// Zero-overhead lazily resolved Unity internal call
static Sx::CachedICall<float()> g_getDeltaTime{"UnityEngine.Time::get_deltaTime"};
static Sx::CachedICall<void(float)> g_setTimeScale{"UnityEngine.Time::set_timeScale"};

if (g_getDeltaTime) {
    float dt = g_getDeltaTime();
    SX_LOG_DEBUG("Time", "deltaTime=%.4f", dt);
}
```

---

### 3.11 Thread-Safe Multi-Sink Logging (`Core/Log.hpp`)

> **See also:** [Log](../obsidian_vault/02%20-%20Platform%20&%20Core/Log.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) (`logs.recent` & `CrashGuard`)

`Sx::Log` is thread-safe, allocation-free on `noexcept` paths (2 KiB stack formatting buffer + automatic 1023-byte Android `logcat` chunking), records a 64-entry chronological boot ring buffer (consumed by `Sx::DevBridge` and `Sx::CrashGuard`), and supports up to **8 concurrent extra sinks** alongside the platform default sink (`OutputDebugStringA` + stderr on Windows, `__android_log_write` on Android, `os_log`/stderr on iOS, stderr on Linux).

| Symbol (`Sx::Log`) | Signature / Members | Description |
|---|---|---|
| `Level` | `Trace = 0`, `Debug = 1`, `Info = 2`, `Warn = 3`, `Error = 4`, `Off = 5` | `enum class : uint8_t` severity filter. |
| `LogEntry` | `{ uint64_t timestampMs; Level level; std::string tag; std::string message; }` | Snapshot record returned by `GetRecentLogs()`. |
| `SinkFn` | `void (*)(Level level, std::string_view tag, std::string_view message, void* userData)` | Sink callback signature. |
| `SetLevel(level)` / `GetLevel()` | `void SetLevel(Level) noexcept` / `Level GetLevel() noexcept` | Sets or queries global minimum log severity. |
| `SetSink(sink, userData)` | `void SetSink(SinkFn sink, void* userData = nullptr) noexcept` | Overrides the primary platform sink; pass `nullptr` to restore platform default. |
| `AddSink(sink, userData)` | `uint32_t AddSink(SinkFn sink, void* userData = nullptr) noexcept` | Adds an additional concurrent sink (capacity 8) without replacing the platform default. Returns non-zero token, or `0` if full/null. |
| `RemoveSink(token)` | `bool RemoveSink(uint32_t token) noexcept` | Unregisters a sink added with `AddSink()`. |
| `GetRecentLogs()` / `ClearRecentLogs()` | `std::vector<LogEntry> GetRecentLogs()` / `void ClearRecentLogs() noexcept` | Copies or clears the 64-entry ring buffer. |
| `Write(...)` / `WriteFormatted(...)` | `void Write(Level, std::string_view tag, std::string_view msg) noexcept` / `void WriteFormatted(Level, std::string_view tag, const char* fmt, ...) noexcept` | Direct log emission functions. |
| `SX_LOG_TRACE` / `DEBUG` / `INFO` / `WARN` / `ERROR` | `SX_LOG_INFO(tag, fmt, ...)` | Standard C++20 `__VA_OPT__` macros (with `_MSVC_TRADITIONAL` fallback); compile to `((void)0)` when `SX_ENABLE_LOGGING == 0`. |

---

### 3.12 `-fno-exceptions`-Safe `Result<T, E>` & `Error` (`Core/Result.hpp`)

> **See also:** [Result & Error](../obsidian_vault/02%20-%20Platform%20&%20Core/Result%20&%20Error.md) · [DebugChecks](#313-debug-checks--bind-time-abi-verification-coredebugcheckshpp)

`Core/Result.hpp` provides zero-allocation, `-fno-exceptions`-safe error propagation. `Result<T, E>` (and `Result<void, E>`) is `constexpr` and **trivially copyable/movable/destructible** whenever `T` and `E` are trivial, while seamlessly supporting move-only and non-default-constructible payloads.

**`Sx::ErrorCode` (`uint16_t` — 20 values):**
`Ok`, `NotInitialized`, `NullHandle`, `ImageNotFound`, `ClassNotFound`, `AmbiguousMatch`, `FieldNotFound`, `MethodNotFound`, `PropertyNotFound`, `EventNotFound`, `StaticFieldMismatch`, `AbiMismatch`, `ThreadNotAttached`, `WrongThread`, `ManagedException`, `HookFailed`, `HookLimitReached`, `MemoryFault`, `InvalidArgument`, `Unsupported`. Helper: `constexpr const char* Sx::ErrorCodeName(ErrorCode code) noexcept`.

**`Sx::Error`:**

| Member / Method | Signature | Description |
|---|---|---|
| Fields | `static constexpr size_t kDetailCapacity = 96;`, `ErrorCode code = ErrorCode::Ok;`, `const char* message = "";`, `char detail[96]{};` | Zero-heap-allocation compact diagnostic payload. |
| Constructors | `Error() noexcept`, `Error(ErrorCode c, const char* msg = "") noexcept` | Default constructs `ErrorCode::Ok`. |
| Factories | `Error::None()`, `Error::Make(c, msg)`, `Error::Formatted(c, msg, fmt, ...)` | `Formatted` writes `vsnprintf` output into the 96-byte `detail` buffer safely. |
| Accessors | `Ok()`, `explicit operator bool()` (**true when error is present**, matching `std::error_code`!), `HasDetail()`, `Message()`, `What()` (`detail` → `message` → `ErrorCodeName(code)`), `SetDetail(const char*)`, `operator==` | Use `.Ok()` to test for `ErrorCode::Ok`. |

**`Sx::Result<T, E = Error>` & `Sx::Result<void, E>`:**

| Category | Methods | Notes |
|---|---|---|
| **Factories** | `Result::Success(val)` / `Result<void>::Success()`, `Result::Emplace(args...)`, `Result::Failure(err)`, `Result::Failure(ErrorCode, msg = "")` | Implicit conversions from `T` and `E` are also enabled whenever `T != E`. |
| **Inspection** | `Ok()`, `HasError()`, `explicit operator bool()` (`true` when `Ok()`) | Contrast with `Error::operator bool()` which is `true` on error. |
| **Accessors** | `Value()` (`&`, `const&`, `&&`, `const&&`; `void` for `Result<void>`), `operator*()`, `operator->()`, `ValueOr(defaultVal)` (`const&`, `&&`), `Err()` (`&`, `const&`, `&&`, `const&&`) | `Value()` / `Err()` are unchecked; check `Ok()` or use `ValueOr()`. |
| **Monads** | `Map(fn)` (`T -> U` or `T -> void`; `() -> U` on `Result<void>`), `AndThen(fn)` (`T -> Result<U, E>`) | Propagate `E` untouched on error across `&`, `const&`, and `&&` ref-qualifiers. |

---

### 3.13 Debug Checks & Bind-Time ABI Verification (`Core/DebugChecks.hpp`)

> **See also:** [DebugChecks](../obsidian_vault/02%20-%20Platform%20&%20Core/DebugChecks.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) (`Mirror`)

| Symbol | Availability | Description |
|---|---|---|
| `SX_CHECK_THREAD_ATTACHED()` | `SX_DEBUG_CHECKS == 1` (`((void)0)` when `0`) | Lock-free **one-shot** ERROR log per call site if `!Sx::IsThreadAttached()`. |
| `SX_CHECK_MAIN_THREAD()` | `SX_DEBUG_CHECKS == 1` (`((void)0)` when `0`) | Lock-free **one-shot** WARN log per call site if `Dispatcher::HasMainThread() && !Dispatcher::IsMainThread()`. |
| `SX_CHECK_NON_NULL(ptr, what)` | `SX_DEBUG_CHECKS == 1` (`((void)0)` when `0`) | Lock-free **one-shot** WARN log per call site if a raw pointer, `ManagedHandle`, or handle is null. |
| `Sx::Debug::CallMode` | Always (Debug & Release) | `Direct` (instance expects leading `this` in `Args[0]`, static expects `ParamCount`), `Instance` (managed params only, asserts `!IsStatic()`), `Static` (managed params only, asserts `IsStatic()`). |
| `Sx::Debug::VerifyDirectCallAbi<Ret(Args...)>(Method m, CallMode mode = CallMode::Direct)` | Always (Debug & Release) | Returns `Sx::Result<void, Sx::Error>`. Validates null handle, non-inflated generic method, return type & `ByRef` return, static vs. instance, argument count, `this` pointer rules (including ValueType `T*` `this`), float vs. int width, pointer/`IntPtr` width, enum underlying width (`il2cpp_class_enum_basetype`), `ValueType` `sizeof` + `std::is_trivially_copyable_v`, and `ByRef` (`ref`/`out`/`in`) pointer/reference indirection. Run automatically at bind time by `MirrorMethod` and `MirrorProperty` when `SX_DEBUG_CHECKS == 1`. |
| `ReportUnattachedThread` / `ReportWrongThread` / `ReportNullHandle` | Always | Low-level reporter helpers invoked by the `SX_CHECK_*` macros. |

---

### 3.14 Main-Thread Dispatcher (`Core/UnityDispatcher.hpp`)

> **See also:** [UnityDispatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [UnityHelpers.md](UnityHelpers.md) (`Unity::Lifecycle`) · [Threading & Main-Thread Dispatch](../obsidian_vault/01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)

`Sx::Dispatcher` marshals work safely from background threads (worker threads, `DevBridge`, ImGui render hooks) onto Unity's main thread. If you use [`Sx::Unity::Lifecycle`](UnityHelpers.md), `Lifecycle` pumps `Dispatcher::Tick()` automatically every frame with **0 hardware hooks**.

| Function (`Sx::Dispatcher`) | Signature | Behavior |
|---|---|---|
| `AttachMainThread()` | `void AttachMainThread() noexcept` | Explicitly records the calling thread as Unity's main thread (`Tick()` also records it automatically on first call). |
| `HasMainThread()` / `IsMainThread()` | `bool HasMainThread() noexcept` / `bool IsMainThread() noexcept` | Queries whether the main thread is registered and whether the caller is currently on it. |
| `Post(task)` | `void Post(std::function<void()> task)` | Fire-and-forget enqueue for execution on a subsequent `Tick()`. |
| `RunSync(task, timeoutMs)` | `bool RunSync(std::function<void()> task, uint32_t timeoutMs = 5000)` | Executes `task` synchronously on Unity's main thread. **Deadlock-safe:** if already on the main thread, executes inline immediately. Returns `false` on timeout or `Dispatcher::Shutdown()`. |
| `RunSyncResult(fn, timeoutMs)` | `template <typename Fn> auto RunSyncResult(Fn&& fn, uint32_t timeoutMs = 5000)` | Returns `bool` for `void` callables or `std::optional<Ret>` for value-returning callables. Heap-allocates `ResultBox<Ret>` and functor state via `std::shared_ptr` so **stack UAF is structurally impossible** even if `RunSync` times out while `fn` is still running on the main thread. |
| `Tick(maxTasks)` | `size_t Tick(size_t maxTasks = 0) noexcept` | Drains queued tasks on the main thread (`0` = drain all currently queued tasks). Returns number of tasks executed. |
| `PendingCount()` | `size_t PendingCount() noexcept` | Current queue depth. |
| `Shutdown()` / `Reset()` | `void Shutdown() noexcept` / `void Reset() noexcept` | Wakes all pending `RunSync` waiters on `Sx::Shutdown()`; re-enables on `Sx::Init()`. |

---

### 3.15 Binding Cache & Hotfix Profiles (`Core/Profile.hpp`)

> **Opt-In Macro:** `SX_ENABLE_PROFILES` (default `0` → inline no-op stubs returning `false` / `"SX_ENABLE_PROFILES is disabled"`).
> **See also:** [Profile](../obsidian_vault/02%20-%20Platform%20&%20Core/Profile.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) (`BindingSet`)

`Sx::Profile` accelerates cold starts by caching resolved `Sx::BindingSet` signatures keyed by `Env::ModuleBuildId(Sx::Module())`, and allows shipping **metadata-validated JSON hotfix overrides** when a game update renames classes/fields/methods.

| Symbol (`Sx::Profile`) | Members / Signature | Description |
|---|---|---|
| `ProfileKey` | `{ std::string buildId, appVersion, platform, arch; }` | Composite cache identity key. |
| `MakeKey(buildId, appVersion)` | `ProfileKey MakeKey(std::string_view buildId, std::string_view appVersion = {})` | Populates `platform` (`"Windows"`, `"Android"`, `"iOS"`, `"Linux"`) and `arch` (`"x64"`, `"arm64"`, `"arm32"`, `"x86"`) automatically from `config.h`. |
| `ProfileLoadIssue` | `{ std::string label, reason; }` | Per-entry validation diagnostic for rejected overrides. |
| `ProfileLoadResult` | `{ bool ok, stale; size_t totalEntries, applied, rejected, skipped; std::string error; std::vector<ProfileLoadIssue> issues; explicit operator bool(); std::string Format() const; }` | Structured result of `LoadCache`, `LoadOverrides`, or `ApplyOverridesJson`. `operator bool()` is `ok && !stale`. |
| `SaveCache(set, filePath, key)` | `bool SaveCache(const BindingSet& set, std::string_view filePath, const ProfileKey& key)` | Serializes resolved `BindingSet` entries (image/ns/class/field/method names, offsets, RVAs, static flags, `TypeEnum`s) to JSON. |
| `LoadCache(set, filePath, expectedKey)` | `ProfileLoadResult LoadCache(BindingSet& set, std::string_view filePath, const ProfileKey& expectedKey)` | Verifies `buildId`, `platform`, `arch` (and `appVersion` when both non-empty) before applying; returns `stale = true, ok = false` without mutating `set` on mismatch. |
| `LoadOverrides(set, jsonPath)` / `ApplyOverridesJson(set, jsonText)` | `ProfileLoadResult LoadOverrides(...)` / `ProfileLoadResult ApplyOverridesJson(...)` | Validates every overridden class/field/method against live IL2CPP metadata (`TypeEnum`, `sizeof`, static flag, param count, return/param ABI) before applying — malformed or ABI-mismatched JSON entries are safely rejected. |

---

## 4. Real-World C++20 Example: Async Bootstrap, Bindings & Main-Thread Dispatch

This production template demonstrates a complete cross-platform mod lifecycle: non-blocking `InitAsync` (safe in `DllMain` / `JNI_OnLoad` / iOS constructor), `ThreadGuard`, `BindingSet` + `VerifyDirectCallAbi`, optional `Sx::Profile` cache, `Dispatcher::RunSyncResult` from a worker thread, `CachedICall`, and clean LIFO `Shutdown`.

```cpp
#include "./SxIL2CPP_v2/include.h"

#include <atomic>
#include <string>

namespace MyMod {

static Sx::BoundClass                 g_playerCls("Assembly-CSharp.dll", "Game", "Player");
static Sx::BoundField<float>          g_healthFld(g_playerCls, "health");
static Sx::BoundMethod<void(float)>   g_healMtd(g_playerCls, "Heal", 1);
static Sx::CachedICall<float()>       g_getTimeScale{"UnityEngine.Time::get_timeScale"};
static Sx::GcRoot<Il2CppObject>       g_cachedLocalPlayer{};
static uint32_t                       g_fileLogSink = 0;

// Safe to call from any background worker thread (e.g. menu or network thread)
Sx::Result<float, Sx::Error> HealLocalPlayerFromWorker(float amount) {
    if (!Sx::IsInitialized()) {
        return Sx::Result<float>::Failure(Sx::ErrorCode::NotInitialized, "Runtime not ready");
    }
    if (amount <= 0.0f) {
        return Sx::Result<float>::Failure(
            Sx::Error::Formatted(Sx::ErrorCode::InvalidArgument, "Invalid heal", "amount=%.2f", amount));
    }

    // Marshal Unity/managed mutation onto Unity's main thread without risk of stack UAF on timeout
    auto newHp = Sx::Dispatcher::RunSyncResult([amount]() -> float {
        SX_CHECK_THREAD_ATTACHED();
        SX_CHECK_MAIN_THREAD();

        Il2CppObject* player = g_cachedLocalPlayer.Get();
        if (!player) return -1.0f;

        g_healMtd.CallDirect(player, amount);
        return g_healthFld.Get(player);
    }, /*timeoutMs=*/3000);

    if (!newHp.has_value()) {
        return Sx::Result<float>::Failure(Sx::ErrorCode::WrongThread, "Main-thread dispatch timed out");
    }
    if (*newHp < 0.0f) {
        return Sx::Result<float>::Failure(Sx::ErrorCode::NullHandle, "No local player rooted");
    }
    return Sx::Result<float>::Success(*newHp);
}

void OnIl2CppReady(Sx::InitResult res, void* /*userData*/) {
    if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) {
        SX_LOG_ERROR("MyMod", "Sx::InitAsync failed (code=%u)", static_cast<unsigned>(res));
        return;
    }

    Sx::ThreadGuard guard;
    if (!guard) return;

    SX_LOG_INFO("MyMod", "Ready | base=0x%llx | %s",
                static_cast<unsigned long long>(Sx::ModuleBase()),
                Sx::Platform::Env::Summary().c_str());
    SX_LOG_INFO("MyMod", "Layout | %s", Sx::Layout().Summary().c_str());

    // Register a LIFO shutdown hook so global GcRoots release BEFORE Exports reset
    Sx::RegisterShutdownHook([] {
        g_cachedLocalPlayer.Reset();
        g_getTimeScale.Reset();
    });

    // Build fallback-resilient BindingSet + startup ABI verification
    g_healthFld.Or("m_Health").Or([] {
        return Sx::Class(g_playerCls.Raw()).FindField(Sx::FieldQuery{}.Type("Single").Nth(0));
    });

    Sx::BindingSet set;
    set.Add(g_playerCls, "Game.Player")
       .Add(g_healthFld, "Game.Player.health", Sx::ExpectedStatic::Instance)
       .Add(g_healMtd,   "Game.Player.Heal",   Sx::ExpectedStatic::Instance);

#if SX_ENABLE_PROFILES
    const std::string cachePath = Sx::Platform::Paths::Join(Sx::Platform::Paths::CacheDir(), "mymod_bindings.json");
    const auto key = Sx::Profile::MakeKey(Sx::Platform::Env::ModuleBuildId(Sx::Module()));
    auto cacheRes = Sx::Profile::LoadCache(set, cachePath, key);
    if (!cacheRes) {
        SX_LOG_INFO("MyMod", "Profile cache miss/stale (%s); resolving live metadata...", cacheRes.Format().c_str());
    }
#endif

    Sx::BindingHealthReport report = set.ResolveAll();
    if (!report.AllOk()) {
        SX_LOG_WARN("MyMod", "Binding issues:\n%s", report.Format().c_str());
    } else {
        auto abi = Sx::Debug::VerifyDirectCallAbi<void(float)>(
            Sx::Method(g_healMtd.Raw()), Sx::Debug::CallMode::Instance);
        if (!abi.Ok()) {
            SX_LOG_ERROR("MyMod", "Heal ABI mismatch: %s", abi.Err().What());
        }
#if SX_ENABLE_PROFILES
        (void)Sx::Platform::Paths::EnsureDir(Sx::Platform::Paths::CacheDir());
        (void)Sx::Profile::SaveCache(set, cachePath, key);
#endif
    }

    // Start zero-HW-hook frame loop (automatically pumps Sx::Dispatcher::Tick() every frame)
    (void)Sx::Unity::Lifecycle::Start();
}

// Call from DllMain(DLL_PROCESS_ATTACH), JNI_OnLoad, or __attribute__((constructor))
void StartMod() {
    Sx::Log::SetLevel(Sx::Log::Level::Info);
    g_fileLogSink = Sx::Log::AddSink([](Sx::Log::Level, std::string_view tag, std::string_view msg, void*) {
        (void)tag; (void)msg; // Forward to ImGui console or custom file sink
    });

    Sx::InitOptions opts{};
    opts.timeoutMs              = 30000;
    opts.allowObfuscatedExports = true;
    opts.attachThread           = true;
    opts.probeLayout            = true;
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
}

// Call from DllMain(DLL_PROCESS_DETACH) or mod unload button
void StopMod() {
    Sx::Shutdown(); // Cancels InitAsync, stops Lifecycle, drains hooks, frees caches & GcRoots
    if (g_fileLogSink != 0) {
        Sx::Log::RemoveSink(g_fileLogSink);
        g_fileLogSink = 0;
    }
}

} // namespace MyMod
```

---

## 5. Cross-Reference Matrix & Vault Navigation

| Subsystem / Topic | Public Reference Guide | Obsidian Vault Deep-Dive |
|---|---|---|
| **Master Symbol Index** | [APIReference.md](APIReference.md) | [Platform & Core MOC](../obsidian_vault/02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md) |
| **Config & Modular Umbrellas** | [Section 1](#1-drop-in-vs-modular-umbrella-headers) · [Section 2](#2-configuring-configh) | [Config & Umbrellas](../obsidian_vault/02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) · [Compile-Time & Opt-In Policy](../obsidian_vault/01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) |
| **Platform Builds & `Platform/*.hpp`** | [Platforms.md](Platforms.md) | [Platform & ABI](../obsidian_vault/02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [DynLib](../obsidian_vault/02%20-%20Platform%20&%20Core/DynLib.md) · [SafeMem](../obsidian_vault/02%20-%20Platform%20&%20Core/SafeMem.md) · [Paths](../obsidian_vault/02%20-%20Platform%20&%20Core/Paths.md) · [ModuleWatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/ModuleWatcher.md) · [Env](../obsidian_vault/02%20-%20Platform%20&%20Core/Env.md) |
| **Core Runtime (`Types`, `Exports`, `Init`, `Layout`, `Cache`)** | [Section 3.1](#31-opaque-vm-types-managedhandle-concept--ecma-335-attributes-coretypeshpp)–[Section 3.5](#35-lifo-shutdown--cache-teardown-registry-corecacheregistryhpp) | [Types & Handles](../obsidian_vault/02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [Exports](../obsidian_vault/02%20-%20Platform%20&%20Core/Exports.md) · [Initializer](../obsidian_vault/02%20-%20Platform%20&%20Core/Initializer.md) · [RuntimeLayout](../obsidian_vault/02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [CacheRegistry](../obsidian_vault/02%20-%20Platform%20&%20Core/CacheRegistry.md) |
| **Threading, Dispatch, Logging, `Result`, `DebugChecks`** | [Section 3.6](#36-raii-thread-attachment-corethreadguardhpp) · [Section 3.10](#310-internal-calls-coreicallhpp)–[Section 3.15](#315-binding-cache--hotfix-profiles-coreprofilehpp) | [ThreadGuard](../obsidian_vault/02%20-%20Platform%20&%20Core/ThreadGuard.md) · [UnityDispatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [ICall](../obsidian_vault/02%20-%20Platform%20&%20Core/ICall.md) · [Log](../obsidian_vault/02%20-%20Platform%20&%20Core/Log.md) · [Result & Error](../obsidian_vault/02%20-%20Platform%20&%20Core/Result%20&%20Error.md) · [DebugChecks](../obsidian_vault/02%20-%20Platform%20&%20Core/DebugChecks.md) · [Profile](../obsidian_vault/02%20-%20Platform%20&%20Core/Profile.md) |
| **API Reflection, `Mirror`, `Bindings` v2, `Query` v2** | [ResolverAndPatterns.md](ResolverAndPatterns.md) | [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [API & Reflection MOC](../obsidian_vault/03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) |
| **System Types, C# Ergonomics & GC Handles** | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) | [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../obsidian_vault/02%20-%20Platform%20&%20Core/Marshal.md) · [System Types MOC](../obsidian_vault/04%20-%20System%20Types/_System%20Types%20MOC.md) |
| **Unity Helpers, Hooking, Binary, Dumpers & Tooling** | [UnityHelpers.md](UnityHelpers.md) · [Hooking.md](Hooking.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [Dumpers.md](Dumpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) | [Memory Patch](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Memory%20Patch.md) · [Cross-Platform Architecture](../obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md) |
