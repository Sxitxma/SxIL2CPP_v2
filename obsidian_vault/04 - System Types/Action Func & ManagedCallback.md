---
title: Action Func & ManagedCallback
tags:
  - system
  - delegate
  - action
  - func
  - unityaction
  - callback
  - zero-jit
aliases:
  - ManagedCallback
  - EventSubscription
  - Action
  - Func
  - UnityAction
  - Sx::ManagedCallback
  - Sx::EventSubscription
layer: system
header: include/SxIL2CPP/System/Delegate.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Action`, `Func`, `UnityAction`, `ManagedCallback` & `EventSubscription`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::ManagedCallback` and `Sx::System::EventSubscription` (aliased as `Sx::ManagedCallback` and `Sx::EventSubscription` in `include.h`) let you turn **any C++20 stateful capturing lambda, stateless function pointer, or existing `Sx::Method`** into a real managed `System.Action<...>`, `System.Func<..., Ret>`, `UnityEngine.Events.UnityAction<...>`, or custom `System.Delegate` — with **ZERO runtime JIT** (100% Apple W^X and `arm64e` PAC safe!) and **automatic RAII unsubscription**.
>
> Because it never allocates RWX memory, `ManagedCallback` works identically on Windows, Linux, Android, and **Non-Jailbroken iOS** — and does not consume a single slot of the [6-hook hardware breakpoint budget](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)!

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Zero-JIT Closure Architecture (100% W^X & `arm64e` PAC Safe)**:
>   - `ManagedCallback` fabricates a heap-allocated `ClosureMethodBlock` whose offset `0` is a dynamically sized copy of the delegate's `Invoke` `MethodInfo` (`std::clamp(Layout().methodInfoSize, 8*sizeof(void*), 128)`, read safely via `Platform::SafeMem::ReadNoFault` — never faulting across page boundaries!).
>   - Immediately following the `MethodInfo` bytes sits `Detail::ClosureState` (`state`, `destroy`, `atomic<uint32_t> activeCalls`, `atomic<bool> alive`, `atomic<bool> stateClaimed`).
>   - Each C++ lambda instantiation compiles normal static C++ trampolines, splitting `methodPtrTrampoline` (`ClosureTrampolineModern` when `!Layout().staticMethodHasDummyThis` vs `ClosureTrampolineDummyThis` on Unity `<2021.2`) from `invokeImplTrampoline` (**always** `ClosureTrampolineDummyThis` with leading `void*`, matching C# `Delegate::Invoke`'s `this->invoke_impl(this->method_code, args..., this->method)` ABI on Unity 2021.2+/Unity 6!), while populating `Layout().delegate.methodCode`.
>   - When IL2CPP invokes the delegate, it passes the fabricated `const MethodInfo*` as the hidden trailing ABI parameter; the trampoline recovers `ClosureMethodHeader*` from `method` with **zero runtime code generation**, signs pointers with `SX_SIGN_PAC_FN`, unmarshals any `Sx::ManagedHandle` arguments automatically, catches all C++ exceptions (`catch (...)`), and marshals the return value back!
> - **Atomic Tombstoning + Deferred Retirement Pool (Zero UAF / Zero Null-Jump)**:
>   - Calling `Reset()` (or destroying `ManagedCallback`) atomically sets `alive = false` first (for stateless callbacks, also patches `methodPointer`/`virtualMethodPointer`/`method_ptr`/`invoke_impl` to `NoOpTrampoline`, which returns `0` cleanly).
>   - If another thread is inside the trampoline (`activeCalls > 0`), the exiting `ClosureCallGuard` destroys the captured functor state as soon as the call returns — safe even if a callback destroys its own `ManagedCallback` from inside itself!
>   - The `ClosureMethodBlock` itself is moved into `RetiredClosurePool` (freed on `Sx::Shutdown()` via `RegisterShutdownHook`) so even if managed code kept a copy of the `Delegate` after `Reset()`, invoking it safely no-ops instead of crashing or jumping to `nullptr`.
> - **GC Pinning**: `ManagedCallback` owns an `Sx::GcRoot<Il2CppObject>` (`delegateRoot_`) keeping the managed delegate alive. `EventSubscription` additionally owns `Sx::GcRoot<Il2CppObject>` (`targetRoot_`) for the instance target / `UnityEvent` object, unsubscribes **before** tombstoning the delegate (so `Delegate.Equals` / `UnityEvent.RemoveListener` still match!), and checks `Sx::IsInitialized()` so teardown during process exit never crashes.

---

## Complete Class, Factory & Method Reference

### 1. `Sx::System::ManagedCallback` (aliased as `Sx::ManagedCallback`)

Move-only RAII owner (copy constructor and copy assignment are deleted).

#### Type-Erased & Method Factories

| Factory | Signature | Use Case |
|---|---|---|
| `Create` | `[[nodiscard]] static ManagedCallback Create(Sx::Class delegateClass, void* nativeCallback, Il2CppObject* target = nullptr, std::string_view name = "SxManagedCallback")` | Low-level stateless binding from a raw IL2CPP-ABI function pointer |
| `CreateFromMethod` (raw) | `[[nodiscard]] static ManagedCallback CreateFromMethod(Sx::Class delegateClass, Sx::Method method, Il2CppObject* target = nullptr)` | Binds a delegate to an existing managed `Sx::Method` (clones `MethodInfo` safely via `ReadNoFault`) |
| `CreateFromMethod` (`Object`) | `[[nodiscard]] static ManagedCallback CreateFromMethod(Sx::Class delegateClass, Sx::Method method, Sx::Object target)` | Convenience overload taking `Sx::Object` |
| `CreateClosure` | `template <typename Ret, typename... Args, typename Functor>`<br>`[[nodiscard]] static ManagedCallback CreateClosure(Sx::Class delegateClass, Functor&& fn, std::string_view name = "SxManagedClosure")` | Zero-JIT stateful C++20 lambda for **any** custom delegate `Sx::Class` (e.g., `Comparison<T>`, `Predicate<T>`, game-specific `delegate bool DamageFilter(Unit u, float dmg)`) |

#### `System.Action` / `System.Action<Args...>` Factories

Resolves `System.Action` (0 args) or inflates ``System.Action`N<Args...>`` via `ToIl2CppClass<Args>()...` (see [TypeMap](TypeMap.md)).

| Overload | Signature | Behavior |
|---|---|---|
| Auto-resolved lambda | `template <typename... Args, typename Functor>`<br>`static ManagedCallback CreateAction(Functor&& fn, std::string_view name = "SxManagedAction")` | Resolves `Action` / `Action<Args...>` automatically and binds stateful/stateless callable |
| Explicit class lambda | `template <typename... Args, typename Functor>`<br>`static ManagedCallback CreateAction(Sx::Class delegateClass, Functor&& fn, std::string_view name = "SxManagedAction")` | Binds `void(Args...)` callable to an explicit Action-like delegate `Sx::Class` (ideal for obfuscated/custom delegates!) |
| Stateless raw pointer | `template <typename... Args>`<br>`static ManagedCallback CreateAction(void* nativeCallback, Il2CppObject* target = nullptr, std::string_view name = "SxManagedAction")` | Resolves `Action<Args...>` and binds raw IL2CPP-ABI function pointer |

#### `System.Func<Args..., Ret>` Factories

> [!IMPORTANT]
> **C++ vs C# Template Argument Order for `CreateFunc`!**
> In C++, `CreateFunc<Ret, Args...>` puts **`Ret` FIRST** (matching `CreateClosure<Ret, Args...>` and natural C++ signature style), while internally `Detail::ResolveFuncClass` places `Ret` **LAST** when inflating C#'s `System.Func<T1, ..., TResult>`!
> Example: C# `Func<string, int, bool>` → `ManagedCallback::CreateFunc<bool, Sx::String, int32_t>([](Sx::String s, int32_t n) -> bool { ... })`.

| Overload | Signature | Behavior |
|---|---|---|
| Auto-resolved lambda | `template <typename Ret, typename... Args, typename Functor>`<br>`static ManagedCallback CreateFunc(Functor&& fn, std::string_view name = "SxManagedFunc")` | Inflates `System.Func<Args..., Ret>` and binds stateful/stateless callable |
| Explicit class lambda | `template <typename Ret, typename... Args, typename Functor>`<br>`static ManagedCallback CreateFunc(Sx::Class delegateClass, Functor&& fn, std::string_view name = "SxManagedFunc")` | Binds `Ret(Args...)` callable to an explicit Func-like delegate `Sx::Class` |
| Stateless raw pointer | `template <typename Ret, typename... Args>`<br>`static ManagedCallback CreateFunc(void* nativeCallback, Il2CppObject* target = nullptr, std::string_view name = "SxManagedFunc")` | Inflates `System.Func<Args..., Ret>` and binds raw IL2CPP-ABI pointer |

#### `UnityEngine.Events.UnityAction` / `UnityAction<Args...>` Factories

Resolves `UnityEngine.Events.UnityAction` (0 args) or inflates ``UnityAction`N<Args...>`` from `UnityCore` (or all images).

| Overload | Signature | Behavior |
|---|---|---|
| Auto-resolved lambda | `template <typename... Args, typename Functor>`<br>`static ManagedCallback CreateUnityAction(Functor&& fn, std::string_view name = "SxUnityAction")` | Inflates `UnityAction` / `UnityAction<Args...>` and binds stateful/stateless callable |
| Explicit class lambda | `template <typename... Args, typename Functor>`<br>`static ManagedCallback CreateUnityAction(Sx::Class delegateClass, Functor&& fn, std::string_view name = "SxUnityAction")` | Binds `void(Args...)` callable to an explicit UnityAction-like `Sx::Class` |
| Stateless raw pointer | `template <typename... Args>`<br>`static ManagedCallback CreateUnityAction(void* nativeCallback, Il2CppObject* target = nullptr, std::string_view name = "SxUnityAction")` | Inflates `UnityAction<Args...>` and binds raw IL2CPP-ABI pointer |

#### Instance Methods on `ManagedCallback`

| Method | Signature | Description |
|---|---|---|
| `GetDelegate()` | `[[nodiscard]] Delegate GetDelegate() const noexcept` | Returns non-owning [`Delegate`](Delegate%20&%20MulticastDelegate.md) handle |
| `Raw()` | `[[nodiscard]] Il2CppObject* Raw() const noexcept` | Returns raw `Il2CppObject*` of the rooted delegate |
| `Valid()` / `operator bool()` | `[[nodiscard]] bool Valid() const noexcept` | `delegateRoot_.Get() != nullptr` |
| `Reset()` | `void Reset() noexcept` | Atomically tombstones closure, patches stateless pointers to `NoOpTrampoline`, clears `delegateRoot_`, destroys state (or defers to active call), and retires block |

---

### 2. `Sx::System::EventSubscription` (aliased as `Sx::EventSubscription`)

Move-only RAII subscription handle (copy constructor and copy assignment are deleted).

| Member | Signature | Behavior |
|---|---|---|
| `Subscribe` (instance/static) | `[[nodiscard]] static EventSubscription Subscribe(Sx::Event ev, Sx::Object instance, ManagedCallback cb)` | Calls `ev.Subscribe(instance, cb.GetDelegate().AsObject())`; pins `instance` (if valid) in `targetRoot_` and takes ownership of `cb` |
| `Subscribe` (static shortcut) | `[[nodiscard]] static EventSubscription Subscribe(Sx::Event ev, ManagedCallback cb)` | Calls `Subscribe(ev, Sx::Object{}, std::move(cb))` |
| `SubscribeUnityEvent` | `[[nodiscard]] static EventSubscription SubscribeUnityEvent(Sx::Object unityEvent, ManagedCallback cb)` | Resolves `AddListener(1)` / `RemoveListener(1)` (including inherited) on `unityEvent`, invokes `AddListener`, roots `unityEvent` in `targetRoot_`, and takes ownership of `cb` |
| `Unsubscribe()` | `void Unsubscribe() noexcept` | If active & `Sx::IsInitialized()`, calls `ev.Unsubscribe(...)` or `RemoveListener(...)`, then calls `callback.Reset()` and `targetRoot.Reset()` |
| `Reset()` | `void Reset() noexcept` | Alias for `Unsubscribe()` |
| `Active()` / `Valid()` / `operator bool()` | `[[nodiscard]] bool Active() const noexcept` | `true` while subscribed |
| `GetDelegate()` | `[[nodiscard]] Delegate GetDelegate() const noexcept` | Returns underlying `Delegate` handle |

---

## Automatic Parameter & Return Marshaling Across Every System Type

`Detail::ClosureAbiType<T>`, `UnmarshalClosureArg`, and `MarshalClosureReturn` let your C++20 lambda parameters and return types use **any System type directly**:

| C++ Lambda Parameter / Return Type | Underlying IL2CPP ABI Type | How `ManagedCallback` Marshals It |
|---|---|---|
| `Sx::String` | `Il2CppString*` | Automatic `FromRawHandle<String>` / `.Raw()` |
| `Sx::Array<T>` / `Sx::ByteArray` | `Il2CppArray*` | Automatic `FromRawHandle<Array<T>>` / `.Raw()` |
| `Sx::List<T>`, `Sx::Dictionary<K,V>`, `Sx::HashSet<T>`, `Sx::Queue<T>`, `Sx::Stack<T>` | `Il2CppObject*` | Automatic `FromRawHandle` / `.Raw()` |
| `Sx::Object`, `Sx::Delegate`, `Sx::Task<T>`, `Sx::AsyncOperation`, `Sx::Unity::*` | `Il2CppObject*` | Automatic `FromRawHandle` / `.Raw()` |
| Primitives (`bool`, `int32_t`, `float`, `double`, pointers) & Value Structs (`Vector3`, `Quaternion`, `DateTime`, `Guid`, `Decimal`, `ValueTuple`, `NativeArray`, custom `TypeMapTraits` structs) | Passed directly by value | Zero-overhead static ABI pass-through |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Subscribing to C# `Action<T>` Events, `Func<T, R>` Filters & `UnityEngine.UI.Button.onClick`

```cpp
#include "./SxIL2CPP_v2/include.h"

struct CombatMod {
    float damageMultiplier = 2.0f;
    int   killCount        = 0;

    Sx::EventSubscription onKillSub;
    Sx::EventSubscription uiButtonSub;
    Sx::ManagedCallback   damageFilterCb;

    void Attach(Sx::Object gameMgr, Sx::Event onKillEvent, Sx::Object buttonOnClick, Sx::Field filterField) {
        // 1. Action<String, int32_t> -> System.Action`2<String, Int32>
        auto killCb = Sx::ManagedCallback::CreateAction<Sx::String, int32_t>(
            [this](Sx::String victimName, int32_t xp) {
                ++killCount;
                SX_LOG_INFO("Combat", "Killed %s (+%d XP, total=%d)",
                            victimName.ToSmallUtf8().c_str(), xp, killCount);
            });
        onKillSub = Sx::EventSubscription::Subscribe(onKillEvent, gameMgr, std::move(killCb));

        // 2. UnityAction -> UnityEngine.Events.UnityAction (zero-arg UI Button.onClick)
        auto btnCb = Sx::ManagedCallback::CreateUnityAction([this] {
            damageMultiplier = (damageMultiplier > 1.5f) ? 1.0f : 2.0f;
            SX_LOG_INFO("UI", "Damage multiplier toggled to %.1fx", damageMultiplier);
        });
        uiButtonSub = Sx::EventSubscription::SubscribeUnityEvent(buttonOnClick, std::move(btnCb));

        // 3. Func<float, float> (C++ template order: <Ret, Args...>)
        damageFilterCb = Sx::ManagedCallback::CreateFunc<float, float>(
            [this](float incomingDmg) -> float {
                return incomingDmg * damageMultiplier;
            });
        filterField.Set(gameMgr, damageFilterCb.GetDelegate());
    }

    // Destructor automatically unsubscribes onKillSub & uiButtonSub and tombstones damageFilterCb!
};
```

### Example 2: Binding a Custom Game Delegate Class & Existing Managed Method

```cpp
// Custom game delegate: `public delegate bool PacketValidator(string channel, byte[] data);`
Sx::Class validatorCls = Sx::Image::Find("Assembly-CSharp.dll").GetClass("Net", "PacketValidator");

