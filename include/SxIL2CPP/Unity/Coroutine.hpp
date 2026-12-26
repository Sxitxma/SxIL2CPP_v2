#pragma once

#include "../Platform/Platform.hpp"

#ifndef SX_ENABLE_COROUTINES
    #define SX_ENABLE_COROUTINES 0
#endif

#include "Engine.hpp"
#include "UnityObject.hpp"
#include "../API/Object.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>

#if defined(SX_ENABLE_COROUTINES) && SX_ENABLE_COROUTINES
    #if defined(__has_include)
        #if __has_include(<coroutine>)
            #define SX_UNITY_CORO_MODE 1
        #elif __has_include(<experimental/coroutine>) && (!defined(__cpp_coroutines) || __cpp_coroutines >= 201703L)
            #define SX_UNITY_CORO_MODE 2
        #else
            #define SX_UNITY_CORO_MODE 0
        #endif
    #else
        #define SX_UNITY_CORO_MODE 1
    #endif
#else
    #define SX_UNITY_CORO_MODE 0
#endif

#if SX_UNITY_CORO_MODE != 0

#include "Lifecycle.hpp"

#include <atomic>
#include <cmath>
#if SX_UNITY_CORO_MODE == 2
    #if defined(__clang__)
        #pragma clang diagnostic ignored "-Wdeprecated-experimental-coroutine"
    #endif
    #include <experimental/coroutine>
#else
    #include <coroutine>
#endif
#if SX_HAS_EXCEPTIONS
    #include <exception>
#endif
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// Coroutine Status & Internal State (zero <mutex>/<functional> in public header)
// -----------------------------------------------------------------------------
enum class CoroStatus : uint8_t {
    Created   = 0,
    Running   = 1,
    Completed = 2,
    Canceled  = 3,
    Faulted   = 4,
};

namespace Detail {

#if SX_UNITY_CORO_MODE == 2
template <typename Promise = void>
using StdCoroHandle    = std::experimental::coroutine_handle<Promise>;
using StdSuspendAlways = std::experimental::suspend_always;
using StdSuspendNever  = std::experimental::suspend_never;
#else
template <typename Promise = void>
using StdCoroHandle    = std::coroutine_handle<Promise>;
using StdSuspendAlways = std::suspend_always;
using StdSuspendNever  = std::suspend_never;
#endif

enum class CoroWaitKind : uint8_t {
    None      = 0,
    Frames    = 1,
    Seconds   = 2,
    Predicate = 3,
    Child     = 4,
};

using CoroPollFn      = bool (*)(void* userData);
using CoroDestroyUdFn = void (*)(void* userData) noexcept;

struct CoroState {
    StdCoroHandle<>               handle{};
    std::atomic<uint8_t>          status{static_cast<uint8_t>(CoroStatus::Created)};
    std::atomic<bool>             inStep{false};
    std::atomic<bool>             cancelRequested{false};
    std::atomic<bool>             frameDestroyed{false};
    bool                          scheduled        = false;
    CoroWaitKind                  waitKind         = CoroWaitKind::None;
    uint32_t                      remainingFrames  = 0u;
    float                         remainingSeconds = 0.0f;
    CoroPollFn                    pollFn           = nullptr;
    void*                         pollUd           = nullptr;
    CoroDestroyUdFn               pollDtor         = nullptr;
    bool                          waitInvert       = false;
    std::shared_ptr<CoroState>    childWait{};
    bool                          hasBoundObject   = false;
    UnityObjectPtr<UnityObject>   boundObject{};
#if SX_HAS_EXCEPTIONS
    std::exception_ptr            exception{};
#endif

    CoroState() noexcept = default;
    CoroState(const CoroState&)            = delete;
    CoroState& operator=(const CoroState&) = delete;

    ~CoroState() noexcept {
        DestroyFrame();
    }

    [[nodiscard]] CoroStatus GetStatus() const noexcept {
        return static_cast<CoroStatus>(status.load(std::memory_order_acquire));
    }

    void ClearWait() noexcept {
        CoroDestroyUdFn dtor = std::exchange(pollDtor, nullptr);
        void* ud             = std::exchange(pollUd, nullptr);
        pollFn               = nullptr;
        waitInvert           = false;
        remainingFrames      = 0u;
        remainingSeconds     = 0.0f;
        waitKind             = CoroWaitKind::None;
        childWait.reset();
        if (dtor && ud) {
            dtor(ud);
        }
    }

