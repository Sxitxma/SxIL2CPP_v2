---
title: ManagedArg
tags:
  - system
  - ergonomics
  - boxing
  - literals
aliases:
  - Sx::ManagedArg
  - Sx::System::ManagedArg
layer: system
header: include/SxIL2CPP/System/ManagedArg.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `ManagedArg<T>` — C#-Style Literal & Boxing Adapter

> [!NOTE]
> **Plain-English Overview**
> `ManagedArg<T>` (`Sx::System::ManagedArg<T>`, aliased as `Sx::ManagedArg<T>` in `include.h`) is the silent engine behind `SxIL2CPP_v2`'s C#-style container initializers and heterogeneous `Sx::Object` writes. Whenever you write:
>
> ```cpp
> Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = { { "key", u8"byte arr" } };
> Sx::Dictionary<Sx::String, Sx::Object> cfg = { { "hp", 100 }, { "nested", { { "ok", true } } } };
> ```
>
> `ManagedArg<T>` converts C++ literals (`"str"`, `u8"bytes"`, `std::span`, nested `{...}` braced-init-lists, primitives, and structs) into live, **GC-collectible** managed handles or boxed `Sx::Object` instances — with **zero permanent GC handle leaks** and zero hacky macro/signature tricks.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **100% GC-collectible allocations**: String literals use `String::NewTemp(...)`, `u8"..."` literals use `ByteArray::FromUtf8(...)`, nested collections call `Array/List/Dictionary/HashSet/Queue/Stack::New(...)`, and value types call `Sx::Object::Box(ToIl2CppClass<T>(), value)`. **Nothing leaks permanent `GcRoot` handles.**
> - **Overflow-checked capacities**: Out-of-line `initializer_list` constructors for `List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, and `Stack<T>` validate `values.size() <= INT32_MAX` via `Detail::CheckedManagedCapacity()` before allocating.
> - **Safe write barriers**: Populating `Array<T>` uses `Array::Set()` (which routes managed references through `Sx::GcWriteField`), while `List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, and `Stack<T>` invoke their real managed `Add`/`set_Item`/`Enqueue`/`Push` methods.
> - **Short-lived argument adapter**: `ManagedArg<T>` holds a non-owning `T value_{}` and is meant to live only as a temporary parameter/initializer expression. If you keep the resulting collection or `Sx::Object` across frames, root it in `Sx::GcRoot<Il2CppObject>`.

---

## Complete Template & Specialization Reference

### 1. Primary Template: `ManagedArg<T>`

Pass-through adapter for primitives, enums, structs, or any type without a dedicated specialization.

| Member | Signature | Behavior |
|---|---|---|
| Default ctor | `constexpr ManagedArg() noexcept = default` | Value-initializes `T{}` |
| Value ctor | `constexpr ManagedArg(T value) noexcept(std::is_nothrow_move_constructible_v<T>)` | Moves `value` into adapter |
| `Get()` | `[[nodiscard]] constexpr const T& Get() const noexcept` | Returns stored `T` |
| Conversion | `[[nodiscard]] constexpr operator T() const noexcept(...)` | Implicitly converts back to `T` |

---

### 2. `ManagedArg<String>`

| Constructor / Member | Accepted Input | Conversion Behavior |
|---|---|---|
| `ManagedArg()` / `ManagedArg(std::nullptr_t)` | Empty / `nullptr` | Null `String{}` |
| `ManagedArg(String)` / `ManagedArg(Il2CppString*)` | Existing handle or raw pointer | Zero-alloc wrap |
| `ManagedArg(const char*)` | UTF-8 C-string (null-safe) | Allocates via `String::NewTemp` (null if `nullptr`) |
| `ManagedArg(std::string_view)` / `ManagedArg(const std::string&)` | UTF-8 view / string | Allocates via `String::NewTemp` |
| `Get()` / `operator String()` | — | Returns `String` |

---

### 3. `ManagedArg<Array<T>>`

Defines `using Item = ManagedArg<T>;`.

