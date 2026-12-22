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
template <typename T>
class TripleSnapshot {
public:
    TripleSnapshot() = default;

    explicit TripleSnapshot(const T& initialValue)
        : buf_{initialValue, initialValue, initialValue} {}

    TripleSnapshot(const TripleSnapshot&)            = delete;
    TripleSnapshot& operator=(const TripleSnapshot&) = delete;
    TripleSnapshot(TripleSnapshot&&)                 = delete;
    TripleSnapshot& operator=(TripleSnapshot&&)      = delete;
    ~TripleSnapshot()                                = default;

    // Producer-only: obtain mutable reference to the inactive back-buffer slot.
    // Callers may reuse vector capacities inside T before calling Publish().
    [[nodiscard]] T& WriteSlot() noexcept {
        return buf_[writeIdx_];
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
        buf_[writeIdx_] = value;
        Publish();
    }

    void PublishValue(T&& value) {
        buf_[writeIdx_] = std::move(value);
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
        return buf_[readIdx_];
    }

    // Consumer-only: inspect the currently held read slot without swapping.
    [[nodiscard]] const T& Peek() const noexcept {
        return buf_[readIdx_];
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
    static constexpr uint8_t kIdxMask  = 0x03u;
    static constexpr uint8_t kDirtyBit = 0x04u;

    // Invariant: {readIdx_, state_ & kIdxMask, writeIdx_} is always a permutation of {0, 1, 2}.
    std::array<T, 3>      buf_{};
    std::atomic<uint8_t>  state_{1u};       // readyIdx = 1, dirty = 0
    std::atomic<uint64_t> generation_{0u};
    uint8_t               writeIdx_ = 2u;   // producer-private
    uint8_t               readIdx_  = 0u;   // consumer-private
};

// -----------------------------------------------------------------------------
// UnityObjectCache<T>: Self-Compacting Weak Cache of UnityEngine.Object Handles
//
// Stores UnityObjectPtr<T> (GcWeakRef + native m_CachedPtr alive check) so cached
// entities never leak across scene unloads and never dereference destroyed native
// Unity objects. ForEachAlive() promotes each live entry to a temporary strong
// GcRoot for the duration of the callback and compacts dead entries in one pass.
// -----------------------------------------------------------------------------
template <typename T = UnityObject>
class UnityObjectCache {
public:
    UnityObjectCache() noexcept = default;

    UnityObjectCache(const UnityObjectCache&)            = delete;
    UnityObjectCache& operator=(const UnityObjectCache&) = delete;
    UnityObjectCache(UnityObjectCache&&) noexcept        = default;
    UnityObjectCache& operator=(UnityObjectCache&&) noexcept = default;
    ~UnityObjectCache() noexcept                         = default;

    // Adds an alive Unity handle to the cache. Dead or null handles are ignored.
    // Returns true if the handle was added.
    bool Add(T obj) {
        if (!UnityObject(obj.Raw()).IsAlive()) {
            return false;
        }
        entries_.emplace_back(obj);
        return true;
    }

    void Clear() noexcept {
        entries_.clear();
    }

    void Reserve(size_t capacity) {
        entries_.reserve(capacity);
    }

    // Removes all GC-collected or Unity-destroyed entries in a single linear pass.
    // Returns the number of pruned entries.
    size_t PruneDead() noexcept {
        size_t writeIdx = 0;
        const size_t count = entries_.size();
        for (size_t readIdx = 0; readIdx < count; ++readIdx) {
            if (!entries_[readIdx].IsAlive()) {
                continue;
            }
            if (writeIdx != readIdx) {
                entries_[writeIdx] = std::move(entries_[readIdx]);
            }
            ++writeIdx;
        }
        const size_t removed = count - writeIdx;
        if (removed > 0) {
            entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(writeIdx), entries_.end());
        }
        return removed;
    }

    // Iterates all alive entries while compacting dead/destroyed entries in one
    // linear pass. Each visited object is strongly rooted via LockedUnityObject<T>
    // for the duration of fn(). Supports callbacks taking either T or
    // const LockedUnityObject<T>&, and returning either void or bool (false = stop).
    template <typename Fn>
    void ForEachAlive(Fn&& fn) {
        size_t writeIdx = 0;
        const size_t count = entries_.size();
        size_t readIdx = 0;
        bool stopped = false;

        for (; readIdx < count; ++readIdx) {
            LockedUnityObject<T> locked = entries_[readIdx].LockAlive();
            if (!locked) {
                continue;
            }
            if (writeIdx != readIdx) {
                entries_[writeIdx] = std::move(entries_[readIdx]);
            }
            ++writeIdx;

            if constexpr (std::is_invocable_v<Fn&, T>) {
                if constexpr (std::is_same_v<std::invoke_result_t<Fn&, T>, bool>) {
                    if (!fn(locked.Get())) {
                        ++readIdx;
                        stopped = true;
                        break;
                    }
                } else {
                    fn(locked.Get());
                }
            } else {
                if constexpr (std::is_same_v<std::invoke_result_t<Fn&, const LockedUnityObject<T>&>, bool>) {
                    if (!fn(locked)) {
                        ++readIdx;
                        stopped = true;
                        break;
                    }
                } else {
                    fn(locked);
                }
            }
        }

        // Preserve any unvisited tail entries if the callback requested early exit.
        if (stopped) {
            for (; readIdx < count; ++readIdx) {
                if (writeIdx != readIdx) {
                    entries_[writeIdx] = std::move(entries_[readIdx]);
                }
                ++writeIdx;
            }
        }

        if (writeIdx < count) {
            entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(writeIdx), entries_.end());
        }
    }

    // Counts currently alive entries (GC target non-null and m_CachedPtr non-null).
    [[nodiscard]] size_t AliveCount() const noexcept {
        size_t alive = 0;
        for (const auto& entry : entries_) {
            if (entry.IsAlive()) {
                ++alive;
            }
        }
        return alive;
    }

    [[nodiscard]] size_t Size() const noexcept { return entries_.size(); }
    [[nodiscard]] bool Empty() const noexcept { return entries_.empty(); }
    [[nodiscard]] std::span<const UnityObjectPtr<T>> Entries() const noexcept { return entries_; }

private:
    std::vector<UnityObjectPtr<T>> entries_;
};

} // namespace Sx::Unity
