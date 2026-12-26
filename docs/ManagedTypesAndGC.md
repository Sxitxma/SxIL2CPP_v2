# Managed Types, C#-Style Helpers & GC Safety

This guide covers all **13 `System/*.hpp` headers** (pulled in by [`system.h`](../system.h)) plus **GC handles and write barriers** (`Core/GcHandle.hpp`).

Every managed container, string, delegate, nullable, and math struct reads offsets from `Sx::Layout()` (no hardcoded Unity version offsets) and works directly with `Sx::Field`, `Sx::Method`, `Sx::Mirror`, and `Sx::BoundMethod`.

> [!NOTE]
> Including [`include.h`](../include.h) adds 22 short aliases into `namespace Sx` (`Sx::byte`, `Sx::String`, `Sx::Array`, `Sx::ByteArray`, `Sx::List`, `Sx::Dictionary`, `Sx::HashSet`, `Sx::Queue`, `Sx::Stack`, `Sx::DateTime`, `Sx::TimeSpan`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple`, `Sx::NativeArray`, `Sx::Task`, `Sx::AsyncOperation`, `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::ManagedCallback`, `Sx::EventSubscription`, `Sx::ManagedArg`). Modular builds using [`system.h`](../system.h) use `Sx::System::*`.

## Feature Guides

Each C# type wrapper and GC helper below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | What it covers |
| --- | --- | --- |
| [TypeMap (`ToIl2CppClass`)](features/system/TypeMap.md) | `System/TypeMap.hpp` | Map C++ types and custom structs to `Il2CppClass*` |
| [Sx::ManagedArg](features/system/ManagedArg.md) | `System/ManagedArg.hpp` | C#-style `{ ... }` literals and auto-boxing for calls/dicts |
| [GcHandle](features/core/GcHandle.md) | `Core/GcHandle.hpp` | `GcRoot`, `GcPinned`, `GcWeakRef`, `GcWriteField` |
| [Sx::String & SmallCStr](features/system/String.md) | `System/String.hpp` | UTF-16 ↔ UTF-8 strings, zero-alloc compares, stack buffers |
| [`Sx::Array<T>` & `ByteArray`](features/system/Array.md) | `System/Array.hpp` | Contiguous C# `T[]` arrays and byte buffers |
| [`Sx::List<T>` & `PinnedListView`](features/system/List.md) | `System/List.hpp` | Dynamic C# `List<T>` with safe pinned iteration |
| [`Sx::Dictionary<K, V>`](features/system/Dictionary.md) | `System/Dictionary.hpp` | C# `Dictionary<K, V>` with `dict[key]` proxy and `ForEach` |
| [HashSet, Queue & Stack](features/system/Collections.md) | `System/Collections.hpp` | `HashSet<T>`, `Queue<T>`, and `Stack<T>` across Unity versions |
| [Sx::Delegate & MulticastDelegate](features/system/Delegate.md) | `System/Delegate.hpp` | Wrap, inspect, combine, and remove C# delegates |
| [Sx::ManagedCallback & EventSubscription](features/system/ManagedCallback.md) | `System/Delegate.hpp` | Bind C++20 lambdas to C# events and `UnityEvent` (zero JIT) |
| [Sx::System::Enum](features/system/Enum.md) | `System/Enum.hpp` | Parse and format C# enum names and values |
| [Nullable, KeyValuePair & Span](features/system/NullableAndSpan.md) | `System/Nullable.hpp` | Layout-safe `Nullable<T>`, `KeyValuePair<K, V>`, `Span<T>` |
| [Modern .NET & Async Types](features/system/ModernTypes.md) | `System/ModernTypes.hpp` | `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple`, `NativeArray`, `Task`, `AsyncOperation` |
| [FastStackWalk & StackTrace](features/system/Diagnostics.md) | `System/Diagnostics.hpp` | Zero-alloc managed stack walking and full `StackTrace` capture |
| [Unity Math Types](features/system/Math.md) | `System/Math.hpp` | `Vector2/3/4`, `Quaternion`, `Color/32`, `Rect`, `Bounds`, `Matrix4x4` |

---

## 1. C#-Style Initialization & Raw Managed Pointers

### `System/TypeMap.hpp` & `System/ManagedArg.hpp`

`TypeMap.hpp` maps C++ types to runtime IL2CPP classes via `Sx::ToIl2CppClass<T>()`. `ManagedArg.hpp` lets you write C#-style `{ ... }` literals for strings, arrays, lists, dictionaries, sets, queues, stacks, and auto-boxed `Sx::Object` values. → Full guides: [TypeMap](features/system/TypeMap.md) · [Sx::ManagedArg](features/system/ManagedArg.md)

```cpp
Sx::String s = "Hello";                              // Allocates GC-collectible System.String
Sx::Array<int32_t> nums = { 1, 2, 3 };               // System.Int32[]
Sx::ByteArray raw = u8"byte arr";                    // System.Byte[] from C++20 u8 literal
Sx::List<Sx::String> names = { "Alpha", "Beta" };    // List<string>

Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = { { "key", u8"byte arr" } };
d["key"] = u8"updated";                              // ValueProxy write

// Dictionary<string, object> auto-boxes primitives, structs, strings, bytes, and nested dicts
Sx::Dictionary<Sx::String, Sx::Object> rpc = {
    { "id", 7 }, { "ok", true }, { "tag", "ping" },
    { "pos", Sx::System::Vector3{ 1, 2, 3 } },
    { "meta", { { "ver", 2 }, { "env", "prod" } } },
};
```

- **Must know:** All literals above create normal GC-collectible managed objects (zero permanent GC leaks). Call them on an attached thread after `Sx::Init()`. To map your own C++ struct, specialize `Sx::System::TypeMapTraits<MyStruct>::Resolve()`.

### Getting Raw Managed Pointers & Passing Them to Calls

Every managed wrapper is pointer-sized (`sizeof == void*`) and auto-unwraps inside `Method::Invoke`, `TryRuntimeInvoke`, `Field::Set`, `BoundMethod`, and `MirrorMethod`.

```cpp
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> dict = { { "cmd", u8"go" } };
Il2CppObject* rawPtr = dict.Raw();               // Raw pointer for hooks or C-API
Sx::GcRoot<Il2CppObject> root(dict.Raw());       // Root across frames; read back via root.Get()

sendMtd.Invoke<void>(client, "main", dict);      // Auto-unwraps String literal & ManagedHandle
sendMtd.Invoke<void>(client, "main", root);      // Auto-unwraps GcRoot / GcPinned too!
Sx::Object boxed = Sx::ManagedArg<Sx::Object>(42).Get(); // Box value for System.Object param
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> wrapped(rawPtr); // Re-wrap raw pointer
```

| Wrapper Type | Get Raw Pointer | Get `Sx::Object` | Auto-Unwraps in `Invoke` / `Set`? |
|---|---|---|---|
| `Sx::String` / `Sx::Array<T>` | `.Raw()` (`Il2CppString*` / `Il2CppArray*`) | `.AsObject()` | Yes |
| `List`, `Dictionary`, `HashSet`, `Queue`, `Stack`, `Delegate`, `Task`, `AsyncOperation` | `.Raw()` (`Il2CppObject*`) | `.AsObject()` | Yes |
| `Sx::GcRoot<T>` / `Sx::GcPinned<T>` | `.Get()` (`T*`) | `Sx::Object((Il2CppObject*)r.Get())` | Yes |
| `Sx::GcWeakRef<T>` | `weak.Lock().Get()` | Lock to `GcRoot` first | Lock first |
| `Sx::ManagedCallback` / `Sx::ManagedArg<T>` | `cb.Raw()` / `arg.Get().Raw()` | `cb.GetDelegate().AsObject()` | Pass `.GetDelegate()` / `.Get()` |

---

## 2. GC Safety, Pinning & Write Barriers (`Core/GcHandle.hpp`)

`GcHandle.hpp` provides RAII garbage-collector handles (`GcRoot`, `GcPinned`, `GcWeakRef`) and the write barrier helper (`GcWriteField`). It is mainly used to stop Unity's Boehm GC from freeing or moving managed objects you store across frames or write into heap fields. → Full guide: [GcHandle](features/core/GcHandle.md)

```cpp
static Sx::GcWeakRef<Il2CppObject> g_target;

void TrackTarget(Sx::Object enemy) { g_target.Reset(enemy.Raw()); }

void TagIfAlive(Sx::Field tagField) {
    if (Sx::GcRoot<Il2CppObject> strong = g_target.Lock()) { // Safe while `strong` is in scope
        tagField.Set(Sx::Object(strong.Get()), Sx::String::Intern("Marked")); // Uses GcWriteField
    }
}
```

| API (`namespace Sx`) | What it does |
|---|---|
| `GcRoot<T>` | Move-only strong root (`Reset`, `Release`, `Get`, `operator->`, `Valid`). Keeps `T*` alive until destroyed |
| `GcPinned<T>` | Move-only pinned root (same API). Stops both collection and movement while reading raw buffers; keep scopes short |
| `GcWeakRef<T>` | Move-only weak handle (`Reset`, `Lock() -> GcRoot<T>`, `IsAlive`, `Get`). Does not block GC |
| `GcWriteField(obj, slot, val)` | Calls `il2cpp_gc_wbarrier_set_field` when storing managed refs into heap fields or arrays |

> [!WARNING]
> **Unity Scene Objects:** Never hold a long-lived `GcRoot` on a `GameObject` or `Component` — Unity clears `m_CachedPtr` on scene unload while the managed shell stays alive. Use `Sx::Unity::UnityObjectPtr<T>` ([UnityHelpers.md](UnityHelpers.md)).
> **Shutdown:** Clear any global `GcRoot` / `GcWeakRef` in `Sx::RegisterShutdownHook` ([GettingStarted.md](GettingStarted.md)).

---

## 3. Strings & Collections

### 3.1 `String` & `SmallCStr<N>` (`System/String.hpp`)

`Sx::String` wraps `Il2CppString*` with UTF-16 ↔ UTF-8 conversion and zero-allocation comparisons. `Sx::System::SmallCStr<N>` is a stack UTF-8 buffer mainly used in hot frame loops and hooks where heap allocations should be avoided. → Full guide: [Sx::String & SmallCStr](features/system/String.md)

```cpp
void LogIfCamera(Sx::String name) {
    if (name == "MainCamera") {                  // 0 heap allocations (inline UTF-16 compare)
        auto s = name.ToSmallUtf8<64>();         // 0 heap allocations (stack NUL-terminated)
        SX_LOG_DEBUG("Cam", "%s", s.c_str());
    }
}
auto pinned = Sx::String::NewPinned("Persistent"); // Returns Sx::GcRoot<Il2CppString>
Sx::String interned = Sx::String::Intern("Tag");   // Cached, auto-cleared on Sx::Shutdown()
```

- **Key APIs:** `Length()`, `Empty()`, `Chars()`, `ViewUtf16()`, `ToUtf8()`, `ToUtf8(span)`, `ToSmallUtf8<N>()`, `Equals(sv)`, `operator==`, `NewTemp(sv)`, `NewTempUtf16(u16)`, `NewPinned(sv)`, `Intern(sv)`.

### 3.2 `Array<T>` & `ByteArray` (`System/Array.hpp`)

`Sx::Array<T>` wraps C# `T[]` (`Sx::ByteArray` is `Array<uint8_t>`). It is mainly used for reading/writing contiguous managed arrays and byte buffers safely across Unity versions. → Full guide: [`Sx::Array<T>` & `ByteArray`](features/system/Array.md)

```cpp
Sx::Array<Sx::String> tags = Sx::Array<Sx::String>::New(2);
tags.Set(0, "Player");                           // Bounds-checked + GC write barrier!
Sx::ByteArray data = Sx::ByteArray::FromString("hello");
std::string text = data.ToString();              // Also: FromBytes(span), FromUtf8(u8sv)
```

- **Key APIs:** `Length()`, `Empty()`, `Data()`, `AsSpan()`, `At(i)`, `operator[]` (`ElementProxy` for managed refs), `Set(i, val)`, `begin()`/`end()`, `ToVector()`, `ElementClass()`, `Clone()`, `New(count)` / `New(span)`.
- **Must know:** Both `arr[i] = val` (via `ElementProxy`) and `.Set(i, val)` run `GcWriteField` automatically for managed handles and VM object pointers, while `AsSpan()` exposes `const T` for reference elements.

### 3.3 `List<T>` & `PinnedListView<T>` (`System/List.hpp`)

`Sx::List<T>` wraps `System.Collections.Generic.List<T>` using dynamically probed `_items`/`_size`/`_version` offsets. `Pin()` returns a move-only `PinnedListView<T>` mainly used to iterate safely across heavy work without GC moving the backing array. → Full guide: [`Sx::List<T>` & `PinnedListView`](features/system/List.md)

```cpp
if (auto pinned = players.Pin()) {               // Pins backing array for this scope
    for (Sx::Object p : pinned) {
        if (p) SX_LOG_DEBUG("P", "%s", p.Prop<Sx::String>("name").ToSmallUtf8().c_str());
    }
}
players.Add(newPlayer);                          // Cached managed List.Add
```

- **Key APIs:** `Items()`, `Count()`, `Capacity()`, `Empty()`, `AsSpan()`, `Pin()`, `At(i)`, `operator[]` (`ElementProxy` for managed refs), `Set(i, v)` (write barrier + `_version` bump), `Add`/`push_back`, `Clear()`, `RemoveAt(i)`, `Contains(v)`, `ToVector()`, `New(cap)`.

### 3.4 `Dictionary<K, V>` (`System/Dictionary.hpp`)

`Sx::Dictionary<K, V>` wraps C# `Dictionary<K, V>` with accurate live counts (`_count - _freeCount`), safe iteration, and `dict[key]` read/write proxy access. It is mainly used to read game lookup tables and build key-value payloads. → Full guide: [`Sx::Dictionary<K, V>`](features/system/Dictionary.md)

```cpp
Sx::Dictionary<Sx::String, int32_t> scores = { { "Alice", 10 }, { "Bob", 20 } };
scores["Alice"] = 25;                            // ValueProxy write
int32_t val = 0;
if (scores.TryGet("Bob", val)) SX_LOG_INFO("Score", "Bob=%d", val);
scores.ForEach([](Sx::String k, int32_t v) { return v < 100; }); // false stops early
```

- **Key APIs:** `operator[]` (`ValueProxy`: `Get`, `TryGet`, `Exists`, `operator=`, `operator V`), `Count()`, `Empty()`, `ForEach(cb)`, `TryGet(k, out)`, `ContainsKey(k)`, `Set(k, v)`, `Remove(k)`, `Clear()`, `New(cap)`.

### 3.5 `HashSet<T>`, `Queue<T>` & `Stack<T>` (`System/Collections.hpp`)

`Collections.hpp` wraps `HashSet<T>`, `Queue<T>`, and `Stack<T>` across all Unity 2018–Unity 6+ assemblies with `{ ... }` initialization and full `TypeMap` / `ManagedArg` nesting support. → Full guide: [HashSet, Queue & Stack](features/system/Collections.md)

```cpp
Sx::HashSet<Sx::String> seen = { "spawn", "boss" };
seen.Add("loot");
seen.ForEach([](Sx::String s) { /* safe on Mono and CoreFX */ });

Sx::Queue<int32_t> q = { 1, 2 }; int32_t front = 0; (void)q.TryDequeue(front);
Sx::Stack<int32_t> st = { 9 };   int32_t top   = 0; (void)st.TryPop(top);
```

- **Key APIs:** `HashSet`: `Count`, `Empty`, `Contains`, `Add`, `Remove`, `Clear`, `ForEach`, `New`. `Queue`: `Enqueue`, `Dequeue`, `TryDequeue`, `Peek`, `TryPeek`, `Contains`, `Clear`, `New`. `Stack`: `Push`, `Pop`, `TryPop`, `Peek`, `TryPeek`, `Contains`, `Clear`, `New`.

---

## 4. Delegates, Callbacks & Events (`System/Delegate.hpp`)

`Delegate.hpp` wraps `System.Delegate` and `System.MulticastDelegate`, and provides `Sx::ManagedCallback` and `Sx::EventSubscription`. They are mainly used to bind capturing C++20 lambdas to C# events, `Action`/`Func`, and Unity UI `UnityEvent`s with **zero runtime JIT** (100% iOS W^X and `arm64e` PAC safe). → Full guides: [Sx::Delegate & MulticastDelegate](features/system/Delegate.md) · [Sx::ManagedCallback & EventSubscription](features/system/ManagedCallback.md)

```cpp
int hits = 0;
auto onHit = Sx::ManagedCallback::CreateAction<int32_t>([&hits](int32_t dmg) { hits += dmg; });
auto sub   = Sx::EventSubscription::Subscribe(onDamageEvent, playerObj, std::move(onHit));

auto pred  = Sx::ManagedCallback::CreateFunc<bool, int32_t>([](int32_t x) { return x > 0; });
auto onBtn = Sx::ManagedCallback::CreateUnityAction([] { SX_LOG_INFO("UI", "Clicked!"); });
auto uiSub = Sx::EventSubscription::SubscribeUnityEvent(buttonOnClick, std::move(onBtn));
// Both unsubscribe automatically when `sub` and `uiSub` go out of scope!
```

| Type | Key APIs | What it does |
|---|---|---|
| `Sx::Delegate` / `MulticastDelegate` | `MethodPtr()`, `InvokeImpl()`, `Target()`, `GetMethod()`, `Combine(a, b)`, `Remove(src, val)`, `InvocationList()` | Inspects or combines existing managed delegates |
| `Sx::ManagedCallback` | `CreateAction<Args...>(fn)`, `CreateFunc<Ret, Args...>(fn)`, `CreateUnityAction<Args...>(fn)`, `CreateClosure<Ret, Args...>(cls, fn)`, `CreateFromMethod(cls, mtd, target)`, `Create(cls, rawPtr)`, `GetDelegate()`, `Raw()`, `Reset()` | Move-only RAII owner turning C++ lambdas or methods into real managed delegates |
| `Sx::EventSubscription` | `Subscribe(ev, [inst,] cb)`, `SubscribeUnityEvent(unityEv, cb)`, `Unsubscribe()`, `Active()`, `GetDelegate()` | Move-only RAII guard that auto-unsubscribes on destruction |

- **Must know:** Keep `ManagedCallback` (or its `EventSubscription`) alive for as long as C# should call your lambda. Calling `Reset()` or destroying it safely disables future calls without crashing copied delegates.

---

## 5. Enums, Nullables, Modern .NET, Diagnostics & Math

### 5.1 `Enum` (`System/Enum.hpp`) & `Nullable` / `Span` (`System/Nullable.hpp`)

`Enum.hpp` converts between C# enum constant names and `int64_t` values. `Nullable.hpp` provides layout-safe `Nullable<T>` (`NullableLayout`, `NullableView`), `KeyValuePair<K, V>`, `Span<T>`, and `ReadOnlySpan<T>` — handling Mono (`{value, hasValue}`) vs. CoreFX/Unity 6 (`{hasValue, value}`) automatically. → Full guides: [Sx::System::Enum](features/system/Enum.md) · [Nullable, KeyValuePair & Span](features/system/NullableAndSpan.md)

```cpp
int64_t val = 0;
if (Sx::System::Enum::Parse(dmgEnumCls, "Fire", val)) {
    std::string name = Sx::System::Enum::NameOf(dmgEnumCls, val); // Also: Enum::Values(cls)
}
// Safe across Mono & CoreFX when reading/unboxing Nullable<float>:
Sx::System::NullableView<float> optCd(cdField.Ptr<void>(skillObj));
float cd = optCd.ValueOr(0.0f); // Or Nullable<float>::ReadFrom(ptr) / boxed.Unbox<Sx::System::Nullable<float>>()
```

### 5.2 Modern .NET & Async Types (`System/ModernTypes.hpp`)

`ModernTypes.hpp` provides exact-ABI C++ structs for `TimeSpan`, `DateTime` (`DateTimeKind`), `Guid`, `Decimal`, `ValueTuple<Ts...>` (structured bindings!), and `NativeArray<T>`, plus handles for `AsyncOperation` and `Task<T>` (both support `co_await` when `SX_ENABLE_COROUTINES == 1`, [UnityHelpers.md](UnityHelpers.md)). → Full guide: [Modern .NET & Async Types](features/system/ModernTypes.md)

```cpp
auto [id, rate, uuid] = dropTuple; // Sx::ValueTuple<int32_t, float, Sx::Guid>
Sx::Guid parsed{};
(void)Sx::Guid::TryParse(uuid.ToString(), parsed);

Sx::String token{};
if (authTask.TryGetResult(token)) {              // Non-blocking — never deadlocks!
    SX_LOG_INFO("Auth", "Token=%s", token.ToSmallUtf8().c_str());
}
```

- **Key APIs:** `TimeSpan` (`FromSeconds`, `TotalMilliseconds`), `DateTime` (`FromUnixSeconds`, `ToUnixMilliseconds`, `Kind`), `Guid` (`ToString`, `TryParse`, `ToBytes`, `FromBytes`), `Decimal` (`FromInt64`, `FromParts`, `ToDouble`), `NativeArray<T>` (`Data`, `Length`, `AsSpan`), `AsyncOperation` (`IsDone`, `Progress`, `SetAllowSceneActivation`, `SetPriority`), `Task<T>` (`IsCompleted`, `IsFaulted`, `IsCanceled`, `IsCompletedSuccessfully`, `GetException`, `TryGetResult`, `Result`).

### 5.3 Managed Stack Walking (`System/Diagnostics.hpp`)

`Diagnostics.hpp` inspects the current managed call stack. `FastStackWalk` does a zero-allocation native walk (safe inside hot hooks), while `StackTrace::Capture()` captures full `StackFrameInfo` including file and line info when available. → Full guide: [FastStackWalk & StackTrace](features/system/Diagnostics.md)

```cpp
Sx::System::FastStackWalk::Walk([](Sx::Method m) {
    auto c = m.DeclaringClass().Name(), fn = m.Name();
    SX_LOG_DEBUG("Stack", "%.*s.%.*s", (int)c.size(), c.data(), (int)fn.size(), fn.data());
    return true; // Return false to stop early
});
auto frames = Sx::System::StackTrace::Capture(/*needFileInfo=*/true);
```

### 5.4 Unity Math Suite (`System/Math.hpp`)

`Math.hpp` defines all 9 exact-ABI Unity math structs in `Sx::System`: `Vector2` (8B), `Vector3` (12B), `Vector4` (16B), `Quaternion` (16B), `Color` (16B), `Color32` (4B), `Rect` (16B), `Bounds` (24B), and column-major `Matrix4x4` (64B). They are mainly used for positions, rotations, colors, and `WorldToScreen` math. → Full guide: [Unity Math Types](features/system/Math.md)

```cpp
using namespace Sx::System;
Vector3 dir = (targetPos - myPos).Normalized();
Quaternion rot = Quaternion::LookRotation(dir);
Vector3 screen{};
if (Matrix4x4::WorldToScreen(targetPos, viewProj, 1920.0f, 1080.0f, screen)) {
    // screen.x, screen.y are top-left pixel coords; screen.z is NDC depth
}
```

- **Must know:** For `Ray`, `RaycastHit`, and mobile/notch-aware `CameraProjection`, see [UnityHelpers.md](UnityHelpers.md).

---

## 6. Related Types

| Type Family | Works Closely With | Guide |
|---|---|---|
| `String`, `SmallCStr`, `ManagedArg` | `Method::Invoke`, `Field::Set`, `Dictionary`, `List` | Sections 1 & 3 · [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `Array`, `List`, `Dictionary`, `HashSet`, `Queue`, `Stack` | `TypeMap`, `Mirror` structs, `GcWriteField`, `RuntimeLayout` | Sections 1–3 · [GettingStarted.md](GettingStarted.md) |
| `Delegate`, `ManagedCallback`, `EventSubscription` | `Sx::Event`, Unity UI `UnityEvent`, `GcRoot` | Section 4 · [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| `GcRoot`, `GcPinned`, `GcWeakRef`, `GcWriteField` | All `ManagedHandle`s, `RegisterShutdownHook`, `UnityObjectPtr` | Section 2 · [UnityHelpers.md](UnityHelpers.md) |
| `AsyncOperation`, `Task<T>`, `Math`, `Diagnostics` | `Coro<T>`, `CameraProjection`, `CrashGuard` | Section 5 · [UnityHelpers.md](UnityHelpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
