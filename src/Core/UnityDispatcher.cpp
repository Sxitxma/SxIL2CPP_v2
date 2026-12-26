#include "../../include/SxIL2CPP/Core/UnityDispatcher.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>

namespace Sx::Dispatcher {

namespace {

enum class TaskState : uint8_t {
    Pending = 0,
    Running,
    Completed,
    TimedOut,
};

struct SyncState {
    std::mutex              mutex;
    std::condition_variable cv;
    TaskState               state     = TaskState::Pending;
    bool                    succeeded = false;
};

struct QueuedTask {
    DispatchTask               fn;
    std::shared_ptr<SyncState> sync;
};

struct DispatcherState {
    std::mutex             mutex;
    std::deque<QueuedTask> queue;
    std::atomic<uint64_t>  mainThreadId{0};
    std::atomic<bool>      shuttingDown{false};
};

DispatcherState& State() noexcept {
    static DispatcherState instance;
    return instance;
}

} // namespace

void AttachMainThread() noexcept {
    State().mainThreadId.store(Platform::CurrentThreadId(), std::memory_order_release);
}

bool HasMainThread() noexcept {
    return State().mainThreadId.load(std::memory_order_acquire) != 0;
}

bool IsMainThread() noexcept {
    const uint64_t mainId = State().mainThreadId.load(std::memory_order_acquire);
    return mainId != 0 && mainId == Platform::CurrentThreadId();
}

void Post(DispatchTask task) {
    if (!task) return;
    auto& st = State();
    if (st.shuttingDown.load(std::memory_order_acquire)) return;

    std::lock_guard lock(st.mutex);
    if (st.shuttingDown.load(std::memory_order_acquire)) return;
    st.queue.push_back(QueuedTask{std::move(task), nullptr});
}

bool RunSync(DispatchTask task, uint32_t timeoutMs) {
    if (!task) return false;
    auto& st = State();
    if (st.shuttingDown.load(std::memory_order_acquire)) return false;

    // Deadlock-safe inline execution when already on the Unity main thread
    if (IsMainThread()) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            task();
            return true;
        } catch (...) {
            SX_LOG_ERROR("UnityDispatcher", "Unhandled exception in inline RunSync task.");
            return false;
        }
#else
        task();
        return true;
#endif
    }

    auto sync = std::make_shared<SyncState>();
    {
        std::lock_guard lock(st.mutex);
        if (st.shuttingDown.load(std::memory_order_acquire)) return false;
        st.queue.push_back(QueuedTask{std::move(task), sync});
    }

    std::unique_lock syncLock(sync->mutex);
    sync->cv.wait_for(
        syncLock,
        std::chrono::milliseconds(timeoutMs),
        [&sync]() {
            return sync->state == TaskState::Completed || sync->state == TaskState::TimedOut;
        });

    if (sync->state == TaskState::Completed) {
        return sync->succeeded;
    }

    if (sync->state == TaskState::Pending) {
        // Cancel before Tick() ever starts it so item.fn() is guaranteed to be skipped.
        sync->state = TaskState::TimedOut;
        return false;
    }

    if (sync->state == TaskState::Running) {
        // Task already began on the main thread right at timeout: wait briefly for completion.
        sync->cv.wait_for(
            syncLock,
            std::chrono::milliseconds(50),
            [&sync]() { return sync->state == TaskState::Completed; });
        if (sync->state == TaskState::Completed) {
            return sync->succeeded;
        }
    }

    return false;
}

size_t Tick(size_t maxTasks) noexcept {
    auto& st = State();
    if (st.shuttingDown.load(std::memory_order_acquire)) {
        return 0;
    }
    if (st.mainThreadId.load(std::memory_order_acquire) == 0) {
        st.mainThreadId.store(Platform::CurrentThreadId(), std::memory_order_release);
    }

    std::deque<QueuedTask> batch;
    {
        std::lock_guard lock(st.mutex);
        if (st.shuttingDown.load(std::memory_order_acquire) || st.queue.empty()) return 0;

        if (maxTasks == 0 || maxTasks >= st.queue.size()) {
            batch.swap(st.queue);
        } else {
            for (size_t i = 0; i < maxTasks; ++i) {
                batch.push_back(std::move(st.queue.front()));
                st.queue.pop_front();
            }
        }
    }

    size_t executed = 0;
    for (auto& item : batch) {
        if (st.shuttingDown.load(std::memory_order_acquire)) {
            item.fn.Reset();
            if (item.sync) {
                {
                    std::lock_guard lock(item.sync->mutex);
                    if (item.sync->state == TaskState::Pending) {
                        item.sync->succeeded = false;
                        item.sync->state     = TaskState::Completed;
                    }
                }
                item.sync->cv.notify_all();
            }
            continue;
        }

        if (item.sync) {
            std::lock_guard lock(item.sync->mutex);
            if (item.sync->state != TaskState::Pending) {
                // Timed out or cancelled before execution began — skip cleanly.
                item.fn.Reset();
                continue;
            }
            item.sync->state = TaskState::Running;
        }

        bool ok = false;
        if (item.fn) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
            try {
                item.fn();
                ok = true;
            } catch (...) {
                SX_LOG_ERROR("UnityDispatcher", "Unhandled exception while executing dispatched task.");
            }
#else
            item.fn();
            ok = true;
#endif
            ++executed;
            // Release task captures on the main thread before notifying the waiter.
            item.fn.Reset();
        }

        if (item.sync) {
            {
                std::lock_guard lock(item.sync->mutex);
                item.sync->succeeded = ok;
                item.sync->state = TaskState::Completed;
            }
            item.sync->cv.notify_all();
        }
    }

    return executed;
}

size_t PendingCount() noexcept {
    auto& st = State();
    std::lock_guard lock(st.mutex);
    return st.queue.size();
}

void Shutdown() noexcept {
    auto& st = State();
    st.shuttingDown.store(true, std::memory_order_release);

    std::deque<QueuedTask> leftover;
    {
        std::lock_guard lock(st.mutex);
        leftover.swap(st.queue);
    }

    for (auto& item : leftover) {
        item.fn = nullptr;
        if (item.sync) {
            {
                std::lock_guard lock(item.sync->mutex);
                if (item.sync->state == TaskState::Pending) {
                    item.sync->succeeded = false;
                    item.sync->state = TaskState::Completed;
                }
            }
            item.sync->cv.notify_all();
        }
    }

    st.mainThreadId.store(0, std::memory_order_release);
}

void Reset() noexcept {
    auto& st = State();
    st.shuttingDown.store(false, std::memory_order_release);
}

} // namespace Sx::Dispatcher
