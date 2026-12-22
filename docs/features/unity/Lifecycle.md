# Lifecycle

`Sx::Unity::Lifecycle` hooks Unity's main loop and scene events so your C++ callbacks run safely on the Unity main thread every frame—without spending any hardware breakpoint slots. Use it for per-frame updates, cache resets on scene loads, and automatically pumping `Sx::Dispatcher`.

```cpp
#include <SxIL2CPP/Unity/Lifecycle.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Lifecycle.hpp`

## Quick Examples

### 1. Start the lifecycle and run code every frame

```cpp
#include <SxIL2CPP/Unity/Lifecycle.hpp>

using namespace Sx::Unity;

Lifecycle::AttachMode mode = Lifecycle::Start();

// Keep the token alive for as long as you want callbacks to run:
Lifecycle::LifecycleToken frameTok = Lifecycle::OnFrame([](float dt) {
    // Runs on the Unity main thread every frame
});
```

### 2. Reset caches when scenes load or unload

```cpp
using namespace Sx::Unity;

auto loadTok = Lifecycle::OnSceneLoaded([](std::string_view sceneName, int loadMode) {
    // Re-find scene objects or rebuild caches
});

auto unloadTok = Lifecycle::OnSceneUnloaded([](std::string_view sceneName) {
    // Clear cached handles before old scene objects are destroyed
});
```

### 3. Physics tick, late update, or manual pumping in tests

```cpp
using namespace Sx::Unity;

auto fixedTok = Lifecycle::OnFixedUpdate([](float dt) {
    // Runs during Unity's FixedUpdate phase
});

// If running in unit tests or stripped builds without engine hooks:
if (Lifecycle::ActiveMode() == Lifecycle::AttachMode::Manual) {
    Lifecycle::NotifyManualFrame(0.016f);
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Lifecycle::Start(opts)` | Attaches to Unity's main loop (returns the chosen `AttachMode`). |
| `Lifecycle::Stop()` | Detaches from Unity's loop and stops firing callbacks. |
| `Lifecycle::IsRunning()` / `ActiveMode()` | Checks if lifecycle is active and which attach tier is running. |
| `Lifecycle::AttachModeName(mode)` | Returns a readable string for an `AttachMode` value. |
| `Lifecycle::OnFrame(fn)` | Subscribes a lambda or function pointer to run every frame. |
| `Lifecycle::OnFixedUpdate(fn)` | Subscribes to Unity's fixed-step physics update (adds PlayerLoop hook only when used). |
| `Lifecycle::OnLateUpdate(fn)` | Subscribes to Unity's late update pass (adds PlayerLoop hook only when used). |
| `Lifecycle::OnBeforeRender(fn)` | Subscribes to `Application.onBeforeRender` before rendering. |
| `Lifecycle::OnSceneLoaded(fn)` | Subscribes to scene load notifications `(sceneName, loadMode)` or `(sceneName)`. |
| `Lifecycle::OnSceneUnloaded(fn)` | Subscribes to scene unload notifications `(sceneName)`. |
| `Lifecycle::NotifyManualFrame(dt)` | Manually pumps `Sx::Dispatcher::Tick()` and `OnFrame` callbacks in `Manual` mode. |
| `LifecycleToken::Reset()` | Unsubscribes early (also called automatically when the token is destroyed). |

## Good to Know

- Always store the returned `LifecycleToken`. If you discard it, the temporary token is destroyed right away and your callback immediately unsubscribes.
- `Lifecycle::Start()` uses zero hardware breakpoint slots (it prefers a `VTableHook` on `UnitySynchronizationContext.ExecuteTasks`, falling back to `BeforeRenderEvent` or `Manual`), keeping all 6 slots free on non-jailbroken iOS.
- `Start()` automatically drains `Sx::Dispatcher::Tick(opts.dispatchBudgetPerFrame)` on the Unity main thread each frame (default `64` tasks per frame).

## See Also

- [UnityDispatcher](../core/UnityDispatcher.md) — Queuing work from background threads onto the main thread
- [Coroutine](Coroutine.md) — C++20 frame-paced coroutines driven by `Lifecycle::OnFrame`
- [VTableHook](../hooking/VTableHook.md) — Zero-slot pointer hooking used under the hood
- [Back to All Features](../../APIReference.md)
