#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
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

// <functional>-free move-only task wrapper with 32B inline SBO.
class DispatchTask {
public:
    using PlainFn = void (*)();

    static constexpr size_t kInlineSize  = 32u;
    static constexpr size_t kInlineAlign = alignof(std::max_align_t);

    constexpr DispatchTask() noexcept = default;
    constexpr DispatchTask(std::nullptr_t) noexcept {}
    constexpr DispatchTask(PlainFn fn) noexcept : plainFn_(fn) {}

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_same_v<Decayed, DispatchTask> &&
                  !std::is_same_v<Decayed, std::nullptr_t> &&
                  !std::is_same_v<Decayed, PlainFn> &&
                  std::is_invocable_r_v<void, Decayed&>>>
    DispatchTask(Fn&& fn) {
        if constexpr (std::is_convertible_v<Decayed, PlainFn>) {
            plainFn_ = static_cast<PlainFn>(fn);
        } else {
            if constexpr (std::is_constructible_v<bool, const Decayed&>) {
                if (!static_cast<bool>(fn)) {
                    return;
                }
            }
            if constexpr (sizeof(Decayed) <= kInlineSize &&
                          alignof(Decayed) <= kInlineAlign &&
                          std::is_nothrow_move_constructible_v<Decayed>) {
                ::new (static_cast<void*>(storage_)) Decayed(std::forward<Fn>(fn));
                ops_ = &InlineOps<Decayed>::kOps;
            } else {
                auto* heapObj = new Decayed(std::forward<Fn>(fn));
                std::memcpy(storage_, &heapObj, sizeof(heapObj));
                ops_ = &HeapOps<Decayed>::kOps;
            }
        }
    }

    DispatchTask(DispatchTask&& other) noexcept {
        MoveFrom(other);
    }

    DispatchTask& operator=(DispatchTask&& other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }

    DispatchTask& operator=(std::nullptr_t) noexcept {
        Reset();
        return *this;
    }

    DispatchTask(const DispatchTask&)            = delete;
    DispatchTask& operator=(const DispatchTask&) = delete;

    ~DispatchTask() noexcept {
        Reset();
    }

    void Reset() noexcept {
        if (ops_) {
            ops_->destroy(storage_);
            ops_ = nullptr;
        }
        plainFn_ = nullptr;
    }

    [[nodiscard]] bool Valid() const noexcept { return plainFn_ != nullptr || ops_ != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void operator()() const {
        if (plainFn_) {
            plainFn_();
        } else if (ops_) {
            ops_->invoke(storage_);
        }
    }

private:
    struct Ops {
        void (*invoke)(const void* storage);
        void (*destroy)(void* storage) noexcept;
        void (*move)(void* dst, void* src) noexcept;
    };

    template <typename F>
    struct InlineOps {
        static void Invoke(const void* storage) {
            (*std::launder(reinterpret_cast<F*>(const_cast<void*>(storage))))();
        }
        static void Destroy(void* storage) noexcept {
            std::launder(reinterpret_cast<F*>(storage))->~F();
        }
        static void Move(void* dst, void* src) noexcept {
            F* srcObj = std::launder(reinterpret_cast<F*>(src));
            ::new (dst) F(std::move(*srcObj));
            srcObj->~F();
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move};
    };

    template <typename F>
    struct HeapOps {
        static void Invoke(const void* storage) {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            (*obj)();
        }
        static void Destroy(void* storage) noexcept {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            delete obj;
        }
        static void Move(void* dst, void* src) noexcept {
            std::memcpy(dst, src, sizeof(F*));
            F* nullObj = nullptr;
            std::memcpy(src, &nullObj, sizeof(F*));
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move};
    };

    void MoveFrom(DispatchTask& other) noexcept {
        plainFn_ = std::exchange(other.plainFn_, nullptr);
        if (other.ops_) {
            ops_ = std::exchange(other.ops_, nullptr);
            ops_->move(storage_, other.storage_);
        }
    }

    PlainFn    plainFn_ = nullptr;
    const Ops* ops_     = nullptr;
    alignas(kInlineAlign) unsigned char storage_[kInlineSize]{};
};

// Explicitly mark the calling thread as the Unity main thread.
// Tick() also records the main thread automatically on its first invocation.
void AttachMainThread() noexcept;

// Returns true if a Unity main thread has been registered via AttachMainThread() or Tick().
[[nodiscard]] bool HasMainThread() noexcept;

// Returns true if the calling thread is the registered Unity main thread.
[[nodiscard]] bool IsMainThread() noexcept;

// Enqueue a task to run on the Unity main thread on a subsequent Tick().
void Post(DispatchTask task);

// Execute `task` synchronously on the Unity main thread.
// Deadlock-safe: if already on the main thread, executes inline immediately.
// Returns true if the task executed, false on timeout or dispatcher shutdown.
[[nodiscard]] bool RunSync(DispatchTask task, uint32_t timeoutMs = 5000);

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
        return RunSync(DispatchTask(std::forward<Fn>(fn)), timeoutMs);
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
