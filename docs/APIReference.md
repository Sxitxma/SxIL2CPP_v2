# SxIL2CPP_v2 API Reference Directory

A standalone quick-lookup map of every public component in `SxIL2CPP_v2` (**9** root `.h` files + **77** headers in `include/SxIL2CPP/` + `tools/sx_cli.py` = **87 components**). Pick a task below to jump straight to the right API and guide.

## Which Feature Do I Need?

| What You Want to Do | Use This API / Tool | Guide |
|---|---|---|
| Init safely from `DllMain`, `JNI_OnLoad`, or iOS ctor | `Sx::InitAsync` (backed by `Platform::WatchModule`) | [GettingStarted.md](GettingStarted.md) |
| Call IL2CPP from a background thread or Unity main thread | `Sx::ThreadGuard` / `Sx::Dispatcher::RunSyncResult` | [GettingStarted.md](GettingStarted.md) |
| Wrap a game class (plain or BeeByte-obfuscated) | `Sx::Mirror<Derived, Base>` + `ClassQuery` / `FieldQuery` / `MethodQuery` | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| Validate bindings at startup & ship JSON hotfixes | `Sx::BindingSet` + `SX_ENABLE_PROFILES=1` (`Sx::Profile`) | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| Pass C# strings, byte arrays, lists, or dicts from C++ | `Sx::String`, `Sx::Array`, `Sx::List`, `Sx::Dictionary`, `Sx::ManagedArg` | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| Keep a C# or Unity object alive across frames | `Sx::GcRoot<T>` / `GcPinned<T>` or `Sx::Unity::UnityObjectPtr<T>` | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| Pass a C++ lambda to a C# `Action`/`Func` or UnityEvent | `Sx::ManagedCallback` + `Sx::EventSubscription` | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| Run per-frame code without using a Non-JB iOS HW slot | `Sx::Unity::Lifecycle::{Start, OnFrame, OnSceneLoaded}` | [UnityHelpers.md](UnityHelpers.md) |
| Draw ESP / overlays from a render thread with 0 IL2CPP calls | `Lifecycle::OnFrame` + `Camera::CaptureProjection` + `TripleSnapshot<T>` | [UnityHelpers.md](UnityHelpers.md) |
| Write timed multi-frame gameplay tasks (`WaitSeconds`) | `SX_ENABLE_COROUTINES=1` → `Sx::Unity::Coro<T>` | [UnityHelpers.md](UnityHelpers.md) |
| Hook a managed method safely (including Non-JB iOS 6-hook cap) | `Sx::Hook::SmartRouter::HookMethod` + `HookHub` | [Hooking.md](Hooking.md) |
| Hook a native function (`Present`, `eglSwapBuffers`) or patch bytes | `Sx::Hook::ScopedHook<Sig>` / `Sx::Memory::Patch` | [Hooking.md](Hooking.md) |
| Dump metadata (`dump.cs` / `dump.json`) without `Sx::Init()` | `#include "./SxIL2CPP_v2/dumper.h"` → `Sx::Dumper::RunPipeline` | [Dumpers.md](Dumpers.md) |
| Diff game updates, generate `Mirror` SDKs, or export to IDA/Ghidra | `python tools/sx_cli.py {diff, sdkgen, export, connect}` | [Dumpers.md](Dumpers.md) |
| Inspect live objects, trace calls, or catch field writes | `Sx::Inspector`, `DevBridge`, `Tracer`, `Watch`, `CrashGuard` | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| Scan IDA/ARM64 patterns, XRefs, or recover stripped exports | `SX_ENABLE_BINARY_ANALYSIS=1` → `Sx::Binary::*` | [BinaryAnalysis.md](BinaryAnalysis.md) |

## Per-OS Setup Guides

