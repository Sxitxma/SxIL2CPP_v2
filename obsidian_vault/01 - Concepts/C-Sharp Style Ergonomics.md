---
title: C-Sharp Style Ergonomics
tags:
  - concept
  - ergonomics
  - managed-types
  - cpp20
aliases:
  - C# Style Ergonomics
  - Managed Ergonomics
  - ManagedArg Design
layer: Concepts
header: include.h
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# C#-Style Ergonomics in C++20

Traditional IL2CPP libraries force verbose, error-prone boilerplate just to construct a managed string, populate a `Dictionary<string, byte[]>`, or pass a boxed `int` into a `Dictionary<string, object>` RPC payload.

`SxIL2CPP_v2` brings **natural, C#-like syntax to C++20** — without sacrificing pointer-sized [[ManagedHandle & GC Safety|ManagedHandle]] layout, without leaking permanent GC handles, and without brittle runtime signature hacks.

---

## 1. Ergonomic `namespace Sx` Aliases (`include.h`)

When you include `#include "./SxIL2CPP_v2/include.h"` (see [[Config & Umbrellas]]), all primary BCL types from `Sx::System::*` are re-exported directly into `namespace Sx` alongside `Sx::byte` (`uint8_t`):

- `Sx::String`, `Sx::Array<T>`, `Sx::ByteArray`
- `Sx::List<T>`, `Sx::Dictionary<K, V>`, `Sx::HashSet<T>`, `Sx::Queue<T>`, `Sx::Stack<T>`
- `Sx::DateTime`, `Sx::TimeSpan`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple<Ts...>`, `Sx::NativeArray<T>`, `Sx::Task`, `Sx::AsyncOperation`
- `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::ManagedCallback`, `Sx::EventSubscription`, `Sx::ManagedArg<T>`

Both `Sx::String` and `Sx::System::String` refer to the exact same type, so modular builds using `#include "./SxIL2CPP_v2/system.h"` stay 100% source-compatible.

---

## 2. Natural Literals & Nested Initializer Lists

Compare writing a managed payload with `SxIL2CPP_v2`:

```cpp
#include "./SxIL2CPP_v2/include.h"

void BuildPayloads() {
    Sx::ThreadGuard guard;

    // 1. Natural UTF-8 string & u8 byte-array literals
    Sx::String greeting = "Hello, World!";
    Sx::Array<int32_t> scores = { 10, 20, 30 };
    Sx::List<Sx::String> tags = { "Player", "Boss", "VIP" };
    Sx::HashSet<int32_t> visited = { 1, 2, 3 };
    Sx::Queue<Sx::String> work = { "Spawn", "Patrol" };
    Sx::Stack<int32_t> undo = { 100, 200 };

    // 2. Typed Dictionary<String, Byte[]> with u8 literals & ValueProxy operator[]
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> payloads = {
        { "key", u8"byte arr" },
        { "sig", u8"SxIL2CPP" },
    };
    payloads["key"] = u8"updated bytes";     // writes back to managed dict
    Sx::Array<Sx::byte> sig = payloads["sig"]; // reads from managed dict

    // 3. Heterogeneous Dictionary<String, Object> with automatic boxing & nesting!
    Sx::Dictionary<Sx::String, Sx::Object> rpcArgs = {
        { "action", "purchase" },
        { "amount", 500 },                   // auto-boxed System.Int32
        { "token",  u8"raw-bytes" },         // auto-converted System.Byte[]
        { "meta",   { { "vip", true }, { "tier", 3 } } }, // nested Dictionary<String, Object>
    };
}
```

---

## 3. How `ManagedArg<T>` Works Under the Hood

The engine behind C#-style literals is **`Sx::System::ManagedArg<T>`** (see [[ManagedArg]] and [[TypeMap]]):

1. **Zero Permanent GC Leaks:** When a `const char*`, `std::string_view`, or `std::string` converts to `ManagedArg<String>` or `ManagedArg<Sx::Object>`, it allocates a **GC-collectible** managed string (`String::NewTemp(...)`) rather than pinning a permanent `GCHandle`.
2. **Type-Directed `u8` Literal Disambiguation:** In C++20, `u8"..."` has type `const char8_t[N]`, distinct from `const char[N]`. `ManagedArg<Array<uint8_t>>` and `ManagedArg<Sx::Object>` overload on `const char8_t*` / `std::u8string_view` to construct a `System.Byte[]` (`ByteArray::FromUtf8`), whereas regular `"..."` constructs a `System.String`.
3. **Automatic Value-Type Boxing via `TypeMap`:** When passing any primitive (`int32_t`, `float`, `bool`) or Unity value struct (`Vector3`, `Quaternion`) to `ManagedArg<Sx::Object>`, `ToIl2CppClass<T>()` ([[TypeMap]]) looks up its cached `Il2CppClass*` and boxes it with `Sx::Object::Box(...)`.
4. **Recursive Container Initialization:** `Array<T>`, `List<T>`, and `Dictionary<K, V>` accept `std::initializer_list<ManagedArg<T>>` / `std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>>`, enabling arbitrary nesting.

