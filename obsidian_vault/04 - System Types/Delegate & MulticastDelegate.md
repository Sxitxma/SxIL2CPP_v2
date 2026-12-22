---
title: Delegate & MulticastDelegate
tags:
  - system
  - delegate
  - multicast-delegate
  - events
  - reflection
aliases:
  - Delegate
  - MulticastDelegate
  - Sx::Delegate
  - Sx::MulticastDelegate
  - Sx::System::Delegate
  - Sx::System::MulticastDelegate
layer: system
header: include/SxIL2CPP/System/Delegate.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Delegate` & `MulticastDelegate`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::Delegate` and `Sx::System::MulticastDelegate` (aliased as `Sx::Delegate` and `Sx::MulticastDelegate` in `include.h`) are pointer-sized, trivially copyable `ManagedHandle` wrappers for `System.Delegate` and `System.MulticastDelegate`. They let you **inspect live C# delegates and event chains** — reading their raw native function pointer (`MethodPtr()`, `InvokeImpl()`), bound receiver object (`Target()`), reflection `MethodInfo*` (`GetMethod()`), full invocation list (`MulticastDelegate::InvocationList()`), and composing/removing delegates safely via `Delegate::Combine()` and `Delegate::Remove()`.
>
> To **create** new managed delegates (`System.Action`, `System.Func`, `UnityEngine.Events.UnityAction`, or custom delegate types) backed by C++20 capturing lambdas or native functions, see [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md).

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **ABI**: `static_assert` verified for both `Delegate` and `MulticastDelegate`: `sizeof == sizeof(void*)`, `std::is_trivially_copyable_v`, and satisfies `Sx::ManagedHandle`.
> - **Zero hardcoded offsets**: All field reads (`method_ptr`, `invoke_impl`, `m_target`, `method`, and `MulticastDelegate::delegates`) use 3-tier probed `Layout().delegate` and `Layout().multicastDelegate` (see [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)).
> - **`TypeMap` built-in**: `ToIl2CppClass<Delegate>()` and `ToIl2CppClass<MulticastDelegate>()` resolve via `Sx::Class::WellKnown::Delegate()` and `MulticastDelegate()`, so delegates work inside `Array<Delegate>`, `List<Delegate>`, `Dictionary<String, Delegate>`, and `ManagedArg<Sx::Object>`.
> - **Null-safe static composition**: `Delegate::Combine(a, b)` returns `b` when `a` is null and `a` when `b` is null (mirroring C# `Delegate.Combine`). `Delegate::Remove(src, val)` returns `{}` when `src` is null and `src` when `val` is null.
> - **Non-owning handles**: `Delegate` and `MulticastDelegate` do **not** root the delegate object. If you extract a delegate from an event or create one via `Combine`, root `.Raw()` in `Sx::GcRoot<Il2CppObject>` if persisted across frames — or keep the owning [`ManagedCallback`](Action%20Func%20&%20ManagedCallback.md) / [`EventSubscription`](Action%20Func%20&%20ManagedCallback.md) alive!

---

## Complete Class, Constructor & Method Reference

### 1. `Sx::System::Delegate` (aliased as `Sx::Delegate`)

#### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr Delegate() noexcept = default`<br>`constexpr Delegate(std::nullptr_t) noexcept` | Null handle |
| Raw VM pointer | `constexpr explicit Delegate(Il2CppObject* raw) noexcept` | Non-owning wrap of `System.Delegate` |
| From `Sx::Object` | `constexpr explicit Delegate(Sx::Object obj) noexcept` | Wraps `obj.Raw()` |

#### Handle Access & Field Inspection

| Method / Operator | Signature | Description |
|---|---|---|
| `Raw()` | `[[nodiscard]] constexpr Il2CppObject* Raw() const noexcept` | Extracts underlying `Il2CppObject*` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` |
| `Valid()` / `operator bool()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `raw_ != nullptr` |
| `operator==` | `[[nodiscard]] constexpr bool operator==(const Delegate& other) const noexcept` | Reference identity (`raw_ == other.raw_`) |
| `MethodPtr()` | `[[nodiscard]] void* MethodPtr() const noexcept` | Reads `System.Delegate::method_ptr` via `Layout().delegate.methodPtr` (raw compiled entry point) |
| `InvokeImpl()` | `[[nodiscard]] void* InvokeImpl() const noexcept` | Reads `System.Delegate::invoke_impl` via `Layout().delegate.invokeImpl` (actual trampoline called by managed `Invoke()`) |
| `Target()` | `[[nodiscard]] Sx::Object Target() const noexcept` | Reads `System.Delegate::m_target` (`null` for static delegates) |
| `GetMethod()` | `[[nodiscard]] Sx::Method GetMethod() const noexcept` | Reads `System.Delegate::method` (`const MethodInfo*`) wrapped as `Sx::Method` |

#### Static Composition Helpers

| Static Method | Signature | Behavior |
|---|---|---|
| `Combine` | `[[nodiscard]] static Delegate Combine(Delegate a, Delegate b)` | Null-safe; invokes `System.Delegate.Combine(Delegate, Delegate)` and returns combined delegate |
| `Remove` | `[[nodiscard]] static Delegate Remove(Delegate source, Delegate value)` | Null-safe; invokes `System.Delegate.Remove(Delegate, Delegate)` and returns remaining delegate (may be null if last subscriber removed) |

---

### 2. `Sx::System::MulticastDelegate` (aliased as `Sx::MulticastDelegate`)

#### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr MulticastDelegate() noexcept = default`<br>`constexpr MulticastDelegate(std::nullptr_t) noexcept` | Null handle |
| Raw VM pointer | `constexpr explicit MulticastDelegate(Il2CppObject* raw) noexcept` | Non-owning wrap of `System.MulticastDelegate` |
| From `Sx::Object` | `constexpr explicit MulticastDelegate(Sx::Object obj) noexcept` | Wraps `obj.Raw()` |
| From `Delegate` | `constexpr explicit MulticastDelegate(Delegate del) noexcept` | Downcasts `del.Raw()` |

#### Handle Access, Delegation & Invocation List

| Method / Operator | Signature | Description |
|---|---|---|
| `Raw()` / `Valid()` / `operator bool()` / `operator==` | Same as `Delegate` | Standard `ManagedHandle` interface |
| `AsDelegate()` | `[[nodiscard]] Delegate AsDelegate() const noexcept` | Upcasts to `Delegate` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` |
| `MethodPtr()` / `InvokeImpl()` / `Target()` / `GetMethod()` | Forwarded to `AsDelegate()` | Same field readers as `Delegate` |
| `InvocationList()` | `[[nodiscard]] std::vector<Delegate> InvocationList() const` | Reads internal `delegates` array (`Layout().multicastDelegate.delegates`) and returns every non-null subscriber; if single-cast (`delegates == nullptr`), returns `{ Delegate(raw_) }`; if null, returns `{}` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Auditing Every Subscriber Attached to a C# Event (`MulticastDelegate::InvocationList`)

```cpp
#include "./SxIL2CPP_v2/include.h"

void DumpEventSubscribers(Sx::Object managerObj, Sx::Field backingDelegateField) {
    // Backing field of a C# event holds a MulticastDelegate (or null if 0 subscribers)
    Sx::MulticastDelegate md = backingDelegateField.Get<Sx::MulticastDelegate>(managerObj);
    if (!md.Valid()) {
        SX_LOG_INFO("EventAudit", "No subscribers attached.");
        return;
    }

    for (const Sx::Delegate& sub : md.InvocationList()) {
        Sx::Method m      = sub.GetMethod();
        Sx::Object target = sub.Target();
        SX_LOG_INFO("EventAudit", "Target=%p Method=%s::%s Ptr=%p InvokeImpl=%p",
                    target.Raw(),
                    m.Valid() && m.DeclaringClass().Valid() ? m.DeclaringClass().FullName().c_str() : "<unknown>",
                    m.Valid() ? std::string(m.Name()).c_str() : "<unknown>",
                    sub.MethodPtr(),
                    sub.InvokeImpl());
    }
}
```

### Example 2: Combining a `ManagedCallback` with an Existing Delegate Field (and Removing It)

```cpp
void ChainCallbackIntoField(Sx::Object targetObj, Sx::Field onHitField, Sx::ManagedCallback& myCb) {
    // Read existing delegate (may be null)
    Sx::Delegate existing = onHitField.Get<Sx::Delegate>(targetObj);

    // Combine safely (works even if existing is null!)
    Sx::Delegate combined = Sx::Delegate::Combine(existing, myCb.GetDelegate());

    // Field::Set automatically invokes Sx::GcWriteField for ManagedHandles!
    onHitField.Set(targetObj, combined);

    // Later, cleanly detach only our delegate:
    Sx::Delegate current = onHitField.Get<Sx::Delegate>(targetObj);
    Sx::Delegate stripped = Sx::Delegate::Remove(current, myCb.GetDelegate());
    onHitField.Set(targetObj, stripped);
}
```

### Example 3: Directly Hooking a Delegate Target Found at Runtime

```cpp
// Find the exact compiled function behind an obfuscated button callback without scanning!
void InspectAndHookDelegate(Sx::Delegate del) {
    if (!del.Valid()) return;
    Sx::Method m = del.GetMethod();
    void* codePtr = m.Valid() ? reinterpret_cast<void*>(m.MethodPointer()) : del.MethodPtr();
    SX_LOG_INFO("RE", "Resolved callback entry: %p (target=%p)", codePtr, del.Target().Raw());
}
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **Apple `arm64e` PAC pointers**: On Apple Silicon / modern iOS (`arm64e`), `MethodPtr()` and `InvokeImpl()` may carry pointer authentication signatures. Use `SX_STRIP_PAC(ptr)` (from [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md)) when comparing or logging raw code addresses!
> - **Prefer `EventSubscription` over manual `Combine`/`Remove` for real C# events**: Events can have custom `add_`/`remove_` accessors (thread locks, side effects, or UnityEvent registration). Use [`EventSubscription::Subscribe`](Action%20Func%20&%20ManagedCallback.md) or `SubscribeUnityEvent` whenever a C# `Event` or `UnityEvent` exists; use `Delegate::Combine`/`Remove` for raw delegate fields (`public Action OnDied;`).
> - **`Delegate::Combine` allocates a new `MulticastDelegate`**: Always write the returned `Delegate` back into the target field — `Combine` does NOT mutate `a` in place (C# delegates are immutable!).

> [!TIP]
> **Reverse Engineering Tip**
> Reading `MulticastDelegate::InvocationList()` on an obfuscated game's `InputManager` or `NetworkDispatcher` event field is one of the fastest ways to discover **every handler class and `MethodInfo*` subscribed to gameplay events** — completely immune to method name obfuscation!

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Companion Note (Creating Callbacks & Event Subscriptions)**: [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Related System Types**: [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [Array & ByteArray](Array%20&%20ByteArray.md), [String & SmallCStr](String%20&%20SmallCStr.md)
- **Core & API**: [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Event](../03%20-%20API%20&%20Reflection/Event.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Class](../03%20-%20API%20&%20Reflection/Class.md), [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md)
- **Hooking & Tooling**: [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md), [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md), [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md)
- **Concepts**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