    void DestroyFrame() noexcept {
        if (frameDestroyed.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        ClearWait();
        hasBoundObject = false;
        boundObject.Reset();
        StdCoroHandle<> h = std::exchange(handle, StdCoroHandle<>{});
        if (h) {
            h.destroy();
        }
    }
};

void   ScheduleAndStartCoro(std::shared_ptr<CoroState> state);
void   CancelCoroState(const std::shared_ptr<CoroState>& state) noexcept;
void   CancelAllActiveCoros() noexcept;
size_t CountActiveCoros() noexcept;

// Base promise shared by Coro<T> and Coro<void> so awaitables and System::Task/AsyncOperation
// can suspend onto Unity::Lifecycle::OnFrame uniformly without knowing T.
class CoroPromiseBase {
public:
    CoroPromiseBase() : state_(std::make_shared<CoroState>()) {}

    [[nodiscard]] StdSuspendAlways initial_suspend() const noexcept { return {}; }

    struct FinalAwaiter {
        [[nodiscard]] bool await_ready() const noexcept { return false; }

        template <typename Promise>
        void await_suspend(StdCoroHandle<Promise> h) noexcept {
            auto& st = h.promise().state_;
            if (st) {
                uint8_t expected = static_cast<uint8_t>(CoroStatus::Running);
                (void)st->status.compare_exchange_strong(
                    expected,
                    static_cast<uint8_t>(CoroStatus::Completed),
                    std::memory_order_acq_rel,
                    std::memory_order_acquire);
                uint8_t expectedCreated = static_cast<uint8_t>(CoroStatus::Created);
                (void)st->status.compare_exchange_strong(
                    expectedCreated,
                    static_cast<uint8_t>(CoroStatus::Completed),
                    std::memory_order_acq_rel,
                    std::memory_order_acquire);
            }
        }

        void await_resume() const noexcept {}
    };

    [[nodiscard]] FinalAwaiter final_suspend() const noexcept { return {}; }

    void unhandled_exception() noexcept {
        if (state_) {
#if SX_HAS_EXCEPTIONS
            state_->exception = std::current_exception();
#endif
            state_->status.store(static_cast<uint8_t>(CoroStatus::Faulted), std::memory_order_release);
        }
    }

    void SetWaitFrames(uint32_t frames) noexcept {
        if (!state_) return;
        state_->ClearWait();
        state_->waitKind        = CoroWaitKind::Frames;
        state_->remainingFrames = frames;
    }

    void SetWaitSeconds(float seconds) noexcept {
        if (!state_) return;
        state_->ClearWait();
        state_->waitKind         = CoroWaitKind::Seconds;
        state_->remainingSeconds = seconds;
    }

    void SetWaitPredicate(CoroPollFn fn, void* ud, CoroDestroyUdFn dtor, bool invert) noexcept {
        if (!state_) return;
        state_->ClearWait();
        state_->waitKind   = CoroWaitKind::Predicate;
        state_->pollFn     = fn;
        state_->pollUd     = ud;
        state_->pollDtor   = dtor;
        state_->waitInvert = invert;
    }

    // Hook invoked by System::AsyncOperation::Awaiter & System::Task<T>::Awaiter
    [[nodiscard]] bool SuspendUntilPoll(CoroPollFn fn, void* ud, CoroDestroyUdFn dtor) noexcept {
        if (!state_ || !fn) return false;
        SetWaitPredicate(fn, ud, dtor, false);
        return true;
    }

    void SetWaitChild(std::shared_ptr<CoroState> child) noexcept {
        if (!state_) return;
        state_->ClearWait();
        state_->waitKind  = CoroWaitKind::Child;
        state_->childWait = std::move(child);
    }

    // Binds coroutine lifetime to a UnityEngine.Object via UnityObjectPtr.
    // Returns false if obj is already dead (marks coroutine canceled immediately).
    [[nodiscard]] bool BindUnityObject(UnityObject obj) noexcept {
        if (!state_) return false;
        if (!obj.IsAlive()) {
            state_->cancelRequested.store(true, std::memory_order_release);
            state_->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);
            return false;
        }
        state_->boundObject.Reset(obj);
        state_->hasBoundObject = true;
        if (!state_->boundObject.IsAlive()) {
            state_->boundObject.Reset();
            state_->hasBoundObject = false;
            state_->cancelRequested.store(true, std::memory_order_release);
            state_->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);
            return false;
        }
        return true;
    }

