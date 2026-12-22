#include "../../include/SxIL2CPP/Unity/Coroutine.hpp"

#if defined(SX_ENABLE_COROUTINES) && SX_ENABLE_COROUTINES

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace Sx::Unity {

namespace {

constexpr std::string_view kCoroLogTag = "UnityCoro";

struct ManagedCoroBindings {
    BoundClass monoBehaviourClass{"UnityEngine", "MonoBehaviour"};
    BoundMethod<Il2CppObject*(Il2CppObject*)> startCoroutineIEnum{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(monoBehaviourClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "StartCoroutine" && !m.IsGeneric() &&
                    m.ParamCount() == 1u &&
                    m.ParamType(0u).Kind() != TypeEnum::String) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    void Reset() noexcept {
        monoBehaviourClass.Reset();
        startCoroutineIEnum.Reset();
    }
};

ManagedCoroBindings& GetManagedCoroBindings() {
    static ManagedCoroBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetManagedCoroBindings().Reset(); });
    });
    return bindings;
}

class CoroScheduler {
public:
    static CoroScheduler& Instance() noexcept {
        static CoroScheduler sched;
        return sched;
    }

    void ScheduleAndStart(std::shared_ptr<Detail::CoroState> state) {
        if (!state) return;

        bool needHook = false;
        bool needFrameSub = false;
        {
            std::lock_guard lock(mutex_);
            if (!shutdownHookRegistered_) {
                shutdownHookRegistered_ = true;
                needHook = true;
            }
            if (!frameSubActive_) {
                frameSubActive_ = true;
                needFrameSub = true;
            }

            uint8_t expected = static_cast<uint8_t>(CoroStatus::Created);
            if (!state->status.compare_exchange_strong(
                    expected,
                    static_cast<uint8_t>(CoroStatus::Running),
                    std::memory_order_acq_rel,
                    std::memory_order_acquire)) {
                return;
            }

            state->scheduled = true;
            active_.push_back(state);
        }

        if (needHook) {
            Sx::RegisterShutdownHook(&OnShutdown);
        }
        if (needFrameSub) {
            Lifecycle::LifecycleToken tok = Lifecycle::OnFrame(&OnFrameTick, nullptr);
            std::lock_guard lock(mutex_);
            if (frameSubActive_) {
                frameToken_ = std::move(tok);
            }
        }

        // Advance synchronously up to the first suspension point (matches Unity StartCoroutine).
        StepOne(state);
    }

    void Cancel(const std::shared_ptr<Detail::CoroState>& state) noexcept {
        if (!state) return;

        std::shared_ptr<Detail::CoroState> childToCancel;
        bool destroyNow = false;
        {
            std::lock_guard lock(mutex_);
            const CoroStatus st = state->GetStatus();
            if (st == CoroStatus::Completed || st == CoroStatus::Faulted || st == CoroStatus::Canceled) {
                RemoveLocked(state.get());
                return;
            }

            state->cancelRequested.store(true, std::memory_order_release);
            state->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);

            if (!state->inStep.load(std::memory_order_acquire)) {
                childToCancel = state->childWait;
                RemoveLocked(state.get());
                destroyNow = true;
            }
        }

