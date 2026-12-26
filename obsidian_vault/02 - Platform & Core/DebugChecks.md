---
title: DebugChecks
tags:
  - api
  - layer/platform-core
  - core
  - debugging
  - abi
aliases:
  - DebugChecks.hpp
  - SX_DEBUG_CHECKS
  - VerifyDirectCallAbi
  - SX_CHECK_THREAD_ATTACHED
  - SX_CHECK_MAIN_THREAD
  - SX_CHECK_NON_NULL
layer: Platform & Core
header: include/SxIL2CPP/Core/DebugChecks.hpp
namespace: Sx::Debug
toggle: SX_DEBUG_CHECKS
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# DebugChecks (`Core/DebugChecks.hpp`)

## Plain-English Overview

Three silent bugs cause the vast majority of hard-to-reproduce IL2CPP mod crashes:
1. Calling IL2CPP from an **unattached background thread** (corrupting BDWGC/TLS).
2. Calling Unity main-thread-only APIs from a **render or worker thread**.
3. Passing a mismatched C++ signature into a **direct native call** (`MethodInfo::methodPointer`) — such as `int` instead of `float`, missing `this`, passing a `const Vector3&` reference to a by-value struct parameter, or binding a `bool` to an `Int32`.

`Core/DebugChecks.hpp` catches all three cleanly:
- **Runtime One-Shot Assertions (`SX_CHECK_*`):** Enabled automatically in Debug builds (`SX_DEBUG_CHECKS == 1`), logging **once per call site** (zero log spam on 60 FPS loops!) with `file:line`, and compiling out to `((void)0)` in Release builds (`SX_DEBUG_CHECKS == 0`).
- **Bind-Time ABI Verification (`VerifyDirectCallAbi<Ret(Args...)>`):** Always available in **both Debug and Release builds** to validate a C++ function signature against live IL2CPP `Method` metadata at startup/bind time!

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/DebugChecks.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Debug`
> - **Toggle:** `SX_DEBUG_CHECKS` (defaults to `1` when `!defined(NDEBUG)`, `0` in Release). Note: `VerifyDirectCallAbi` is **always callable** even when `SX_DEBUG_CHECKS == 0`.
> - **4-Platform Support:** Identical across Windows, Linux, Android, and iOS; validates pointer widths (`sizeof(void*)`), `ValueType` sizes (`il2cpp_class_value_size`), `ByRef` indirection, and enum underlying integer widths on both 32-bit and 64-bit targets.

---

## Complete Enum, Function & Macro Reference

### 1. `enum class CallMode : uint8_t`

| Enumerator | How `Ret(Args...)` Is Validated Against `Method m` |
|---|---|
| `CallMode::Direct` (`0`) | Full native direct-call signature (excluding trailing `const MethodInfo*`): instance methods expect leading `this` in `Args[0]` (`ParamCount + 1` args; `ValueType` `this` must be `T*`/`T&`, reference class `this` must be pointer/`ManagedHandle`/`GcRoot`); static methods expect exactly `ParamCount` args. |
| `CallMode::Instance` | Managed parameters only (no explicit `this` in `Args...`); asserts `!m.IsStatic()` and `sizeof...(Args) == m.ParamCount()`. Matches `BoundMethod::CallDirect` and `MirrorMethod::CallDirect`. |
| `CallMode::Static` | Managed parameters only; asserts `m.IsStatic()` and `sizeof...(Args) == m.ParamCount()`. Matches `BoundMethod::CallDirectStatic` and `MirrorMethod::CallDirectStatic`. |

### 2. `VerifyDirectCallAbi<Signature>`

```cpp
template <typename Signature>
[[nodiscard]] inline Result<void, Error> VerifyDirectCallAbi(
    Method m,
    CallMode mode = CallMode::Direct) noexcept;
