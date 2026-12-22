# Sx::Event

`Sx::Event` is a lightweight handle wrapping `const EventInfo*`, representing a C# `event` member on a managed class. It is mainly used to inspect an event's delegate type and accessor methods (`add_*`, `remove_*`, `raise_*`) and to subscribe or unsubscribe managed delegates at runtime.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Event.hpp"`) · Header: `include/SxIL2CPP/API/Event.hpp`

## Quick Examples

### 1. Subscribe and unsubscribe a delegate on an instance event

```cpp
Sx::Class playerCls = Sx::Image::AssemblyCSharp().Class("Game.Player");
Sx::Event onDeath   = playerCls.Event("OnDeath");

if (onDeath && handlerDelegate) {
    bool added = onDeath.Subscribe(playerObj, handlerDelegate);
    // ... later, before unloading or destroying the handler:
    if (added) {
        onDeath.Unsubscribe(playerObj, handlerDelegate);
    }
}
```

### 2. Subscribe to a static C# event

```cpp
Sx::Class sceneMgr    = Sx::Image::UnityCore().GetClass("UnityEngine.SceneManagement", "SceneManager");
Sx::Event sceneLoaded = sceneMgr.Event("sceneLoaded");

if (sceneLoaded && loadedDelegate) {
    // Pass an empty Sx::Object{} as `instance` for static events
    sceneLoaded.Subscribe(Sx::Object{}, loadedDelegate);
}
```

### 3. Inspect an event's delegate type and accessor methods

```cpp
Sx::Event ev = playerCls.Event("OnDamaged");
if (ev) {
    SX_LOG_INFO("Event", "%.*s : %s (add=%d, remove=%d, raise=%d)",
                (int)ev.Name().size(), ev.Name().data(),
                ev.GetType().FullName().c_str(),
                ev.Adder().Valid(), ev.Remover().Valid(), ev.Raiser().Valid());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Valid()` / `operator bool()` / `Raw()` | Checks if the handle is non-null or returns `const EventInfo*` |
| `Name()` / `GetType()` (`Type()`) / `Parent()` | Returns event name, delegate `Sx::Type`, and declaring `Sx::Class` |
| `Adder()` / `Remover()` / `Raiser()` | Returns the `add_*`, `remove_*`, and optional `raise_*` `Sx::Method` handles |
| `Subscribe(instance, delegate)` | Invokes `Adder()` safely and returns `true` on success |
| `Unsubscribe(instance, delegate)` | Invokes `Remover()` safely and returns `true` on success |

## Good to Know

- Pass an empty `Sx::Object{}` as `instance` when subscribing to or unsubscribing from a **static** event.
- `Raiser()` is usually invalid because standard C# `event` declarations only compile `add_*` and `remove_*` methods.
- Keep subscribed delegates rooted in GC memory and always call `Unsubscribe()` before unloading your mod; for automatic cleanup, pair with `Sx::System::EventSubscription`.

## See Also

- [Sx::Class](Class.md) — Looking up events with `Class::Event()` and `Class::Events()`
- [Sx::Method](Method.md) — Calling or hooking `Adder()` and `Remover()` directly
- [Delegate](../system/Delegate.md) — Working with C# delegates and `EventSubscription`
- [ManagedCallback](../system/ManagedCallback.md) — Creating managed delegates backed by C++ functions
- [Back to All Features](../../APIReference.md)