---

## 4. Declarative `Sx::Mirror` Classes

Instead of manually declaring raw offsets and casting `Il2CppObject*` at every call site, **`Sx::Mirror<Derived, Base>`** ([[Mirror]]) gives you C#-like property and method syntax with pointer-sized `ManagedHandle` semantics:

```cpp
struct Player : Sx::Mirror<Player, Sx::Unity::Component> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}.Inherits("UnityEngine.MonoBehaviour")
                        .HasFieldMultiset({ {"Single", 2}, {"Int32", 1} })
                        .Unique())

    SX_MIRROR_FIELD(float, Health, Sx::FieldQuery{}.Type("Single").Nth(0))
    SX_MIRROR_FIELD(Sx::String, DisplayName, Sx::FieldQuery{}.Type("String").Unique())
    SX_MIRROR_METHOD(void, TakeDamage, (float amount),
        Sx::MethodQuery{}.Returns("Void").Params({"Single"}).Unique())
};

// Natural C#-style usage:
void HealIfLow(Player p) {
    if (p && p.Health() < 50.0f) {
        p.SetHealth(100.0f);
        p.SetDisplayName("Invincible"); // auto-marshals const char* + GcWriteField!
        p.TakeDamage(0.0f);
    }
}
```

Every `SX_MIRROR_*` macro compiles down to a function-local `static BoundClass` / `BoundField<T>` / `BoundMethod<Ret(Args...)>` registered with [[CacheRegistry]], so:
- First access resolves once with 3-state atomic caching (`Unresolved` → `Resolved`/`Failed`).
- Subsequent accesses are a single relaxed atomic load + pointer arithmetic.
- `sizeof(Player) == sizeof(void*)` and `std::is_trivially_copyable_v<Player> == true`.

---

## 5. Seamless Method Argument Marshaling & `ManagedCallback`

- **Automatic String Marshaling:** `BoundMethod::Invoke`, `TryInvoke`, and `CallDirect` accept `"literal"`, `std::string_view`, `std::string`, `Sx::String`, `GcRoot<Il2CppString>`, or `Il2CppString*` interchangeably, rooting temporary strings with `MarshalScope<N>` ([[Marshal]]).
- **Zero-JIT Stateful Closures:** `Sx::ManagedCallback` and `Sx::EventSubscription` ([[Action Func & ManagedCallback]]) let you pass capturing C++ lambdas into C# `Action<T>` / `Func<T, R>` delegates and Unity C# events without JIT compilation — 100% safe on Non-JB iOS (W^X / `arm64e` PAC).

---

## Pitfalls & Best Practices

> [!warning] Don't Construct Managed Literals Before `Sx::Init()` or Off an Attached Thread
> `Sx::String s = "Hi";` calls `il2cpp_string_new_len` immediately. Always ensure `Sx::IsInitialized()` is true and the calling thread is attached via [[ThreadGuard]] (or running on the Unity main thread).

> [!tip] Prefer `Sx::System::SmallCStr` / `String::ToSmallUtf8` on Hot Loops
> Natural `Sx::String` literals allocate on the managed heap — perfect for setup, UI actions, and RPC calls, but avoid allocating fresh managed strings inside a 60–144 FPS loop when a stack-allocated UTF-8 view (`SmallCStr` / `String::ToUtf8(std::span<char>)` / `String::Equals(std::string_view)`) avoids GC pressure altogether (see [[String & SmallCStr]]).

---

## Cross-References (XRefs)

- **Foundations:** [[ManagedHandle & GC Safety]] · [[Types & Handles]] · [[Marshal]] · [[Bindings & BindingSet]]
- **System Ergonomics:** [[ManagedArg]] · [[TypeMap]] · [[String & SmallCStr]] · [[Array & ByteArray]] · [[List]] · [[Dictionary]] · [[HashSet Queue Stack]] · [[ModernTypes]] · [[Action Func & ManagedCallback]]
- **Declarative API:** [[Mirror]] · [[Query v2]]
