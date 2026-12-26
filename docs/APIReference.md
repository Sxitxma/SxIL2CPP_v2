# SxIL2CPP_v2 Master Feature Index

Press `Ctrl+F` to find any feature, class, or header — every row links to its own short guide with quick examples. Covers all **80 standalone feature pages** across **12** root `.h` files, **77** `include/SxIL2CPP/` headers, `tools/sx_cli.py` (**90 components**), plus vendored `third_party/titanox`.

## Quick Jump by Category

- [Looking for...?](#looking-for) (15 common tasks)
- [Per-OS Setup Guides](#per-os-setup-guides) (Windows, Linux, Android, iOS)
- [Platform & Setup](#platform--setup) (7 features)
- [Core](#core) (15 features)
- [API & Reflection](#api--reflection) (15 features)
- [C# System Types](#c-system-types) (14 features)
- [Unity Engine](#unity-engine) (9 features)
- [Hooking & Memory](#hooking--memory) (7 features)
- [Dumpers, Tooling & Binary](#dumpers-tooling--binary) (13 features)
- [Opt-In Feature Toggles (`config.h`)](#opt-in-feature-toggles-configh)
- [Subsystem Overview Guides](#subsystem-overview-guides) (9 topic summaries)

## Looking for...?

| What you want to do | Feature page(s) |
|---|---|
| Start up safely from `DllMain`, `JNI_OnLoad`, or an iOS ctor | [Initializer](features/core/Initializer.md) · [ModuleWatcher](features/platform/ModuleWatcher.md) |
| Pick `include.h` vs modular headers and `config.h` toggles | [Config & Umbrellas](features/platform/ConfigAndUmbrellas.md) |
| Call IL2CPP from a worker thread or the Unity main thread | [ThreadGuard](features/core/ThreadGuard.md) · [UnityDispatcher](features/core/UnityDispatcher.md) |
| Wrap a game class (plain or BeeByte-obfuscated) cleanly in C++ | [Sx::Mirror](features/api/Mirror.md) · [Query Builders](features/api/Query.md) |
| Cache lookups at startup and apply JSON hotfix overrides | [Bindings](features/core/Bindings.md) · [Profile](features/core/Profile.md) |
| Pass C# strings, byte arrays, lists, or dicts using `{ ... }` syntax | [Sx::String](features/system/String.md) · [Sx::Array & ByteArray](features/system/Array.md) · [Sx::List](features/system/List.md) · [Sx::Dictionary](features/system/Dictionary.md) |
| Keep a C# or Unity object alive across frames safely | [GcHandle](features/core/GcHandle.md) · [UnityObject](features/unity/UnityObject.md) |
| Pass a capturing C++ lambda to a C# `Action`, `Func`, or `UnityEvent` | [Sx::ManagedCallback](features/system/ManagedCallback.md) |
| Run per-frame code without using a Non-JB iOS HW hook slot | [Lifecycle](features/unity/Lifecycle.md) |
| Draw ESP or overlays from a render thread with 0 IL2CPP calls | [Snapshot](features/unity/Snapshot.md) · [Screen & CameraProjection](features/unity/Screen.md) |
| Write timed multi-frame gameplay tasks (`WaitSeconds`, `co_await`) | [`Coro<T>`](features/unity/Coroutine.md) |
| Hook a managed method safely (including Non-JB iOS 6-slot cap) | [SmartRouter](features/hooking/SmartRouter.md) · [HookHub](features/hooking/HookHub.md) · [Titanox](features/hooking/Titanox.md) |
| Hook a native function (`Present`, `eglSwapBuffers`) or patch bytes | [Hook](features/hooking/Hook.md) · [Patch](features/hooking/Patch.md) |
| Dump `dump.cs` / `dump.json`, diff updates, or generate `Mirror` SDKs | [Dumper](features/tooling/Dumper.md) · [OfflineCLI](features/tooling/OfflineCLI.md) |
| Inspect live objects, trace calls, watch writes, or scan binaries | [ObjectInspector](features/tooling/ObjectInspector.md) · [DevBridge](features/tooling/DevBridge.md) · [Watch](features/tooling/Watch.md) · [Pattern](features/tooling/Pattern.md) |

## Per-OS Setup Guides

| Platform | Setup Guide | Architectures & Notes |
|---|---|---|
| **Windows** | [setup/Windows.md](setup/Windows.md) | `x64`, `x86` (`Win32`), VS 2022 (`SxIL2CPP_v2.props`), CMake, MinHook, Proton & Steam Deck. |
| **Linux** | [setup/Linux.md](setup/Linux.md) | `x86_64`, `aarch64`, CMake, static Dobby (`prebuild_dobby.sh`), `LD_PRELOAD`, Steam Runtime. |
| **Android** | [setup/Android.md](setup/Android.md) | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`, root & non-root, split-APK, BlueStacks/MuMu/AVD. |
| **iOS** | [setup/iOS.md](setup/iOS.md) | `arm64`, `arm64e`, Non-JB sideloaded `.ipa` (Titanox 6-hook cap) & JB Theos (Dobby/ElleKit/Substrate). |

## Platform & Setup

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [Config & Umbrellas](features/platform/ConfigAndUmbrellas.md) | `config.h`, `include.h`, `core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h` | `SX_PLATFORM_*`, `SX_ARCH_*`, `SX_ENABLE_*`, `SX_IOS_JAILBROKEN`, `Sx::*` aliases | Choosing drop-in vs modular headers, OS/CPU overrides, and feature toggles. |
| [Platform](features/platform/Platform.md) | `include/SxIL2CPP/Platform/Platform.hpp` | `SX_PTR_SIZE`, `SX_HAS_EXCEPTIONS`, `SX_TRY`, `SX_CATCH_ALL`, `SX_HAS_PAC`, `SX_STRIP_PAC`, `SX_SIGN_PAC_FN`, `IsWindows`..`IsLinux` | Compile-time OS/arch/compiler checks, `-fno-exceptions` / `/EHs-c-` helpers, and `arm64e` PAC pointer helpers. |
| [DynLib](features/platform/DynLib.md) | `include/SxIL2CPP/Platform/DynLib.hpp` | `ModuleHandle`, `GetLoadedModule`, `WaitForModule`, `GetSymbol`, `EnumerateExports` | Finding loaded game libraries and walking PE, ELF, or Mach-O exports. |
| [SafeMem](features/platform/SafeMem.md) | `include/SxIL2CPP/Platform/SafeMem.hpp` | `ReadNoFault`, `TryReadBytes`, `TryRead<T>`, `SafeCall`, `IsInSafeGuard`, `IsReadable` | Reading unverified or execute-only memory safely without crashing. |
| [Paths](features/platform/Paths.md) | `include/SxIL2CPP/Platform/Paths.hpp` | `WritableDir`, `CacheDir`, `BinaryDir`, `Join`, `EnsureDir` | Finding writable app data, cache, and binary folders without JNI or Obj-C. |
| [ModuleWatcher](features/platform/ModuleWatcher.md) | `include/SxIL2CPP/Platform/ModuleWatcher.hpp` | `ModuleWatchHandle`, `WatchModule`, `CancelModuleWatch` | Waiting for `GameAssembly` or `libil2cpp` to load outside OS loader locks. |
| [Env](features/platform/Env.md) | `include/SxIL2CPP/Platform/Env.hpp` | `IsWineOrProton`, `IsSteamDeck`, `IsAndroidEmulator`, `DiagnoseAbiMismatch`, `ModuleBuildId` | Detecting Wine/Proton, Steam Deck, Android emulators, ABI mismatches, and build IDs. |

## Core

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [Types](features/core/Types.md) | `include/SxIL2CPP/Core/Types.hpp` | `Il2Cpp*` structs, `Il2CppGCHandle`, `ManagedHandleTag`, `ManagedHandle`, `TypeEnum`, `*Attr` | Shared IL2CPP forward types, pointer-width GC handle alias, handle concept, and metadata flag enums. |
| [Exports](features/core/Exports.md) | `include/SxIL2CPP/Core/Exports.hpp` | `Exports`, `CustomExportResolver`, `GetExports`, `ResolveExports`, `ResetExports` | Loading `il2cpp_*` C-API functions, including renamed or stripped exports. |
| [Initializer](features/core/Initializer.md) | `include/SxIL2CPP/Core/Initializer.hpp` | `InitOptions`, `InitResult`, `Init`, `InitAsync`, `CancelInitAsync`, `Shutdown`, `ModuleBase` | Starting up and shutting down `SxIL2CPP_v2` safely across all platforms. |
| [RuntimeLayout](features/core/RuntimeLayout.md) | `include/SxIL2CPP/Core/RuntimeLayout.hpp` | `RuntimeLayout`, `Layout()`, `ProbeRuntimeLayout`, `ResetRuntimeLayout` | Auto-probing Unity 2018–6000+ internal struct offsets at startup. |
| [CacheRegistry](features/core/CacheRegistry.md) | `include/SxIL2CPP/Core/CacheRegistry.hpp` | `RegisterShutdownHook`, `UnregisterShutdownHook`, `RunShutdownHooks` | Clearing internal and user caches in reverse order on `Sx::Shutdown()`. |
| [ThreadGuard](features/core/ThreadGuard.md) | `include/SxIL2CPP/Core/ThreadGuard.hpp` | `ThreadGuard`, `IsThreadAttached` | Attaching a native thread to IL2CPP with automatic RAII detach. |
| [GcHandle](features/core/GcHandle.md) | `include/SxIL2CPP/Core/GcHandle.hpp` | `Il2CppGCHandle`, `GcWriteField`, `GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>` | Keeping C# objects safe from GC (Unity 2019–6000.3+) and writing reference fields properly. |
| [Marshal](features/core/Marshal.md) | `include/SxIL2CPP/Core/Marshal.hpp` | `MarshalScope<N>`, `ToRawHandle`, `FromRawHandle`, `MarshalDirectArg`, `MarshalRuntimeArg` | Converting C++ handles, strings, and values across IL2CPP calls. |
| [Bindings](features/core/Bindings.md) | `include/SxIL2CPP/Core/Bindings.hpp` | `BoundClass`, `BoundField<T>`, `BoundMethod<Sig>`, `ResolveChain`, `BindingSet`, `BindingHealthReport` | Caching one-time lookups with startup health reports and ABI checks. |
| [ICall](features/core/ICall.md) | `include/SxIL2CPP/Core/ICall.hpp` | `ResolveICallRaw`, `ResolveICall<FnPtr>`, `CachedICall<Sig>` | Calling Unity engine C++ internal functions directly by icall name. |
| [Log](features/core/Log.md) | `include/SxIL2CPP/Core/Log.hpp` | `Sx::Log::{SetLevel, AddSink, GetRecentLogs}`, `SX_LOG_{TRACE..ERROR}` | Thread-safe logging, custom sinks, and a 64-entry crash log ring buffer. |
| [`Result<T, E>`](features/core/Result.md) | `include/SxIL2CPP/Core/Result.hpp` | `ErrorCode`, `Error`, `Result<T, E>`, `Result<void, E>` | Returning values or structured errors cleanly with `-fno-exceptions`. |
| [DebugChecks](features/core/DebugChecks.md) | `include/SxIL2CPP/Core/DebugChecks.hpp` | `VerifyDirectCallAbi<Sig>`, `SX_CHECK_{THREAD_ATTACHED,MAIN_THREAD,NON_NULL}` | Catching unattached threads, wrong-thread Unity calls, null handles, and ABI bugs. |
| [UnityDispatcher](features/core/UnityDispatcher.md) | `include/SxIL2CPP/Core/UnityDispatcher.hpp` | `Sx::Dispatcher::{AttachMainThread, Post, RunSync, RunSyncResult, Tick}` | Running Unity main-thread code safely from worker, UI, or RPC threads. |
| [Profile](features/core/Profile.md) | `include/SxIL2CPP/Core/Profile.hpp` | `ProfileKey`, `MakeKey`, `SaveCache`, `LoadCache`, `LoadOverrides`, `ApplyOverridesJson` | Opt-in (`SX_ENABLE_PROFILES`) fast startup binding cache and JSON hotfixes. |

## API & Reflection

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [Sx::Domain](features/api/Domain.md) | `include/SxIL2CPP/API/Domain.hpp` | `Domain::{Current, Assemblies, OpenAssembly, FindImage, FindClass, FindBestClass}` | Browsing loaded managed assemblies and searching across all images. |
| [Sx::Assembly](features/api/Assembly.md) | `include/SxIL2CPP/API/Assembly.hpp` | `Assembly::{GetImage, Name}` | Wrapping an `Il2CppAssembly*` and getting its `Sx::Image`. |
| [Sx::Image](features/api/Image.md) | `include/SxIL2CPP/API/Image.hpp` | `Image::{Find, All, Corlib, AssemblyCSharp, UnityCore, GetClass, Class, FindClass}` | Looking up classes inside a DLL (`Assembly-CSharp.dll`, `mscorlib`, etc.). |
| [Sx::Class](features/api/Class.md) | `include/SxIL2CPP/API/Class.hpp` | `Class` (`Field`, `Method`, `Property`, `Event`, `FieldsSpan`, `MethodsSpan`, `Instantiate`, `Inflate`), `WellKnown` | Inspecting class members, creating objects, and inflating generic types. |
| [Sx::Type](features/api/Type.md) | `include/SxIL2CPP/API/Type.hpp` | `Type` (`Kind`, `Name`, `PatternFullName`, `GetClass`), `IsObfuscated`, `PatternFormat` | Checking field/parameter types and building readable type patterns. |
| [Sx::Field](features/api/Field.md) | `include/SxIL2CPP/API/Field.hpp` | `Field` (`Offset`, `IsStatic`, `IsThreadStatic`, `HasFieldRva`, `Ptr`, `Ref<T>`, `Get<T>`, `Set<T>`, `Pattern`) | Reading and writing instance or static fields with automatic GC barriers. |
| [Sx::Method](features/api/Method.md) | `include/SxIL2CPP/API/Method.hpp` | `Method` (`Invoke<R>`, `TryRuntimeInvoke<R>`, `Inflate`, `VA`, `RVA`, `Pattern`) | Calling C# methods directly or safely catching managed exceptions. |
| [Sx::Property](features/api/Property.md) | `include/SxIL2CPP/API/Property.hpp` | `Property` (`Getter`, `Setter`, `Get<T>`, `Set<T>`) | Reading and writing C# properties via their getter and setter methods. |
| [Sx::Event](features/api/Event.md) | `include/SxIL2CPP/API/Event.hpp` | `Event` (`Adder`, `Remover`, `Raiser`, `Subscribe`, `Unsubscribe`) | Subscribing to and unsubscribing from C# events directly. |
| [Sx::Object](features/api/Object.md) | `include/SxIL2CPP/API/Object.hpp` | `Object` (`GetClass`, `Is`, `GetField`, `SetField`, `Prop`, `Call`, `TryCall`, `Box`, `Unbox`) | Dynamic access to any live C# object instance plus boxing and unboxing. |
| [Sx::Exception](features/api/Exception.md) | `include/SxIL2CPP/API/Exception.hpp` | `Exception` (`Message`, `StackTrace`, `Format`), `InvokeResult<R>` | Catching and formatting managed C# exceptions without crashing C++. |
| [Sx::NameClassifier](features/api/NameClassifier.md) | `include/SxIL2CPP/API/NameClassifier.hpp` | `NameClassifier`, `ObfuscationReason`, `IsLikelyObfuscated`, `SemanticObfTag` | Spotting scrambled BeeByte/Unicode names and tagging them consistently. |
| [Sx::MetadataIndex](features/api/MetadataIndex.md) | `include/SxIL2CPP/API/MetadataIndex.hpp` | `MetadataIndex` (`EnsureBuilt`, `DerivedClasses`, `Implementers`, `ClassesWithFieldOfType`) | Fast `< 4 MiB` reverse-lookup graph for inheritance and field-type searches. |
| [Query Builders](features/api/Query.md) | `include/SxIL2CPP/API/Query.hpp` | `ClassQuery`, `FieldQuery`, `MethodQuery`, `ScoredMatch<T>` | Finding obfuscated classes, fields, and methods by structure and score. |
| [Sx::Mirror](features/api/Mirror.md) | `include/SxIL2CPP/API/Mirror.hpp` | `Mirror<Derived, Base>`, `MirrorClass/Field/Method/Property`, `SX_MIRROR_*` | Defining clean, pointer-sized C++20 wrapper structs for C# game classes. |

## C# System Types

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [TypeMap](features/system/TypeMap.md) | `include/SxIL2CPP/System/TypeMap.hpp` | `TypeMapTraits<T>`, `ToIl2CppClass<T>()` | Mapping C++ types to their IL2CPP `Class` for arrays and generics. |
| [Sx::ManagedArg](features/system/ManagedArg.md) | `include/SxIL2CPP/System/ManagedArg.hpp` | `ManagedArg<T>` (for `String`, `Array`, `List`, `Dictionary`, `Object`) | Powering C#-style `{ ... }` brace literals and auto-boxing into `Sx::Object`. |
| [Sx::String](features/system/String.md) | `include/SxIL2CPP/System/String.hpp` | `String` (`NewTemp`, `NewPinned`, `Intern`, `ToUtf8`, `ToSmallUtf8`), `SmallCStr<N>` | Creating, reading, and comparing C# strings with zero heap allocs on compare. |
| [Sx::Array & ByteArray](features/system/Array.md) | `include/SxIL2CPP/System/Array.hpp` | `Array<T>` (`New`, `FromUtf8`, `Length`, `Data`, `AsSpan`, `At`, `Set`, `operator[]`), `ElementProxy`, `ByteArray` | Working with C# `T[]` and `byte[]` arrays with GC-safe element writes. |
| [Sx::List](features/system/List.md) | `include/SxIL2CPP/System/List.hpp` | `List<T>` (`New`, `Count`, `Add`, `RemoveAt`, `At`, `Set`, `operator[]`, `Pin()`), `ElementProxy`, `PinnedListView<T>` | Working with C# `List<T>` and pinning its backing array for fast loops. |
| [Sx::Dictionary](features/system/Dictionary.md) | `include/SxIL2CPP/System/Dictionary.hpp` | `Dictionary<K, V>` (`New`, `Count`, `TryGet`, `Set`, `ForEach`, `operator[]`), `ValueProxy` | Reading, looping over, and updating C# `Dictionary<K, V>` (`dict["k"] = v`). |
| [Collections](features/system/Collections.md) | `include/SxIL2CPP/System/Collections.hpp` | `HashSet<T>`, `Queue<T>`, `Stack<T>` | Creating and modifying C# `HashSet`, `Queue`, and `Stack` collections. |
| [Sx::Delegate](features/system/Delegate.md) | `include/SxIL2CPP/System/Delegate.hpp` | `Delegate` (`MethodPtr`, `Target`, `GetMethod`, `Combine`, `Remove`), `MulticastDelegate` (`InvocationList`) | Wrapping, combining, and inspecting C# delegates. |
| [Sx::ManagedCallback](features/system/ManagedCallback.md) | `include/SxIL2CPP/System/Delegate.hpp` | `ManagedCallback` (`CreateAction`, `CreateFunc`, `CreateUnityAction`, `CreateClosure`), `EventSubscription` | Passing capturing C++ lambdas to C# events, delegates, and `UnityEvent` without JIT. |
| [Sx::System::Enum](features/system/Enum.md) | `include/SxIL2CPP/System/Enum.hpp` | `Enum::{NameOf, Parse, Values}` | Converting between C# enum constant names and integer values at runtime. |
| [Nullable & Span](features/system/NullableAndSpan.md) | `include/SxIL2CPP/System/Nullable.hpp` | `Nullable<T>`, `NullableView<T>`, `KeyValuePair<K, V>`, `Span<T>`, `ReadOnlySpan<T>` | Handling Mono vs CoreFX `Nullable<T>`, `KeyValuePair`, and spans cleanly. |
| [ModernTypes](features/system/ModernTypes.md) | `include/SxIL2CPP/System/ModernTypes.hpp` | `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `Task<T>`, `AsyncOperation` | Layout-exact .NET/Unity structs and `co_await`-able async handles. |
| [StackWalk & StackTrace](features/system/Diagnostics.md) | `include/SxIL2CPP/System/Diagnostics.hpp` | `StackFrameInfo`, `FastStackWalk`, `StackTrace` | Capturing live C# call stacks for debugging and crash logs. |
| [Unity Math](features/system/Math.md) | `include/SxIL2CPP/System/Math.hpp` | `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, `Matrix4x4` | Binary-compatible Unity math structs for gameplay and rendering. |

## Unity Engine

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [UnityObject](features/unity/UnityObject.md) | `include/SxIL2CPP/Unity/UnityObject.hpp` | `UnityObject` (`IsAlive`, `IsAliveSafe`, `Destroy`), `LockedUnityObject<T>`, `UnityObjectPtr<T>` | Checking both GC and native `m_CachedPtr` liveness on Unity objects. |
| [Engine](features/unity/Engine.md) | `include/SxIL2CPP/Unity/Engine.hpp` | `Transform`, `Component`, `Behaviour`, `GameObject`, `Camera`, `Time`, `Scene`, `SceneManager` | Everyday Unity gameplay wrappers supporting Unity 2018 through Unity 6+. |
| [Lifecycle](features/unity/Lifecycle.md) | `include/SxIL2CPP/Unity/Lifecycle.hpp` | `Lifecycle::{Start, Stop, OnFrame, OnFixedUpdate, OnLateUpdate, OnBeforeRender, OnSceneLoaded}` | Running frame/scene callbacks and draining `Dispatcher` with 0 HW slots. |
| [Snapshot](features/unity/Snapshot.md) | `include/SxIL2CPP/Unity/Snapshot.hpp` | `TripleSnapshot<T>`, `UnityObjectCache<T>` | Passing lock-free frame data to render threads and caching live objects. |
| [Screen & CameraProjection](features/unity/Screen.md) | `include/SxIL2CPP/Unity/Screen.hpp` | `Screen::{Width, Height, Dpi, ScaleFactor, SafeArea}`, `CameraProjection::WorldToScreen` | Mobile-accurate world-to-screen projection safe on any render thread. |
| [`Coro<T>`](features/unity/Coroutine.md) | `include/SxIL2CPP/Unity/Coroutine.hpp` | `Coro<T>`, `CoroHandle`, `NextFrame`, `WaitFrames`, `WaitSeconds`, `WaitUntil`, `BoundTo`, `StartCoroutine` | Opt-in (`SX_ENABLE_COROUTINES`) C++20 frame-paced Unity coroutines. |
| [Physics](features/unity/Physics.md) | `include/SxIL2CPP/Unity/Physics.hpp` | `Ray`, `LayerMask`, `RaycastHit`, `RaycastHit2D`, `Collider`, `Rigidbody`, `Physics`, `Physics2D` | 3D/2D raycasts, colliders, and Unity 6 + legacy `Rigidbody` access. |
| [Rendering](features/unity/Rendering.md) | `include/SxIL2CPP/Unity/Rendering.hpp` | `HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D` | Bone transforms, materials/colors (Built-in/URP/HDRP), and textures. |
| [Services](features/unity/Services.md) | `include/SxIL2CPP/Unity/Services.hpp` | `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json` | App info, input/cursor state, saved prefs, resources, and asset bundles. |

## Hooking & Memory

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [Hook](features/hooking/Hook.md) | `include/SxIL2CPP/Hooking/Hook.hpp` | `Backend`, `Status`, `EngineHint`, `Install`, `Remove`, `CallOriginal<Fn>`, `OriginalCallGuard`, `HookTelemetry` (`lastForeignPc`), `ScopedHook<Sig>` | Low-level native hooks (MinHook, Dobby, Titanox, Substrate) with RAII cleanup and Titanox-safe original calls. |
| [VTableHook](features/hooking/VTableHook.md) | `include/SxIL2CPP/Hooking/VTableHook.hpp` | `VTableHook` (`Install`, `Restore`, `Original<FnPtr>`, `PatchedVTableSlotCount`) | Zero-slot, zero-`.text`-patch IL2CPP method/vtable hooks (always built in `Core`). |
| [Quiescence](features/hooking/Quiescence.md) | `include/SxIL2CPP/Hooking/Quiescence.hpp` | `QuiescenceSlot`, `QuiescenceGuard`, `WaitForQuiescence`, `WaitForQuiescenceBatch` | Draining in-flight hook callbacks safely before unhooking or unloading. |
| [HookHub](features/hooking/HookHub.md) | `include/SxIL2CPP/Hooking/HookHub.hpp` | `HookContext<Sig>` (`Target`, `Original` w/ `OriginalCallGuard` + PAC), `ChainHandle`, `HookHub::{Attach, AttachOneShot, SlotsSaved}` | Sharing one hook slot across multiple listeners in priority order (`VTable`, `ICall`, and `Native`). |
| [SmartRouter](features/hooking/SmartRouter.md) | `include/SxIL2CPP/Hooking/SmartRouter.hpp` | `HookTier`, `HookFreq`, `ICallHook` (`CallOriginal`, `LastStatus`, `NeedsTitanoxArm`), `SmartHookHandle` (`InstallMethod`, `InstallMethodDirect`, `InstallICall`, `Install`, `CallOriginal`), `CallMethodOriginal`, `SmartRouter::{HookMethod, HookMethodDirect, InstallICall, Install, BudgetSummary}` | Auto-picking the cheapest hook tier (`ICall` -> `VTable` -> `PageFault` -> `HW`/`Inline`) with race-free in-place installs. |
| [Patch](features/hooking/Patch.md) | `include/SxIL2CPP/Memory/Patch.hpp` | `PatchStatus`, `Patch::{Create, Nop, ReturnVoid, ReturnBool, ReturnInt, Enable, Disable}` | Atomic RAII byte/opcode patches that restore exact bytes and page perms. |
| [Titanox](features/hooking/Titanox.md) | `third_party/titanox` | `titanox::InstallHook`, `titanox::Shutdown`, `titanox::LastError`, `titanox::OrigGuard`, `titanox::OrigFn<Sig>`, `TITANOX_ENGINE_{HW,PAGE}`, `titanox::MaxHooks`, `titanox::MaxTotalHooks`, `titanox::Stats` (`last_foreign_pc`) | Vendored ARM64 Mach-exception hook engine for Non-JB iOS (6 HW slots + up to 256 combined hooks). |

## Dumpers, Tooling & Binary

| Feature Page | Header / Tool | Key Types / Functions | What it's used for |
|---|---|---|---|
| [Dumper](features/tooling/Dumper.md) | `include/SxIL2CPP/Dumper/Dumper.hpp`, `include/SxIL2CPP/Dumper/DumperCommon.hpp` | `Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, `RunPipeline`, `PipelineResult` | Standalone `dump.cs`, collision-linted `dump-advanced.cs`, and streamed `dump.json` (no `Sx::Init()`). |
| [OfflineCLI](features/tooling/OfflineCLI.md) | `tools/sx_cli.py` | `diff`, `sdkgen`, `export` (`ida`/`ghidra`/`binja`/`x64dbg`/`ce`/`frida`), `connect` | Zero-pip Python 3.10+ CLI for update diffs, `Mirror` SDK generation, RE exports, and `DevBridge`. |
| [ObjectInspector](features/tooling/ObjectInspector.md) | `include/SxIL2CPP/Inspector/ObjectInspector.hpp` | `InspectOptions`, `DumpObject`, `DumpStaticFields` | Pretty-printing live object and static fields safely without triggering `.cctor`. |
| [ObjectScanner](features/tooling/ObjectScanner.md) | `include/SxIL2CPP/Inspector/ObjectScanner.hpp` | `FindHeapObjects`, `FindGCHandleObjects` | Scanning BoehmGC heap chunks or live GCHandles (zero-world-stop) for class instances (`std::vector<GcRoot>`). |
| [DevBridge](features/tooling/DevBridge.md) | `include/SxIL2CPP/DevBridge/DevBridge.hpp` | `Options`, `Status`, `Start`, `Stop`, `EndpointUrl`, `RegisterObject`, `BroadcastEvent` | Opt-in (`SX_ENABLE_DEVBRIDGE`) localhost HTTP/WS live explorer, 13 RPCs, and browser UI. |
| [CrashGuard](features/tooling/CrashGuard.md) | `include/SxIL2CPP/Diagnostics/CrashGuard.hpp` | `CrashGuardOptions`, `Install`, `Uninstall`, `LastCrashPath`, `FormatDiagnosticsSnapshot` | Opt-in (`SX_ENABLE_CRASHGUARD`) crash dump writer (`sx_last_crash.txt`). |
| [Tracer](features/tooling/Tracer.md) | `include/SxIL2CPP/Diagnostics/Tracer.hpp` | `TraceFilter`, `TraceEvent`, `TraceMethod`, `TraceClass`, `GetTopMethods`, `ExportPerfettoJson` | Opt-in (`SX_ENABLE_TRACER`) zero-HW-slot method profiler for Chrome/Perfetto. |
| [Watch](features/tooling/Watch.md) | `include/SxIL2CPP/Diagnostics/Watch.hpp` | `FieldRef`, `FieldDiff`, `WriteHit`, `FieldWatcher`, `WatchManager::{WatchField, InstallDataWatch}` | Opt-in (`SX_ENABLE_WATCH`) field-value diffs and 4-platform write traps. |
| [ImageView](features/tooling/ImageView.md) | `include/SxIL2CPP/Binary/ImageView.hpp` | `ImageView`, `SegmentView`, `FunctionRange`, `FunctionIndex::{Build, IndexLoadedMethods, FindMethodContaining}` | Opt-in (`SX_ENABLE_BINARY_ANALYSIS`) XOM-safe PE/ELF/Mach-O segments and PC-to-method lookup. |
| [Pattern](features/tooling/Pattern.md) | `include/SxIL2CPP/Binary/Pattern.hpp` | `BytePattern`, `Arm64Pattern`, `ParseIdaPattern`, `ScanModule`, `ParseArm64Pattern`, `ScanModuleArm64` | Opt-in (`SX_ENABLE_BINARY_ANALYSIS`) SIMD IDA byte scanning and ARM64 instruction scanning. |
| [XRefEngine](features/tooling/XRefEngine.md) | `include/SxIL2CPP/Binary/XRefEngine.hpp` | `XRefKind`, `XRef`, `XRefEngine::{Build, FindCallersOf, FindXRefsToString, FindMethodsReferencingString}` | Opt-in (`SX_ENABLE_BINARY_ANALYSIS`) finding callers, data refs, and methods referencing strings. |
| [GlobalMetadata](features/tooling/GlobalMetadata.md) | `include/SxIL2CPP/Binary/GlobalMetadata.hpp` | `GlobalMetadataHeader`, `GlobalMetadataView::{FindInMemory, GetStringLiteral, DumpToFile}` | Opt-in (`SX_ENABLE_BINARY_ANALYSIS`) reading or dumping live `global-metadata.dat` in memory. |
| [ExportRecovery](features/tooling/ExportRecovery.md) | `include/SxIL2CPP/Binary/ExportRecovery.hpp` | `RecoveryStage`, `ExportResolver`, `ExportRecovery::{Recover, BuildResolver}` | Opt-in (`SX_ENABLE_BINARY_ANALYSIS`) recovering stripped `il2cpp_*` exports for `InitOptions`. |

## Opt-In Feature Toggles (`config.h`)

All opt-in dev/RE tools default to `0` and compile away to empty inline stubs until turned on in `config.h` or via `-D` / CMake flags. See [Config & Umbrellas](features/platform/ConfigAndUmbrellas.md) for core defaults (`SX_ENABLE_LOGGING`, `SX_ENABLE_HOOKS`, `SX_ENABLE_DUMPER`, `SX_IOS_JAILBROKEN`, `SX_DEBUG_CHECKS`).

| Macro | Default | Feature Page(s) | What it enables |
|---|---|---|---|
| `SX_ENABLE_PROFILES` | `0` | [Profile](features/core/Profile.md) | `buildId`-keyed startup binding cache and validated JSON hotfix overrides. |
| `SX_ENABLE_COROUTINES` | `0` | [`Coro<T>`](features/unity/Coroutine.md) | C++20 frame-paced Unity coroutines (`NextFrame`, `WaitSeconds`, `co_await Task`). |
| `SX_ENABLE_DEVBRIDGE` | `0` | [DevBridge](features/tooling/DevBridge.md) | Localhost HTTP/WebSocket live explorer, 13 JSON-RPC commands, and browser UI (dev only). |
| `SX_ENABLE_CRASHGUARD` | `0` | [CrashGuard](features/tooling/CrashGuard.md) | Writes `sx_last_crash.txt` on fatal crashes with stacks, active hooks, and recent logs. |
| `SX_ENABLE_TRACER` | `0` | [Tracer](features/tooling/Tracer.md) | Zero-HW-slot method call profiler exporting Chrome/Perfetto JSON. |
| `SX_ENABLE_WATCH` | `0` | [Watch](features/tooling/Watch.md) | Live field-change diffs plus 4-platform hardware/page write watchpoints. |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | [ImageView](features/tooling/ImageView.md) · [Pattern](features/tooling/Pattern.md) · [XRefEngine](features/tooling/XRefEngine.md) · [GlobalMetadata](features/tooling/GlobalMetadata.md) · [ExportRecovery](features/tooling/ExportRecovery.md) | In-process PE/ELF/Mach-O inspection, pattern scanning, XRefs, metadata dump, and export recovery. |

## Subsystem Overview Guides

Want a topic-wide walkthrough showing how features in one area fit together? Read these 9 summary guides:

| Guide | Topic Summary |
|---|---|
| [GettingStarted.md](GettingStarted.md) | Setup, `include.h` vs modular headers, `config.h`, `Sx::Init`/`InitAsync`, `Result`, `ThreadGuard`, `Log`, `Core/*`. |
| [Platforms.md](Platforms.md) | Cross-platform builds, CMake targets, `Platform/*` helpers, and OS/emulator quirks. |
| [ResolverAndPatterns.md](ResolverAndPatterns.md) | Reflection handles, `MetadataIndex`, `NameClassifier`, `Query`, `Mirror`, and `Bindings`. |
| [ManagedTypesAndGC.md](ManagedTypesAndGC.md) | GC handles, write barriers, `String`, `Array`, `List`, `Dictionary`, `Collections`, `Delegate`, `ModernTypes`, `Math`. |
| [UnityHelpers.md](UnityHelpers.md) | `UnityObjectPtr`, `Lifecycle`, `TripleSnapshot`, `Screen`, `Engine`, `Physics`, `Rendering`, `Services`, `Coro<T>`, `Dispatcher`. |
| [Hooking.md](Hooking.md) | `SmartRouter`, `HookHub`, `VTableHook`, `ICallHook`, `ScopedHook`, `Quiescence`, Non-JB iOS Titanox, and `Memory::Patch`. |
| [Dumpers.md](Dumpers.md) | Standalone `Sx::Dumper` (`Normal`, `Advanced`, `Json`, `RunPipeline`) and `tools/sx_cli.py`. |
| [DevBridgeAndTooling.md](DevBridgeAndTooling.md) | `ObjectInspector`, `ObjectScanner`, `DevBridge`, `Profile`, `CrashGuard`, `Tracer`, and `Watch`. |
| [BinaryAnalysis.md](BinaryAnalysis.md) | `ImageView`, `FunctionIndex`, IDA & ARM64 pattern scanning, `XRefEngine`, `GlobalMetadataView`, and `ExportRecovery`. |
