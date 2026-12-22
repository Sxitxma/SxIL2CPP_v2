#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx::Unity::Lifecycle {

// -----------------------------------------------------------------------------
// AttachMode: Active zero-HW-slot Unity lifecycle attachment mechanism
// -----------------------------------------------------------------------------
enum class AttachMode : uint8_t {
    Detached = 0,
    ExecuteTasksVTable,
    PlayerLoop,
    BeforeRenderEvent,
    Manual,
};

[[nodiscard]] constexpr const char* AttachModeName(AttachMode mode) noexcept {
    switch (mode) {
        case AttachMode::ExecuteTasksVTable: return "ExecuteTasksVTable";
        case AttachMode::PlayerLoop:         return "PlayerLoop";
        case AttachMode::BeforeRenderEvent:  return "BeforeRenderEvent";
        case AttachMode::Manual:             return "Manual";
        case AttachMode::Detached:
        default:                             return "Detached";
    }
}

struct LifecycleOptions {
    uint32_t dispatchBudgetPerFrame = 64u;
    bool     hookScenes             = true;
};

using FrameCallback         = void (*)(float deltaTime, void* userData);
using SceneLoadedCallback   = void (*)(std::string_view sceneName, int loadMode, void* userData);
using SceneUnloadedCallback = void (*)(std::string_view sceneName, void* userData);

namespace Detail {

enum class CallbackSlot : uint8_t {
    Frame = 0,
    FixedUpdate,
    LateUpdate,
    BeforeRender,
    SceneLoaded,
    SceneUnloaded,
};

using DestroyFn = void (*)(void*) noexcept;

void UnsubscribeToken(uint64_t id) noexcept;

} // namespace Detail

// -----------------------------------------------------------------------------
// LifecycleToken: Move-only RAII subscription handle.
// Automatically unsubscribes on destruction (safe to destroy inside its own
// callback, from any thread, or after Stop() / Sx::Shutdown()).
// -----------------------------------------------------------------------------
struct LifecycleToken {
    LifecycleToken() noexcept = default;
    explicit LifecycleToken(uint64_t id) noexcept : id_(id) {}
    ~LifecycleToken() noexcept { Reset(); }

    LifecycleToken(const LifecycleToken&)            = delete;
    LifecycleToken& operator=(const LifecycleToken&) = delete;

    LifecycleToken(LifecycleToken&& other) noexcept
        : id_(std::exchange(other.id_, 0u)) {}

    LifecycleToken& operator=(LifecycleToken&& other) noexcept {
        if (this != &other) {
            Reset();
            id_ = std::exchange(other.id_, 0u);
        }
        return *this;
    }

    void Reset() noexcept {
        const uint64_t oldId = std::exchange(id_, 0u);
        if (oldId != 0u) {
            Detail::UnsubscribeToken(oldId);
        }
    }

    [[nodiscard]] uint64_t Id() const noexcept { return id_; }
    [[nodiscard]] bool     Valid() const noexcept { return id_ != 0u; }
    [[nodiscard]] explicit operator bool() const noexcept { return id_ != 0u; }

private:
    uint64_t id_ = 0u;
};