auto validatorCb = Sx::ManagedCallback::CreateClosure<bool, Sx::String, Sx::ByteArray>(
    validatorCls,
    [](Sx::String channel, Sx::ByteArray data) -> bool {
        if (channel == "AntiCheat") {
            return false; // Drop packet!
        }
        return data.Length() > 0;
    },
    "ModPacketValidator");

// Or wrap an existing managed method as a delegate without writing any native code:
Sx::ManagedCallback methodDel = Sx::ManagedCallback::CreateFromMethod(actionCls, existingMethod, targetObj);
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **Keep the `ManagedCallback` (or `EventSubscription`) alive!** If a `ManagedCallback` local variable goes out of scope right after you pass `cb.GetDelegate()` into a game field, its destructor tombstones the closure immediately — future invocations will silently no-op instead of running your lambda. Store `ManagedCallback` / `EventSubscription` as a member or in a mod lifetime container.
> - **`CreateFunc<Ret, Args...>` argument order**: Always put the **return type first** in C++ (`CreateFunc<bool, Sx::String>` = C# `Func<string, bool>`).
> - **Value-type generic AOT stripping**: `CreateAction<int32_t>` inflates ``System.Action`1<Int32>``, which succeeds if `Action<int>` exists in the game binary. For custom value-type delegates or obfuscated games, pass the exact `Sx::Class` obtained from the event's `AddMethod().ParamType(0).GetClass()` via the explicit `CreateAction(delegateCls, lambda)` / `CreateClosure<Ret, Args...>(delegateCls, lambda)` overloads!
> - **Captured references outliving the callback**: Don't capture stack locals by reference (`[&]`) inside a callback that outlives the current function. Capture by value or capture a stable `this` whose destructor destroys the `EventSubscription`/`ManagedCallback` before the referenced members.

> [!TIP]
> **Non-JB iOS & Hook-Budget Superpower**
> On Non-Jailbroken iOS (where hardware breakpoints allow only 6 concurrent detours), replacing hooks on UI buttons, scene-loaded callbacks, or game manager events with `EventSubscription::Subscribe` / `SubscribeUnityEvent` uses **0 hooks** and **0 RWX pages**! See [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) and [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md).

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Companion Handle Note**: [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md)
- **System Types That Marshal Automatically**: [TypeMap](TypeMap.md), [String & SmallCStr](String%20&%20SmallCStr.md), [Array & ByteArray](Array%20&%20ByteArray.md), [List](List.md), [Dictionary](Dictionary.md), [HashSet Queue Stack](HashSet%20Queue%20Stack.md), [ModernTypes](ModernTypes.md), [Math Suite](Math%20Suite.md)
- **Core & Platform Foundations**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md), [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md)
- **API Integration**: [Event](../03%20-%20API%20&%20Reflection/Event.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Class](../03%20-%20API%20&%20Reflection/Class.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Field](../03%20-%20API%20&%20Reflection/Field.md)
- **Concepts & Recipes**: [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