    [[nodiscard]] const std::shared_ptr<CoroState>& State() const noexcept { return state_; }

protected:
    std::shared_ptr<CoroState> state_;
};

template <typename T>
struct CoroResultBox {
    std::optional<T> value{};
};

} // namespace Detail

// -----------------------------------------------------------------------------
// CoroHandle: Move-only RAII cancellation handle for a running Unity coroutine.
// Destroying an active CoroHandle cancels the coroutine unless Detach() is called.
// -----------------------------------------------------------------------------
class CoroHandle {
public:
    CoroHandle() noexcept = default;

    explicit CoroHandle(std::shared_ptr<Detail::CoroState> state, bool ownsCancel = true) noexcept
        : state_(std::move(state)), ownsCancel_(ownsCancel) {}

    ~CoroHandle() noexcept {
        if (ownsCancel_ && state_) {
            Detail::CancelCoroState(state_);
        }
    }

    CoroHandle(const CoroHandle&)            = delete;
    CoroHandle& operator=(const CoroHandle&) = delete;

    CoroHandle(CoroHandle&& other) noexcept
        : state_(std::move(other.state_))
        , ownsCancel_(std::exchange(other.ownsCancel_, false)) {}

    CoroHandle& operator=(CoroHandle&& other) noexcept {
        if (this != &other) {
            if (ownsCancel_ && state_) {
                Detail::CancelCoroState(state_);
            }
            state_      = std::move(other.state_);
            ownsCancel_ = std::exchange(other.ownsCancel_, false);
        }
        return *this;
    }

    void Cancel() noexcept {
        ownsCancel_ = false;
        if (state_) {
            Detail::CancelCoroState(state_);
        }
    }

    // Releases RAII cancellation ownership so the coroutine runs to completion
    // (still auto-cancels on bound UnityObjectPtr death or Sx::Shutdown()).
    void Detach() noexcept {
        ownsCancel_ = false;
    }

    [[nodiscard]] bool Valid() const noexcept { return state_ != nullptr; }

    [[nodiscard]] CoroStatus Status() const noexcept {
        return state_ ? state_->GetStatus() : CoroStatus::Canceled;
    }

    [[nodiscard]] bool IsRunning() const noexcept {
        return Status() == CoroStatus::Running;
    }

    [[nodiscard]] bool IsDone() const noexcept {
        const CoroStatus s = Status();
        return s == CoroStatus::Completed || s == CoroStatus::Canceled || s == CoroStatus::Faulted;
    }

    [[nodiscard]] bool IsCanceled() const noexcept {
        return Status() == CoroStatus::Canceled;
    }

    [[nodiscard]] bool IsFaulted() const noexcept {
        return Status() == CoroStatus::Faulted;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return Valid() && !IsDone();
    }

private:
    std::shared_ptr<Detail::CoroState> state_{};
    bool                               ownsCancel_ = false;
};

// -----------------------------------------------------------------------------
// Frame-Paced Coroutine Awaitables
// -----------------------------------------------------------------------------
struct WaitFramesAwaiter {
    uint32_t frames = 1u;

    [[nodiscard]] bool await_ready() const noexcept { return frames == 0u; }

    template <typename Promise>
    bool await_suspend(Detail::StdCoroHandle<Promise> h) const noexcept {
        static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                      "WaitFrames/NextFrame can only be co_awaited inside Sx::Unity::Coro<T>");
        h.promise().SetWaitFrames(frames);
        return true;
    }

    void await_resume() const noexcept {}
};

struct WaitSecondsAwaiter {
    float seconds = 0.0f;

    [[nodiscard]] bool await_ready() const noexcept {
        return !(seconds > 0.0f) || !std::isfinite(seconds);
    }

    template <typename Promise>
    bool await_suspend(Detail::StdCoroHandle<Promise> h) const noexcept {
        static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                      "WaitSeconds can only be co_awaited inside Sx::Unity::Coro<T>");
        h.promise().SetWaitSeconds(seconds);
        return true;
    }

    void await_resume() const noexcept {}
};

