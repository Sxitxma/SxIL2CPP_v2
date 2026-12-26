---
title: Array & ByteArray
tags:
  - system
  - array
  - bytearray
  - collections
  - gc
aliases:
  - Array
  - ByteArray
  - Sx::Array
  - Sx::ByteArray
  - Sx::byte
layer: system
header: include/SxIL2CPP/System/Array.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Array<T>` & `ByteArray`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::Array<T>` (aliased as `Sx::Array<T>` in `include.h`) is a pointer-sized, trivially copyable `ManagedHandle` wrapping 1-D managed arrays (`Il2CppArray*`, i.e., C# `T[]`). `Sx::System::ByteArray` (aliased as `Sx::ByteArray`, identical to `Sx::Array<Sx::byte>` / `Array<uint8_t>`) adds UTF-8 byte literal and `std::string` conversion helpers so binary payloads and network buffers feel like native C# `byte[]`.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **ABI**: `static_assert` verified: `sizeof(Array<T>) == sizeof(void*)`, `std::is_trivially_copyable_v<Array<T>>`, satisfies `Sx::ManagedHandle`.
> - **Zero hardcoded offsets**: Reads length at `Layout().arrayLengthOffset` (`Il2CppArraySize`) and element buffer at `Layout().arrayHeaderSize` — immune to 32-bit vs 64-bit and Unity 2018–6000+ header variations (see [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)).
> - **Automatic GC write barrier**: Whenever `T` is an IL2CPP VM managed pointer (`Detail::IsVmManagedObjectPtrV<T>`) or satisfies `Sx::ManagedHandle`, `operator[]` (`ElementProxy`), `Set(index, value)`, `Clone()`, and `New(span)` automatically write every slot through `Sx::GcWriteField(raw_, slot, ptr)` (see [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)), while `AsSpan()` and `begin()`/`end()` expose `const T` for managed reference slots so raw spans cannot bypass the barrier. Value-type arrays (`int32_t`, `float`, `Vector3`, `uint8_t`, `void*`) use fast `std::memcpy`.
> - **Non-owning handle**: Newly constructed arrays (`New`, `{...}`, `FromUtf8`, `Clone`) are normal **GC-collectible** managed heap allocations. Root `.Raw()` in `Sx::GcRoot<Il2CppArray>` or `Sx::GcPinned<Il2CppArray>` if you keep the array across frames or heavy native work.

---

## Complete Class, Constructor, Operator & Method Reference

### Type Aliases

- `Sx::System::ByteArray` = `Sx::System::Array<uint8_t>`
- `Sx::Array<T>` = `Sx::System::Array<T>` (via `include.h`)
- `Sx::ByteArray` = `Sx::System::ByteArray` (via `include.h`)
- `Sx::byte` = `uint8_t` (via `include.h`)
- Member type: `using value_type = T;`

### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr Array() noexcept = default`<br>`constexpr Array(std::nullptr_t) noexcept` | Null handle (`raw_ == nullptr`) |
| Raw VM pointer | `constexpr explicit Array(Il2CppArray* raw) noexcept` | Non-owning wrap of `Il2CppArray*` |
| From `Sx::Object` | `explicit Array(Sx::Object obj) noexcept` | Reinterprets `obj.Raw()` as `Il2CppArray*` |
| From `std::span` | `Array(std::span<const T> items)` | Allocates managed `T[]` via `New(items)` |
| C#-style braced list | `Array(std::initializer_list<ManagedArg<T>> values)` | Defined in [ManagedArg.hpp](ManagedArg.md); supports nested literals |
| UTF-8 byte literal (`T == uint8_t`) | `Array(const char8_t* utf8)`<br>`Array(std::u8string_view utf8)`<br>`Array(const std::u8string& utf8)` | Constrained by `requires std::is_same_v<T, uint8_t>`; allocates `byte[]` via `FromUtf8` |

### Handle Access, Extraction & Comparison

| Method / Operator | Signature | Description |
|---|---|---|
| `Raw()` | `[[nodiscard]] constexpr Il2CppArray* Raw() const noexcept` | Extracts underlying `Il2CppArray*` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` |
| `Valid()` / `operator bool()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `raw_ != nullptr` |
| `operator==` | `[[nodiscard]] constexpr bool operator==(const Array& other) const noexcept` | Reference identity (`raw_ == other.raw_`) |

### Element Access, Iteration & Metadata

| Method / Operator | Signature | Safety / Notes |
|---|---|---|
| `Length()` | `[[nodiscard]] size_t Length() const noexcept` | Null-safe (`0` if null); uses `Layout().arrayLengthOffset` |
| `Empty()` | `[[nodiscard]] bool Empty() const noexcept` | `Length() == 0` |
| `Data()` | `[[nodiscard]] T* Data() const noexcept` | Raw pointer to element 0 (`nullptr` if null); uses `Layout().arrayHeaderSize` |
| `AsSpan()` | `[[nodiscard]] std::span<SpanElementT> AsSpan() const noexcept` | Null-safe contiguous view (`const T` for managed ref elements, `T` for value types) |
| `At(size_t index)` | `[[nodiscard]] T At(size_t index) const noexcept` | **Bounds-checked** read (`T{}` if null or out-of-range) |
| `operator[](size_t index)` | `[[nodiscard]] decltype(auto) operator[](size_t index) const noexcept` | Returns write-barrier-enforcing `ElementProxy` (delegating to `Set`/`At`) for managed reference slots, or unchecked `T&` for value types |
| `Set(size_t index, const T& value)` | `void Set(size_t index, const T& value) const noexcept` | **Bounds-checked** write; uses `GcWriteField` for VM object pointers & `ManagedHandle`s, `memcpy` for value types |
| `begin()` / `end()` | `[[nodiscard]] SpanElementT* begin() const noexcept` / `end()` | Null-safe range-for iterators (`const T*` for managed reference slots) |
| `ToVector()` | `[[nodiscard]] std::vector<T> ToVector() const` | Copies elements into an owned `std::vector<T>` |
| `ElementClass()` | `[[nodiscard]] Sx::Class ElementClass() const noexcept` | Returns runtime element `Sx::Class` via `AsObject().GetClass().ElementClass()` |
| `Clone()` | `[[nodiscard]] Array<T> Clone() const noexcept` | Allocates a shallow copy using the array's live `ElementClass()` (GC-barrier safe for refs) |

### Static Factories & `ByteArray`-Specific Helpers

| Method | Signature | Constraint / Behavior |
|---|---|---|
| `New(size_t)` | `[[nodiscard]] static Array<T> New(size_t count)` | Resolves element class via `ToIl2CppClass<T>()` and calls `il2cpp_array_new` |
| `New(std::span<const T>)` | `[[nodiscard]] static Array<T> New(std::span<const T> items)` | Allocates and copies elements (with `GcWriteField` for reference slots) |
| `ToString()` | `[[nodiscard]] std::string ToString() const` | `T == uint8_t` only; copies raw bytes into `std::string` (null/empty safe) |
| `FromBytes(span)` | `[[nodiscard]] static Array<uint8_t> FromBytes(std::span<const uint8_t> bytes)` | `T == uint8_t` only; alias for `New(bytes)` |
| `FromString(string_view)` | `[[nodiscard]] static Array<uint8_t> FromString(std::string_view sv)` | `T == uint8_t` only; converts raw `char` bytes to `ByteArray` |
| `FromUtf8(u8string_view)` | `[[nodiscard]] static Array<uint8_t> FromUtf8(std::u8string_view sv)` | `T == uint8_t` only; converts `char8_t` UTF-8 bytes to `ByteArray` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: C#-Style Initialization, Pinning & Modifying Network `byte[]` Payloads

```cpp
#include "./SxIL2CPP_v2/include.h"

void SendPacketExample(Sx::Object socketObj, Sx::Method sendMethod) {
    // 1. C#-style byte[] and typed array creation
    Sx::ByteArray          payload = u8"{\"cmd\":\"ping\"}";
    Sx::Array<int32_t>     ids     = { 10, 20, 30, 40 };
    Sx::Array<Sx::String>  tags    = { "MainCamera", "Player" };

    // 2. Dictionary<String, Array<byte>> with u8 literals
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> headers = {
        { "key", u8"byte arr" },
    };

    // 3. Pin a ByteArray while hashing or passing its raw buffer to native crypto
    Sx::GcPinned<Il2CppArray> pinned(payload.Raw());
    if (pinned.Valid()) {
        Sx::ByteArray live(pinned.Get());
        std::span<uint8_t> rawBytes = live.AsSpan();
        // Safe to read rawBytes.data() across GC cycles while `pinned` is in scope
        SX_LOG_INFO("Net", "Pinned %zu bytes: %s", rawBytes.size(), live.ToString().c_str());
    }

    // 4. Pass directly into IL2CPP methods (or extract .Raw() / .AsObject())
    sendMethod.Invoke<void>(socketObj, payload);
}
```

### Example 2: Inspecting a Managed Array Returned by a Hook or `ManagedCallback`

```cpp
// Receive UnityEngine.Collider[] or System.Byte[] directly inside a zero-JIT ManagedCallback!
auto onPacket = Sx::ManagedCallback::CreateAction<Sx::ByteArray>([](Sx::ByteArray bytes) {
    if (!bytes.Valid() || bytes.Empty()) return;
    // Clone so we can mutate safely without affecting other listeners
    Sx::ByteArray patched = bytes.Clone();
    patched.Set(0, 0x7F);
    SX_LOG_INFO("Packet", "Received %zu bytes", patched.Length());
});
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **GC-safe subscripting (`ElementProxy`)**: For managed handles and VM object pointers, `arr[i] = handle;` returns an `ElementProxy` that calls `Set(i, handle)` and runs `GcWriteField` automatically (while `Data()` should still never be written directly for reference elements — always go through `Set` or `operator[]`).
> - **Multi-dimensional arrays (`T[,]`)**: `Array<T>` is designed for 1-D SZArrays (`T[]`). `ToIl2CppClass<Array<T>>()` calls `il2cpp_array_class_get(elem, 1)`.
> - **Pinning before long native loops**: `AsSpan()` and `Data()` return raw pointers into the GC heap. If your loop triggers managed allocations or crosses frames, wrap `arr.Raw()` in `Sx::GcPinned<Il2CppArray>` first.

> [!TIP]
> **Performance Tip**
> For value-type arrays (`Array<Vector3>`, `Array<float>`, `ByteArray`), `AsSpan()` and `range-for` compile down to a single offset load plus direct contiguous memory traversal — zero managed calls and zero per-element overhead.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [String & SmallCStr](String%20&%20SmallCStr.md), [List](List.md), [Dictionary](Dictionary.md), [Nullable & Span](Nullable%20&%20Span.md), [ModernTypes](ModernTypes.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & GC**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md)
- **API & Unity Consumers**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Physics](../05%20-%20Unity%20Engine/Physics.md), [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md)
- **Concepts**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)
