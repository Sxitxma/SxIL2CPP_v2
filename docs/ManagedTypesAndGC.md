# Managed Types, C#-Style Ergonomics & GC Safety Reference

This is the complete reference guide to the **System Types Subsystem** (`include/SxIL2CPP/System/*.hpp` — all **13 headers**, pulled in by [`system.h`](../system.h)) plus **GC Safety & Write Barriers** (`Core/GcHandle.hpp`, `Core/Types.hpp`, `Core/Marshal.hpp`, `Core/RuntimeLayout.hpp`).

Every managed container, string, delegate, math struct, and async wrapper in `Sx::System` uses dynamically probed `RuntimeLayout` offsets (zero hardcoded Mono vs. CoreFX vs. Unity 6 offsets) and integrates seamlessly with `Sx::Field`, `Sx::Method`, `Sx::BoundField`, `Sx::BoundMethod`, and `Sx::Mirror`.

> **See also:** [APIReference.md](APIReference.md) (master symbol index) · [GettingStarted.md](GettingStarted.md) (`Core/*`, `Marshal`, `RuntimeLayout`) · [ResolverAndPatterns.md](ResolverAndPatterns.md) (`Object`, `Event`, `Method`, `Mirror`) · [UnityHelpers.md](UnityHelpers.md) (`UnityObjectPtr<T>`, `Ray`, `CameraProjection`, `Coro<T>`) · [System Types MOC](../obsidian_vault/04%20-%20System%20Types/_System%20Types%20MOC.md) · [C-Sharp Style Ergonomics](../obsidian_vault/01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)

---

## 1. Ownership Model, C#-Style Initialization & Raw Pointer Extraction

### Three Ownership & ABI Categories

1. **Non-Owning `ManagedHandle` Wrappers** (`String`, `Array<T>`, `ByteArray`, `List<T>`, `Dictionary<K, V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>`, `Delegate`, `MulticastDelegate`, `Task<T>`, `AsyncOperation`):
   - Inherit `Sx::ManagedHandleTag` and satisfy the C++20 `Sx::ManagedHandle` concept (`static_assert` verified).
   - Strictly **pointer-sized** (`sizeof(T) == sizeof(void*)`) and **trivially copyable** — zero overhead passing by value in registers.
   - **Not GC-rooted on their own:** safe as stack locals on an attached thread for the current call/frame; wrap `.Raw()` in `Sx::GcRoot<T>` or `Sx::GcPinned<T>` whenever stored in globals, heap containers, or across frames.
2. **Exact-ABI Value Structs & Non-Owning Memory Views** (`Vector2..Matrix4x4`, `TimeSpan`, `DateTime`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `Nullable<T>`, `NullableMono<T>`, `NullableCoreFX<T>`, `NullableLayout<T>`, `NullableView<T>`, `KeyValuePair<K, V>`, `Span<T>`, `ReadOnlySpan<T>`, `SmallCStr<N>`):
   - `static_assert`-verified sizes and trivial copyability; stored inline with zero GC handles.
3. **Move-Only RAII Resource Owners** (`GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`, `PinnedListView<T>`, `ManagedCallback`, `EventSubscription`):
   - Deterministically own GC roots/pins, event unsubscriptions, and zero-JIT closure lifetimes.

### C#-Style Ergonomic Initialization (`include.h` Aliases + `ManagedArg<T>`)

