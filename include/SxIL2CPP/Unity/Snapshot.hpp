#pragma once

#include "UnityObject.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// TripleSnapshot<T>: Wait-Free SPSC Triple Buffer (Main Thread -> Render Thread)
//
// Designed for publishing frame snapshots (camera matrices, entity positions,
// HUD state) on the Unity main thread and consuming them at 1000+ FPS on a
// DX11/DX12/Vulkan/GLES/Metal ImGui render thread with:
//   - ZERO locks, ZERO mutexes, ZERO CAS retry loops (strictly O(1) wait-free)
//   - ZERO allocations on Read() or Publish() (reuses internal slot storage)
//   - ZERO IL2CPP calls on the consumer thread
//
// Threading contract:
//   - Producer thread (Unity main thread): WriteSlot(), Publish(), PublishValue()
//   - Consumer thread (render thread):     Read(), Peek()
//   - Any thread:                          Generation(), HasNew()
// -----------------------------------------------------------------------------
#if defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

template <typename T>
class TripleSnapshot {
public:
    TripleSnapshot() = default;

    explicit TripleSnapshot(const T& initialValue)
        : buf_{{{initialValue}, {initialValue}, {initialValue}}} {}

    TripleSnapshot(const TripleSnapshot&)            = delete;
    TripleSnapshot& operator=(const TripleSnapshot&) = delete;
    TripleSnapshot(TripleSnapshot&&)                 = delete;
    TripleSnapshot& operator=(TripleSnapshot&&)      = delete;
    ~TripleSnapshot()                                = default;

    // Producer-only: obtain mutable reference to the inactive back-buffer slot.
    // Callers may reuse vector capacities inside T before calling Publish().
    [[nodiscard]] T& WriteSlot() noexcept {
        return buf_[writeIdx_].value;
    }

    // Producer-only: atomically publish WriteSlot() for the consumer and rotate
    // to the previously unconsumed/returned spare slot (wait-free).
    void Publish() noexcept {
        const uint8_t nextState = static_cast<uint8_t>((writeIdx_ & kIdxMask) | kDirtyBit);
        const uint8_t prevState = state_.exchange(nextState, std::memory_order_acq_rel);
        writeIdx_ = static_cast<uint8_t>(prevState & kIdxMask);
        generation_.fetch_add(1u, std::memory_order_release);
    }

    // Producer-only convenience: assign into WriteSlot() and Publish().
    void PublishValue(const T& value) {
        buf_[writeIdx_].value = value;
        Publish();
    }

    void PublishValue(T&& value) {
        buf_[writeIdx_].value = std::move(value);
        Publish();
    }

    // Consumer-only: if a newer snapshot was published, atomically swap to it
    // (wait-free) and return a stable const reference valid until the next Read().
    [[nodiscard]] const T& Read() noexcept {
        const uint8_t cur = state_.load(std::memory_order_relaxed);
        if ((cur & kDirtyBit) != 0u) {
            const uint8_t prev = state_.exchange(
                static_cast<uint8_t>(readIdx_ & kIdxMask),
                std::memory_order_acq_rel);
            readIdx_ = static_cast<uint8_t>(prev & kIdxMask);
        }
        return buf_[readIdx_].value;
    }

    // Consumer-only: inspect the currently held read slot without swapping.
    [[nodiscard]] const T& Peek() const noexcept {
        return buf_[readIdx_].value;
    }

    // Any-thread: returns true if the producer has published a snapshot not yet consumed.
    [[nodiscard]] bool HasNew() const noexcept {
        return (state_.load(std::memory_order_acquire) & kDirtyBit) != 0u;
    }

    // Any-thread: monotonically increasing count of Publish() calls completed.
    [[nodiscard]] uint64_t Generation() const noexcept {
        return generation_.load(std::memory_order_acquire);
    }

private:
    static constexpr size_t  kCacheLine = 64u;
    static constexpr uint8_t kIdxMask   = 0x03u;
    static constexpr uint8_t kDirtyBit  = 0x04u;

    struct alignas(kCacheLine) AlignedSlot {
        T value{};
    };

    // Invariant: {readIdx_, state_ & kIdxMask, writeIdx_} is always a permutation of {0, 1, 2}.
    // Cache-line isolated across slots, shared atomic state, producer cursor, and consumer cursor.
    std::array<AlignedSlot, 3>             buf_{};
    alignas(kCacheLine) std::atomic<uint8_t>  state_{1u};       // readyIdx = 1, dirty = 0
    std::atomic<uint64_t>                  generation_{0u};
    alignas(kCacheLine) uint8_t            writeIdx_ = 2u;      // producer-private
    alignas(kCacheLine) uint8_t            readIdx_  = 0u;      // consumer-private
};

#if defined(_MSC_VER)
    #pragma warning(pop)
#endif

// -----------------------------------------------------------------------------
// UnityObjectCache<T>: Self-Compacting Weak Cache of UnityEngine.Object Handles
//
// Stores UnityObjectPtr<T> (GcWeakRef + native m_CachedPtr alive check) so cached
// entities never leak across scene unloads and never dereference destroyed native
// Unity objects. ForEachAlive() promotes each live entry to a temporary strong
// GcRoot for the duration of the callback, handles re-entrant Add()/Clear() safely,
// and compacts dead entries once iteration finishes.
// -----------------------------------------------------------------------------
template <typename T = UnityObject>
class UnityObjectCache {
public:
    UnityObjectCache() noexcept = default;

