---
title: Bindings & BindingSet
tags:
  - api
  - layer/platform-core
  - core
  - bindings
  - abi
aliases:
  - Bindings.hpp
  - BoundClass
  - BoundField
  - BoundMethod
  - BindingSet
  - ResolveChain
  - BindingHealthReport
layer: Platform & Core
header: include/SxIL2CPP/Core/Bindings.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Bindings & BindingSet (`Core/Bindings.hpp`)

## Plain-English Overview

Looking up an IL2CPP class, field offset, or method pointer on every frame wastes CPU cycles, while storing raw `static` pointers breaks when a game unloads/re-initializes or when a lookup fails repeatedly.

`Core/Bindings.hpp` provides `SxIL2CPP_v2`'s **3-state atomic lazy binding engine**:
- **`BoundClass`**, **`BoundField<T>`**, and **`BoundMethod<Ret(Args...)>`** cache both **positive (`Resolved`)** and **negative (`Failed`)** resolution states using lock-free `std::atomic<uint8_t>` loads on the hot path, store fallback resolvers without `<functional>` (`TinyResolver` with 32-byte SBO), and auto-register in an intrusive doubly-linked list so **`Sx::Shutdown()` resets every live binding automatically** (and destructors unlink cleanly!).
- **`ResolveChain<PtrT>`** and chainable **`.Or(...)`** build ordered multi-strategy fallback ladders (exact name → obfuscated `Query v2` → fuzzy match).
- **`BindingSet`** + **`BindingHealthReport`** resolve an entire mod's bindings upfront, verify C++ vs. IL2CPP metadata ABI (sizes, `static` vs. instance, parameter count, return/param types), and report the **top-3 closest candidate** classes/fields/methods for every patch-day breakage!

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Bindings.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On (integrates with opt-in [Profile](Profile.md) when `SX_ENABLE_PROFILES == 1`)
> - **4-Platform Support:** Pure C++20 lock-free atomics; handles Unity <2021.2 dummy-`this` static methods via [RuntimeLayout](RuntimeLayout.md) and incremental GC write barriers via [GcWriteField](GcHandle%20&%20WriteBarrier.md) across Windows, Linux, Android, and iOS.

---

## Complete Enum, Struct & Class Reference

### 1. Core Enums

```cpp
enum class BindState : uint8_t { Unresolved = 0, Resolved = 1, Failed = 2 };
enum class BindingKind : uint8_t { Class = 0, Field = 1, Method = 2 };
enum class ExpectedStatic : uint8_t { Any = 0, Instance = 1, Static = 2 };
```

### 2. `ResolveChain<PtrT>` (`Il2CppClass*`, `FieldInfo*`, or `const MethodInfo*`)

Move-only ordered fallback chain (zero `<functional>`):

| Method | Description |
|---|---|
| `Then(Fn&& fn)` | Appends any callable returning a raw pointer or `Sx::Class`/`Sx::Field`/`Sx::Method` handle (stateless lambdas decay to plain function pointers with 0 heap allocations). |
| `ThenResolver(Detail::TinyResolver<PtrT>)` | Appends a pre-built `TinyResolver`. |
| `ThenName(assemblyName, ns, className)` / `ThenName(nsOrAssembly, classNameOrFullName)` | (`Il2CppClass*` chains) Appends a name-based class lookup step. |
| `ThenField(const BoundClass& owner, const char* fieldName)` | (`FieldInfo*` chains) Appends a field lookup on `owner`. |
| `ThenMethod(const BoundClass& owner, const char* methodName, int argCount = -1)` | (`const MethodInfo*` chains) Appends a method lookup on `owner`. |
| `Resolve()` | Evaluates steps in order and returns the first non-null pointer (or `nullptr`). |
| `Empty()` / `Size()` / `TakeSteps()` | Inspects or extracts the step vector. |

### 3. `class BoundClass` (Non-Copyable, Non-Movable)

| Constructor / Method | Signature / Behavior |
|---|---|
| Constructors | `BoundClass()`<br>`BoundClass(const char* assemblyName, const char* ns, const char* className)`<br>`BoundClass(const char* nsOrAssembly, const char* classNameOrFullName)` (supports both `("UnityEngine", "Transform")` and `("Assembly-CSharp.dll", "Game.Player")`, including nested `Outer/Inner`, `Outer+Inner`, `Ns.Outer.Inner`)<br>`explicit BoundClass(const char* fullName)`<br>`explicit BoundClass(ResolveChain<Il2CppClass*> chain)`<br>`explicit BoundClass(Fn&& resolver)` |
| Fallbacks | `Or(assembly, ns, name)` · `Or(nsOrAssembly, nameOrFullName)` · `Or(ResolveChain)` · `Or(Fn&& resolver)` (chainable `BoundClass&`) |
| Hot-path access | `Raw()` → `Il2CppClass*` (single acquire/relaxed atomic read once resolved/failed)<br>`State()` → `BindState`<br>`Valid()` / `operator bool()` → `bool`<br>`Reset()` → returns to `BindState::Unresolved` |
| Diagnostic hints | `HintAssembly()`, `HintNamespace()`, `HintName()`, `IsTwoArgHint()` |

