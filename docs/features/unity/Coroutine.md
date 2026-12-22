# Coroutines (`Coro<T>`)

`Coroutine.hpp` adds opt-in C++20 coroutines (`Sx::Unity::Coro<T>`) stepped frame-by-frame by `Lifecycle::OnFrame`, plus a helper to start C# `IEnumerator` coroutines. Use it to write timed sequences, wait for game state without blocking the main thread, and auto-cancel work when a Unity object is destroyed.

```cpp
// Opt-in feature (off by default): enable via CMake -DSX_ENABLE_COROUTINES=ON or config.h
#define SX_ENABLE_COROUTINES 1
#include <SxIL2CPP/Unity/Coroutine.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Coroutine.hpp`

## Quick Examples

### 1. Run a timed sequence bound to a Unity object

```cpp
#include <SxIL2CPP/Unity/Coroutine.hpp>

using namespace Sx::Unity;

Coro<> FadeAndMove(GameObject target) {
    co_await BoundTo(target); // auto-cancels if target is destroyed
    co_await WaitSeconds(1.5f);
    target.GetTransform().SetPosition({0.0f, 5.0f, 0.0f});
    co_await NextFrame();
}

// Launch (Lifecycle::Start() must be active):
CoroHandle handle = StartCoroutine(FadeAndMove(player));
```

### 2. Wait for a condition and `co_await` a child coroutine

```cpp
using namespace Sx::Unity;

Coro<int> WaitForCoins() {
    co_await WaitUntil([] { return GameObject::Find("Coin").IsAlive(); });
    co_return 100;
}

Coro<> RewardLoop() {
    int coins = co_await WaitForCoins();
    co_await WaitFrames(10);
}
```

### 3. Start a C# `IEnumerator` coroutine on a `Behaviour`

```cpp
// If you already hold a managed MonoBehaviour and IEnumerator object:
Sx::Object managedCoro = Sx::Unity::StartManagedCoroutine(monoBehaviour, ienumeratorObj);
```

## Key APIs

| API | What it does |
| --- | --- |
| `Coro<T>` (default `Coro<void>`) | Move-only C++20 coroutine task (`Start()`, `Cancel()`, `Detach()`, `Result()`, `TryGetResult()`). |
| `StartCoroutine(Coro<T>&&)` | Starts a coroutine on `Lifecycle::OnFrame` and returns a `CoroHandle`. |
| `CoroHandle` | Move-only RAII handle (`Cancel()`, `Detach()`, `Status()`, `IsRunning()`, `IsDone()`). |
| `NextFrame()` / `WaitFrames(n)` | Suspends the coroutine for 1 frame or `n` frames. |
| `WaitSeconds(seconds)` | Suspends until `seconds` of frame delta time have passed. |
| `WaitUntil(pred)` / `WaitWhile(pred)` | Suspends until a lambda or function pointer returns `true` (or `false`). |
| `BoundTo(unityObj)` | Binds the coroutine to a Unity handle; auto-cancels if the object dies. |
| `CancelAllCoroutines()` / `ActiveCoroutineCount()` | Cancels every active C++ coroutine or returns the running count. |
| `StartManagedCoroutine(owner, ienum)` | Calls Unity's `MonoBehaviour.StartCoroutine(IEnumerator)`. |

## Good to Know

- `SX_ENABLE_COROUTINES` defaults to `0` (compiles to empty stubs with zero `<coroutine>` overhead). Enable it with `-DSX_ENABLE_COROUTINES=ON` or `#define SX_ENABLE_COROUTINES 1` before including SxIL2CPP.
- Call `Lifecycle::Start()` before launching coroutines—they resume on `Lifecycle::OnFrame` on the Unity main thread (and can also `co_await` `Sx::System::AsyncOperation` or `Sx::System::Task<T>`).
- Destroying a `CoroHandle` cancels the coroutine immediately. Call `handle.Detach()` if you want it to run to completion on its own (still auto-canceled on `BoundTo` death or `Sx::Shutdown()`).

## See Also

- [Lifecycle](Lifecycle.md) — Frame loop that steps `Coro<T>`
- [UnityObject](UnityObject.md) — Alive checking used by `BoundTo()`
- [ModernTypes](../system/ModernTypes.md) — `AsyncOperation` and `Task<T>` awaitables
- [Back to All Features](../../APIReference.md)
