#pragma once

#include "../Platform/Platform.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace Sx::Hook {

inline constexpr size_t   kQuiescenceStripes          = 16u;
inline constexpr size_t   kQuiescenceCacheLine        = 64u;
inline constexpr uint32_t kDefaultQuiescenceTimeoutMs = 2000u;

class QuiescenceSlot;

namespace Detail {

inline constexpr size_t kMaxTrackedSelfSlots = 64u;

// Round-robin stripe allocator (called at most once per OS thread).
[[nodiscard]] size_t AllocateQuiescenceStripe() noexcept;

struct ThreadQuiescenceEntry {
    const QuiescenceSlot* slot  = nullptr;
    uint32_t              depth = 0u;
};

struct ThreadQuiescenceState {
    uint8_t               stripePlusOne = 0u; // 0 = unassigned, 1..16 = stripe + 1
    uint8_t               count         = 0u;
    ThreadQuiescenceEntry entries[kMaxTrackedSelfSlots]{};
};

// Shared across all translation units via inline linkage; constant-initialized
// (zero dynamic TLS init guard, zero TLS destructor, zero OS/thread headers).
[[nodiscard]] inline ThreadQuiescenceState& GetThreadQuiescenceState() noexcept {
    thread_local ThreadQuiescenceState state{};
    return state;
}

[[nodiscard]] inline size_t CurrentThreadStripe() noexcept {
    ThreadQuiescenceState& st = GetThreadQuiescenceState();
    uint8_t v = st.stripePlusOne;
    if (v == 0u) {
        v = static_cast<uint8_t>((AllocateQuiescenceStripe() & (kQuiescenceStripes - 1u)) + 1u);
        st.stripePlusOne = v;
    }
    return static_cast<size_t>(v - 1u);
}

inline void PushSelfQuiescence(const QuiescenceSlot* slot) noexcept {
    ThreadQuiescenceState& st = GetThreadQuiescenceState();
    for (uint8_t i = 0u; i < st.count; ++i) {
        if (st.entries[i].slot == slot) {
            ++st.entries[i].depth;
            return;
        }
    }
    if (st.count < kMaxTrackedSelfSlots) {
        st.entries[st.count].slot  = slot;
        st.entries[st.count].depth = 1u;
        ++st.count;
    }
}

inline void PopSelfQuiescence(const QuiescenceSlot* slot) noexcept {
    ThreadQuiescenceState& st = GetThreadQuiescenceState();
    for (uint8_t i = st.count; i > 0u; --i) {
        const uint8_t idx = static_cast<uint8_t>(i - 1u);
        if (st.entries[idx].slot == slot) {
            if (st.entries[idx].depth > 1u) {
                --st.entries[idx].depth;
            } else {
                const uint8_t last = static_cast<uint8_t>(st.count - 1u);
                if (idx != last) {
                    st.entries[idx] = st.entries[last];
                }
                st.entries[last].slot  = nullptr;
                st.entries[last].depth = 0u;
                --st.count;
            }
            return;
        }
    }
}

[[nodiscard]] inline int64_t CurrentThreadQuiescenceDepth(const QuiescenceSlot* slot) noexcept {
    if (slot == nullptr) {
        return 0;
    }
    const ThreadQuiescenceState& st = GetThreadQuiescenceState();
    for (uint8_t i = 0u; i < st.count; ++i) {
        if (st.entries[i].slot == slot) {
            return static_cast<int64_t>(st.entries[i].depth);
        }
    }
    return 0;
}

} // namespace Detail

// -----------------------------------------------------------------------------
// QuiescenceSlot: Cache-line-striped (16 x 64B) lock-free in-flight call tracker
// -----------------------------------------------------------------------------
// Each OS thread maps once to a dedicated stripe (round-robin modulo 16), so
// concurrent detour entries/exits across CPU cores incur zero lock contention
// and zero cache-line false sharing.
// -----------------------------------------------------------------------------
class QuiescenceSlot {
public:
    QuiescenceSlot() noexcept = default;
    ~QuiescenceSlot() noexcept = default;

    QuiescenceSlot(const QuiescenceSlot&)            = delete;
    QuiescenceSlot& operator=(const QuiescenceSlot&) = delete;
    QuiescenceSlot(QuiescenceSlot&&)                 = delete;
    QuiescenceSlot& operator=(QuiescenceSlot&&)      = delete;

