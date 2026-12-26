#include "../../include/SxIL2CPP/Unity/Coroutine.hpp"

#if SX_UNITY_CORO_MODE != 0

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

        // First pass: pin inStep under mutex_ BEFORE inspecting bound UnityObjectPtr,
        // mutating wait counters/timers, invoking predicate pollFn(pollUd), or resuming,
        // so concurrent or re-entrant Cancel() can never DestroyFrame() mid-poll/mid-step!
        bool anyChildCompleted = false;
        for (const auto& st : snapshot) {
            if (!st) continue;
            if (TickOrStepOne(st, safeDt, /*childFollowUpOnly=*/false)) {
                anyChildCompleted = true;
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
                if (!st) continue;
                if (TickOrStepOne(st, 0.0f, /*childFollowUpOnly=*/true)) {
                    anyChildCompleted = true;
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

    // Steps a newly started coroutine synchronously to its first suspension point.
    void StepOne(const std::shared_ptr<Detail::CoroState>& st) noexcept {
        (void)TickOrStepOne(st, 0.0f, /*childFollowUpOnly=*/false);
    }

    // Returns true iff `st` transitioned from Running to a terminal state during this step.
    bool TickOrStepOne(const std::shared_ptr<Detail::CoroState>& st,
                       float                                     dt,
                       bool                                      childFollowUpOnly) noexcept {
        if (!st) return false;

        bool               hasBound   = false;
        bool               needPoll   = false;
        bool               ready      = false;
        Detail::CoroPollFn pollFn     = nullptr;
        void*              pollUd     = nullptr;
        bool               waitInvert = false;

        {
            std::unique_lock lock(mutex_);
            if (st->GetStatus() != CoroStatus::Running) {
                RemoveLocked(st.get());
                const bool destroyNow = !st->inStep.load(std::memory_order_acquire);
                lock.unlock();
                if (destroyNow) {
                    st->DestroyFrame();
                }
                return false;
            }
            if (st->inStep.load(std::memory_order_acquire)) {
                return false;
            }
            if (st->cancelRequested.load(std::memory_order_acquire)) {
                lock.unlock();
                Cancel(st);
                return true;
            }
            if (childFollowUpOnly && st->waitKind != Detail::CoroWaitKind::Child) {
                return false;
            }
            if (!st->handle || st->handle.done()) {
                st->status.store(static_cast<uint8_t>(CoroStatus::Completed), std::memory_order_release);
                RemoveLocked(st.get());
                lock.unlock();
                st->DestroyFrame();
                return true;
            }

            // Pin inStep = true BEFORE unlocking so Cancel() / CancelAll() defer DestroyFrame()
            // until boundObject check, predicate polling, and optional resume complete!
            st->inStep.store(true, std::memory_order_release);
            hasBound = st->hasBoundObject;

            switch (st->waitKind) {
                case Detail::CoroWaitKind::None:
                    ready = true;
                    break;

                case Detail::CoroWaitKind::Frames:
                    if (st->remainingFrames > 0u) {
                        --st->remainingFrames;
                    }
                    ready = (st->remainingFrames == 0u);
                    break;

                case Detail::CoroWaitKind::Seconds:
                    st->remainingSeconds -= dt;
                    ready = (st->remainingSeconds <= 0.0f);
                    break;

                case Detail::CoroWaitKind::Predicate:
                    if (st->pollFn == nullptr) {
                        ready = true;
                    } else {
                        needPoll   = true;
                        pollFn     = st->pollFn;
                        pollUd     = st->pollUd;
                        waitInvert = st->waitInvert;
                    }
                    break;

                case Detail::CoroWaitKind::Child:
                    ready = (!st->childWait || st->childWait->GetStatus() != CoroStatus::Running);
                    break;

                default:
                    ready = true;
                    break;
            }
        }

        bool boundDead = false;
        bool faulted   = false;

        if (hasBound && !st->boundObject.IsAlive()) {
            boundDead = true;
        }

        if (!boundDead && needPoll && !st->cancelRequested.load(std::memory_order_acquire)) {
            SX_TRY {
                const bool res = pollFn(pollUd);
                ready = waitInvert ? !res : res;
            } SX_CATCH_ALL {
#if SX_HAS_EXCEPTIONS
                st->exception = std::current_exception();
#endif
                faulted       = true;
            }
        }

        if (!boundDead && !faulted && ready && !st->cancelRequested.load(std::memory_order_acquire)) {
            Detail::StdCoroHandle<> h{};
            {
                std::lock_guard lock(mutex_);
                if (!st->cancelRequested.load(std::memory_order_acquire) &&
                    st->GetStatus() == CoroStatus::Running &&
                    st->handle && !st->handle.done()) {
                    st->ClearWait();
                    h = st->handle;
                }
            }
            if (h) {
                SX_TRY {
                    h.resume();
                } SX_CATCH_ALL {
#if SX_HAS_EXCEPTIONS
                    st->exception = std::current_exception();
#endif
                    faulted       = true;
                    SX_LOG_ERROR(kCoroLogTag, "Unhandled exception while resuming Unity coroutine.");
                }
            }
        }

        bool finished = false;
        std::shared_ptr<Detail::CoroState> childToCancel;
        {
            std::lock_guard lock(mutex_);
            st->inStep.store(false, std::memory_order_release);

            const bool canceled = boundDead || st->cancelRequested.load(std::memory_order_acquire);
            if (canceled) {
                st->cancelRequested.store(true, std::memory_order_release);
                st->status.store(static_cast<uint8_t>(CoroStatus::Canceled), std::memory_order_release);
                childToCancel = st->childWait;
                RemoveLocked(st.get());
                finished = true;
            } else if (faulted) {
                st->status.store(static_cast<uint8_t>(CoroStatus::Faulted), std::memory_order_release);
                childToCancel = st->childWait;
                RemoveLocked(st.get());
                finished = true;
            } else {
                const CoroStatus cur = st->GetStatus();
                if (cur != CoroStatus::Running || !st->handle || st->handle.done()) {
                    if (cur == CoroStatus::Running) {
                        st->status.store(static_cast<uint8_t>(CoroStatus::Completed), std::memory_order_release);
                    }
                    RemoveLocked(st.get());
                    finished = true;
                }
            }
        }

        if (childToCancel) {
            Cancel(childToCancel);
        }
        if (finished) {
            st->DestroyFrame();
        }
        return finished;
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