| Platform | Guide | Architectures & Notes |
|---|---|---|
| **Windows** | [setup/Windows.md](setup/Windows.md) | `x64`, `x86` (`Win32`), VS 2022 (`SxIL2CPP_v2.props`), CMake, MinHook, Proton/Steam Deck. |
| **Linux** | [setup/Linux.md](setup/Linux.md) | `x86_64`, `aarch64`, CMake, static Dobby (`prebuild_dobby.sh`), `LD_PRELOAD`, Steam Runtime. |
| **Android** | [setup/Android.md](setup/Android.md) | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`, root & non-root, split-APK, BlueStacks/MuMu/AVD. |
| **iOS** | [setup/iOS.md](setup/iOS.md) | `arm64`, `arm64e`, Non-JB sideloaded `.ipa` (Titanox 6-hook cap) & JB Theos (Dobby/ElleKit/Substrate). |

## Root Headers & Build Macros

### Root Headers (9 `.h` Files)

| Root Header | What It Includes | CMake Target | Used For |
|---|---|---|---|
| `config.h` | Platform/arch detection & feature toggles | `SxIL2CPP::Core` | Setting OS/arch overrides, iOS mode, and `SX_ENABLE_*` flags. |
| `core.h` | `config.h` + `Platform/*` (6) + `Core/*` (15) + `Memory/Patch.hpp` | `SxIL2CPP::Core` | Init, OS helpers, GC handles, bindings, dispatcher, memory patching. |
| `api.h` | `core.h` + `API/*` (15) | `SxIL2CPP::Core` | Metadata handles, `MetadataIndex`, `Query`, `NameClassifier`, `Mirror`. |
| `system.h` | `api.h` + `System/*` (13) | `SxIL2CPP::Core` | C# strings, collections, delegates, modern .NET structs, Unity math. |
| `unity.h` | `system.h` + `Unity/*` (9) | `SxIL2CPP::Core` | `UnityObjectPtr`, `Lifecycle`, `TripleSnapshot`, camera, physics, rendering. |
| `hooks.h` | `core.h` + `Hooking/*` (5) | `SxIL2CPP::Hooks` | `Hook`, `ScopedHook`, `VTableHook`, `HookHub`, `SmartRouter`, `Quiescence`. |
| `inspector.h` | `api.h` + `Inspector/*` (2) | `SxIL2CPP::Inspector` | Live object field dumping and GC heap object scanning. |
| `dumper.h` | `config.h` + `Dumper/*` (2) | `SxIL2CPP::Dumper` | Standalone runtime dumper (zero dependency on `Core`, `API`, or `Sx::Init()`). |
| `include.h` | All umbrellas + `Binary/*`, `Diagnostics/*`, `DevBridge/*` | `SxIL2CPP::SxIL2CPP_v2` | Single drop-in header; also adds 22 `Sx::*` aliases (`Sx::String`, `Sx::byte`, etc.). |

### Key Macros & CMake Toggles (`config.h`)

| Macro / Option | Default | What It Controls |
|---|---|---|
| `SX_AUTO_DETECT_PLATFORM` | `1` | Auto-sets one `SX_PLATFORM_{WINDOWS,ANDROID,IOS,LINUX}` and one `SX_ARCH_{X64,ARM64,ARM32,X86}` (plus `SX_PLATFORM_POSIX`, `SX_ARCH_{64BIT,32BIT}`). |
| `SX_IOS_JAILBROKEN` / `SX_IOS_USE_SUBSTRATE` | `0` / `0` | iOS hook mode: `0` = Titanox (Non-JB, 6 HW slots max); `1` = Dobby (or ElleKit/Substrate if `SX_IOS_USE_SUBSTRATE=1`). |
| `SX_INIT_TIMEOUT_MS` / `SX_GAME_ASSEMBLY_NAME` | `15000` / OS default | Default `Sx::Init()` wait timeout and IL2CPP module name (`GameAssembly.dll`, `libil2cpp.so`, `UnityFramework`). |
| `SX_ENABLE_LOGGING` / `HOOKS` / `DUMPER` | `1` / `1` / `1` | Core toggles for `Sx::Log`, native hooking backends (`VTableHook` stays in `Core`), and standalone dumper. |
| `SX_ENABLE_DEVBRIDGE` / `PROFILES` / `CRASHGUARD` | `0` / `0` / `0` | Opt-in HTTP/WS live explorer (`DevBridge`), binding cache/hotfixes (`Profile`), and crash reports (`CrashGuard`). |
| `SX_ENABLE_BINARY_ANALYSIS` / `COROUTINES` / `TRACER` / `WATCH` | `0` / `0` / `0` / `0` | Opt-in binary RE (`Binary`), C++20 coroutines (`Coro<T>`), call profiler (`Tracer`), and field/write traps (`Watch`). |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Release | One-shot thread/null checks (`SX_CHECK_*`); `VerifyDirectCallAbi` is always available. |
| `SX_DOBBY_PREBUILT_DIR` / `SX_BUILD_TESTS` / `SX_HEADER_HYGIENE_TESTS` | `""` / `ON` / `OFF` | CMake options for prebuilt `libdobby.a`, local mock test suite, and zero-`-I` header checks. |

## All 12 Subsystems & CLI (77 Headers + `tools/sx_cli.py`)

### Platform (6 Headers — `core.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Platform/Platform.hpp` | `SX_PTR_SIZE`, `SX_HAS_PAC`, `SX_STRIP_PAC`, `SX_SIGN_PAC_FN`, `IsWindows`..`IsLinux` | Compile-time OS/compiler checks and `arm64e` PAC helpers. | [Platforms.md](Platforms.md) |
| `include/SxIL2CPP/Platform/DynLib.hpp` | `ModuleHandle`, `GetLoadedModule`, `WaitForModule`, `GetSymbol`, `EnumerateExports` | Finding loaded game libraries and scanning PE/ELF/Mach-O exports. | [Platforms.md](Platforms.md) |
| `include/SxIL2CPP/Platform/SafeMem.hpp` | `ReadNoFault`, `TryReadBytes`, `TryRead<T>`, `SafeCall`, `IsReadable` | Reading unverified or XOM memory safely without crashing. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Platform/Paths.hpp` | `WritableDir`, `CacheDir`, `BinaryDir`, `Join`, `EnsureDir` | Finding writable app folders without JNI or Objective-C. | [Platforms.md](Platforms.md) |
| `include/SxIL2CPP/Platform/Env.hpp` | `IsWineOrProton`, `IsSteamDeck`, `IsAndroidEmulator`, `DiagnoseAbiMismatch`, `ModuleBuildId` | Detecting emulators, native bridges, Wine/Proton, and binary build IDs. | [Platforms.md](Platforms.md) |
| `include/SxIL2CPP/Platform/ModuleWatcher.hpp` | `ModuleWatchHandle`, `WatchModule`, `CancelModuleWatch` | Waiting for `GameAssembly`/`libil2cpp` to load outside loader locks. | [Platforms.md](Platforms.md) |

### Core (15 Headers — `core.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Core/Types.hpp` | `Il2Cpp*` forward structs, `ManagedHandleTag`, `ManagedHandle`, `TypeEnum`, `*Attr` | Shared IL2CPP pointer types, handle concept, and metadata flags. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/Result.hpp` | `ErrorCode`, `Error`, `Result<T, E>`, `Result<void, E>` | Returning errors cleanly with `-fno-exceptions`. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/Log.hpp` | `Sx::Log::{SetLevel, AddSink, GetRecentLogs}`, `SX_LOG_{TRACE..ERROR}` | Thread-safe logging, custom sinks, and 64-entry crash ring buffer. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/Exports.hpp` | `Exports`, `CustomExportResolver`, `GetExports`, `ResolveExports`, `ResetExports` | Resolving `il2cpp_*` C-API functions, including obfuscated export names. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/RuntimeLayout.hpp` | `RuntimeLayout`, `Layout()`, `ProbeRuntimeLayout`, `ResetRuntimeLayout` | Auto-detecting Unity 2018–6000+ internal struct field offsets. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/Core/CacheRegistry.hpp` | `RegisterShutdownHook`, `UnregisterShutdownHook`, `RunShutdownHooks` | Clearing internal caches cleanly in LIFO order on `Sx::Shutdown()`. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/ThreadGuard.hpp` | `ThreadGuard`, `IsThreadAttached` | Attaching a native thread to IL2CPP with automatic RAII detach. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/GcHandle.hpp` | `GcWriteField`, `GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>` | Keeping C# objects safe from GC and writing reference fields properly. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/Core/Marshal.hpp` | `MarshalScope<N>`, `ToRawHandle`, `FromRawHandle`, `MarshalDirectArg`, `MarshalRuntimeArg` | Converting C++ handles, strings, and values across IL2CPP calls. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/Core/ICall.hpp` | `ResolveICallRaw`, `ResolveICall<FnPtr>`, `CachedICall<Sig>` | Calling Unity internal C++ engine functions directly by icall name. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Core/Bindings.hpp` | `BoundClass`, `BoundField<T>`, `BoundMethod<Sig>`, `ResolveChain`, `BindingSet`, `BindingHealthReport` | Cached one-time lookups with startup health reports and ABI checks. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/Core/Profile.hpp` | `ProfileKey`, `MakeKey`, `SaveCache`, `LoadCache`, `LoadOverrides`, `ApplyOverridesJson` | Opt-in (`SX_ENABLE_PROFILES`) fast startup cache and JSON hotfixes. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `include/SxIL2CPP/Core/UnityDispatcher.hpp` | `Sx::Dispatcher::{AttachMainThread, Post, RunSync, RunSyncResult, Tick}` | Running Unity-main-thread work safely from worker or RPC threads. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Core/DebugChecks.hpp` | `VerifyDirectCallAbi<Sig>`, `SX_CHECK_{THREAD_ATTACHED,MAIN_THREAD,NON_NULL}` | Catching unattached threads, wrong threads, null handles, and ABI bugs. | [GettingStarted.md](GettingStarted.md) |
| `include/SxIL2CPP/Core/Initializer.hpp` | `InitOptions`, `InitResult`, `Init`, `InitAsync`, `CancelInitAsync`, `Shutdown`, `ModuleBase` | Starting up and shutting down `SxIL2CPP_v2` safely. | [GettingStarted.md](GettingStarted.md) |

### API & Reflection (15 Headers — `api.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/API/Domain.hpp` | `Domain::{Current, Assemblies, OpenAssembly, FindImage, FindClass, FindBestClass}` | Entry point for browsing loaded assemblies and searching all classes. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Assembly.hpp` | `Assembly::{GetImage, Name}` | Wrapping an `Il2CppAssembly*` and getting its `Image`. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Image.hpp` | `Image::{Find, All, Corlib, AssemblyCSharp, UnityCore, GetClass, Class, FindClass}` | Looking up classes inside a DLL (`Assembly-CSharp.dll`, `mscorlib`, etc.). | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Class.hpp` | `Class` (`Field`, `Method`, `Property`, `Event`, `FieldsSpan`, `MethodsSpan`, `Instantiate`, `Inflate`), `WellKnown` | Inspecting class members, instantiating objects, and inflating generics. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Type.hpp` | `Type` (`Kind`, `Name`, `PatternFullName`, `GetClass`), `IsObfuscated`, `PatternFormat` | Checking field/param types and formatting readable type patterns. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Field.hpp` | `Field` (`Offset`, `IsStatic`, `Ptr`, `Ref<T>`, `Get<T>`, `Set<T>`, `Pattern`) | Reading and writing instance/static fields with automatic GC barriers. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Method.hpp` | `Method` (`Invoke<R>`, `TryRuntimeInvoke<R>`, `Inflate`, `VA`, `RVA`, `Pattern`) | Calling C# methods directly or safely catching C# exceptions. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Property.hpp` | `Property` (`Getter`, `Setter`, `Get<T>`, `Set<T>`) | Reading and writing C# properties via their getter/setter methods. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Event.hpp` | `Event` (`Adder`, `Remover`, `Raiser`, `Subscribe`, `Unsubscribe`) | Subscribing to and unsubscribing from C# events directly. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Object.hpp` | `Object` (`GetClass`, `Is`, `GetField`, `SetField`, `Prop`, `Call`, `TryCall`, `Box`, `Unbox`) | Dynamic access to any managed object instance and boxing/unboxing. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Exception.hpp` | `Exception` (`Message`, `StackTrace`, `Format`), `InvokeResult<R>` | Catching and printing managed C# exceptions without crashing C++. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/NameClassifier.hpp` | `NameClassifier`, `ObfuscationReason`, `IsLikelyObfuscated`, `SemanticObfTag` | Spotting scrambled BeeByte/Unicode names and tagging them consistently. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/MetadataIndex.hpp` | `MetadataIndex` (`EnsureBuilt`, `DerivedClasses`, `Implementers`, `ClassesWithFieldOfType`) | Fast `<4 MiB` graph index for inheritance and field-type searches. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Query.hpp` | `ClassQuery`, `FieldQuery`, `MethodQuery`, `ScoredMatch<T>` | Finding obfuscated classes, fields, and methods by structure and score. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `include/SxIL2CPP/API/Mirror.hpp` | `Mirror<Derived, Base>`, `MirrorClass/Field/Method/Property`, `SX_MIRROR_*` macros | Defining clean, pointer-sized C++20 wrapper structs for game classes. | [ResolverAndPatterns.md](ResolverAndPatterns.md) |

### System: Managed BCL & Math (13 Headers — `system.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/System/TypeMap.hpp` | `TypeMapTraits<T>`, `ToIl2CppClass<T>()` | Mapping C++ types to their IL2CPP `Class` for arrays and generics. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/ManagedArg.hpp` | `ManagedArg<T>` (specialized for `String`, `Array`, `List`, `Dictionary`, `Object`) | Powering C#-style `{ ... }` literals and auto-boxing into `Sx::Object`. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/String.hpp` | `String` (`NewTemp`, `NewPinned`, `Intern`, `ToUtf8`, `ToSmallUtf8`), `SmallCStr<N>` | Creating, reading, and comparing C# strings with zero heap allocs on compare. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Array.hpp` | `Array<T>` (`New`, `FromUtf8`, `Length`, `Data`, `AsSpan`, `At`, `Set`), `ByteArray` | Working with C# `T[]` and `byte[]` arrays with GC-safe element writes. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/List.hpp` | `List<T>` (`New`, `Count`, `Add`, `RemoveAt`, `At`, `Set`, `Pin()`), `PinnedListView<T>` | Working with C# `List<T>` and safely pinning its array for fast loops. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Dictionary.hpp` | `Dictionary<K, V>` (`New`, `Count`, `TryGet`, `Set`, `ForEach`, `operator[]`), `ValueProxy` | Reading, iterating, and updating C# `Dictionary<K, V>` (`dict["k"] = v`). | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Collections.hpp` | `HashSet<T>`, `Queue<T>`, `Stack<T>` (+ `TypeMapTraits` & `ManagedArg`) | Creating and modifying C# `HashSet`, `Queue`, and `Stack` collections. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Delegate.hpp` | `Delegate`, `MulticastDelegate`, `ManagedCallback` (`CreateAction`, `CreateFunc`, `CreateUnityAction`, `CreateClosure`), `EventSubscription` | Calling C# delegates and passing capturing C++ lambdas without JIT. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Enum.hpp` | `Enum::{NameOf, Parse, Values}` | Converting between C# enum names and integer values at runtime. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Nullable.hpp` | `Nullable<T>`, `NullableView<T>`, `KeyValuePair<K, V>`, `Span<T>`, `ReadOnlySpan<T>` | Handling Mono vs CoreFX `Nullable<T>`, `KeyValuePair`, and spans. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/ModernTypes.hpp` | `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `Task<T>`, `AsyncOperation` | Modern .NET/Unity value structs and `co_await`-able async handles. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Diagnostics.hpp` | `StackFrameInfo`, `FastStackWalk`, `StackTrace` | Capturing live C# call stacks for debugging and crash logs. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `include/SxIL2CPP/System/Math.hpp` | `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, `Matrix4x4` | Exact binary-compatible Unity math structs for gameplay and rendering. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |

### Unity Engine (9 Headers — `unity.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Unity/UnityObject.hpp` | `UnityObject` (`IsAlive`, `Destroy`), `LockedUnityObject<T>`, `UnityObjectPtr<T>` | Checking both GC and native `m_CachedPtr` liveness on Unity objects. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Engine.hpp` | `Transform`, `Component`, `Behaviour`, `GameObject`, `Camera`, `Time`, `Scene`, `SceneManager` | Everyday Unity gameplay wrappers supporting Unity 2018–6000+. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Lifecycle.hpp` | `Lifecycle::{Start, Stop, OnFrame, OnFixedUpdate, OnLateUpdate, OnBeforeRender, OnSceneLoaded}` | Running frame/scene callbacks and draining `Dispatcher` with 0 HW slots. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Snapshot.hpp` | `TripleSnapshot<T>`, `UnityObjectCache<T>` | Passing lock-free frame data to render threads and caching live objects. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Screen.hpp` | `Screen::{Width, Height, Dpi, ScaleFactor, SafeArea}`, `CameraProjection::WorldToScreen` | Mobile-accurate world-to-screen projection on any render thread. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Coroutine.hpp` | `Coro<T>`, `CoroHandle`, `NextFrame`, `WaitFrames`, `WaitSeconds`, `WaitUntil`, `BoundTo`, `StartCoroutine` | Opt-in (`SX_ENABLE_COROUTINES`) C++20 frame-paced Unity coroutines. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Physics.hpp` | `Ray`, `LayerMask`, `RaycastHit`, `RaycastHit2D`, `Collider`, `Rigidbody`, `Physics`, `Physics2D` | 3D/2D raycasts, colliders, and Unity 6 + legacy `Rigidbody` access. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Rendering.hpp` | `HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D` | Bone transforms, materials/colors (Built-in/URP/HDRP), and textures. | [UnityHelpers.md](UnityHelpers.md) |
| `include/SxIL2CPP/Unity/Services.hpp` | `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json` | App info, input/cursor, saved prefs, resources, and asset bundles. | [UnityHelpers.md](UnityHelpers.md) |

### Hooking (5 Headers — `hooks.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Hooking/Quiescence.hpp` | `QuiescenceSlot`, `QuiescenceGuard`, `WaitForQuiescence`, `WaitForQuiescenceBatch` | Draining in-flight hook callbacks safely before unhooking or unloading. | [Hooking.md](Hooking.md) |
| `include/SxIL2CPP/Hooking/Hook.hpp` | `Backend`, `Status`, `EngineHint`, `Install`, `Remove`, `GetTelemetry`, `ScopedHook<Sig>` | Low-level native hooks (MinHook, Dobby, Titanox, Substrate) with RAII cleanup. | [Hooking.md](Hooking.md) |
| `include/SxIL2CPP/Hooking/VTableHook.hpp` | `VTableHook` (`Install`, `Restore`, `Original<FnPtr>`, `PatchedVTableSlotCount`) | Zero-slot, zero-`.text`-patch virtual/method hooks (always built in `Core`). | [Hooking.md](Hooking.md) |
| `include/SxIL2CPP/Hooking/HookHub.hpp` | `HookContext<Sig>`, `ChainHandle`, `HookHub::{Attach, AttachOneShot, SlotsSaved}` | Sharing one hook slot across multiple listeners in priority order. | [Hooking.md](Hooking.md) |
| `include/SxIL2CPP/Hooking/SmartRouter.hpp` | `HookTier`, `HookFreq`, `ICallHook`, `SmartHookHandle`, `CallMethodOriginal`, `SmartRouter::{HookMethod, HookMethodDirect, InstallICall, Install, BudgetSummary}` | Auto-picking the cheapest hook tier (`ICall` → `VTable` → `PageFault` → `HW`/`Inline`). | [Hooking.md](Hooking.md) |

### Memory (1 Header — `core.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Memory/Patch.hpp` | `PatchStatus`, `Patch::{Create, Nop, ReturnVoid, ReturnBool, ReturnInt, Enable, Disable}` | Atomic RAII byte/opcode patches that restore exact bytes and page perms. | [Hooking.md](Hooking.md) |

### Dumper (2 Headers — `dumper.h`, Standalone)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Dumper/DumperCommon.hpp` | `LogCallback`, `StreamWriteCallback`, `ClassSummaryCallback`, `ClassSummary`, `Result`, `PipelineResult` | Shared callback types and result structs for the standalone dumper. | [Dumpers.md](Dumpers.md) |
| `include/SxIL2CPP/Dumper/Dumper.hpp` | `Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, `RunPipeline` | Single-pass `dump.cs`, collision-linted `dump-advanced.cs`, and streamed `dump.json`. | [Dumpers.md](Dumpers.md) |

### Inspector (2 Headers — `inspector.h`)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Inspector/ObjectInspector.hpp` | `InspectOptions`, `DumpObject`, `DumpStaticFields` | Pretty-printing live object/static fields safely without triggering `.cctor`. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `include/SxIL2CPP/Inspector/ObjectScanner.hpp` | `FindHeapObjects` | Scanning the GC heap for live instances of a class (`std::vector<GcRoot>`). | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |

### DevBridge (1 Header — `include.h`, Opt-In)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/DevBridge/DevBridge.hpp` | `Options`, `Status`, `Start`, `Stop`, `EndpointUrl`, `RegisterObject`, `BroadcastEvent` | Opt-in (`SX_ENABLE_DEVBRIDGE`) localhost HTTP/WS explorer, 13 RPCs & browser UI. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |

### Diagnostics (3 Headers — `include.h`, Opt-In)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Diagnostics/CrashGuard.hpp` | `CrashGuardOptions`, `Install`, `Uninstall`, `LastCrashPath`, `FormatDiagnosticsSnapshot` | Opt-in (`SX_ENABLE_CRASHGUARD`) crash dump writer (`sx_last_crash.txt`). | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `include/SxIL2CPP/Diagnostics/Tracer.hpp` | `TraceFilter`, `TraceEvent`, `TraceMethod`, `TraceClass`, `GetTopMethods`, `ExportPerfettoJson` | Opt-in (`SX_ENABLE_TRACER`) zero-HW-slot method profiler for Perfetto/Chrome. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `include/SxIL2CPP/Diagnostics/Watch.hpp` | `FieldRef`, `FieldDiff`, `WriteHit`, `FieldWatcher`, `WatchManager::{WatchField, InstallDataWatch}` | Opt-in (`SX_ENABLE_WATCH`) field-value diffs and 4-platform write traps. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |

### Binary Analysis (5 Headers — `include.h`, Opt-In)

| Header | Key Types / Functions | What It's Used For | Guide |
|---|---|---|---|
| `include/SxIL2CPP/Binary/ImageView.hpp` | `ImageView`, `SegmentView`, `FunctionRange`, `FunctionIndex::{Build, IndexLoadedMethods, FindMethodContaining}` | Inspecting PE/ELF/Mach-O segments safely (XOM-aware) and mapping PCs to methods. | [BinaryAnalysis.md](BinaryAnalysis.md) |
| `include/SxIL2CPP/Binary/Pattern.hpp` | `BytePattern`, `Arm64Pattern`, `ParseIdaPattern`, `ScanModule`, `ParseArm64Pattern`, `ScanModuleArm64` | Fast SIMD IDA byte scanning and register-agnostic ARM64 instruction scanning. | [BinaryAnalysis.md](BinaryAnalysis.md) |
| `include/SxIL2CPP/Binary/XRefEngine.hpp` | `XRefKind`, `XRef`, `XRefEngine::{Build, FindCallersOf, FindXRefsToString, FindMethodsReferencingString}` | Finding callers, data references, and methods referencing a given string. | [BinaryAnalysis.md](BinaryAnalysis.md) |
| `include/SxIL2CPP/Binary/GlobalMetadata.hpp` | `GlobalMetadataHeader`, `GlobalMetadataView::{FindInMemory, GetStringLiteral, DumpToFile}` | Reading or dumping live `global-metadata.dat` string literals in memory. | [BinaryAnalysis.md](BinaryAnalysis.md) |
| `include/SxIL2CPP/Binary/ExportRecovery.hpp` | `RecoveryStage`, `ExportResolver`, `ExportRecovery::{Recover, BuildResolver}` | Recovering stripped `il2cpp_*` exports for `InitOptions::customExportResolver`. | [BinaryAnalysis.md](BinaryAnalysis.md) |

### Offline CLI (`tools/sx_cli.py`, Zero-Pip Python 3.10+)

| Subcommand | Main Flags & What It Does | Guide |
|---|---|---|
| `tools/sx_cli.py diff` | `<old_dump> <new_dump> [--bindings <manifest>] [--out]` — Matches renamed classes/fields/methods across game updates. | [Dumpers.md](Dumpers.md) |
| `tools/sx_cli.py sdkgen` | `<dump> [--matrix <dump2>...] --out <path> [--mode mirror\|offsets]` — Generates C++20 `Sx::Mirror` or offset headers. | [Dumpers.md](Dumpers.md) |
| `tools/sx_cli.py export` | `--target {ida,ghidra,binja,x64dbg,ce,frida} <dump> --out <file>` — Exports symbols and structs to 6 RE tools. | [Dumpers.md](Dumpers.md) |
| `tools/sx_cli.py connect` | `<host:port> [--token] [--cmd <rpc>] [--dump-out <file>]` — Connects to live `Sx::DevBridge` over loopback/USB. | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |

## How Features Connect

| Feature Group | How They Work Together | Guides |
|---|---|---|
| **C# Types & GC Safety** | `String`, `Array`, `List`, `Dictionary`, `Collections`, and `Delegate`/`ManagedCallback` use `ManagedArg<T>` for C#-style `{ ... }` literals, `TypeMap` for generic types, `GcWriteField` for reference stores, and `GcRoot`/`GcPinned`/`GcWeakRef` to keep objects alive. | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| **Reflection, Queries & Mirrors** | `Domain`/`Image`/`Class` feed `MetadataIndex` and `NameClassifier`, which power `ClassQuery`/`FieldQuery`/`MethodQuery`; `Sx::Mirror` and `BindingSet` cache those lookups and can load fast caches or JSON hotfixes via `Sx::Profile`. | [ResolverAndPatterns.md](ResolverAndPatterns.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| **Unity Gameplay & Render Thread** | `Unity::Lifecycle` hooks frame ticks with 0 HW slots, drains `Sx::Dispatcher`, steps `Coro<T>`, and captures `UnityObjectPtr`/`CameraProjection` into wait-free `TripleSnapshot<T>` so render threads never touch IL2CPP. | [UnityHelpers.md](UnityHelpers.md) |
| **Hooking & Memory Patching** | `SmartRouter` picks `ICallHook` → `VTableHook` → `PageFault` → `Hook`/`ScopedHook` and routes shared targets through `HookHub` + `Quiescence`; `Memory::Patch` handles direct byte patches (returning `CodesignForbidden` on jailed iOS code pages). | [Hooking.md](Hooking.md) |
| **Dumpers, Live Debug & Binary RE** | Standalone `Sx::Dumper` streams JSON v1 to `tools/sx_cli.py` (`diff`/`sdkgen`/`export`) or `DevBridge`; `Inspector`, `CrashGuard`, `Tracer`, `Watch`, and `Sx::Binary` (`FunctionIndex`, `XRefEngine`, `ExportRecovery`) tie runtime state back to methods and exports. | [Dumpers.md](Dumpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [BinaryAnalysis.md](BinaryAnalysis.md) |
