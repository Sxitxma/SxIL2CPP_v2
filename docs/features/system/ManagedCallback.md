# Sx::ManagedCallback & EventSubscription

`Sx::ManagedCallback` turns a C++20 lambda, function pointer, or existing `Sx::Method` into a real managed C# delegate (`Action`, `Func`, `UnityAction`, or any custom delegate) with zero runtime JIT. `Sx::EventSubscription` is an RAII handle mainly used to subscribe that callback to C# events or Unity UI `UnityEvent`s and automatically unsubscribe on cleanup.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Delegate.hpp`

## Quick Examples

### 1. Bind a capturing C++ lambda to a C# `Event` (`CreateAction` + `EventSubscription`)

```cpp
int totalDamage = 0;

// Capturing lambdas work on every platform — no JIT (iOS W^X & arm64e PAC safe)
auto cb = Sx::ManagedCallback::CreateAction<int32_t>([&totalDamage](int32_t dmg) {
    totalDamage += dmg;
});

Sx::Event onDamage = playerClass.Event("OnDamage");
auto sub = Sx::EventSubscription::Subscribe(onDamage, playerObj, std::move(cb));
// For static C# events, omit the instance: EventSubscription::Subscribe(staticEv, std::move(cb))
// Automatically unsubscribes when `sub` goes out of scope!
```

### 2. Pass a C++ lambda as `System.Func<T..., Ret>`

```cpp
// Template order is <ReturnType, ArgTypes...> (unlike C#'s Func<Arg..., Ret>)
auto filter = Sx::ManagedCallback::CreateFunc<bool, Sx::String>([](Sx::String name) {
    return name.Valid() && !name.Empty();
});

// Pass cb.GetDelegate() (or cb.Raw()) into a C# method expecting Func<string, bool>
findWhereMethod.Invoke<Sx::Object>(inventoryObj, filter.GetDelegate());
```

### 3. Subscribe a `UnityAction` to a Unity UI `Button.onClick`

```cpp
Sx::Object onClick = buttonObj.Prop<Sx::Object>("onClick"); // UnityEngine.UI.Button.ButtonClickedEvent
auto onBtn = Sx::ManagedCallback::CreateUnityAction([] {
    SX_LOG_INFO("UI", "Button clicked!");
});

// Calls AddListener now, and RemoveListener automatically when `uiSub` is destroyed
auto uiSub = Sx::EventSubscription::SubscribeUnityEvent(onClick, std::move(onBtn));
```

### 4. Create a custom game delegate (`CreateClosure` / `CreateFromMethod`)

```cpp
Sx::Class customDelCls = Sx::Image::AssemblyCSharp().GetClass("Game", "DamageFilter");

// Bind a C++ lambda to any custom C# delegate type
auto customCb = Sx::ManagedCallback::CreateClosure<float, Sx::Object, float>(
    customDelCls,
    [](Sx::Object attacker, float dmg) { return attacker.Valid() ? dmg * 0.5f : dmg; }
);

// Or wrap an existing managed Sx::Method into a delegate
auto fromMtd = Sx::ManagedCallback::CreateFromMethod(customDelCls, existingMethod, targetObj);
```

## Key APIs

| API | What it does |
|---|---|
| `ManagedCallback::CreateAction<Args...>(fn)` | Builds a `System.Action` / `Action<Args...>` delegate from a C++ callable (also accepts explicit `Sx::Class` or raw `void*`). |
| `ManagedCallback::CreateFunc<Ret, Args...>(fn)` | Builds a `System.Func<Args..., Ret>` delegate (`Ret` comes first in C++ template args). |
| `ManagedCallback::CreateUnityAction<Args...>(fn)` | Builds a `UnityEngine.Events.UnityAction` / `UnityAction<Args...>` delegate. |
| `ManagedCallback::CreateClosure<Ret, Args...>(cls, fn)` | Binds a capturing C++ callable to any custom C# delegate `Sx::Class`. |
| `ManagedCallback::CreateFromMethod(cls, mtd, target)` | Wraps an existing `Sx::Method` (with optional target) into a managed delegate. |
| `ManagedCallback::GetDelegate()` / `Raw()` / `Reset()` | Gets `Sx::Delegate` or `Il2CppObject*`, or safely disables and retires the callback. |
| `EventSubscription::Subscribe(ev, [inst,] cb)` | Subscribes to an instance or static `Sx::Event` and unsubscribes automatically on destruction. |
| `EventSubscription::SubscribeUnityEvent(ue, cb)` | Subscribes to any `UnityEvent` via `AddListener` / `RemoveListener`. |
| `EventSubscription::Unsubscribe()` / `Active()` | Manually unsubscribes early or checks if the subscription is still active. |

## Good to Know

- Both `ManagedCallback` and `EventSubscription` are move-only RAII owners — keep them alive as long as C# should call your lambda.
- Destroying or calling `Reset()` on a `ManagedCallback` safely disables future calls so even if C# kept a copy of the delegate, it will never crash or jump to freed memory.
- Remember to destroy or `Reset()` any global `ManagedCallback` / `EventSubscription` before or during `Sx::Shutdown()`.

## See Also

- [`Sx::Delegate` & `MulticastDelegate`](Delegate.md)
- [`Sx::Event`](../api/Event.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [`Sx::Method`](../api/Method.md)
- [Back to All Features](../../APIReference.md)