    UnityObjectCache(const UnityObjectCache&)            = delete;
    UnityObjectCache& operator=(const UnityObjectCache&) = delete;

    UnityObjectCache(UnityObjectCache&& other) noexcept
        : entries_(std::move(other.entries_))
        , pendingAdds_(std::move(other.pendingAdds_))
        , iterationDepth_(std::exchange(other.iterationDepth_, 0u))
        , clearRequested_(std::exchange(other.clearRequested_, false)) {}

    UnityObjectCache& operator=(UnityObjectCache&& other) noexcept {
        if (this != &other) {
            entries_        = std::move(other.entries_);
            pendingAdds_    = std::move(other.pendingAdds_);
            iterationDepth_ = std::exchange(other.iterationDepth_, 0u);
            clearRequested_ = std::exchange(other.clearRequested_, false);
        }
        return *this;
    }

    ~UnityObjectCache() noexcept = default;

    // Adds an alive Unity handle to the cache. Dead or null handles are ignored.
    // Re-entrancy safe when called from inside ForEachAlive().
    bool Add(T obj) {
        if (!UnityObject(obj.Raw()).IsAlive()) {
            return false;
        }
        if (iterationDepth_ > 0u) {
            pendingAdds_.emplace_back(obj);
        } else {
            entries_.emplace_back(obj);
        }
        return true;
    }

    void Clear() noexcept {
        if (iterationDepth_ > 0u) {
            clearRequested_ = true;
            pendingAdds_.clear();
            return;
        }
        entries_.clear();
        pendingAdds_.clear();
        clearRequested_ = false;
    }

    void Reserve(size_t capacity) {
        entries_.reserve(capacity);
    }

    // Removes all GC-collected or Unity-destroyed entries in a single linear pass.
    // Returns the number of pruned entries (deferred safely if currently iterating).
    size_t PruneDead() noexcept {
        if (iterationDepth_ > 0u) {
            return 0u;
        }
        size_t writeIdx = 0u;
        const size_t count = entries_.size();
        for (size_t readIdx = 0u; readIdx < count; ++readIdx) {
            if (!entries_[readIdx].IsAlive()) {
                continue;
            }
            if (writeIdx != readIdx) {
                entries_[writeIdx] = std::move(entries_[readIdx]);
            }
            ++writeIdx;
        }
        const size_t removed = count - writeIdx;
        if (removed > 0u) {
            entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(writeIdx), entries_.end());
        }
        return removed;
    }

    // Iterates all alive entries while compacting dead/destroyed entries safely.
    // Each visited object is strongly rooted via LockedUnityObject<T> for the
    // duration of fn(). Safe under re-entrant Add(), Clear(), PruneDead(), and
    // nested ForEachAlive() calls.
    template <typename Fn>
    void ForEachAlive(Fn&& fn) {
        struct IterationGuard {
            UnityObjectCache& self;

            explicit IterationGuard(UnityObjectCache& s) noexcept : self(s) {
                ++self.iterationDepth_;
            }

            ~IterationGuard() {
                --self.iterationDepth_;
                if (self.iterationDepth_ == 0u) {
                    if (self.clearRequested_) {
                        self.entries_.clear();
                        self.clearRequested_ = false;
                    } else {
                        (void)self.PruneDead();
                    }
                    if (!self.pendingAdds_.empty()) {
                        self.entries_.reserve(self.entries_.size() + self.pendingAdds_.size());
                        for (auto& added : self.pendingAdds_) {
                            self.entries_.push_back(std::move(added));
                        }
                        self.pendingAdds_.clear();
                    }
                }
            }
        } guard(*this);

        const size_t count = entries_.size();
        for (size_t readIdx = 0u; readIdx < count; ++readIdx) {
            if (clearRequested_) {
                break;
            }
            LockedUnityObject<T> locked = entries_[readIdx].LockAlive();
            if (!locked) {
                continue;
            }

            if constexpr (std::is_invocable_v<Fn&, T>) {
                if constexpr (std::is_same_v<std::invoke_result_t<Fn&, T>, bool>) {
                    if (!fn(locked.Get())) {
                        break;
                    }
                } else {
                    fn(locked.Get());
                }
            } else {
                if constexpr (std::is_same_v<std::invoke_result_t<Fn&, const LockedUnityObject<T>&>, bool>) {
                    if (!fn(locked)) {
                        break;
                    }
                } else {
                    fn(locked);
                }
            }
        }
    }

    // Counts currently alive entries (GC target non-null and m_CachedPtr non-null).
    [[nodiscard]] size_t AliveCount() const noexcept {
        size_t alive = 0u;
        if (!clearRequested_) {
            for (const auto& entry : entries_) {
                if (entry.IsAlive()) {
                    ++alive;
                }
            }
        }
        for (const auto& pending : pendingAdds_) {
            if (pending.IsAlive()) {
                ++alive;
            }
        }
        return alive;
    }

    [[nodiscard]] size_t Size() const noexcept {
        return (clearRequested_ ? 0u : entries_.size()) + pendingAdds_.size();
    }
    [[nodiscard]] bool Empty() const noexcept { return Size() == 0u; }
    [[nodiscard]] std::span<const UnityObjectPtr<T>> Entries() const noexcept { return entries_; }

private:
    std::vector<UnityObjectPtr<T>> entries_;
    std::vector<UnityObjectPtr<T>> pendingAdds_;
    uint32_t                       iterationDepth_ = 0u;
    bool                           clearRequested_ = false;
};

} // namespace Sx::Unity
