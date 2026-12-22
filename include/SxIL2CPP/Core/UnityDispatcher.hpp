#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace Sx::Dispatcher {

namespace Detail {

template <typename Ret>
struct ResultBox {
    std::optional<Ret> value;
};

} // namespace Detail

// Explicitly mark the calling thread as the Unity main thread.
// Tick() also records the main thread automatically on its first invocation.
void AttachMainThread() noexcept;

// Returns true if a Unity main thread has been registered via AttachMainThread() or Tick().
[[nodiscard]] bool HasMainThread() noexcept;

// Returns true if the calling thread is the registered Unity main thread.
[[nodiscard]] bool IsMainThread() noexcept;

// Enqueue a task to run on the Unity main thread on a subsequent Tick().
void Post(std::function<void()> task);

// Execute `task` synchronously on the Unity main thread.
// Deadlock-safe: if already on the main thread, executes inline immediately.
// Returns true if the task executed, false on timeout or dispatcher shutdown.
[[nodiscard]] bool RunSync(std::function<void()> task, uint32_t timeoutMs = 5000);

// Convenience typed wrapper over RunSync.
// Heap-allocates ResultBox<Ret> and task state via shared_ptr so stack UAF
// is structurally impossible even if RunSync times out while Running.
template <typename Fn>
[[nodiscard]] auto RunSyncResult(Fn&& fn, uint32_t timeoutMs = 5000)
    -> std::conditional_t<std::is_void_v<std::invoke_result_t<Fn>>,
                          bool,
                          std::optional<std::invoke_result_t<Fn>>> {
    using Ret = std::invoke_result_t<Fn>;
    if constexpr (std::is_void_v<Ret>) {
        return RunSync(std::forward<Fn>(fn), timeoutMs);
    } else {
        auto box = std::make_shared<Detail::ResultBox<Ret>>();
        auto fnHolder = std::make_shared<std::decay_t<Fn>>(std::forward<Fn>(fn));
        const bool ok = RunSync([box, fnHolder]() {
            box->value.emplace((*fnHolder)());
        }, timeoutMs);
        if (!ok) return std::nullopt;
        return std::move(box->value);
    }
}

// Drain queued tasks on the Unity main thread. Call from a hooked Unity main-thread
// callback (e.g. Update / LateUpdate / Present).
// maxTasks == 0 drains all currently queued tasks. Returns the number of tasks executed.
size_t Tick(size_t maxTasks = 0) noexcept;

// Number of tasks currently waiting in the queue.
[[nodiscard]] size_t PendingCount() noexcept;

// Reset & wake all pending RunSync waiters (called automatically by Sx::Shutdown()).
void Shutdown() noexcept;

// Re-enable the dispatcher after a Shutdown() (called automatically by Sx::Init()).
void Reset() noexcept;

} // namespace Sx::Dispatcher