| Constructor / Member | Accepted Input | Conversion Behavior |
|---|---|---|
| `ManagedArg()` / `ManagedArg(std::nullptr_t)` | Empty / `nullptr` | Null `Array<T>{}` |
| `ManagedArg(Array<T>)` / `ManagedArg(Il2CppArray*)` | Existing handle or raw pointer | Zero-alloc wrap |
| `ManagedArg(std::span<const T>)` | Contiguous C++ span | Allocates via `Array<T>::New(items)` |
| `ManagedArg(std::initializer_list<Item>)` | Nested `{ ... }` literal | Allocates `Array<T>` and populates via `.Set()` |
| `ManagedArg(const char8_t*)` (`T == uint8_t`) | C++20 `u8"..."` literal | Allocates `ByteArray` via `FromUtf8` (null if `nullptr`) |
| `ManagedArg(std::u8string_view)` (`T == uint8_t`) | `u8string_view` | Allocates `ByteArray` via `FromUtf8` |
| `ManagedArg(const std::u8string&)` (`T == uint8_t`) | `std::u8string` | Allocates `ByteArray` via `FromUtf8` |
| `Get()` / `operator Array<T>()` | — | Returns `Array<T>` |

---

### 4. `ManagedArg<List<T>>` & `ManagedArg<Dictionary<K, V>>`

| Specialization | `Item` Alias | Constructors | Accessors |
|---|---|---|---|
| `ManagedArg<List<T>>` | `ManagedArg<T>` | `()`, `(nullptr_t)`, `(List<T>)`, `(Il2CppObject*)`, `(std::initializer_list<Item>)` | `Get()`, `operator List<T>()` |
| `ManagedArg<Dictionary<K, V>>` | `std::pair<ManagedArg<K>, ManagedArg<V>>` | `()`, `(nullptr_t)`, `(Dictionary<K,V>)`, `(Il2CppObject*)`, `(std::initializer_list<Item>)` | `Get()`, `operator Dictionary<K, V>()` |

---

### 5. `ManagedArg<HashSet<T>>`, `ManagedArg<Queue<T>>`, `ManagedArg<Stack<T>>` (in `Collections.hpp`)

Defined in [`Collections.hpp`](HashSet%20Queue%20Stack.md) so sets, queues, and stacks nest seamlessly inside `Dictionary`, `List`, and `Array` literals!

| Specialization | `Item` Alias | Constructors | Accessors |
|---|---|---|---|
| `ManagedArg<HashSet<T>>` | `ManagedArg<T>` | `()`, `(nullptr_t)`, `(HashSet<T>)`, `(Il2CppObject*)`, `(std::initializer_list<Item>)` | `Get()`, `operator HashSet<T>()` |
| `ManagedArg<Queue<T>>` | `ManagedArg<T>` | `()`, `(nullptr_t)`, `(Queue<T>)`, `(Il2CppObject*)`, `(std::initializer_list<Item>)` | `Get()`, `operator Queue<T>()` |
| `ManagedArg<Stack<T>>` | `ManagedArg<T>` | `()`, `(nullptr_t)`, `(Stack<T>)`, `(Il2CppObject*)`, `(std::initializer_list<Item>)` | `Get()`, `operator Stack<T>()` |

---

### 6. `ManagedArg<Sx::Object>` (Universal Boxing & Polymorphic Adapter)

This specialization is the Swiss Army knife for any `System.Object` slot (`List<Sx::Object>::Add`, `Dictionary<K, Sx::Object>::Set`, `dict["k"] = val`, `HashSet<Sx::Object>::Add`, `Queue<Sx::Object>::Enqueue`, `Stack<Sx::Object>::Push`):

| Accepted Input | Runtime Managed Conversion |
|---|---|
| `()` / `nullptr` | Null `Sx::Object{}` |
| `Sx::Object`, `Il2CppObject*`, `Il2CppString*`, `Il2CppArray*` | Zero-alloc wrap as `Sx::Object` |
| Any `Sx::ManagedHandle H` (e.g., `String`, `Array<T>`, `List<T>`, `Dictionary<K,V>`, `Delegate`, `Unity::GameObject`, `Task<T>`) | Zero-alloc upcast via `reinterpret_cast<Il2CppObject*>(handle.Raw())` |
| `const char*`, `std::string_view`, `const std::string&` | `String::NewTemp(...).AsObject()` (`System.String`) |
| `const char8_t*`, `std::u8string_view`, `const std::u8string&` | `ByteArray::FromUtf8(...).AsObject()` (`System.Byte[]`) |
| `std::span<const uint8_t>` | `ByteArray::FromBytes(bytes).AsObject()` (`System.Byte[]`) |
| `std::initializer_list<std::pair<ManagedArg<String>, ManagedArg<Sx::Object>>>` | Recursively builds `Dictionary<String, Sx::Object>` and upcasts `.AsObject()` |
| Another `ManagedArg<U>` | Unwraps `other.Get()` and recursively converts to `Sx::Object` |
| Any value type / struct `T` (primitives, `Vector3`, `DateTime`, `Guid`, `Decimal`, or custom [TypeMapTraits](TypeMap.md) structs) | Boxes via `Sx::Object::Box(ToIl2CppClass<T>(), value)` |