### 4. `class BoundField<T>` (Inherits `Detail::BoundFieldBase`, Non-Copyable, Non-Movable)

`static constexpr size_t kUnresolved = static_cast<size_t>(-1);`

| Constructor / Method | Behavior |
|---|---|
| Constructors | `BoundField()`<br>`BoundField(const BoundClass& owner, const char* fieldName)`<br>`explicit BoundField(ResolveChain<FieldInfo*> chain)`<br>`explicit BoundField(Fn&& resolver)`<br>`BoundField(const BoundClass& owner, Fn&& resolver)` (accepts `fn(Il2CppClass*)`, `fn(const BoundClass&)`, or `fn()`) |
| Fallbacks | `Or(const char* altFieldName)` · `Or(const BoundClass& altOwner, const char* altFieldName)` · `Or(ResolveChain)` · `Or(Fn&& resolver)` |
| Metadata access | `Raw()` → `FieldInfo*` · `Offset()` → `size_t` (`kUnresolved` on failure) · `IsStatic()` → `bool` · `State()` → `BindState` · `Valid()` / `operator bool()` · `Reset()` · `HintOwner()` · `HintName()` |
| Instance access | `Ptr(void* instance)` / `Ptr(const void* instance)` / `Ptr(const ManagedHandle& instance)` → `T*` (returns `nullptr` and logs error if static; rejects `std::string_view`/`char*` at compile time via `static_assert`!)<br>`Get(const Obj& instance)` → `T` (unwraps `ManagedHandle`, `GcRoot`, `GcPinned`, raw pointer; converts `Il2CppString*` to `std::string` if `T == std::string`)<br>`Set(const Obj& instance, const T& value)` → `bool` (automatically routes `ManagedHandle`, `IsVmManagedObjectPtrV`, `nullptr`, and string writes through [GcWriteField](GcHandle%20&%20WriteBarrier.md)!) |
| Static access | `GetStatic<U = T>()` → `U` (size-validated `il2cpp_field_static_get_value`)<br>`SetStatic<U = T>(const U& value)` → `bool` (passes `Il2CppObject*` directly for reference fields per IL2CPP VM ABI, bounce-buffers value types, and safely rejects non-static / `Literal` / `HasFieldRVA` / ref-vs-value mismatches) |

### 5. `class BoundMethod<Ret(Args...)>` (Inherits `Detail::BoundMethodBase`, Non-Copyable, Non-Movable)

| Constructor / Method | Behavior |
|---|---|
| Constructors | `BoundMethod()`<br>`BoundMethod(const BoundClass& owner, const char* methodName, int argCount = sizeof...(Args))`<br>`explicit BoundMethod(ResolveChain<const MethodInfo*> chain)`<br>`explicit BoundMethod(Fn&& resolver)`<br>`BoundMethod(const BoundClass& owner, Fn&& resolver)` |
| Fallbacks | `Or(altName, argCount)` · `Or(altOwner, altName, argCount)` · `Or(ResolveChain)` · `Or(Fn&& resolver)` |
| Metadata access | `Raw()` → `const MethodInfo*` · `State()` → `BindState` · `Valid()` / `operator bool()` · `Reset()` · `HintOwner()` · `HintName()` · `HintArgCount()` |
| **Managed Path** (`il2cpp_runtime_invoke`, full exception capture) | `TryInvoke(instance, args...)` → `InvokeResult<Ret>` (captures managed `Sx::Exception` under `SX_TRY`/`SX_CATCH_ALL`; stages `ByRef` `T&`, mutable `ManagedHandle&`, `std::string&`, and `in string` string-like args with explicit `Commit()` only when `invoked && exc == nullptr`, plus `Nullable<T>` returns)<br>`TryInvokeStatic(args...)` → `InvokeResult<Ret>`<br>`InvokeEx(instance, Il2CppException** outExc, args...)` → `Ret`<br>`Invoke(instance, args...)` → `Ret`<br>`InvokeStatic(args...)` → `Ret` |
| **Direct Native Path** (zero GC boxing via `MethodInfo::methodPointer`) | `CallDirect(instance, args...)` → `Ret` (supports `ByRef` `T&`/`ManagedHandle&`/`std::string&` staging with explicit post-call `Commit()`, Windows `x64`/`x86` 1/2/4/8B struct return integer-register coercion, PAC signing, and unboxed value-type `this`)<br>`CallDirectStatic(args...)` → `Ret` (automatically adapts to `Layout().staticMethodHasDummyThis`!)<br>`CallVirtual(instance, args...)` → `Ret` (resolves concrete override via `il2cpp_object_get_virtual_method` then invokes directly!) |