struct WaitPredicateFnAwaiter {
    using PredFn = bool (*)(void*);

    PredFn pred   = nullptr;
    void*  ud     = nullptr;
    bool   invert = false; // false = WaitUntil (resume on true), true = WaitWhile (resume on false)

    [[nodiscard]] bool await_ready() const {
        if (!pred) return true;
        const bool val = pred(ud);
        return invert ? !val : val;
    }

    template <typename Promise>
    bool await_suspend(Detail::StdCoroHandle<Promise> h) const noexcept {
        static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                      "WaitUntil/WaitWhile can only be co_awaited inside Sx::Unity::Coro<T>");
        h.promise().SetWaitPredicate(pred, ud, nullptr, invert);
        return true;
    }

    void await_resume() const noexcept {}
};

template <typename Pred>
struct WaitPredicateLambdaAwaiter {
    Pred pred;
    bool invert = false;

    [[nodiscard]] bool await_ready() {
        const bool val = static_cast<bool>(pred());
        return invert ? !val : val;
    }

    template <typename Promise>
    bool await_suspend(Detail::StdCoroHandle<Promise> h) noexcept {
        static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                      "WaitUntil/WaitWhile can only be co_awaited inside Sx::Unity::Coro<T>");
        auto thunk = +[](void* ud) -> bool {
            return static_cast<bool>((*static_cast<Pred*>(ud))());
        };
        // Awaiter lives in the coroutine frame across suspension -> zero heap allocation!
        h.promise().SetWaitPredicate(thunk, &pred, nullptr, invert);
        return true;
    }

    void await_resume() const noexcept {}
};

struct BoundToAwaiter {
    UnityObject target{};

    [[nodiscard]] bool await_ready() const noexcept { return false; }

    template <typename Promise>
    bool await_suspend(Detail::StdCoroHandle<Promise> h) const noexcept {
        static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                      "BoundTo can only be co_awaited inside Sx::Unity::Coro<T>");
        // If target is alive, bind and continue immediately without wasting a frame (return false).
        // If target is already dead, mark canceled and stay suspended so scheduler destroys frame cleanly.
        return !h.promise().BindUnityObject(target);
    }

    void await_resume() const noexcept {}
};

[[nodiscard]] constexpr WaitFramesAwaiter NextFrame() noexcept {
    return WaitFramesAwaiter{1u};
}

[[nodiscard]] constexpr WaitFramesAwaiter WaitFrames(uint32_t frameCount) noexcept {
    return WaitFramesAwaiter{frameCount};
}

[[nodiscard]] constexpr WaitSecondsAwaiter WaitSeconds(float seconds) noexcept {
    return WaitSecondsAwaiter{seconds};
}

[[nodiscard]] constexpr WaitPredicateFnAwaiter WaitUntil(bool (*pred)(void*), void* userData = nullptr) noexcept {
    return WaitPredicateFnAwaiter{pred, userData, false};
}

template <typename Pred>
    requires (!std::is_convertible_v<std::decay_t<Pred>, bool (*)(void*)>) &&
             std::is_invocable_r_v<bool, std::decay_t<Pred>&>
[[nodiscard]] inline WaitPredicateLambdaAwaiter<std::decay_t<Pred>> WaitUntil(Pred&& pred) {
    return WaitPredicateLambdaAwaiter<std::decay_t<Pred>>{std::forward<Pred>(pred), false};
}

[[nodiscard]] constexpr WaitPredicateFnAwaiter WaitWhile(bool (*pred)(void*), void* userData = nullptr) noexcept {
    return WaitPredicateFnAwaiter{pred, userData, true};
}

template <typename Pred>
    requires (!std::is_convertible_v<std::decay_t<Pred>, bool (*)(void*)>) &&
             std::is_invocable_r_v<bool, std::decay_t<Pred>&>
[[nodiscard]] inline WaitPredicateLambdaAwaiter<std::decay_t<Pred>> WaitWhile(Pred&& pred) {
    return WaitPredicateLambdaAwaiter<std::decay_t<Pred>>{std::forward<Pred>(pred), true};
}

