---
title: Marshal
tags:
  - api
  - layer/platform-core
  - core
  - marshaling
  - gc
aliases:
  - Marshal.hpp
  - MarshalScope
  - MarshalDirectArg
  - MarshalRuntimeArg
layer: Platform & Core
header: include/SxIL2CPP/Core/Marshal.hpp
namespace: Sx::Detail
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Marshal (`Core/Marshal.hpp`)

## Plain-English Overview

`Core/Marshal.hpp` is the internal C++20 type-bridging engine powering [Bindings & BindingSet](Bindings%20&%20BindingSet.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), and [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md). It seamlessly translates between C++ values, [ManagedHandle](Types%20&%20Handles.md) wrappers, `GcRoot`/`GcPinned` smart handles, and UTF-8 C++ strings (`const char*`, `std::string_view`, `std::string`) across both IL2CPP calling conventions:

1. **Managed Path (`il2cpp_runtime_invoke`)** — builds `void* params[]` where reference types pass their raw pointer directly and value types pass `&arg`.
2. **Direct Native Path (`MethodInfo::methodPointer`)** — unwraps handles to native ABI pointers/scalars with zero boxing and converts managed return values (`Il2CppString*`, `Il2CppObject*`, or primitives) back into C++ return types (`std::string`, `ManagedHandle`, or scalars).

Critically, **`MarshalScope<N>`** roots temporary `Il2CppString*` allocations on the stack for the duration of a multi-argument call — and compiles to a **zero-overhead empty struct** (`MarshalScope<0>`) when a call has no C++ string arguments.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Marshal.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Detail` (internal infrastructure header; used indirectly through `BoundMethod`, `BoundField`, `Method`, `Mirror`)
> - **Toggle:** Always-On
> - **4-Platform Support:** Pure C++20 header; full UTF-16 surrogate pair ↔ UTF-8 conversion across Windows, Linux, Android, and iOS.

---

## Complete Trait, Struct & Function Reference (`namespace Sx::Detail`)

### 1. Compile-Time Traits

| Trait | Definition / Matches |
|---|---|
| `IsVmManagedObjectPtrV<T>` | `true` strictly for the 7 IL2CPP VM GC-object pointer types (`Il2CppObject*`, `Il2CppString*`, `Il2CppArray*`, `Il2CppThread*`, `Il2CppException*`, `Il2CppReflectionType*`, `Il2CppReflectionMethod*`). |
| `NullableTraits<T>` | Primary trait specialized by `Sx::System::Nullable<T>` for ECMA-335 boxing/unboxing. |
| `IsGcRoot<T>` / `IsGcPinned<T>` | Type traits detecting `Sx::GcRoot<U>` and `Sx::GcPinned<U>`. |
| `IsGcSmartHandleV<T>` | `true` for `GcRoot<U>` or `GcPinned<U>` (cv/ref stripped). |
| `IsStringLikeArgV<T>` | `true` for `const char*`, `char*`, `std::string_view`, `std::string`. |
| `IsWinSmallStructDirectReturnV<R>` | `true` on Windows `x64`/`x86` for 1-, 2-, 4-, or 8-byte trivially copyable non-handle value structs (`Vector2`, `Color32`, `TimeSpan`, `DateTime`, `Nullable<T> <= 8B`, `ValueTuple`). |
| `DirectReturnType<R>` / `DirectReturnTypeT<R>` | Maps C++ return type `R` to its native `MethodInfo::methodPointer` return ABI: `void` → `void`, `ManagedHandle H` → `decltype(h.Raw())`, `std::string` → `Il2CppString*`, `IsWinSmallStructDirectReturnV<R>` → `uint8_t`..`uint64_t` (avoiding Windows C++ hidden `sret` register shifts on structs with constructors!), else `R`. |

### 2. Handle Unwrapping & Wrapping

| Function | Signature | Behavior |
|---|---|---|
| `ToRawHandle` | `template <ManagedHandle H> Il2CppObject* ToRawHandle(const H& h) noexcept` | Extracts `h.Raw()` as a non-const `Il2CppObject*`. |
| `FromRawHandle` | `template <ManagedHandle H> H FromRawHandle(void* p) noexcept` | Constructs handle `H` from raw pointer `p`. |
| `UnwrapObject` | `template <typename Obj> Il2CppObject* UnwrapObject(const Obj& obj) noexcept` | Accepts `nullptr`, any `ManagedHandle`, `GcRoot`/`GcPinned`, any raw pointer, or any type with `.Raw()` and returns `Il2CppObject*`. |

### 3. Managed String ↔ UTF-8 Helpers

| Function | Signature | Behavior |
|---|---|---|
| `ManagedStringToUtf8` | `std::string ManagedStringToUtf8(Il2CppString* str)` | Converts an `Il2CppString*` (UTF-16, including surrogate pairs `0xD800–0xDBFF` + `0xDC00–0xDFFF`) into UTF-8 `std::string`. Returns empty string if null/empty. |
| `AllocManagedString` | `Il2CppString* AllocManagedString(const char* data, size_t len) noexcept` | Allocates a managed `Il2CppString*` via `il2cpp_string_new_len` (null `data` becomes `""`). |

### 4. `struct MarshalScope<size_t Capacity = 16>`

```cpp
template <size_t Capacity = 16>
struct MarshalScope {
    std::array<GcRoot<Il2CppString>, Capacity> roots{};
    size_t count = 0;

    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept;
};