---

### 7. Out-of-Line Container Initializer-List Constructors Defined in `ManagedArg.hpp`

`ManagedArg.hpp` supplies the out-of-line implementations for:
- `Array<T>::Array(std::initializer_list<ManagedArg<T>> values)`
- `List<T>::List(std::initializer_list<ManagedArg<T>> values)`
- `Dictionary<K, V>::Dictionary(std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>> values)`
- `ManagedArg<Sx::Object>::ManagedArg(std::initializer_list<std::pair<ManagedArg<String>, ManagedArg<Sx::Object>>> dictValues)`

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Building a Nested RPC / Analytics Payload Like C#

```cpp
#include "./SxIL2CPP_v2/include.h"

Sx::Dictionary<Sx::String, Sx::Object> BuildLoginPayload(const Sx::System::Vector3& spawnPos) {
    // Strings -> System.String, u8"..." -> System.Byte[], numbers/bools/Vector3 -> boxed Object,
    // nested braces -> nested Dictionary<String, Object>
    return Sx::Dictionary<Sx::String, Sx::Object>{
        { "clientVersion", "2.4.1" },
        { "protocol",      42 },
        { "isModded",      false },
        { "sessionKey",    u8"\xDE\xAD\xBE\xEF" },
        { "spawn",         spawnPos },
        { "device",        {
            { "os",     "iOS" },
            { "cores",  6 },
            { "tablet", false },
        } },
    };
}
```

### Example 2: Passing C#-Style Collections into a Managed Method or `ManagedCallback`

```cpp
// Nested Dictionary<String, Array<byte>> + Dictionary<String, HashSet<int32_t>>
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> headers = {
    { "X-Token", u8"abc123" },
    { "X-Nonce", u8"998877" },
};

Sx::Dictionary<Sx::String, Sx::HashSet<int32_t>> roomMembers = {
    { "lobby", { 101, 102, 103 } },
    { "raid",  { 201, 202 } },
};

// Extract raw pointers or pass directly into Sx::Method::Invoke / ManagedCallback
sendHeadersMethod.Invoke<void>(netClient, headers);

// Passing a ManagedCallback alongside C#-style managed arguments
auto onAck = Sx::ManagedCallback::CreateAction<Sx::String, Sx::Object>(
    [](Sx::String status, Sx::Object extra) {
        SX_LOG_INFO("Net", "Ack: %s (valid=%d)", status.ToSmallUtf8().c_str(), extra.Valid());
    });
sendWithCallbackMethod.Invoke<void>(netClient, headers, onAck.GetDelegate());
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`"text"` vs `u8"text"` in `Sx::Object` contexts**: `"text"` (`const char*`) allocates a managed `System.String`, whereas `u8"text"` (`const char8_t*`) allocates a managed `System.Byte[]` (`ByteArray`). Use `u8"..."` whenever a managed API expects `byte[]` inside an `Object` slot!
> - **Don't forget to include `ManagedArg.hpp` (or `system.h` / `include.h`)**: If you include only `Array.hpp` or `List.hpp` directly without `ManagedArg.hpp`, the `std::initializer_list<ManagedArg<T>>` constructors are declared but defined in `ManagedArg.hpp`. Always include `system.h` or `include.h`.
> - **Unregistered custom value types**: Passing a custom C++ struct into `ManagedArg<Sx::Object>` calls `ToIl2CppClass<T>()`. If you haven't specialized `TypeMapTraits<T>`, `ToIl2CppClass<T>()` returns an invalid `Sx::Class` and `Object::Box()` yields a null `Sx::Object{}`.

> [!TIP]
> **Performance Tip**
> Every literal conversion inside `{ ... }` allocates a managed object on the IL2CPP GC heap. For hot per-frame loops (such as ESP rendering or `Update` hooks), prefer reusing a `Sx::String::Intern(...)` handle or caching a `GcRoot`-pinned collection instead of rebuilding `{ ... }` literals every frame.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Powered Containers**: [String & SmallCStr](String%20&%20SmallCStr.md), [Array & ByteArray](Array%20&%20ByteArray.md), [List](List.md), [Dictionary](Dictionary.md), [HashSet Queue Stack](HashSet%20Queue%20Stack.md)
- **Type Resolution & Boxing**: [TypeMap](TypeMap.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Class](../03%20-%20API%20&%20Reflection/Class.md)
- **Delegates & Method Invocation**: [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md), [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [Method](../03%20-%20API%20&%20Reflection/Method.md)
- **Concepts**: [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