[[nodiscard]] constexpr BoundToAwaiter BoundTo(UnityObject obj) noexcept {
    return BoundToAwaiter{obj};
}

template <typename HandleT>
    requires (!std::is_same_v<std::remove_cvref_t<HandleT>, UnityObject>) &&
             requires(const HandleT& h) {
                 requires std::is_same_v<decltype(h.AsUnityObject()), UnityObject>;
             }
[[nodiscard]] inline BoundToAwaiter BoundTo(const HandleT& handle) noexcept {
    return BoundToAwaiter{handle.AsUnityObject()};
}

// -----------------------------------------------------------------------------
// Coro<T = void>: Frame-Paced C++20 Coroutine Task stepped by Unity::Lifecycle::OnFrame
// -----------------------------------------------------------------------------
template <typename T = void>
class Coro {
public:
    using value_type = T;

    struct promise_type : public Detail::CoroPromiseBase {
        std::shared_ptr<Detail::CoroResultBox<T>> resultBox = std::make_shared<Detail::CoroResultBox<T>>();

        Coro get_return_object() {
            auto h = Detail::StdCoroHandle<promise_type>::from_promise(*this);
            state_->handle = h;
            return Coro(state_, resultBox);
        }

        template <typename U>
            requires std::is_convertible_v<U, T>
        void return_value(U&& value) {
            if (resultBox) {
                resultBox->value.emplace(std::forward<U>(value));
            }
        }
    };

    Coro() noexcept = default;

    ~Coro() noexcept {
        if (ownsCancel_ && state_) {
            Detail::CancelCoroState(state_);
        }
    }

    Coro(const Coro&)            = delete;
    Coro& operator=(const Coro&) = delete;

    Coro(Coro&& other) noexcept
        : state_(std::move(other.state_))
        , resultBox_(std::move(other.resultBox_))
        , ownsCancel_(std::exchange(other.ownsCancel_, false)) {}

    Coro& operator=(Coro&& other) noexcept {
        if (this != &other) {
            if (ownsCancel_ && state_) {
                Detail::CancelCoroState(state_);
            }
            state_      = std::move(other.state_);
            resultBox_  = std::move(other.resultBox_);
            ownsCancel_ = std::exchange(other.ownsCancel_, false);
        }
        return *this;
    }

    // Schedules the coroutine on Unity::Lifecycle::OnFrame and runs synchronously
    // up to its first suspension point (matching Unity StartCoroutine semantics).
    void Start() {
        if (state_) {
            Detail::ScheduleAndStartCoro(state_);
        }
    }

    void Cancel() noexcept {
        ownsCancel_ = false;
        if (state_) {
            Detail::CancelCoroState(state_);
        }
    }

    void Detach() noexcept {
        ownsCancel_ = false;
    }

    // Transfers RAII cancellation ownership into a CoroHandle while keeping Result() readable here.
    [[nodiscard]] CoroHandle TakeHandle() noexcept {
        const bool owned = std::exchange(ownsCancel_, false);
        return CoroHandle(state_, owned);
    }

    [[nodiscard]] bool Valid() const noexcept { return state_ != nullptr; }

    [[nodiscard]] CoroStatus Status() const noexcept {
        return state_ ? state_->GetStatus() : CoroStatus::Canceled;
    }

    [[nodiscard]] bool IsRunning() const noexcept { return Status() == CoroStatus::Running; }

    [[nodiscard]] bool IsDone() const noexcept {
        const CoroStatus s = Status();
        return s == CoroStatus::Completed || s == CoroStatus::Canceled || s == CoroStatus::Faulted;
    }

    [[nodiscard]] bool IsCanceled() const noexcept { return Status() == CoroStatus::Canceled; }
    [[nodiscard]] bool IsFaulted() const noexcept { return Status() == CoroStatus::Faulted; }

#if SX_HAS_EXCEPTIONS
    [[nodiscard]] std::exception_ptr Exception() const noexcept {
        return state_ ? state_->exception : nullptr;
    }
#endif

    [[nodiscard]] bool HasResult() const noexcept {
        return Status() == CoroStatus::Completed && resultBox_ && resultBox_->value.has_value();
    }

    [[nodiscard]] bool TryGetResult(T& outValue) const {
        if (!HasResult()) return false;
        outValue = *resultBox_->value;
        return true;
    }