template <>
struct MarshalScope<0> {
    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept;
};
```

- When `Capacity >= 2`, `AllocTempString` roots the first `Capacity - 1` temporary `Il2CppString*` allocations in `roots[count++]` (`GcRoot<Il2CppString>`) so subsequent argument allocations cannot trigger BDWGC collection of earlier string arguments.
- When `Capacity == 0` or `Capacity == 1`, occupies zero GC handles and zero handle round-trips.

### 5. Argument Marshaling & Return Unwrapping

| Function | Used By | Conversion Rules |
|---|---|---|
| `MarshalRuntimeArg(arg, scope)` | `il2cpp_runtime_invoke` (`void* params[]`) | `ManagedHandle` → `ToRawHandle`; `GcRoot`/`GcPinned` → `.Get()`; `nullptr` → `nullptr`; string-like → `scope.AllocTempString`; raw pointer → pointer as `void*`; value types → `&arg`. |
| `MarshalDirectArg(arg, scope)` | Direct `MethodInfo::methodPointer` calls | `ManagedHandle` → `arg.Raw()`; `GcRoot`/`GcPinned` → `arg.Get()`; `nullptr` → `(void*)nullptr`; string-like → `scope.AllocTempString`; value types & raw pointers → forwarded by value. |
| `DirectCallParamStage<ParamT, N>` | `BoundMethod::CallDirect*` signature-aware staging | Stages `ByRef` mutable `ManagedHandle&` (`&rawSlot` → `RawPtr*`) and mutable `std::string&` (`&rawSlot` → `Il2CppString**`) with explicit `Commit()` invoked only on normal non-throwing return, passes non-handle `T&`/`const T&` as `&arg`, and delegates by-value parameters to `MarshalDirectArg`. |
| `UnwrapDirectReturn<R>(rawRet)` | Direct native calls | `ManagedHandle` → `FromRawHandle<R>`; `std::string` → `ManagedStringToUtf8`; `IsWinSmallStructDirectReturnV<R>` → `std::memcpy(static_cast<void*>(&out), ...)` from integer register return; other types → forwarded unchanged. |
| `UnwrapRuntimeReturn<R>(retObj)` | `il2cpp_runtime_invoke` | `void` → returns; `NullableTraits` → `Unbox`; `ManagedHandle` → `FromRawHandle<R>`; `std::string` → `ManagedStringToUtf8`; `IsVmManagedObjectPtrV` → `reinterpret_cast<R>`; value types → unboxes via `il2cpp_object_unbox` + `std::memcpy`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Seamless Multi-String Direct Call Powered by `MarshalScope`

```cpp
#include "./SxIL2CPP_v2/include.h"

static Sx::BoundClass g_chatCls("Assembly-CSharp.dll", "Game", "ChatService");
// BoundMethod automatically computes kStrCount = 2 and allocates MarshalScope<2> on stack!
static Sx::BoundMethod<bool(std::string_view, std::string_view)> g_sendMsg(g_chatCls, "SendMessage", 2);

bool SendSystemNotice(Il2CppObject* chatObj) {
    // Both temporary Il2CppString* allocations stay GC-rooted across the entire native call
    // and are released automatically as soon as CallDirect returns!
    return g_sendMsg.CallDirect(chatObj, "global", "Welcome to SxIL2CPP_v2!");
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Raw `MarshalDirectArg` vs. Signature-Staged `BoundMethod` / `MirrorMethod` on C# `ref`/`out`**
> Raw `MarshalDirectArg` (used by `Method::Invoke`) passes `ManagedHandle` arguments by **value** (`arg.Raw()`), so raw `Method::Invoke` requires `Il2CppString**` / `T*` for `ByRef` parameters. By contrast, `BoundMethod` and `MirrorMethod` use `DirectCallParamStage` / `MirrorDirectArgStage` to stage mutable `ManagedHandle&` and `std::string&` as `&rawSlot` automatically and call `Commit()` only when the callee returns normally — [VerifyDirectCallAbi](DebugChecks.md) enforces both modes accurately!

> [!NOTE]
> **Prefer Public APIs Over Calling `Sx::Detail::*` Directly**
> `Core/Marshal.hpp` lives in `namespace Sx::Detail`. Use [Bindings & BindingSet](Bindings%20&%20BindingSet.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md), and [ManagedArg](../04%20-%20System%20Types/ManagedArg.md) in application code.

---

## Cross-References (XRefs)

- **Built On:** [Types & Handles](Types%20&%20Handles.md) · [Exports](Exports.md) · [GcHandle & WriteBarrier](GcHandle%20&%20WriteBarrier.md)
- **Consumers:** [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [DebugChecks](DebugChecks.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Field](../03%20-%20API%20&%20Reflection/Field.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md)
- **Concepts:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)