        if (childToCancel) {
            Cancel(childToCancel);
        }
        if (destroyNow) {
            state->DestroyFrame();
        }
    }

    void CancelAll() noexcept {
        std::vector<std::shared_ptr<Detail::CoroState>> toDestroy;
        {
            std::lock_guard lock(mutex_);
            toDestroy.reserve(active_.size());
            for (auto& st : active_) {
                if (!st) continue;
                const CoroStatus cur = st->GetStatus();
                if (cur == CoroStatus::Running || cur == CoroStatus::Created) {
                    st->cancelRequested.store(true, std::memory_order_release);
                    st->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);
                }
                if (!st->inStep.load(std::memory_order_acquire)) {
                    toDestroy.push_back(std::move(st));
                }
            }
            active_.clear();
        }

        for (auto& st : toDestroy) {
            if (st) {
                st->DestroyFrame();
            }
        }
    }

    void Shutdown() noexcept {
        CancelAll();
        Lifecycle::LifecycleToken oldToken;
        {
            std::lock_guard lock(mutex_);
            frameSubActive_ = false;
            oldToken = std::move(frameToken_);
        }
        oldToken.Reset();
    }

    [[nodiscard]] size_t ActiveCount() const noexcept {
        std::lock_guard lock(mutex_);
        return active_.size();
    }

    void TickFrame(float deltaTime) noexcept {
        const float safeDt = (deltaTime > 0.0f) ? deltaTime : 0.0f;

        std::vector<std::shared_ptr<Detail::CoroState>> snapshot;
        {
            std::lock_guard lock(mutex_);
            if (active_.empty()) return;
            snapshot = active_;
        }

        // First pass: check bound UnityObjectPtr liveness & advance timers/frames/predicates
        bool anyChildCompleted = false;
        for (const auto& st : snapshot) {
            if (!st) continue;
            if (st->GetStatus() != CoroStatus::Running) {
                CleanupFinished(st);
                continue;
            }
            if (st->cancelRequested.load(std::memory_order_acquire)) {
                Cancel(st);
                continue;
            }
            if (st->hasBoundObject && !st->boundObject.IsAlive()) {
                Cancel(st);
                continue;
            }

            if (IsReadyToResume(st, safeDt)) {
                StepOne(st);
                if (st->GetStatus() != CoroStatus::Running) {
                    anyChildCompleted = true;
                }
            }
        }

        // Follow-up passes so parent coroutines awaiting a child Coro resume on the same frame
        for (int pass = 0; anyChildCompleted && pass < 16; ++pass) {
            anyChildCompleted = false;
            snapshot.clear();
            {
                std::lock_guard lock(mutex_);
                snapshot = active_;
            }
            for (const auto& st : snapshot) {
                if (!st || st->GetStatus() != CoroStatus::Running) continue;
                if (st->waitKind != Detail::CoroWaitKind::Child) continue;
                if (st->cancelRequested.load(std::memory_order_acquire) ||
                    (st->hasBoundObject && !st->boundObject.IsAlive())) {
                    Cancel(st);
                    continue;
                }
                if (!st->childWait || st->childWait->GetStatus() != CoroStatus::Running) {
                    StepOne(st);
                    if (st->GetStatus() != CoroStatus::Running) {
                        anyChildCompleted = true;
                    }
                }
            }
        }
    }