When you include root [`include.h`](../include.h), **22 aliases** from `Sx::System::*` are re-exported directly into `namespace Sx` (`Sx::byte`, `Sx::String`, `Sx::Array`, `Sx::ByteArray`, `Sx::List`, `Sx::Dictionary`, `Sx::HashSet`, `Sx::Queue`, `Sx::Stack`, `Sx::DateTime`, `Sx::TimeSpan`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple`, `Sx::NativeArray`, `Sx::Task`, `Sx::AsyncOperation`, `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::ManagedCallback`, `Sx::EventSubscription`, `Sx::ManagedArg`; plus `Sx::ToIl2CppClass` exported by `TypeMap.hpp`). Modular builds including [`system.h`](../system.h) use `Sx::System::*`.

Every literal below allocates a normal **GC-collectible** managed object on the IL2CPP heap with **zero permanent GC handle leaks** (always run on an attached thread after `Sx::Init()`):

```cpp
#include "./SxIL2CPP_v2/include.h"

void ShowcaseCSharpErgonomics() {
    Sx::ThreadGuard guard;

    // Strings (UTF-8 -> System.String via String::NewTemp)
    Sx::String greeting = "Hello, World!";

    // Arrays & C++20 char8_t byte arrays (u8"..." -> System.Byte[])
    Sx::Array<int32_t>   scores  = { 10, 20, 30, 40 };
    Sx::ByteArray        payload = u8"raw utf8 bytes";
    Sx::List<Sx::String> names   = { "Alpha", "Beta", "Gamma" };

    // Nested Dictionary<String, Byte[]> with u8 literals & ergonomic ValueProxy operator[]
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> packets = {
        { "key",     u8"byte arr" },
        { "payload", u8"hello" },
    };
    packets["key"] = u8"updated bytes";              // Write via ValueProxy
    Sx::Array<Sx::byte> val = packets["key"];        // Implicit read via ValueProxy

    // Heterogeneous Dictionary<String, Object>: auto-boxes primitives/structs & nests dicts!
    Sx::Dictionary<Sx::String, Sx::Object> rpc = {
        { "version", 2 },                                          // boxed System.Int32
        { "enabled", true },                                       // boxed System.Boolean
        { "label",   "SxIL2CPP" },                                 // System.String
        { "blob",    u8"bin" },                                    // System.Byte[]
        { "pos",     Sx::System::Vector3{ 1.0f, 2.0f, 3.0f } },    // boxed UnityEngine.Vector3
        { "nested",  { { "gravity", 9.81f }, { "name", "Earth" } } },
    };

    // HashSet, Queue, Stack & arbitrarily nested containers
    Sx::HashSet<Sx::String> seen   = { "spawn", "combat" };
    Sx::Queue<int32_t>      jobs   = { 1, 2, 3 };
    Sx::Stack<int32_t>      states = { 100, 200 };
    Sx::Dictionary<Sx::String, Sx::HashSet<int32_t>> groups = {
        { "admins", { 1001, 1002 } },
    };
    (void)greeting; (void)scores; (void)payload; (void)names;
    (void)val; (void)rpc; (void)seen; (void)jobs; (void)states; (void)groups;
}
```

### Extracting Raw Managed Pointers & Passing into `Method::Invoke` / Hooks / GC

| From Type | Extract Typed Raw Pointer | Extract `Sx::Object` / `Il2CppObject*` | Automatic Unwrapping in `Method::Invoke` / `Field::Set` / `Mirror` |
|---|---|---|---|
| `Sx::String` | `str.Raw()` → `Il2CppString*` | `str.AsObject()` / `str.AsObject().Raw()` | **Automatic** (`MarshalDirectArg` / `MarshalRuntimeArg` unwrap `.Raw()` directly) |
| `Sx::Array<T>` / `ByteArray` | `arr.Raw()` → `Il2CppArray*` | `arr.AsObject()` / `arr.AsObject().Raw()` | **Automatic** |
| `Sx::List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>`, `Delegate`, `MulticastDelegate`, `Task<T>`, `AsyncOperation` | `h.Raw()` → `Il2CppObject*` | `h.AsObject()` / `h.Raw()` | **Automatic** |
| `Sx::Object`, `Sx::Exception`, `Sx::Mirror<D, B>` | `obj.Raw()` → `Il2CppObject*` / `Il2CppException*` | `exc.AsObjectRaw()`, `mir.AsObject()` | **Automatic** |
| `Sx::GcRoot<T>`, `Sx::GcPinned<T>`, `Sx::GcWeakRef<T>` | `root.Get()` → `T*` (call `weak.Lock().Get()` for weak refs) | `Sx::Object(reinterpret_cast<Il2CppObject*>(root.Get()))` | **Automatic** for `GcRoot<T>` & `GcPinned<T>` (via `IsGcSmartHandleV`) |
| `Sx::ManagedCallback` / `EventSubscription` | `cb.Raw()` → `Il2CppObject*` / `cb.GetDelegate()` | `cb.GetDelegate().AsObject()` | Pass `cb.GetDelegate()` or `cb.Raw()` |
| `Sx::ManagedArg<T>` | `arg.Get()` → `T` (or `arg.Get().Raw()`) | `static_cast<T>(arg)` | Pass `ManagedArg<Sx::Object>(val).Get()` when calling a method expecting boxed `System.Object` |

```cpp
// Passing handles, GcRoots, C++ strings, and boxed ManagedArg values into Method::Invoke / TryRuntimeInvoke
void InvokeExamples(Sx::Method sendPacketMtd, Sx::Method logObjMtd, Sx::Object netClient) {
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> dict = { { "cmd", u8"ping" } };
    Sx::GcRoot<Il2CppObject> pinnedDict(dict.Raw()); // Extract raw Il2CppObject* to root across frames

    // 1. Direct zero-boxing call: C++ string literal is auto-rooted via MarshalScope<1>,
    //    ManagedHandle and GcRoot auto-unwrap to Il2CppObject*!
    sendPacketMtd.Invoke<void>(netClient, "channel_main", dict);
    sendPacketMtd.Invoke<void>(netClient, "channel_main", pinnedDict);

    // 2. Managed call taking System.Object: box any C++ value cleanly via ManagedArg<Sx::Object>
    Sx::Object boxedInt = Sx::ManagedArg<Sx::Object>(42).Get();
    (void)logObjMtd.TryRuntimeInvoke<void>(nullptr, boxedInt);

    // 3. Reconstruct strongly typed handle from a raw Il2CppObject* received in a hook detour
    Il2CppObject* rawFromHook = pinnedDict.Get();
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> wrapped(rawFromHook);
    SX_LOG_INFO("Net", "Entries=%d", wrapped.Count());
}
```

---

## 2. System Types & GC Cross-Reference Matrix

| Type Family | Header | Key Types | Interoperates Directly With | Vault Deep-Dive |
|---|---|---|---|---|
| **GC Roots, Pins & Write Barriers** | `Core/GcHandle.hpp` | `GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`, `GcWriteField` | Every `ManagedHandle`, `Field::Set`, `BoundField::Set`, `MirrorField::Set`, `Array::Set`, `List::Set`/`Pin`, `String::NewPinned`/`Intern`, `ManagedCallback`, `MarshalScope` | [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) |
| **Type Mapping** | `System/TypeMap.hpp` | `ToIl2CppClass<T>()`, `TypeMapTraits<T>` | `Array::New`, `List::New`, `Dictionary::New`, `Collections`, `ModernTypes`, `ManagedArg<Object>`, `ManagedCallback`, `MirrorHandle`, `Math`, `Unity::*` | [TypeMap](../obsidian_vault/04%20-%20System%20Types/TypeMap.md) |
| **C# Literal & Boxing Adapter** | `System/ManagedArg.hpp` | `ManagedArg<T>` (specialized for `String`, `Array`, `List`, `Dictionary`, `HashSet`, `Queue`, `Stack`, `Object`) | All collection `{...}` constructors, `Dictionary::ValueProxy`, `List<Object>::Add`, `HashSet<Object>::Add`, `Object::Box` | [ManagedArg](../obsidian_vault/04%20-%20System%20Types/ManagedArg.md) |
| **Strings & Stack UTF-8** | `System/String.hpp` | `String`, `SmallCStr<N>` | `ManagedArg<String>`, `GcRoot<Il2CppString>` (`NewPinned`), `CacheRegistry` (`Intern`), `MarshalScope`, `Array<uint8_t>` | [String & SmallCStr](../obsidian_vault/04%20-%20System%20Types/String%20&%20SmallCStr.md) |
| **Arrays & Byte Arrays** | `System/Array.hpp` | `Array<T>`, `ByteArray` (`Array<uint8_t>`) | `RuntimeLayout`, `GcWriteField`, `TypeMap`, `ManagedArg`, `List::Items()`, `Dictionary::ReadEntries()`, `HashSet::ForEach()` | [Array & ByteArray](../obsidian_vault/04%20-%20System%20Types/Array%20&%20ByteArray.md) |
| **Dynamic Lists** | `System/List.hpp` | `List<T>`, `PinnedListView<T>` | `RuntimeLayout::list`, `Array<T>`, `GcPinned<Il2CppArray>`, `GcWriteField`, `CacheRegistry` (`ListMethodCache`) | [List](../obsidian_vault/04%20-%20System%20Types/List.md) |
| **Dictionaries** | `System/Dictionary.hpp` | `Dictionary<K, V>`, `Entry`, `ValueProxy` | `RuntimeLayout::dictionary`, `Array<Entry>`, `ManagedArg`, `TypeMap`, `CacheRegistry` (`DictMethodCache`) | [Dictionary](../obsidian_vault/04%20-%20System%20Types/Dictionary.md) |
| **Sets, Queues & Stacks** | `System/Collections.hpp` | `HashSet<T>`, `Queue<T>`, `Stack<T>` | Cross-assembly `GenericCollectionDefs`, `Array<T>` (`CopyTo`), `GcRoot` (enumerator fallback), `TypeMapTraits`, `ManagedArg` | [HashSet Queue Stack](../obsidian_vault/04%20-%20System%20Types/HashSet%20Queue%20Stack.md) |
| **Delegates & Zero-JIT Closures** | `System/Delegate.hpp` | `Delegate`, `MulticastDelegate`, `ManagedCallback`, `EventSubscription` | `RuntimeLayout::delegate` / `multicastDelegate` / `methodInfoSize` / `staticMethodHasDummyThis`, `SafeMem::ReadNoFault`, `GcRoot`, `Sx::Event`, `UnityEngine.Events.UnityEvent` | [Delegate & MulticastDelegate](../obsidian_vault/04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) · [Action Func & ManagedCallback](../obsidian_vault/04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) |
| **Managed Enums** | `System/Enum.hpp` | `Enum` | `Sx::Class`, `Sx::Field` (`IsLiteral`), `ClassQuery::HasEnumValues` | [Enum](../obsidian_vault/04%20-%20System%20Types/Enum.md) |
| **Nullables, KVP & Spans** | `System/Nullable.hpp` | `Nullable<T>`, `NullableMono<T>`, `NullableCoreFX<T>`, `NullableLayout<T>`, `NullableView<T>`, `KeyValuePair<K,V>`, `Span<T>`, `ReadOnlySpan<T>` | `RuntimeLayout::nullableHasValueFirst` (Mono vs. CoreFX/Unity 6), `std::span<T>`, `std::optional<T>` | [Nullable & Span](../obsidian_vault/04%20-%20System%20Types/Nullable%20&%20Span.md) |
| **Modern .NET & Async Types** | `System/ModernTypes.hpp` | `TimeSpan`, `DateTime`, `DateTimeKind`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `AsyncOperation`, `Task<T>` | `TypeMapTraits`, `GcRoot` (coroutine `co_await`), `Sx::Unity::Coro<T>` ([UnityHelpers.md](UnityHelpers.md)), `Sx::Exception` | [ModernTypes](../obsidian_vault/04%20-%20System%20Types/ModernTypes.md) |
| **Stack Walking & Traces** | `System/Diagnostics.hpp` | `StackFrameInfo`, `FastStackWalk`, `StackTrace` | `il2cpp_current_thread_walk_frame_stack`, `RuntimeLayout::stackFrame`, `Sx::Method`, `Sx::CrashGuard` | [Diagnostics & StackWalk](../obsidian_vault/04%20-%20System%20Types/Diagnostics%20&%20StackWalk.md) |
| **Unity Math Suite** | `System/Math.hpp` | `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, `Matrix4x4` | `TypeMap`, `Unity/Screen.hpp` (`CameraProjection`), `Unity/Physics.hpp` (`Ray`, `RaycastHit`), `Unity/Engine.hpp` (`Transform`) | [Math Suite](../obsidian_vault/04%20-%20System%20Types/Math%20Suite.md) |

---

## 3. GC Safety, Pinning & Write Barriers (`Core/GcHandle.hpp`)

> **See also:** [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [GettingStarted.md](GettingStarted.md) (`Types`, `Marshal`, `CacheRegistry`) · [UnityHelpers.md](UnityHelpers.md) (`UnityObjectPtr<T>`)

IL2CPP uses **Boehm-Demers-Weiser GC (BDWGC)** with **incremental marking** in modern Unity builds. BDWGC scans the C++ stack/registers of attached threads, **not** native `new`/`std::vector`/globals or unattached threads. Storing an unrooted `Il2CppObject*` or `ManagedHandle` across frames causes dangling pointers; overwriting a reference field or array slot without a write barrier can cause incremental GC to collect a live object.

### Complete `Core/GcHandle.hpp` API (`namespace Sx`)

| Symbol | Methods & Signatures | Behavior & Lifetime Guarantee |
|---|---|---|
| **`Sx::GcWriteField`** | `void GcWriteField(void* obj, void** fieldSlot, void* value) noexcept` | Invokes `il2cpp_gc_wbarrier_set_field(obj, fieldSlot, value)` when exported, falling back to `*fieldSlot = value`. **Always use** (directly or via `Field::Set`, `BoundField::Set`, `MirrorField::Set`, `Array::Set`, `List::Set`) when storing managed references into heap objects or reference arrays! |
| **`Sx::GcRoot<T = Il2CppObject>`** | `GcRoot()`, `explicit GcRoot(T* obj)`, move ctor/assign (copy deleted), `~GcRoot()`, `void Reset(T* obj = nullptr)`, `uint32_t Release()`, `T* Get()`, `T* operator->()`, `uint32_t Handle()`, `bool Valid()`, `explicit operator bool()` (`Get() != nullptr`) | Move-only RAII **strong GC root** (`il2cpp_gchandle_new(obj, false)`). Prevents collection until destroyed or `.Reset()`. |
| **`Sx::GcPinned<T = Il2CppObject>`** | Same exact API as `GcRoot<T>` (`Reset`, `Release`, `Get`, `operator->`, `Handle`, `Valid`, `operator bool`) | Move-only RAII **pinned GC root** (`il2cpp_gchandle_new(obj, true)`). Prevents collection **and** relocation while native code reads raw memory buffers (e.g., `PinnedListView<T>`). Keep scopes short to avoid heap fragmentation. |
| **`Sx::GcWeakRef<T = Il2CppObject>`** | `GcWeakRef()`, `explicit GcWeakRef(T* obj, bool trackResurrection = false)`, move ctor/assign (copy deleted), `~GcWeakRef()`, `void Reset(T* obj = nullptr, bool trackResurrection = false)`, `uint32_t Release()`, `T* Get()`, `GcRoot<T> Lock()`, `bool IsAlive()`, `uint32_t Handle()`, `bool Valid()`, `explicit operator bool()` (`IsAlive()`) | Move-only RAII **weak reference** (`il2cpp_gchandle_new_weakref`). Does not prevent GC; call `.Lock()` to promote to a strong `GcRoot<T>` before dereferencing. |

> **Golden Rules for GC Safety:**
> 1. **Unity Scene Objects (`UnityEngine.Object`, `GameObject`, `Component`):** Never store long-lived strong `GcRoot` handles to scene objects — Unity zeroes `m_CachedPtr` on scene unload while leaving the managed shell alive. Use **`Sx::Unity::UnityObjectPtr<T>`** or **`UnityObjectCache<T>`** ([UnityHelpers.md](UnityHelpers.md)), which verify both weak GC liveness and `m_CachedPtr != nullptr`.
> 2. **Global `GcRoot` / `GcWeakRef` Shutdown:** Register a cleanup lambda via `Sx::RegisterShutdownHook` ([GettingStarted.md](GettingStarted.md)) to `.Reset()` global GC handles while `Sx::IsInitialized()` is still `true`.
> 3. **Boxing & Unboxing:** Use `Sx::Object::Box<T>(cls, val)` / `obj.Unbox<T>()` ([ResolverAndPatterns.md](ResolverAndPatterns.md)) or `Sx::ManagedArg<Sx::Object>(val)`.
> 4. **Reference Array Elements:** Never write `managedArr[i] = newObj;` directly for reference/handle arrays — always use `managedArr.Set(i, newObj)` (or `Sx::GcWriteField(arr.Raw(), slot, val)`) so the incremental GC write barrier fires.

```cpp
// Safe cross-frame rooting, weak promotion, and write barrier usage
Sx::GcWeakRef<Il2CppObject> g_weakTarget;

void StoreWeakTarget(Sx::Object enemy) {
    g_weakTarget.Reset(enemy.Raw());
}

void InspectTargetAndAssignTag(Sx::Field tagField) {
    if (Sx::GcRoot<Il2CppObject> strong = g_weakTarget.Lock()) {
        // Object is guaranteed alive until `strong` leaves scope
        Sx::Object obj(strong.Get());
        tagField.Set(obj, Sx::String::Intern("PriorityTarget")); // Routes through GcWriteField
    }
}
```

---

## 4. Complete System Subsystem API Reference (`include/SxIL2CPP/System/*.hpp`)

### 4.1 `TypeMap` (`System/TypeMap.hpp`)

> **See also:** [TypeMap](../obsidian_vault/04%20-%20System%20Types/TypeMap.md) · [`Mirror`](ResolverAndPatterns.md) · [`ManagedArg`](#42-managedargt-systemmanagedarghpp)

Maps C++ compile-time types to runtime `Sx::Class` descriptors via `Sx::ToIl2CppClass<T>()` (defined in `Sx::System` and hoisted into `namespace Sx`).

| C++ Type `T` | Resolved Runtime `Sx::Class` |
|---|---|
| `Il2CppString*`, `Il2CppObject*`, `Il2CppArray*`, `Il2CppException*` | `WellKnown::String()`, `Object()`, `Array()`, `Exception()` |
| Any other raw pointer (`void*`, `int32_t*`, `T*`) | `WellKnown::IntPtr()` (never mis-strips to `Void`/`Int32`) |
| `void`, `bool`, `char16_t`, `int8_t`/`signed char`, `uint8_t`/`unsigned char`, `char` (signedness-aware), `int16_t`, `uint16_t`, `int32_t`, `uint32_t`, `int64_t`, `uint64_t`, `intptr_t`, `uintptr_t`, `long`/`unsigned long` (width-aware), `float`, `double` | Matching `Class::WellKnown::*` BCL primitive |
| `String`, `Sx::Object`, `Sx::Exception`, `Delegate`, `MulticastDelegate` | Matching `Class::WellKnown::*` |
| `Array<Elem>`, `List<Elem>`, `Dictionary<K, V>` | `il2cpp_array_class_get(Elem, 1)`, `List`1.Inflate({Elem})`, `Dictionary`2.Inflate({K, V})` |
| `HashSet<T>`, `Queue<T>`, `Stack<T>` (via `Collections.hpp`) | Cross-assembly inflated `HashSet`1`, `Queue`1`, `Stack`1` |
| `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `AsyncOperation`, `Task<T>` (via `ModernTypes.hpp`) | Matching System / `Unity.Collections` / `UnityEngine` classes |
| `Sx::Unity::{UnityObject, GameObject, Transform, Component, Camera}` & `Vector2..Matrix4x4` | `UnityEngine.*` from `Image::UnityCore()` |
| Any `Sx::MirrorHandle` subclass (`struct Player : Sx::Mirror<Player>`) | Automatically resolves `Player::StaticClass()` via `Mirror.hpp`'s `TypeMapTraits` |
| Custom user types | Specialize `template <> struct Sx::System::TypeMapTraits<MyStruct> { static Sx::Class Resolve(); };` |

---

### 4.2 `ManagedArg<T>` (`System/ManagedArg.hpp`)

> **Note:** Additional `ManagedArg` specializations for `HashSet<T>`, `Queue<T>`, and `Stack<T>` live in `System/Collections.hpp`.
> **See also:** [ManagedArg](../obsidian_vault/04%20-%20System%20Types/ManagedArg.md) · [C-Sharp Style Ergonomics](../obsidian_vault/01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)

| Specialization | Accepted Inputs (all expose `.Get()` and `operator T()`) |
|---|---|
| `ManagedArg<T>` (primary) | `T` (default or value-initialized) |
| `ManagedArg<String>` | `nullptr_t`, `String`, `Il2CppString*`, `const char*`, `std::string_view`, `std::string` (via `String::NewTemp`) |
| `ManagedArg<Array<T>>` | `nullptr_t`, `Array<T>`, `Il2CppArray*`, `std::span<const T>`, `std::initializer_list<ManagedArg<T>>`; when `T == uint8_t`: `const char8_t*`, `std::u8string_view`, `std::u8string` |
| `ManagedArg<List<T>>` | `nullptr_t`, `List<T>`, `Il2CppObject*`, `std::initializer_list<ManagedArg<T>>` |
| `ManagedArg<Dictionary<K, V>>` | `nullptr_t`, `Dictionary<K, V>`, `Il2CppObject*`, `std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>>` |
| `ManagedArg<HashSet<T>>` / `Queue<T>` / `Stack<T>` (`Collections.hpp`) | `nullptr_t`, handle, `Il2CppObject*`, `std::initializer_list<ManagedArg<T>>` |
| `ManagedArg<Sx::Object>` | `nullptr_t`, `Object`, `Il2CppObject*`/`Il2CppString*`/`Il2CppArray*`, any `ManagedHandle`, UTF-8 string (`const char*`/`string_view`/`string` → `String::NewTemp`), `char8_t` string / `std::span<const uint8_t>` (→ `ByteArray`), nested `Dictionary<String, Object>` `{ {k, v}, ... }`, another `ManagedArg<U>`, or any value type/struct (→ `Sx::Object::Box(ToIl2CppClass<T>(), value)`) |

---

### 4.3 `String` & `SmallCStr<N>` (`System/String.hpp`)

> **See also:** [String & SmallCStr](../obsidian_vault/04%20-%20System%20Types/String%20&%20SmallCStr.md) · [`GcRoot`](#3-gc-safety-pinning--write-barriers-coregchandlehpp)

#### `Sx::System::SmallCStr<size_t N = 128>`

Trivially copyable, stack-allocated, NUL-terminated UTF-8 buffer (`N >= 1`) with zero heap allocations:
- `c_str()`, `Data()`, `View()` (`std::string_view`), `Size()`, `Length()`, `Empty()`, `Truncated()`, `static Capacity()` (`N - 1`), implicit `operator std::string_view()`, and `operator==` against `std::string_view`, `const char*`, and `SmallCStr`.

#### `Sx::System::String` (`Sx::String`)

`ManagedHandle` wrapping `Il2CppString*` (`sizeof == void*`, trivially copyable).

| Group | Signatures | Behavior |
|---|---|---|
| **Constructors** | `String()`, `String(nullptr_t)`, `explicit String(Il2CppString*)`, `explicit String(Sx::Object)`, **implicit** `String(const char*)`, `String(std::string_view)`, `String(const std::string&)` | Implicit C++ string constructors allocate a GC-collectible managed string via `NewTemp()`. |
| **Handle Ops** | `Raw()` (`Il2CppString*`), `Valid()`, `operator bool()`, `AsObject()` (`Sx::Object`) | Standard `ManagedHandle` interface. |
| **Inspection (null-safe)** | `int32_t Length()`, `bool Empty()`, `const Il2CppChar* Chars()`, `std::u16string_view ViewUtf16()`, `std::string ToUtf8()` | Full UTF-16 including surrogate pairs. |
| **Zero-Alloc UTF-8** | `size_t ToUtf8(std::span<char> outBuf) const noexcept`, `SmallCStr<128> ToSmallUtf8() const noexcept`, `template <size_t N> SmallCStr<N> ToSmallUtf8() const noexcept` | UTF-8 codepoint-boundary-safe truncation + NUL termination with **0 heap allocations** (ideal for 60–144 FPS ESP/hooks). |
| **Zero-Alloc Equality** | `Equals(std::string_view)`, `operator==` against `const String&`, `std::string_view`, `const std::string&`, `const char*`, `nullptr_t` | Decodes UTF-16 inline against UTF-8 with **0 heap allocations**; explicit overloads prevent temporary `String` construction on `s == "Player"`. |
| **Allocation & Lifetime** | `static String NewTemp(std::string_view)`, `static String NewTempUtf16(std::u16string_view)`, `static GcRoot<Il2CppString> NewPinned(std::string_view)`, `static String Intern(std::string_view)` | `NewTemp*` = GC-collectible; `NewPinned` = RAII `GcRoot<Il2CppString>`; `Intern` = bounded thread-safe `GcRoot`-backed cache auto-cleared on `Sx::Shutdown()`. |

```cpp
void InspectObjectNameZeroAlloc(Sx::String name) {
    if (name == "MainCamera") { // Zero heap allocs (inline UTF-16 <-> UTF-8 compare)
        auto utf8 = name.ToSmallUtf8<64>();
        if (!utf8.Truncated()) {
            SX_LOG_DEBUG("Cam", "Found %s", utf8.c_str());
        }
    }
}
```

---

### 4.4 `Array<T>` & `ByteArray` (`System/Array.hpp`)

> **See also:** [Array & ByteArray](../obsidian_vault/04%20-%20System%20Types/Array%20&%20ByteArray.md) · [`List<T>`](#45-listt--pinnedlistviewt-systemlisthpp)

`ManagedHandle` wrapping `Il2CppArray*` (`using ByteArray = Array<uint8_t>;`), using dynamically probed `Layout().arrayLengthOffset` and `Layout().arrayHeaderSize`.

| Group | Signatures | Behavior |
|---|---|---|
| **Constructors** | `Array()`, `Array(nullptr_t)`, `explicit Array(Il2CppArray*)`, `explicit Array(Sx::Object)`, `Array(std::span<const T>)`, `Array(std::initializer_list<ManagedArg<T>>)`; for `ByteArray` (`T == uint8_t`): `Array(const char8_t*)`, `Array(std::u8string_view)`, `Array(const std::u8string&)` | Natural C#-style construction & raw handle wrapping. |
| **Handle & Buffer** | `Raw()` (`Il2CppArray*`), `Valid()`, `operator bool()`, `operator==`, `AsObject()`, `size_t Length()`, `bool Empty()`, `T* Data()`, `std::span<T> AsSpan()`, `T* begin()`, `T* end()`, `std::vector<T> ToVector()`, `Class ElementClass()` | Null-safe range-for and contiguous span access. |
| **Element Access** | `T At(size_t index)` (bounds-checked), `T& operator[](size_t index)` (unchecked), `void Set(size_t index, const T& value)` (bounds-checked + **automatic `GcWriteField` for pointers and `ManagedHandle`s**) | Always use `.Set(i, val)` when writing reference types or `ManagedHandle`s! |
| **Factories & Clone** | `Array<T> Clone()`, `static Array<T> New(size_t count)`, `static Array<T> New(std::span<const T>)` | Allocates via `il2cpp_array_new` + `ToIl2CppClass<T>()`; `Clone()` preserves write barriers on reference arrays. |
| **`ByteArray`-Only (`T == uint8_t`)** | `std::string ToString()`, `static ByteArray FromBytes(std::span<const uint8_t>)`, `static ByteArray FromString(std::string_view)`, `static ByteArray FromUtf8(std::u8string_view)` | Safe on null and empty byte arrays. |

---

### 4.5 `List<T>` & `PinnedListView<T>` (`System/List.hpp`)

> **See also:** [List](../obsidian_vault/04%20-%20System%20Types/List.md) · [`Array<T>`](#44-arrayt--bytearray-systemarrayhpp) · [`GcPinned`](#3-gc-safety-pinning--write-barriers-coregchandlehpp)

`List<T>` wraps `System.Collections.Generic.List`1<T>` using dynamically probed `Layout().list` (`_items`, `_size`, `_version`) and a lock-free per-`Il2CppClass*` `ListMethodCache` (128 slots, epoch-protected, auto-cleared on `Sx::Shutdown()`).

- **`PinnedListView<T>`** (move-only RAII returned by `List<T>::Pin()`): Holds `Sx::GcPinned<Il2CppArray>` + `std::span<T>` so the backing array cannot be collected or relocated during heavy loops. Methods: `begin()`, `end()`, `Data()`, `Span()`, `Size()`, `size()`, `Empty()`, `Valid()`, `operator bool()`, `operator[]`, `At(index)`, `Release()`.
- **`List<T>`** (`ManagedHandle`, `sizeof == void*`, trivially copyable):
  - **Constructors:** `List()`, `List(nullptr_t)`, `explicit List(Il2CppObject*)`, `explicit List(Sx::Object)`, `List(std::initializer_list<ManagedArg<T>>)`.
  - **Inspection & Views:** `Raw()`, `Valid()`, `operator bool()`, `operator==`, `AsObject()`, `Array<T> Items()`, `int32_t Count()`, `int32_t Capacity()`, `bool Empty()`, `std::span<T> AsSpan()` (single-snapshot consistent slice), `PinnedListView<T> Pin()`, `T At(int32_t index)`, `T& operator[](int32_t index)`, `ToVector()`.
  - **Non-Torn Iteration:** `Iterator begin()` / `EndSentinel end()` captures a single consistent span snapshot on `begin()` so concurrent `_items` resizes cannot tear `begin()` vs. `end()`.
  - **Mutation & Factory:** `Set(int32_t index, const T& value)` (GC write barrier + `_version` increment), `Add(const T&)` / `push_back(const T&)` (plus `ManagedArg<Sx::Object>` overloads when `T == Sx::Object`), `Clear()`, `RemoveAt(int32_t index)`, `Contains(const T&)`, `static List<T> New(int32_t capacity = 0)`.

```cpp
void IteratePlayersSafely(Sx::List<Sx::Object> players) {
    // Pin backing array across heavy per-player work & potential GC allocations
    if (auto pinned = players.Pin()) {
        for (Sx::Object p : pinned) {
            if (!p) continue;
            auto name = p.Prop<Sx::String>("name").ToSmallUtf8();
            SX_LOG_DEBUG("Players", "%s", name.c_str());
        }
    }
}
```

---

### 4.6 `Dictionary<K, V>`, `Entry` & `ValueProxy` (`System/Dictionary.hpp`)

> **See also:** [Dictionary](../obsidian_vault/04%20-%20System%20Types/Dictionary.md) · [`ManagedArg`](#42-managedargt-systemmanagedarghpp)

Wraps `System.Collections.Generic.Dictionary`2<K, V>` using dynamically probed `Layout().dictionary` and a lock-free per-`Il2CppClass*` `DictMethodCache` (cleared on `Sx::Shutdown()`).

- **`Dictionary<K, V>::Entry`**: `{ int32_t hashCode = -1; int32_t next = -1; K key{}; V value{}; }`
- **`Dictionary<K, V>::ValueProxy`** (returned by `dict[key]`):
  - Writes: `operator=(const V&)`, `operator=(const ValueProxy&)`, `operator=(U&&)` via `ManagedArg<Sx::Object>` when `V == Sx::Object`, or `std::is_convertible_v<U, V>` (e.g., `u8"..."` → `ByteArray`, `"..."` → `String`).
  - Reads & Queries: `V Get()` (`V{}` if absent), `bool TryGet(V& outValue)`, `bool Exists()`, implicit `operator V()`, `operator==` against `const V&`, `const ValueProxy&`, and compatible `U`.
- **`Dictionary<K, V>`** (`ManagedHandle`, `sizeof == void*`, trivially copyable):
  - **Constructors:** `Dictionary()`, `Dictionary(nullptr_t)`, `explicit Dictionary(Il2CppObject*)`, `explicit Dictionary(Sx::Object)`, `Dictionary(std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>>)`.
  - **Subscript:** `ValueProxy operator[](const K& key)` (+ `ManagedArg<Sx::Object>` key overload when `K == Sx::Object`).
  - **Inspection & Iteration:** `Count()` (accurate live count `_count - _freeCount`), `Empty()`, `ForEach(Fn&& callback)` (null-checks `_entries`, bounds by `min(_count, entries.Length())`, skips free slots where `hashCode < 0`, stops early if callback returns `false`).
  - **Managed Ops & Factory:** `bool TryGet(const K&, V& outValue)` (handles both value types and `ManagedHandle` `V`), `bool ContainsKey(const K&)`, `void Set(const K&, const V&)` (+ `ManagedArg<Sx::Object>` overload), `bool Remove(const K&)`, `void Clear()`, `static Dictionary<K, V> New(int32_t capacity = 0)`.

---

### 4.7 `HashSet<T>`, `Queue<T>` & `Stack<T>` (`System/Collections.hpp`)

> **See also:** [HashSet Queue Stack](../obsidian_vault/04%20-%20System%20Types/HashSet%20Queue%20Stack.md) · [`TypeMap`](#41-typemap-systemtypemaphpp) · [`ManagedArg`](#42-managedargt-systemmanagedarghpp)

All three are `ManagedHandle` types (`sizeof == void*`, trivially copyable) with cross-assembly generic definition resolution (`mscorlib.dll`, `System.Core.dll`, `System.dll`, `System.Collections.dll`, `netstandard.dll`, plus fallback scan across all images), lock-free per-class method caches (cleared on `Sx::Shutdown()`), `{...}` initializer-list constructors, and full `TypeMapTraits` + `ManagedArg` specializations (enabling `Dictionary<String, HashSet<int32_t>>`, `List<Queue<String>>`, etc.).

| Container | Complete Public Methods | Unity 2018–Unity 6+ Notes |
|---|---|---|
| **`HashSet<T>`** | Ctors (`()`, `nullptr`, `Il2CppObject*`, `Object`, `{...}`), `Raw`/`Valid`/`operator bool`/`operator==`/`AsObject`, `Count()`, `Empty()`, `Contains(val)` (+ `Object` overload), `Add(val)` (+ `Object` overload), `Remove(val)` (+ `Object` overload), `Clear()`, `ForEach(Fn&& cb)`, `static New(capacity = 0)` | `ForEach` uses a fast single `CopyTo(T[])` path avoiding struct-layout fragility across Mono/CoreFX, with an automatic `GetEnumerator()`/`MoveNext()`/`get_Current()`/`Dispose()` fallback (GC-rooting boxed struct enumerators). |
| **`Queue<T>`** | Ctors (`()`, `nullptr`, `Il2CppObject*`, `Object`, `{...}`), `Raw`/`Valid`/`operator bool`/`operator==`/`AsObject`, `Count()`, `Empty()`, `Enqueue(val)` (+ `Object` overload), `Dequeue()`, `TryDequeue(T& out)`, `Peek()`, `TryPeek(T& out)`, `Contains(val)`, `Clear()`, `static New(capacity = 0)` | `TryDequeue`/`TryPeek` call native .NET Core `TryDequeue`/`TryPeek` when present, automatically falling back to `Count() > 0` + `TryRuntimeInvoke` on `Dequeue`/`Peek` on older Unity 2018–2020 runtimes! |
| **`Stack<T>`** | Ctors (`()`, `nullptr`, `Il2CppObject*`, `Object`, `{...}`), `Raw`/`Valid`/`operator bool`/`operator==`/`AsObject`, `Count()`, `Empty()`, `Push(val)` (+ `Object` overload), `Pop()`, `TryPop(T& out)`, `Peek()`, `TryPeek(T& out)`, `Contains(val)`, `Clear()`, `static New(capacity = 0)` | Same Unity 2018–6000+ `TryPop`/`TryPeek` fallback behavior. |

---

### 4.8 `Delegate`, `MulticastDelegate`, `ManagedCallback` & `EventSubscription` (`System/Delegate.hpp`)

> **See also:** [Delegate & MulticastDelegate](../obsidian_vault/04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) · [Action Func & ManagedCallback](../obsidian_vault/04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) (`Sx::Event`) · [Platforms.md](Platforms.md) (iOS W^X / PAC)

#### `Delegate` & `MulticastDelegate` (`ManagedHandle`, `sizeof == void*`)

| Type | Methods | Description |
|---|---|---|
| **`Sx::Delegate`** | Ctors (`()`, `nullptr`, `Il2CppObject*`, `Object`), handle ops, `AsObject()`, `void* MethodPtr()`, `void* InvokeImpl()`, `Object Target()`, `Method GetMethod()`, `static Delegate Combine(Delegate a, Delegate b)`, `static Delegate Remove(Delegate source, Delegate value)` | Uses dynamically probed `Layout().delegate` offsets; null-safe `Combine`/`Remove`. |
| **`Sx::MulticastDelegate`** | Ctors (`()`, `nullptr`, `Il2CppObject*`, `Object`, `Delegate`), handle ops, `AsDelegate()`, `AsObject()`, `MethodPtr()`, `InvokeImpl()`, `Target()`, `GetMethod()`, `std::vector<Delegate> InvocationList()` | Walks `Layout().multicastDelegate.delegates` array (returning single element if unicast). |

#### `ManagedCallback` (Zero-JIT Stateful C++20 Closures — 100% W^X & `arm64e` PAC Safe)

`ManagedCallback` is a move-only RAII owner that turns **stateful capturing C++20 lambdas** (or raw function pointers / `Sx::Method`s) into real `System.Delegate`, `System.Action<...>`, `System.Func<..., R>`, or `UnityEngine.Events.UnityAction<...>` managed objects with **zero runtime JIT compilation**:

- Clones a dynamically sized `MethodInfo` (`std::clamp(Layout().methodInfoSize, 8 * sizeof(void*), 128)`, read safely via `SafeMem::ReadNoFault`) inside a `ClosureMethodBlock` and embeds `ClosureState` directly after it.
- Static templated C++ trampolines recover `ClosureState` from IL2CPP's hidden trailing `const MethodInfo*` parameter — automatically choosing `ClosureTrampolineModern` (Unity `>= 2021.2`) vs. `ClosureTrampolineDummyThis` (Unity `< 2021.2`) via `Layout().staticMethodHasDummyThis`.
- **Reentrancy & UAF safety:** On `Reset()` / destruction, atomically tombstones `alive = false`, waits/defers functor destruction via `activeCalls` refcount if called reentrantly from inside the running callback, and moves the `ClosureMethodBlock` to a deferred retirement pool so copied managed delegates never null-jump!

| Factory / Method (`Sx::ManagedCallback`) | Signature | Description |
|---|---|---|
| `Create` | `static ManagedCallback Create(Class delegateCls, void* nativeCallback, Il2CppObject* target = nullptr, std::string_view name = "SxManagedCallback")` | Low-level stateless raw IL2CPP-ABI function pointer delegate. |
| `CreateFromMethod` | `static ManagedCallback CreateFromMethod(Class delegateCls, Method method, Il2CppObject* \| Sx::Object target = nullptr)` | Binds a delegate to an existing managed `Sx::Method`. |
| `CreateClosure<Ret, Args...>` | `static ManagedCallback CreateClosure<Ret, Args...>(Class delegateCls, Functor&& fn, std::string_view name = "SxManagedClosure")` | Zero-JIT stateful C++20 closure for **any** custom C# delegate class. |
| `CreateAction<Args...>` | 3 overloads: `(Functor&& fn, name)`, `(Class delegateCls, Functor&& fn, name)`, `(void* nativeCb, target, name)` | Automatically resolves & inflates `System.Action` / `Action<Args...>` via `TypeMap`. |
| `CreateFunc<Ret, Args...>` | 3 overloads: `(Functor&& fn, name)`, `(Class delegateCls, Functor&& fn, name)`, `(void* nativeCb, target, name)` | Automatically resolves & inflates `System.Func<Args..., Ret>` via `TypeMap`. |
| `CreateUnityAction<Args...>` | 3 overloads: `(Functor&& fn, name)`, `(Class delegateCls, Functor&& fn, name)`, `(void* nativeCb, target, name)` | Automatically resolves & inflates `UnityEngine.Events.UnityAction` / `UnityAction<Args...>`. |
| Accessors & Lifecycle | `Delegate GetDelegate()`, `Il2CppObject* Raw()`, `bool Valid()`, `explicit operator bool()`, `void Reset()` | `Raw()`/`GetDelegate()` read from the owned `GcRoot<Il2CppObject>`. |

#### `EventSubscription` (Move-Only RAII Event & `UnityEvent` Guard)

| Method (`Sx::EventSubscription`) | Signature | Description |
|---|---|---|
| `Subscribe` (instance / static) | `static EventSubscription Subscribe(Sx::Event ev, Sx::Object instance, ManagedCallback cb)` · `static EventSubscription Subscribe(Sx::Event ev, ManagedCallback cb)` | Subscribes a `ManagedCallback` to a C# event (`ev.Adder()`); roots `instance` internally. |
| `SubscribeUnityEvent` | `static EventSubscription SubscribeUnityEvent(Sx::Object unityEvent, ManagedCallback cb)` | Subscribes a `UnityAction` `ManagedCallback` to a `UnityEngine.Events.UnityEvent` (or `UnityEvent<T...>`) via `AddListener` / `RemoveListener`. |
| Lifecycle & Access | `void Unsubscribe() noexcept`, `void Reset() noexcept`, `bool Active()`, `bool Valid()`, `explicit operator bool()`, `Delegate GetDelegate()` | Auto-unsubscribes on destruction (checking `Sx::IsInitialized()` first) and tombstones the owned callback. |

```cpp
// Real-world example: subscribe capturing lambdas to both a C# event and a Unity UI Button.onClick
struct CombatHudListener {
    int                   totalDamage = 0;
    Sx::EventSubscription damageSub;
    Sx::EventSubscription buttonSub;

    void Attach(Sx::Event onDamageEvent, Sx::Object playerObj, Sx::Object buttonOnClick) {
        auto onDmg = Sx::ManagedCallback::CreateAction<int32_t, Sx::String>(
            [this](int32_t dmg, Sx::String source) {
                totalDamage += dmg;
                auto src = source.ToSmallUtf8<64>();
                SX_LOG_INFO("HUD", "Took %d from %s (total=%d)", dmg, src.c_str(), totalDamage);
            });
        damageSub = Sx::EventSubscription::Subscribe(onDamageEvent, playerObj, std::move(onDmg));

        auto onClick = Sx::ManagedCallback::CreateUnityAction([this] {
            totalDamage = 0;
            SX_LOG_INFO("HUD", "Damage counter reset via UI button!");
        });
        buttonSub = Sx::EventSubscription::SubscribeUnityEvent(buttonOnClick, std::move(onClick));
    }
    // ~CombatHudListener() automatically unsubscribes & tombstones both callbacks cleanly!
};
```

---

### 4.9 `Enum` (`System/Enum.hpp`)

> **See also:** [Enum](../obsidian_vault/04%20-%20System%20Types/Enum.md) · [`ClassQuery::HasEnumValues`](ResolverAndPatterns.md)

| Method (`Sx::System::Enum`) | Signature | Description |
|---|---|---|
| `NameOf` | `static std::string NameOf(Sx::Class enumClass, int64_t value)` | Returns the managed constant name matching `value` (empty string if not found). |
| `Parse` | `static bool Parse(Sx::Class enumClass, std::string_view name, int64_t& outValue)` | Parses an enum constant name into its `int64_t` underlying value. |
| `Values` | `static std::vector<std::pair<std::string, int64_t>> Values(Sx::Class enumClass)` | Enumerates all `(name, value)` literal fields of `enumClass`. |

---

### 4.10 `Nullable`, `KeyValuePair`, `Span` & `ReadOnlySpan` (`System/Nullable.hpp`)

> **See also:** [Nullable & Span](../obsidian_vault/04%20-%20System%20Types/Nullable%20&%20Span.md) · [`RuntimeLayout`](#5-3-tier-structural-runtimelayout-coreruntimelayouthpp)

Mono/.NET 4.x lays out `System.Nullable<T>` as `{ T value; bool hasValue; }` (`NullableMono<T>`), whereas Unity 2021.2+ / Unity 6 CoreFX lays it out as `{ bool hasValue; T value; }` (`NullableCoreFX<T>`). Always use `NullableLayout<T>`, `NullableView<T>`, or `Nullable<T>::ReadFrom`/`WriteTo` when touching live managed memory so your mod works seamlessly across Unity 2018–Unity 6+.

| Type (`Sx::System`) | Members & Methods | Notes |
|---|---|---|
| `NullableMono<T>` / `NullableCoreFX<T>` | `{ T value; bool hasValue; }` / `{ bool hasValue; T value; }` | Explicit ABI structs (`static_assert` size-verified). |
| `NullableLayout<T>` | `HasValueFirst()` (`Layout().nullableHasValueFirst`), `HasValueOffset()`, `ValueOffset()`, `Size()`, `ReadHasValue(addr)`, `ReadValue(addr)`, `Read(addr) -> std::optional<T>`, `Write(addr, val)`, `Clear(addr)` | Requires `std::is_trivially_copyable_v<T>`. |
| `NullableView<T>` | `NullableView()`, `explicit NullableView(void* addr)`, `Valid()`, `HasValue()`, `operator bool()`, `Value()`, `ValueOr(fallback)`, `ToOptional()`, `Set(val)`, `Clear()` | Non-owning runtime-ABI-aware view over a live `Nullable<T>` field address. |
| `Nullable<T>` | `{ T value; bool hasValue; }`, `Nullable()`, `Nullable(val)`, `HasValue()`, `operator bool()`, `Value()`, `ValueOr(fallback)`, `static ReadFrom(const void* addr)`, `void WriteTo(void* addr)` | Value wrapper with runtime-layout-aware `ReadFrom`/`WriteTo`. |
| `KeyValuePair<K, V>` | `{ K key{}; V value{}; }`, ctors | Matches `System.Collections.Generic.KeyValuePair`2<K, V>`. |
| `Span<T>` / `ReadOnlySpan<T>` | `{ [const] T* pointer; int32_t length; }`, `Data()`, `Length()`, `Empty()`, `operator[]`, `begin()`, `end()`, `AsStdSpan()` (`ReadOnlySpan` also implicitly constructs from `Span<T>`) | Matches `System.Span`1<T>` / `System.ReadOnlySpan`1<T>`. |

---

### 4.11 Modern .NET & Unity Types (`System/ModernTypes.hpp`)

> **See also:** [ModernTypes](../obsidian_vault/04%20-%20System%20Types/ModernTypes.md) · [UnityHelpers.md](UnityHelpers.md) (`Coro<T>`)

All value structs below are `static_assert`-verified for exact managed byte size and trivial copyability, and every type registers a `TypeMapTraits` specialization.

| Type (`Sx::System` / `Sx::*`) | Size / Kind | Public Members, Methods & Operators |
|---|---|---|
| **`TimeSpan`** | `8 B` value | Constants `kTicksPerMillisecond`..`kTicksPerDay`; field `int64_t ticks`; `Zero()`, `FromTicks()`, `FromSeconds()`, `FromMilliseconds()`, `Ticks()`, `TotalMilliseconds/Seconds/Minutes/Hours/Days()`, unary `-`, `+`/`-`/`+=`/`-=`, `==`/`<=>`. |
| **`DateTimeKind` & `DateTime`** | `8 B` value | `DateTimeKind::{Unspecified, Utc, Local}`; constants `kTicksMask`, `kMaxTicks`, `kUnixEpochTicks`; field `uint64_t dateData`; `Encode(ticks, kind)`, `Ticks()`, `Kind()`, `ToUnixSeconds()`, `ToUnixMilliseconds()`, `FromTicks()`, `FromUnixSeconds()`, `FromUnixMilliseconds()`, `+`/`-` (`TimeSpan`), `DateTime - DateTime -> TimeSpan`, `==`/`<=>`. |
| **`Guid`** | `16 B` value | Fields `uint32_t a; uint16_t b, c; uint8_t d..k;`; `Empty()`, `IsEmpty()`, `operator==`, `ToString()` (RFC 4122 lowercase `D` format), `TryParse(sv, out)` (supports `D` 36-char, `N` 32-char, `B` `{...}`, `P` `(...)`), `ToBytes()` (`std::array<uint8_t, 16>`), `FromBytes(std::span<const uint8_t, 16>)`. |
| **`Decimal`** | `16 B` value | Exact .NET/COM layout `{ int32_t flags; uint32_t hi, lo, mid; }`; `Zero()`, `FromInt64()`, `FromUInt64()`, `FromInt32()`, `FromParts(lo, mid, hi, isNegative, scale)`, `IsNegative()`, `Scale()`, `ToDouble()`, `operator==`. |
| **`ValueTuple<Ts...>`** | Value | Supports `0..7` elements (`item1`..`item7`) AND `8+` elements via exact C# `ValueTuple`8` recursive `rest` nesting; `Get<I>()`, ADL `get<I>(t)`, `operator==`, and `std::tuple_size` / `std::tuple_element` for C++20 structured bindings (`auto [a, b, c] = tup;`). |
| **`NativeArray<T>`** | `sizeof(void*) + 8` B value | Exact Unity DOTS/Jobs release layout `{ void* buffer; int32_t length; int32_t allocator; }`; `Data()`, `Length()`, `Empty()`, `Valid()`, `operator bool()`, `AsSpan()`, `operator[]`, `At(index)`, `begin()`, `end()`, `operator==`. |
| **`AsyncOperation`** | `ManagedHandle` (`void*`) | Wraps `UnityEngine.AsyncOperation`: `IsDone()`, `Progress()`, `AllowSceneActivation()`, `SetAllowSceneActivation(bool)`, `Priority()`, `SetPriority(int32_t)`. When `SX_ENABLE_COROUTINES == 1`, defines `operator co_await()` with GC-rooted `Awaiter` (`GcRoot<Il2CppObject>`). |
| **`Task<T = void>`** | `ManagedHandle` (`void*`) | Wraps `System.Threading.Tasks.Task` / `Task<T>`: `IsCompleted()`, `IsDone()`, `IsFaulted()`, `IsCanceled()`, `IsCompletedSuccessfully()`, `GetException()` (`Sx::Exception`), **non-blocking** `TryGetResult(T& out)` / `TryGetResult()` (never deadlocks by calling `Task.Result` while incomplete!), `Result()`. When `SX_ENABLE_COROUTINES == 1`, defines GC-rooted `operator co_await()`. |

```cpp
// Structured bindings on ValueTuple, Guid parsing, and non-blocking Task<T> polling
void InspectModernManagedValues(Sx::ValueTuple<int32_t, float, Sx::Guid> dropInfo,
                                Sx::Task<Sx::String> authTask) {
    auto [itemId, chance, uuid] = dropInfo;
    SX_LOG_INFO("Drop", "id=%d p=%.2f guid=%s", itemId, chance, uuid.ToString().c_str());

    Sx::String token{};
    if (authTask.TryGetResult(token)) {
        SX_LOG_INFO("Auth", "Completed token=%s", token.ToSmallUtf8<96>().c_str());
    } else if (authTask.IsFaulted()) {
        SX_LOG_ERROR("Auth", "Task faulted: %s", authTask.GetException().Message().c_str());
    }
}
```

---

### 4.12 Managed Stack Walking & Diagnostics (`System/Diagnostics.hpp`)

> **See also:** [Diagnostics & StackWalk](../obsidian_vault/04%20-%20System%20Types/Diagnostics%20&%20StackWalk.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) (`CrashGuard`)

| Symbol (`Sx::System`) | Members / Signatures | Description |
|---|---|---|
| `StackFrameInfo` | `{ std::string methodName, className, fileName; int32_t lineNumber, columnNumber, ilOffset, nativeOffset; Sx::Method method; }` | Decoded frame entry returned by `StackTrace::Capture()`. |
| `FastStackWalk::RawCallback` | `using RawCallback = bool (*)(Sx::Method method, void* userData);` | Return `false` to stop walking early. |
| `FastStackWalk::WalkRaw(cb, ud)` / `Walk(Fn&& cb)` | `static void WalkRaw(RawCallback, void*) noexcept` · `template <typename Fn> static void Walk(Fn&&) noexcept` | **Zero-allocation** native managed stack walk backed by `il2cpp_current_thread_walk_frame_stack` — safe inside hot hooks! |
| `StackTrace::Capture(needFileInfo)` | `static std::vector<StackFrameInfo> Capture(bool needFileInfo = true)` | Allocates a managed `System.Diagnostics.StackTrace` and reads frames via dynamically probed `Layout().stackFrame`. |

---

### 4.13 Unity Math Suite (`System/Math.hpp`)

> **See also:** [Math Suite](../obsidian_vault/04%20-%20System%20Types/Math%20Suite.md) · [UnityHelpers.md](UnityHelpers.md) (`Ray`, `RaycastHit`, `CameraProjection`)

All 9 math structs live in `Sx::System`, are `static_assert`-verified for exact UnityEngine C# ABI size and trivial copyability, and map automatically via `ToIl2CppClass<T>()`.

| Struct | Byte Size | Fields & Key Operations |
|---|---|---|
| **`Vector2`** | `8 B` | `x, y`; presets `Zero`, `One`, `Up`, `Down`, `Left`, `Right`; full vector & scalar arithmetic (safe zero-div), `==`, `SqrMagnitude`, `Magnitude`, `Normalized`, `Normalize`, `Dot`, `Distance`, `Angle`, `Lerp`, `LerpUnclamped`. |
| **`Vector3`** | `12 B` | `x, y, z`; `Vector3(Vector2, z=0)`; presets `Zero`, `One`, `Up`, `Down`, `Left`, `Right`, `Forward`, `Backward`; full vector & scalar arithmetic, `==`, `SqrMagnitude`, `Magnitude`, `Normalized`, `Normalize`, `Dot`, `Cross`, `Distance`, `Angle`, `SignedAngle`, `Project`, `ProjectOnPlane`, `Reflect`, `Orthogonal`, `Lerp`, `LerpUnclamped`, `MoveTowards`, `ClampMagnitude`. |
| **`Vector4`** | `16 B` | `x, y, z, w`; `Vector4(Vector3, w=0)`; `Zero`, `One`; vector & scalar arithmetic, `==`, `SqrMagnitude`, `Magnitude`, `Normalized`, `Dot`. |
| **`Quaternion`** | `16 B` | `x, y, z, w=1`; `Identity()`; unary `-`, `+`, `-`, `*`/`/` scalar, `Quaternion * Quaternion`, `Quaternion * Vector3` (rotate vector), `==`, `SqrMagnitude`, `Magnitude`, `Normalized`, `Conjugate`, `Inverse`, `ToEuler`, `ToAngleAxis`, `Dot`, `Angle`, `FromEuler` (2 overloads), `AngleAxis`, `LookRotation`, `Slerp`, `Lerp`. |
| **`Color`** | `16 B` | `r, g, b, a=1`; presets `White`, `Black`, `Red`, `Green`, `Blue`, `Yellow`, `Cyan`, `Magenta`, `Clear`; `==`, `ToColor32()`, `Lerp()`. |
| **`Color32`** | `4 B` | `uint8_t r, g, b, a=255`; `==`, `ToColor()`. |
| **`Rect`** | `16 B` | `x, y, width, height`; `XMin`, `YMin`, `XMax`, `YMax`, `Center`, `Size`, `Contains(Vector2)`, `==`. |
| **`Bounds`** | `24 B` | `Vector3 center, extents`; `Bounds(center, size)` (halves `size` to `extents`); `Size`, `Min`, `Max`, `Contains(Vector3)`, `==`. |
| **`Matrix4x4`** | `64 B` | Column-major `m00..m33` matching `UnityEngine.Matrix4x4`; `Identity()`, `Zero()`, `==`, `operator*(Matrix4x4)`, `operator*(Vector4)`, `MultiplyPoint`, `MultiplyPoint3x4`, `MultiplyVector`, `Transpose`, and static `WorldToScreen(worldPos, viewProjection, screenWidth, screenHeight, outScreenPos)` (top-left pixel origin, `z` = NDC depth, returns `true` when in front of camera). |

> **Looking for `Ray`, `RaycastHit`, or Mobile-Accurate `CameraProjection`?** Those live in the Unity Engine layer (`Unity/Physics.hpp` and `Unity/Screen.hpp`, handling mobile notch/safe-area/DPI/orientation scaling and camera frustum projection) — see [UnityHelpers.md](UnityHelpers.md).

---

## 5. 3-Tier Structural `RuntimeLayout` (`Core/RuntimeLayout.hpp`)

> **See also:** [GettingStarted.md](GettingStarted.md) (complete `RuntimeLayout` field inventory) · [RuntimeLayout](../obsidian_vault/02%20-%20Platform%20&%20Core/RuntimeLayout.md)

Every offset-dependent System type (`Array`, `List`, `Dictionary`, `Delegate`, `MulticastDelegate`, `ManagedCallback`, `NullableLayout`/`NullableView`, `StackTrace`) queries `Sx::Layout()` instead of hardcoding offsets. Populated automatically during `Sx::Init()` via:

1. **Tier 1 (`LayoutSource::Name`):** Probes known Mono/.NET 4.x, CoreFX, and Unity 6 field names.
2. **Tier 2 (`LayoutSource::Structural`):** Survives 100% obfuscated corlib/UnityEngine field names by matching exact field type signatures.
3. **Tier 3 (`LayoutSource::Fallback`):** Architecture-verified safe defaults if metadata is stripped.

Inspect active layout provenance at runtime anytime with `SX_LOG_INFO("Layout", "%s", Sx::Layout().Summary().c_str());`.

---

## 6. Cross-Reference Matrix & Vault Navigation

| Subsystem / Header | Public Reference Guide | Obsidian Vault Deep-Dive |
|---|---|---|
| **Master Symbol Index** | [APIReference.md](APIReference.md) | [System Types MOC](../obsidian_vault/04%20-%20System%20Types/_System%20Types%20MOC.md) |
| **GC Handles, Write Barriers & Marshaling** | [Section 3](#3-gc-safety-pinning--write-barriers-coregchandlehpp) · [GettingStarted.md](GettingStarted.md) | [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../obsidian_vault/02%20-%20Platform%20&%20Core/Marshal.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) |
| **`TypeMap` & `ManagedArg`** | [Section 4.1](#41-typemap-systemtypemaphpp) · [Section 4.2](#42-managedargt-systemmanagedarghpp) | [TypeMap](../obsidian_vault/04%20-%20System%20Types/TypeMap.md) · [ManagedArg](../obsidian_vault/04%20-%20System%20Types/ManagedArg.md) · [C-Sharp Style Ergonomics](../obsidian_vault/01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) |
| **Strings & Collections (`String`, `Array`, `List`, `Dictionary`, `Collections`)** | [Section 4.3](#43-string--smallcstrn-systemstringhpp)–[Section 4.7](#47-hashsett-queuet--stackt-systemcollectionshpp) | [String & SmallCStr](../obsidian_vault/04%20-%20System%20Types/String%20&%20SmallCStr.md) · [Array & ByteArray](../obsidian_vault/04%20-%20System%20Types/Array%20&%20ByteArray.md) · [List](../obsidian_vault/04%20-%20System%20Types/List.md) · [Dictionary](../obsidian_vault/04%20-%20System%20Types/Dictionary.md) · [HashSet Queue Stack](../obsidian_vault/04%20-%20System%20Types/HashSet%20Queue%20Stack.md) |
| **Delegates, `ManagedCallback`, `Enum`, `Nullable`, `ModernTypes`, `Diagnostics`, `Math`** | [Section 4.8](#48-delegate-multicastdelegate-managedcallback--eventsubscription-systemdelegatehpp)–[Section 4.13](#413-unity-math-suite-systemmathhpp) | [Delegate & MulticastDelegate](../obsidian_vault/04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) · [Action Func & ManagedCallback](../obsidian_vault/04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) · [Enum](../obsidian_vault/04%20-%20System%20Types/Enum.md) · [Nullable & Span](../obsidian_vault/04%20-%20System%20Types/Nullable%20&%20Span.md) · [ModernTypes](../obsidian_vault/04%20-%20System%20Types/ModernTypes.md) · [Diagnostics & StackWalk](../obsidian_vault/04%20-%20System%20Types/Diagnostics%20&%20StackWalk.md) · [Math Suite](../obsidian_vault/04%20-%20System%20Types/Math%20Suite.md) |
| **Reflection, Unity & Hooking Consumers** | [ResolverAndPatterns.md](ResolverAndPatterns.md) · [UnityHelpers.md](UnityHelpers.md) · [Hooking.md](Hooking.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) | [RuntimeLayout](../obsidian_vault/02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [UnityObject & UnityObjectPtr](../obsidian_vault/05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) · [Coroutines](../obsidian_vault/05%20-%20Unity%20Engine/Coroutines.md) |