```

Validates:
- Non-null `Method` (`ErrorCode::NullHandle`) and rejects uninflated open generic methods (`ErrorCode::Unsupported`).
- Return type compatibility (including `void` vs. non-`void` and `ByRef` ref-returns requiring `T*` or `T&`).
- `static` vs. instance consistency and exact parameter count.
- Every parameter slot against live `Il2CppType`:
  - `Boolean` (1B `bool`), `I1`/`U1` (1B int/enum), `Char`/`I2`/`U2` (2B int/enum), `I4`/`U4` (4B int/enum), `I8`/`U8` (8B int/enum), `R4` (4B `float`), `R8` (8B `double`).
  - `I`/`U`/`Ptr`/`FnPtr` (`sizeof(void*)` pointer or integer).
  - `String` (`ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr_t`, string-like, or non-arithmetic pointer).
  - `Object`/`Class`/`SzArray`/`Array`/reference `GenericInst` (`ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr_t`, or raw pointer).
  - `ValueType`/`TypedByRef` (by-value, trivially copyable C++ struct whose `sizeof(T)` matches `il2cpp_class_value_size`; on Windows `x64`/`x86`, 1/2/4/8B structs with constructors are accepted because [Marshal](Marshal.md) coerces `DirectReturnTypeT<R>` to integer registers, whereas on System V `x86_64` Linux/Android, 16-byte float-containing `Nullable<double>` / `Nullable<Vector2>` by-value returns/args are rejected with `ErrorCode::AbiMismatch` due to `INTEGER` vs `SSE` eightbyte classification).
  - Managed `ByRef` (`ref`/`out`/`in`) requiring `T*` or `T&` (`CallMode::Instance` and `CallMode::Static` also accept staged mutable `ManagedHandle&` and `std::string&` for `BoundMethod` / `MirrorMethod`, while raw `CallMode::Direct` requires `Il2CppObject**` / `T*`).
  - Non-`ByRef` C++ references (`const Vector3&`, or staged mutable `ManagedHandle&` / `std::string&`) rejected on by-value managed parameters!
  - Managed `Enum` unwrapped to its underlying integer width via `il2cpp_class_enum_basetype` / `il2cpp_class_value_size`.

Returns `Result<void, Error>::Success()` on match, or a detailed `Error` (`ErrorCode::AbiMismatch` / `ErrorCode::Unsupported` / `ErrorCode::NullHandle`) pinpointing the exact slot and byte sizes.

### 3. Diagnostic Reporters & Zero-Overhead Macros

```cpp
void ReportUnattachedThread(const char* file, int line) noexcept;
void ReportWrongThread(const char* file, int line) noexcept;
void ReportNullHandle(const char* what, const char* file, int line) noexcept;
```

| Macro | Active (`SX_DEBUG_CHECKS == 1`) | Inactive (`SX_DEBUG_CHECKS == 0`) |
|---|---|---|
| `SX_CHECK_THREAD_ATTACHED()` | If `!Sx::IsThreadAttached()`, logs one-shot `Error` via `ReportUnattachedThread(__FILE__, __LINE__)`. | `((void)0)` |
| `SX_CHECK_MAIN_THREAD()` | If `Dispatcher::HasMainThread() && !Dispatcher::IsMainThread()`, logs one-shot `Warn` via `ReportWrongThread(__FILE__, __LINE__)`. | `((void)0)` |
| `SX_CHECK_NON_NULL(ptr, what)` | If `ptr` is `nullptr`, null `ManagedHandle`, or falsy, logs one-shot `Warn` via `ReportNullHandle(what, __FILE__, __LINE__)`. | `((void)0)` |

Each macro uses a function-local `static std::atomic<bool>` (`exchange(true, memory_order_relaxed)`), guaranteeing each call site logs **at most once** even inside a 144 FPS loop.

---

## Real-World Game RE/Modding Examples

### Example 1: Verifying a Direct Hook / Call Signature Before Installing a Hook

```cpp
#include "./SxIL2CPP_v2/include.h"

struct DamagePacket {
    float   amount;
    int32_t kind;
};

bool VerifyAndHookApplyDamage(Sx::Method m) {
    // Check C++ native direct-call signature BEFORE hooking or calling!
    auto abi = Sx::Debug::VerifyDirectCallAbi<bool(Il2CppObject*, DamagePacket, Sx::String)>(
        m, Sx::Debug::CallMode::Direct);
    if (!abi) {
        SX_LOG_ERROR("ABI", "Refusing to hook ApplyDamage — %s", abi.Err().What());
        return false;
    }
    return true;
}
```

### Example 2: Guarding Your Own Mod Helper Functions

```cpp
#include "./SxIL2CPP_v2/include.h"

void TeleportPlayerMainThread(Sx::Unity::Transform tr, const Sx::Unity::Vector3& pos) {
    SX_CHECK_THREAD_ATTACHED();
    SX_CHECK_MAIN_THREAD();
    SX_CHECK_NON_NULL(tr, "Player Transform");

    if (!tr.Valid()) return;
    tr.SetPosition(pos);
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Always Run `VerifyDirectCallAbi` Once at Bind Time, Never Inside Frame Loops**
> `VerifyDirectCallAbi` inspects IL2CPP reflection metadata (`Method::ReturnType()`, `ParamType()`, `il2cpp_class_value_size`). Run it once during initialization / hook setup so hot-path direct calls stay 100% zero-overhead.

> [!NOTE]
> **Why `SX_CHECK_MAIN_THREAD()` Is Silent Until `AttachMainThread()` or `Tick()` Runs**
> `SX_CHECK_MAIN_THREAD()` only warns when `Sx::Dispatcher::HasMainThread()` is `true`. Calling `Sx::Unity::Lifecycle::Start()` (or `Sx::Dispatcher::AttachMainThread()` inside a Unity main-thread hook) activates main-thread checking across the entire toolkit!

---

## Cross-References (XRefs)

- **Built On:** [Result & Error](Result%20&%20Error.md) · [ThreadGuard](ThreadGuard.md) · [UnityDispatcher](UnityDispatcher.md) · [Log](Log.md) · [RuntimeLayout](RuntimeLayout.md) · [Marshal](Marshal.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Type](../03%20-%20API%20&%20Reflection/Type.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md)
- **Complementary Bind-Time Checks:** [Bindings & BindingSet](Bindings%20&%20BindingSet.md) (`BindingSet::ResolveAll`) · [Profile](Profile.md)
- **Concepts:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
