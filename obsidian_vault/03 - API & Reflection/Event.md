---
title: Event
tags:
  - api
  - reflection
  - event
  - delegates
  - il2cpp
aliases:
  - Sx::Event
  - EventInfo
layer: api
header: include/SxIL2CPP/API/Event.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Event`

## Plain-English Overview

`Sx::Event` wraps IL2CPP's `const EventInfo*`, representing a C# `event` declaration (such as `SceneManager.sceneLoaded`, `Application.quitting`, or a game's `Player.OnDeath`). Every C# event exposes up to three backing [Method](Method.md)s: an `Adder` (`add_<Name>`), a `Remover` (`remove_<Name>`), and an optional `Raiser` (`raise_<Name>`).

**Important IL2CPP ABI nuance (`src/API/Event.cpp`)**: Unlike fields, methods, and properties, IL2CPP does **not** export `il2cpp_event_get_*` C API functions! Instead, `Sx::Event` reads the stable IL2CPP `EventInfo` struct layout directly via a `.cpp`-private `EventView` (`name`, `type`, `parent`, `add`, `remove`, `raise`, `token` — compile-time checked with `static_assert(offsetof(EventView, add) == 3 * sizeof(void*))`). This works identically across Windows, Linux, Android, and iOS with zero export overhead.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Event.hpp"  // Direct header (also includes Method.hpp)
#include "./SxIL2CPP_v2/api.h"             // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"         // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const EventInfo*` |
| **Layout** | `sizeof(Sx::Event) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM `const EventInfo*` |
| **Subscription Safety** | `Subscribe` and `Unsubscribe` invoke `Adder()` / `Remover()` via `Method::TryRuntimeInvoke<void>` and return `bool` (`true` iff no exception occurred). |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Event() noexcept = default` | Constructs an invalid/null `Event` handle. |
| `constexpr explicit Event(const EventInfo* raw) noexcept` | Wraps a raw `const EventInfo*`. |
| `[[nodiscard]] constexpr const EventInfo* Raw() const noexcept` | Returns the underlying `const EventInfo*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Event&) const noexcept = default` | Pointer equality comparison. |

### Metadata & Backing Methods

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Event name (`EventView::name`), zero-copy view. |
| `[[nodiscard]] Sx::Type GetType() const noexcept` | Delegate [Type](Type.md) of the event (`EventView::type`), e.g. `System.Action<Player>`. |
| `[[nodiscard]] Sx::Type Type() const noexcept` | Alias for `GetType()`. |
| `[[nodiscard]] Sx::Class Parent() const noexcept` | Declaring [Class](Class.md) (`EventView::parent`). |
| `[[nodiscard]] Method Adder() const noexcept` | The `add_<Name>` [Method](Method.md) (`EventView::add`). |
| `[[nodiscard]] Method Remover() const noexcept` | The `remove_<Name>` [Method](Method.md) (`EventView::remove`). |
| `[[nodiscard]] Method Raiser() const noexcept` | The `raise_<Name>` [Method](Method.md) (`EventView::raise`), or invalid (C# compilers normally emit `null` for `raise` and invoke the backing multicast delegate field directly). |

### Subscription Helpers

| Signature | Description |
| --- | --- |
| `bool Subscribe(Object instance, Object delegate) const` | Calls `Adder().TryRuntimeInvoke<void>(instance, delegate).Ok()`. Returns `false` if `!Adder().Valid()`, `!delegate.Valid()`, or if `add_<Name>` throws. Pass `Sx::Object{}` for `instance` on static events. |
| `bool Unsubscribe(Object instance, Object delegate) const` | Calls `Remover().TryRuntimeInvoke<void>(instance, delegate).Ok()`. Returns `false` if `!Remover().Valid()`, `!delegate.Valid()`, or if `remove_<Name>` throws. |

---

## Real-World Game RE & Modding Examples

### 1. Subscribing a Native C++ Callback to a Managed C# Event

Pair `Sx::Event` with [Sx::ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) (or `Sx::EventSubscription` for RAII auto-unsubscribe):

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cstdio>

void AttachDeathListener(Sx::Object matchController) {
    Sx::Class ctrlCls = matchController.GetClass();
    Sx::Event onDeath = ctrlCls.Event("OnPlayerDied");
    if (!onDeath) return;

    // Inspect delegate type & create a native-backed managed delegate:
    Sx::Class delegateCls = onDeath.GetType().GetClass();
    auto cb = Sx::ManagedCallback::Create(delegateCls, [](Sx::Object victim) {
        std::printf("Player died: %p\n", static_cast<void*>(victim.Raw()));
    });

    if (onDeath.Subscribe(matchController, cb.GetDelegate())) {
        // Keep `cb` alive (and unsubscribe via onDeath.Unsubscribe(...) before unloading!)
    }
}
```

### 2. Discovering All Events on a Class (Including Backing Delegate Fields)

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void DumpEvents(Sx::Class cls) {
    for (const Sx::Event& ev : cls.Events()) {
        std::printf("event %s %.*s (add=%s, remove=%s, raise=%s)\n",
                    ev.GetType().FullName().c_str(),
                    static_cast<int>(ev.Name().size()), ev.Name().data(),
                    ev.Adder() ? "yes" : "no",
                    ev.Remover() ? "yes" : "no",
                    ev.Raiser() ? "yes" : "no");
    }
}
```

---

## Gotchas & Best Practices

> [!NOTE]
> **`Raiser()` Is Almost Always Null in C#-Compiled Assemblies**
> The C# compiler (`csc` / Roslyn) does not populate `EventInfo::raise` by default — instead, C# classes invoke the compiler-generated private backing field of the same name (`cls.Field(ev.Name())`) as a `MulticastDelegate`. To trigger a C# event manually, read that backing field as a [Sx::MulticastDelegate](../04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) and invoke it, or call the class's `On<EventName>(...)` helper method.

> [!WARNING]
> **Always Unsubscribe Before Unloading Your Mod DLL/Dylib**
> If you subscribe a native callback via [ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) and unload your mod without calling `Event::Unsubscribe(...)`, the game will jump into unmapped memory the next time the event fires! Prefer `Sx::EventSubscription` from [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) for automatic RAII unsubscription.

> [!TIP]
> **Static Events Use a Null `Sx::Object{}` Instance**
> When calling `Subscribe` / `Unsubscribe` on a `static event` (such as `SceneManager.sceneLoaded`), pass `Sx::Object{}` as the first parameter (`ev.Subscribe(Sx::Object{}, delegate)`).

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Neighbors**: [Class](Class.md) · [Method](Method.md) · [Type](Type.md) · [Object](Object.md)
- **Delegates & Callbacks**: [Delegate & MulticastDelegate](../04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) · [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md)
- **Unity Lifecycle Events**: [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Unity Services](../05%20-%20Unity%20Engine/Unity%20Services.md)
- **Tooling**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md)