    // Enter a detour protected by this slot. Returns the stripe index to pass to Leave().
    [[nodiscard]] SX_FORCEINLINE size_t Enter() noexcept {
        const size_t stripe = Detail::CurrentThreadStripe();
        stripes_[stripe].active.fetch_add(1, std::memory_order_seq_cst);
        Detail::PushSelfQuiescence(this);
        return stripe;
    }

    // Leave a detour previously entered on `stripe`.
    SX_FORCEINLINE void Leave(size_t stripe) noexcept {
        Detail::PopSelfQuiescence(this);
        stripes_[stripe & (kQuiescenceStripes - 1u)].active.fetch_sub(1, std::memory_order_release);
    }

    // Sum of all active in-flight calls across all 16 stripes.
    [[nodiscard]] int64_t ActiveCount() const noexcept {
        int64_t total = 0;
        for (size_t i = 0u; i < kQuiescenceStripes; ++i) {
            total += static_cast<int64_t>(stripes_[i].active.load(std::memory_order_acquire));
        }
        return total;
    }

    // Number of nested active calls on THIS slot held by the calling thread.
    [[nodiscard]] int64_t SelfActiveCount() const noexcept {
        return Detail::CurrentThreadQuiescenceDepth(this);
    }

    // True when no OTHER thread currently has an active detour in this slot.
    [[nodiscard]] bool IsQuiescentForCaller() const noexcept {
        return ActiveCount() <= SelfActiveCount();
    }

    // True when zero threads (including the calling thread) are inside this slot.
    [[nodiscard]] bool IsIdle() const noexcept {
        return ActiveCount() <= 0;
    }

private:
    struct alignas(kQuiescenceCacheLine) Stripe {
        std::atomic<int32_t> active{0};
        uint8_t              pad[kQuiescenceCacheLine - sizeof(std::atomic<int32_t>)]{};
    };
    static_assert(sizeof(Stripe) == kQuiescenceCacheLine, "Quiescence stripe must be exactly 64 bytes");
    static_assert(alignof(Stripe) == kQuiescenceCacheLine, "Quiescence stripe must be 64-byte aligned");

    Stripe stripes_[kQuiescenceStripes]{};
};

// -----------------------------------------------------------------------------
// QuiescenceGuard: Zero-overhead RAII active-detour guard
// -----------------------------------------------------------------------------
// Non-copyable and non-movable so a guard can never migrate across threads.
// C++17/20 guaranteed copy elision supports `auto g = hook.EnterQuiescence();`.
// -----------------------------------------------------------------------------
class QuiescenceGuard {
public:
    explicit QuiescenceGuard(QuiescenceSlot& slot) noexcept
        : slot_(&slot)
        , stripe_(slot.Enter()) {}

    explicit QuiescenceGuard(QuiescenceSlot* slot) noexcept
        : slot_(slot)
        , stripe_(slot ? slot->Enter() : 0u) {}

    ~QuiescenceGuard() noexcept {
        if (slot_ != nullptr) {
            slot_->Leave(stripe_);
        }
    }

    QuiescenceGuard(const QuiescenceGuard&)            = delete;
    QuiescenceGuard& operator=(const QuiescenceGuard&) = delete;
    QuiescenceGuard(QuiescenceGuard&&)                 = delete;
    QuiescenceGuard& operator=(QuiescenceGuard&&)      = delete;

private:
    QuiescenceSlot* slot_   = nullptr;
    size_t          stripe_ = 0u;
};

// Wait until all in-flight detours on `slot` (excluding the calling thread's
// own active nested frames, preventing self-deadlock on self-unhook) exit,
// or until `timeoutMs` elapses. Returns true if quiescent, false on timeout.
[[nodiscard]] bool WaitForQuiescence(QuiescenceSlot& slot,
                                     uint32_t        timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept;

// Wait until all provided slots become quiescent within a single shared timeout budget.
// Returns true iff every non-null slot became quiescent before the deadline.
[[nodiscard]] bool WaitForQuiescenceBatch(QuiescenceSlot* const* slots,
                                          size_t                 count,
                                          uint32_t               timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept;

} // namespace Sx::Hook
