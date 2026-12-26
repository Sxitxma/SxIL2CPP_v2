#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace Sx {

using ShutdownHookFn = void (*)();

// <functional>-free move-only callable holder for token-based shutdown hooks.
class ShutdownCallback {
public:
    static constexpr size_t kInlineSize  = 32u;
    static constexpr size_t kInlineAlign = alignof(std::max_align_t);

    constexpr ShutdownCallback() noexcept = default;
    constexpr ShutdownCallback(std::nullptr_t) noexcept {}
    constexpr ShutdownCallback(ShutdownHookFn fn) noexcept : plainFn_(fn) {}

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_same_v<Decayed, ShutdownCallback> &&
                  !std::is_same_v<Decayed, std::nullptr_t> &&
                  !std::is_same_v<Decayed, ShutdownHookFn> &&
                  std::is_invocable_r_v<void, Decayed&>>>
    ShutdownCallback(Fn&& fn) {
        if constexpr (std::is_convertible_v<Decayed, ShutdownHookFn>) {
            plainFn_ = static_cast<ShutdownHookFn>(fn);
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

    ShutdownCallback(ShutdownCallback&& other) noexcept {
        MoveFrom(other);
    }

    ShutdownCallback& operator=(ShutdownCallback&& other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }

    ShutdownCallback(const ShutdownCallback&)            = delete;
    ShutdownCallback& operator=(const ShutdownCallback&) = delete;

    ~ShutdownCallback() noexcept {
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

    void MoveFrom(ShutdownCallback& other) noexcept {
        plainFn_ = std::exchange(other.plainFn_, nullptr);
        if (other.ops_) {
            ops_ = std::exchange(other.ops_, nullptr);
            ops_->move(storage_, other.storage_);
        }
    }

    ShutdownHookFn plainFn_ = nullptr;
    const Ops*     ops_     = nullptr;
    alignas(kInlineAlign) unsigned char storage_[kInlineSize]{};
};

// Register a persistent C-style shutdown hook (deduplicated by function pointer).
// Invoked in LIFO order during Sx::Shutdown().
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

// Register a callable shutdown hook. Returns a non-zero token that can be passed to UnregisterShutdownHook.
// If oneShot is true, the hook is automatically removed after running once.
uint64_t RegisterShutdownHook(ShutdownCallback callback, bool oneShot = false);

// Remove a previously registered callable shutdown hook.
void UnregisterShutdownHook(uint64_t token) noexcept;

// Internal: invoked by Sx::Shutdown() to clear all registered caches and subsystems.
void RunShutdownHooks() noexcept;

} // namespace Sx