    [[nodiscard]] T Result() const {
        if (!HasResult()) return T{};
        return *resultBox_->value;
    }

    // Supports `T val = co_await ChildCoro();` inside another Coro<R>
    struct ChildAwaiter {
        std::shared_ptr<Detail::CoroState>        childState;
        std::shared_ptr<Detail::CoroResultBox<T>> childResult;

        [[nodiscard]] bool await_ready() {
            if (!childState) return true;
            if (childState->GetStatus() == CoroStatus::Created) {
                Detail::ScheduleAndStartCoro(childState);
            }
            return childState->GetStatus() != CoroStatus::Running;
        }

        template <typename Promise>
        bool await_suspend(Detail::StdCoroHandle<Promise> h) noexcept {
            static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                          "Coro<T> can only be co_awaited inside Sx::Unity::Coro<R>");
            if (!childState || childState->GetStatus() != CoroStatus::Running) {
                return false;
            }
            h.promise().SetWaitChild(childState);
            return true;
        }

        [[nodiscard]] T await_resume() {
#if SX_HAS_EXCEPTIONS
            if (childState && childState->GetStatus() == CoroStatus::Faulted && childState->exception) {
                std::rethrow_exception(childState->exception);
            }
#endif
            if (childState && childState->GetStatus() == CoroStatus::Completed &&
                childResult && childResult->value.has_value()) {
                return std::move(*childResult->value);
            }
            return T{};
        }
    };

    [[nodiscard]] ChildAwaiter operator co_await() && noexcept {
        ownsCancel_ = false;
        return ChildAwaiter{std::move(state_), std::move(resultBox_)};
    }

private:
    Coro(std::shared_ptr<Detail::CoroState> state,
         std::shared_ptr<Detail::CoroResultBox<T>> resultBox) noexcept
        : state_(std::move(state)), resultBox_(std::move(resultBox)), ownsCancel_(true) {}

    template <typename U>
    friend CoroHandle StartCoroutine(Coro<U>&& coro);

    std::shared_ptr<Detail::CoroState>        state_{};
    std::shared_ptr<Detail::CoroResultBox<T>> resultBox_{};
    bool                                      ownsCancel_ = false;
};

template <>
class Coro<void> {
public:
    using value_type = void;

    struct promise_type : public Detail::CoroPromiseBase {
        Coro<void> get_return_object() {
            auto h = Detail::StdCoroHandle<promise_type>::from_promise(*this);
            state_->handle = h;
            return Coro<void>(state_);
        }

        void return_void() const noexcept {}
    };

    Coro() noexcept = default;

    ~Coro() noexcept {
        if (ownsCancel_ && state_) {
            Detail::CancelCoroState(state_);
        }
    }

    Coro(const Coro&)            = delete;
    Coro& operator=(const Coro&) = delete;

    Coro(Coro&& other) noexcept
        : state_(std::move(other.state_))
        , ownsCancel_(std::exchange(other.ownsCancel_, false)) {}

    Coro& operator=(Coro&& other) noexcept {
        if (this != &other) {
            if (ownsCancel_ && state_) {
                Detail::CancelCoroState(state_);
            }
            state_      = std::move(other.state_);
            ownsCancel_ = std::exchange(other.ownsCancel_, false);
        }
        return *this;
    }

    void Start() {
        if (state_) {
            Detail::ScheduleAndStartCoro(state_);
        }
    }

    void Cancel() noexcept {
        ownsCancel_ = false;
        if (state_) {
            Detail::CancelCoroState(state_);
        }
    }

    void Detach() noexcept {
        ownsCancel_ = false;
    }

    [[nodiscard]] CoroHandle TakeHandle() noexcept {
        const bool owned = std::exchange(ownsCancel_, false);
        return CoroHandle(state_, owned);
    }

    [[nodiscard]] bool Valid() const noexcept { return state_ != nullptr; }

    [[nodiscard]] CoroStatus Status() const noexcept {
        return state_ ? state_->GetStatus() : CoroStatus::Canceled;
    }

    [[nodiscard]] bool IsRunning() const noexcept { return Status() == CoroStatus::Running; }