All invoke and direct-call paths automatically wrap string arguments (`const char*`, `std::string_view`, `std::string`) in a call-scoped `MarshalScope<kStrCount>` ([Marshal](Marshal.md)).

### 6. `BindingSet`, `BindingFailure` & `BindingHealthReport`

```cpp
struct BindingFailure {
    BindingKind              kind = BindingKind::Class;
    std::string              label;
    std::string              reason;
    std::vector<std::string> candidates; // top-3 closest candidate classes/fields/methods
};

struct BindingHealthReport {
    size_t                      total    = 0;
    size_t                      resolved = 0;
    size_t                      failed   = 0;
    std::vector<BindingFailure> failures;

    [[nodiscard]] bool AllOk() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] std::string Format() const;
};
```

`BindingSet` methods:
- `Add(BoundClass& binding, std::string_view label = {})` (and overload with `ResolveChain<Il2CppClass*>`)
- `Add(BoundField<T>& binding, std::string_view label = {}, ExpectedStatic expectedStatic = ExpectedStatic::Any)` (and overload with `ResolveChain<FieldInfo*>`)
- `Add(BoundMethod<Ret(Args...)>& binding, std::string_view label = {}, ExpectedStatic expectedStatic = ExpectedStatic::Any)` (and overload with `ResolveChain<const MethodInfo*>`)
- `ResolveAll()` → `BindingHealthReport` (resolves every registered binding, runs bind-time ABI verification on `sizeof`, `TypeEnum`, `static` flag, and param count, and collects top-3 closest candidates for failures)
- `ResetAll()` · `Size()` · `Empty()` · `Clear()`

---

## Real-World Game RE/Modding Examples

### Example 1: Patch-Resilient Bindings with Fallback Chains & Health Diagnostics

```cpp
#include "./SxIL2CPP_v2/include.h"

namespace ModBindings {

static Sx::BoundClass g_player("Assembly-CSharp.dll", "Game", "Player");
static Sx::BoundField<float> g_health(g_player, "_health");
static Sx::BoundMethod<void(float)> g_takeDamage(g_player, "TakeDamage", 1);

bool InitAllBindings() {
    // Attach structural obfuscation fallbacks for patch-day resilience
    g_player.Or([]() {
        return Sx::ClassQuery{}
            .Inherits("UnityEngine.MonoBehaviour")
            .HasFieldMultiset({ {"Single", 2}, {"Int32", 1} })
            .Unique()
            .Find(Sx::Domain::Current().FindImage("Assembly-CSharp.dll"));
    });
    g_health.Or("m_Health").Or([](Il2CppClass* cls) {
        return Sx::FieldQuery{}.Type("Single").Nth(0).Find(Sx::Class(cls));
    });
    g_takeDamage.Or([](Il2CppClass* cls) {
        return Sx::MethodQuery{}.Returns("Void").Params({"Single"}).Unique().Find(Sx::Class(cls));
    });

    Sx::BindingSet set;
    set.Add(g_player, "Player")
       .Add(g_health, "Player.Health", Sx::ExpectedStatic::Instance)
       .Add(g_takeDamage, "Player.TakeDamage", Sx::ExpectedStatic::Instance);

    Sx::BindingHealthReport report = set.ResolveAll();
    if (!report) {
        SX_LOG_ERROR("Bindings", "Patch-day binding failure:\n%s", report.Format().c_str());
        return false;
    }
    SX_LOG_INFO("Bindings", "All %zu/%zu bindings verified healthy!", report.resolved, report.total);
    return true;
}

} // namespace ModBindings
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Copy or Move `BoundClass` / `BoundField` / `BoundMethod`**
> Each binding owns an intrusive `Detail::BindingNode` linked into the global shutdown registry, so bindings are intentionally non-copyable and non-movable. Declare them as `static` / global variables or members of a non-movable singleton struct.

> [!TIP]
> **Use `CallDirect` for Hot Loops, `TryInvoke` When C# Exceptions Matter**
> `CallDirect` / `CallVirtual` skip `il2cpp_runtime_invoke` boxing overhead completely, making them 5–10× faster in frame loops — but C# exceptions thrown inside a direct call will propagate directly as native exceptions unless caught via `TryInvoke` / `InvokeEx`.

---

## Cross-References (XRefs)

- **Built On:** [Marshal](Marshal.md) · [GcHandle & WriteBarrier](GcHandle%20&%20WriteBarrier.md) · [RuntimeLayout](RuntimeLayout.md) · [CacheRegistry](CacheRegistry.md) · [Exception](../03%20-%20API%20&%20Reflection/Exception.md) · [Log](Log.md)
- **Higher-Level Sugar:** [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Profile](Profile.md) · [DebugChecks](DebugChecks.md)
- **Concepts & Recipes:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