private:
    static void OnFrameTick(float deltaTime, void*) {
        Instance().TickFrame(deltaTime);
    }

    static void OnShutdown() {
        Instance().Shutdown();
    }

    void RemoveLocked(const Detail::CoroState* rawPtr) noexcept {
        auto it = std::remove_if(active_.begin(), active_.end(),
                                 [rawPtr](const std::shared_ptr<Detail::CoroState>& p) {
                                     return p.get() == rawPtr;
                                 });
        active_.erase(it, active_.end());
    }

    void CleanupFinished(const std::shared_ptr<Detail::CoroState>& st) noexcept {
        bool destroyNow = false;
        {
            std::lock_guard lock(mutex_);
            RemoveLocked(st.get());
            destroyNow = !st->inStep.load(std::memory_order_acquire);
        }
        if (destroyNow) {
            st->DestroyFrame();
        }
    }

    [[nodiscard]] bool IsReadyToResume(const std::shared_ptr<Detail::CoroState>& st, float dt) noexcept {
        switch (st->waitKind) {
            case Detail::CoroWaitKind::None:
                return true;

            case Detail::CoroWaitKind::Frames:
                if (st->remainingFrames > 0u) {
                    --st->remainingFrames;
                }
                return st->remainingFrames == 0u;

            case Detail::CoroWaitKind::Seconds:
                st->remainingSeconds -= dt;
                return st->remainingSeconds <= 0.0f;

            case Detail::CoroWaitKind::Predicate: {
                if (!st->pollFn) return true;
                try {
                    const bool res = st->pollFn(st->pollUd);
                    return st->waitInvert ? !res : res;
                } catch (...) {
                    st->exception = std::current_exception();
                    st->status.store(static_cast<uint8_t>(CoroStatus::Faulted), std::memory_order_release);
                    CleanupFinished(st);
                    return false;
                }
            }

            case Detail::CoroWaitKind::Child:
                return !st->childWait || st->childWait->GetStatus() != CoroStatus::Running;

            default:
                return true;
        }
    }

    void StepOne(const std::shared_ptr<Detail::CoroState>& st) noexcept {
        if (!st) return;

        std::coroutine_handle<> h{};
        {
            std::lock_guard lock(mutex_);
            if (st->GetStatus() != CoroStatus::Running ||
                st->cancelRequested.load(std::memory_order_acquire) ||
                st->inStep.load(std::memory_order_acquire)) {
                return;
            }
            if (!st->handle || st->handle.done()) {
                RemoveLocked(st.get());
                return;
            }
            st->inStep.store(true, std::memory_order_release);
            st->ClearWait();
            h = st->handle;
        }

        try {
            h.resume();
        } catch (...) {
            st->exception = std::current_exception();
            st->status.store(static_cast<uint8_t>(CoroStatus::Faulted), std::memory_order_release);
            SX_LOG_ERROR(kCoroLogTag, "Unhandled exception while resuming Unity coroutine.");
        }

        bool finished = false;
        std::shared_ptr<Detail::CoroState> childToCancel;
        {
            std::lock_guard lock(mutex_);
            st->inStep.store(false, std::memory_order_release);

            const bool canceled = st->cancelRequested.load(std::memory_order_acquire);
            if (canceled) {
                st->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);
                childToCancel = st->childWait;
            }

            const CoroStatus cur = st->GetStatus();
            if (canceled || cur != CoroStatus::Running || !st->handle || st->handle.done()) {
                if (!canceled && cur == CoroStatus::Running) {
                    st->status.store(static_cast<uint8_t>(CoroStatus::Completed), std::memory_order_release);
                }
                RemoveLocked(st.get());
                finished = true;
            }
        }

        if (childToCancel) {
            Cancel(childToCancel);
        }
        if (finished) {
            st->DestroyFrame();
        }
    }

    mutable std::mutex                              mutex_;
    std::vector<std::shared_ptr<Detail::CoroState>> active_;
    Lifecycle::LifecycleToken                       frameToken_{};
    bool                                            frameSubActive_         = false;
    bool                                            shutdownHookRegistered_ = false;
};

} // namespace

namespace Detail {

void ScheduleAndStartCoro(std::shared_ptr<CoroState> state) {
    CoroScheduler::Instance().ScheduleAndStart(std::move(state));
}

void CancelCoroState(const std::shared_ptr<CoroState>& state) noexcept {
    CoroScheduler::Instance().Cancel(state);
}

void CancelAllActiveCoros() noexcept {
    CoroScheduler::Instance().CancelAll();
}

size_t CountActiveCoros() noexcept {
    return CoroScheduler::Instance().ActiveCount();
}

} // namespace Detail

Sx::Object StartManagedCoroutine(Behaviour owner, Sx::Object ienumerator) noexcept {
    if (!Sx::IsInitialized() || !owner.IsAlive() || !ienumerator.Valid()) {
        return {};
    }
    auto& b = GetManagedCoroBindings();
    if (!b.startCoroutineIEnum.Valid()) {
        return {};
    }
    return Sx::Object(b.startCoroutineIEnum.Invoke(owner.Raw(), ienumerator.Raw()));
}

} // namespace Sx::Unity

#else // !(defined(SX_ENABLE_COROUTINES) && SX_ENABLE_COROUTINES)

namespace Sx::Unity::Detail {
void DisabledCoroutineAnchor() noexcept {}
} // namespace Sx::Unity::Detail

#endif // defined(SX_ENABLE_COROUTINES) && SX_ENABLE_COROUTINES