    [[nodiscard]] bool IsDone() const noexcept {
        const CoroStatus s = Status();
        return s == CoroStatus::Completed || s == CoroStatus::Canceled || s == CoroStatus::Faulted;
    }

    [[nodiscard]] bool IsCanceled() const noexcept { return Status() == CoroStatus::Canceled; }
    [[nodiscard]] bool IsFaulted() const noexcept { return Status() == CoroStatus::Faulted; }

#if SX_HAS_EXCEPTIONS
    [[nodiscard]] std::exception_ptr Exception() const noexcept {
        return state_ ? state_->exception : nullptr;
    }
#endif

    struct ChildAwaiter {
        std::shared_ptr<Detail::CoroState> childState;

        [[nodiscard]] bool await_ready() {
            if (!childState) return true;
            if (childState->GetStatus() == CoroStatus::Created) {
                Detail::ScheduleAndStartCoro(childState);
            }
            return childState->GetStatus() != CoroStatus::Running;
        }

        template <typename Promise>
        bool await_suspend(Detail::StdCoroHandle<Promise> h) noexcept {
            static_assert(std::is_base_of_v<Detail::CoroPromiseBase, Promise>,
                          "Coro<void> can only be co_awaited inside Sx::Unity::Coro<R>");
            if (!childState || childState->GetStatus() != CoroStatus::Running) {
                return false;
            }
            h.promise().SetWaitChild(childState);
            return true;
        }

        void await_resume() {
#if SX_HAS_EXCEPTIONS
            if (childState && childState->GetStatus() == CoroStatus::Faulted && childState->exception) {
                std::rethrow_exception(childState->exception);
            }
#endif
        }
    };

    [[nodiscard]] ChildAwaiter operator co_await() && noexcept {
        ownsCancel_ = false;
        return ChildAwaiter{std::move(state_)};
    }

private:
    explicit Coro(std::shared_ptr<Detail::CoroState> state) noexcept
        : state_(std::move(state)), ownsCancel_(true) {}

    template <typename U>
    friend CoroHandle StartCoroutine(Coro<U>&& coro);

    std::shared_ptr<Detail::CoroState> state_{};
    bool                               ownsCancel_ = false;
};

// Launches a Coro<T> on Unity::Lifecycle::OnFrame and returns an RAII CoroHandle.
template <typename T>
[[nodiscard]] inline CoroHandle StartCoroutine(Coro<T>&& coro) {
    coro.Start();
    return coro.TakeHandle();
}

inline void CancelAllCoroutines() noexcept {
    Detail::CancelAllActiveCoros();
}

[[nodiscard]] inline size_t ActiveCoroutineCount() noexcept {
    return Detail::CountActiveCoros();
}

// Thin managed interop helper: MonoBehaviour.StartCoroutine(IEnumerator)
[[nodiscard]] Sx::Object StartManagedCoroutine(Behaviour owner, Sx::Object ienumerator) noexcept;

} // namespace Sx::Unity

#else // SX_UNITY_CORO_MODE == 0

namespace Sx::Unity {

// Minimal zero-<coroutine> stubs when SX_ENABLE_COROUTINES == 0
class CoroHandle {
public:
    constexpr CoroHandle() noexcept = default;
    CoroHandle(const CoroHandle&)            = delete;
    CoroHandle& operator=(const CoroHandle&) = delete;
    CoroHandle(CoroHandle&&) noexcept        = default;
    CoroHandle& operator=(CoroHandle&&) noexcept = default;

    void Cancel() noexcept {}
    void Detach() noexcept {}
    [[nodiscard]] constexpr bool Valid() const noexcept { return false; }
    [[nodiscard]] constexpr bool IsRunning() const noexcept { return false; }
    [[nodiscard]] constexpr bool IsDone() const noexcept { return true; }
    [[nodiscard]] constexpr bool IsCanceled() const noexcept { return false; }
    [[nodiscard]] constexpr bool IsFaulted() const noexcept { return false; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return false; }
};

inline void CancelAllCoroutines() noexcept {}
[[nodiscard]] constexpr size_t ActiveCoroutineCount() noexcept { return 0u; }
[[nodiscard]] inline Sx::Object StartManagedCoroutine(Behaviour, Sx::Object) noexcept { return {}; }

} // namespace Sx::Unity

#endif // SX_UNITY_CORO_MODE != 0