namespace Detail {

[[nodiscard]] LifecycleToken RegisterFrameCallback(CallbackSlot  slot,
                                                   FrameCallback invoke,
                                                   void*         userData,
                                                   DestroyFn     destroy);

[[nodiscard]] LifecycleToken RegisterSceneLoadedCallback(SceneLoadedCallback invoke,
                                                         void*               userData,
                                                         DestroyFn           destroy);

[[nodiscard]] LifecycleToken RegisterSceneUnloadedCallback(SceneUnloadedCallback invoke,
                                                           void*                 userData,
                                                           DestroyFn             destroy);

template <typename Fn>
[[nodiscard]] LifecycleToken RegisterFrameLambda(CallbackSlot slot, Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    if constexpr (std::is_pointer_v<Decayed>) {
        if (fn == nullptr) {
            return {};
        }
    }
    auto* box = new Decayed(std::forward<Fn>(fn));
    FrameCallback thunk = nullptr;
    if constexpr (std::is_invocable_v<Decayed&, float>) {
        thunk = +[](float dt, void* ud) {
            (*static_cast<Decayed*>(ud))(dt);
        };
    } else {
        thunk = +[](float, void* ud) {
            (*static_cast<Decayed*>(ud))();
        };
    }
    DestroyFn dtor = +[](void* ud) noexcept {
        delete static_cast<Decayed*>(ud);
    };
    return RegisterFrameCallback(slot, thunk, box, dtor);
}

template <typename Fn>
[[nodiscard]] LifecycleToken RegisterSceneLoadedLambda(Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    if constexpr (std::is_pointer_v<Decayed>) {
        if (fn == nullptr) {
            return {};
        }
    }
    auto* box = new Decayed(std::forward<Fn>(fn));
    SceneLoadedCallback thunk = nullptr;
    if constexpr (std::is_invocable_v<Decayed&, std::string_view, int>) {
        thunk = +[](std::string_view sceneName, int loadMode, void* ud) {
            (*static_cast<Decayed*>(ud))(sceneName, loadMode);
        };
    } else {
        thunk = +[](std::string_view sceneName, int, void* ud) {
            (*static_cast<Decayed*>(ud))(sceneName);
        };
    }
    DestroyFn dtor = +[](void* ud) noexcept {
        delete static_cast<Decayed*>(ud);
    };
    return RegisterSceneLoadedCallback(thunk, box, dtor);
}

template <typename Fn>
[[nodiscard]] LifecycleToken RegisterSceneUnloadedLambda(Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    if constexpr (std::is_pointer_v<Decayed>) {
        if (fn == nullptr) {
            return {};
        }
    }
    auto* box = new Decayed(std::forward<Fn>(fn));
    SceneUnloadedCallback thunk = +[](std::string_view sceneName, void* ud) {
        (*static_cast<Decayed*>(ud))(sceneName);
    };
    DestroyFn dtor = +[](void* ud) noexcept {
        delete static_cast<Decayed*>(ud);
    };
    return RegisterSceneUnloadedCallback(thunk, box, dtor);
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Lifecycle Control (Zero-HW-Slot Attach Cascade, registered with CacheRegistry)
// -----------------------------------------------------------------------------
// Tier 1A: VTableHook on UnityEngine.UnitySynchronizationContext.ExecuteTasks()
//          (+ SceneManager.Internal_SceneLoaded / Internal_SceneUnloaded when hookScenes=true)
// Tier 1B: Lazy-only UnityEngine.LowLevel.PlayerLoop mutation ONLY when OnFixedUpdate
//          or OnLateUpdate is explicitly subscribed (never touched by Start() alone).
// Tier 1C: Application.onBeforeRender via ManagedCallback if ExecuteTasks is unavailable.
// Manual : Fallback mode pumped via NotifyManualFrame(deltaTime).
AttachMode Start(const LifecycleOptions& opts = {});
void       Stop() noexcept;
[[nodiscard]] bool       IsRunning() noexcept;
[[nodiscard]] AttachMode ActiveMode() noexcept;

// Manual frame pump for unit tests or heavily stripped runtimes without engine hooks.
// Auto-attaches Dispatcher main thread, drains Dispatcher::Tick(budget), and invokes OnFrame callbacks.
void NotifyManualFrame(float deltaTime = 0.0f) noexcept;

// -----------------------------------------------------------------------------
// Frame, Loop & Scene Event Subscriptions (C Function Pointer + Zero-<functional> Lambda)
// -----------------------------------------------------------------------------
[[nodiscard]] LifecycleToken OnFrame(FrameCallback cb, void* userData = nullptr);
[[nodiscard]] LifecycleToken OnFixedUpdate(FrameCallback cb, void* userData = nullptr);
[[nodiscard]] LifecycleToken OnLateUpdate(FrameCallback cb, void* userData = nullptr);
[[nodiscard]] LifecycleToken OnBeforeRender(FrameCallback cb, void* userData = nullptr);
[[nodiscard]] LifecycleToken OnSceneLoaded(SceneLoadedCallback cb, void* userData = nullptr);
[[nodiscard]] LifecycleToken OnSceneUnloaded(SceneUnloadedCallback cb, void* userData = nullptr);

template <typename Fn>
    requires (std::is_invocable_v<std::decay_t<Fn>&, float> ||
              std::is_invocable_v<std::decay_t<Fn>&>)
[[nodiscard]] LifecycleToken OnFrame(Fn&& fn) {
    return Detail::RegisterFrameLambda(Detail::CallbackSlot::Frame, std::forward<Fn>(fn));
}

template <typename Fn>
    requires (std::is_invocable_v<std::decay_t<Fn>&, float> ||
              std::is_invocable_v<std::decay_t<Fn>&>)
[[nodiscard]] LifecycleToken OnFixedUpdate(Fn&& fn) {
    return Detail::RegisterFrameLambda(Detail::CallbackSlot::FixedUpdate, std::forward<Fn>(fn));
}

template <typename Fn>
    requires (std::is_invocable_v<std::decay_t<Fn>&, float> ||
              std::is_invocable_v<std::decay_t<Fn>&>)
[[nodiscard]] LifecycleToken OnLateUpdate(Fn&& fn) {
    return Detail::RegisterFrameLambda(Detail::CallbackSlot::LateUpdate, std::forward<Fn>(fn));
}

template <typename Fn>
    requires (std::is_invocable_v<std::decay_t<Fn>&, float> ||
              std::is_invocable_v<std::decay_t<Fn>&>)
[[nodiscard]] LifecycleToken OnBeforeRender(Fn&& fn) {
    return Detail::RegisterFrameLambda(Detail::CallbackSlot::BeforeRender, std::forward<Fn>(fn));
}

template <typename Fn>
    requires (std::is_invocable_v<std::decay_t<Fn>&, std::string_view, int> ||
              std::is_invocable_v<std::decay_t<Fn>&, std::string_view>)
[[nodiscard]] LifecycleToken OnSceneLoaded(Fn&& fn) {
    return Detail::RegisterSceneLoadedLambda(std::forward<Fn>(fn));
}

template <typename Fn>
    requires std::is_invocable_v<std::decay_t<Fn>&, std::string_view>
[[nodiscard]] LifecycleToken OnSceneUnloaded(Fn&& fn) {
    return Detail::RegisterSceneUnloadedLambda(std::forward<Fn>(fn));
}

} // namespace Sx::Unity::Lifecycle
