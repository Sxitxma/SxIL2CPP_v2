#pragma once

#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"
#include "../Platform/Platform.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef SX_ENABLE_WATCH
    #define SX_ENABLE_WATCH 0
#endif

namespace Sx {
class Field;
class Object;
} // namespace Sx

namespace Sx::Watch {

// -----------------------------------------------------------------------------
// FieldRef: Ultra-thin, zero-<functional> FieldInfo* wrapper convertible to/from Sx::Field
// -----------------------------------------------------------------------------
class FieldRef {
public:
    constexpr FieldRef() noexcept = default;
    constexpr explicit FieldRef(FieldInfo* raw) noexcept : raw_(raw) {}

    template <typename F>
        requires std::is_same_v<std::remove_cvref_t<F>, Sx::Field>
    constexpr FieldRef(const F& field) noexcept : raw_(field.Raw()) {}

    template <typename F = Sx::Field>
        requires std::is_same_v<F, Sx::Field>
    [[nodiscard]] constexpr operator F() const noexcept {
        return F(raw_);
    }

    [[nodiscard]] constexpr FieldInfo* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool       Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool       operator==(const FieldRef&) const noexcept = default;

    template <typename F>
        requires std::is_same_v<std::remove_cvref_t<F>, Sx::Field>
    [[nodiscard]] constexpr bool operator==(const F& rhs) const noexcept {
        return raw_ == rhs.Raw();
    }

#if defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH
    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] size_t           Offset() const noexcept;
    [[nodiscard]] uint32_t         Flags() const noexcept;
    [[nodiscard]] bool             IsStatic() const noexcept;
#else
    [[nodiscard]] constexpr std::string_view Name() const noexcept { return {}; }
    [[nodiscard]] constexpr size_t           Offset() const noexcept { return 0u; }
    [[nodiscard]] constexpr uint32_t         Flags() const noexcept { return 0u; }
    [[nodiscard]] constexpr bool             IsStatic() const noexcept { return false; }
#endif

private:
    FieldInfo* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Tier 1: FieldDiff — Snapshot delta + ready-to-copy Sx::FieldQuery snippet
// -----------------------------------------------------------------------------
struct FieldDiff {
    FieldRef    field{};
    size_t      offset = 0u;
    std::string before;
    std::string after;
    std::string suggestedQuery;
};

// -----------------------------------------------------------------------------
// Tier 2: WriteHit — Hardware / page-trap exact-writer attribution record
// -----------------------------------------------------------------------------
struct WriteHit {
    uintptr_t watchAddr    = 0u;
    uintptr_t faultingPc   = 0u;
    uintptr_t framePointer = 0u;
    uint32_t  threadId     = 0u;
    uint64_t  timestampNs  = 0u;
};

using FieldChangeCallback = void (*)(const FieldDiff& diff, void* userData);
using WriteHitCallback    = void (*)(const WriteHit& hit, void* userData);

namespace Detail {
struct FieldWatcherState;
using PosixFaultPreFilterFn = bool (*)(int sig, const void* siginfo, void* uctx) noexcept;
inline std::atomic<PosixFaultPreFilterFn> g_posixFaultPreFilter{nullptr};
} // namespace Detail

#if defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH

// -----------------------------------------------------------------------------
// FieldWatcher: GC-safe weak-ref live object snapshot & field diff engine
// -----------------------------------------------------------------------------
// - Holds GcWeakRef<Il2CppObject> so collected/destroyed objects never dangle.
// - Reads all field values strictly via SafeMem::ReadNoFault with zero managed
//   allocations and zero .cctor side effects.
// -----------------------------------------------------------------------------
class FieldWatcher {
public:
    FieldWatcher() noexcept = default;
    explicit FieldWatcher(const Sx::Object& obj, bool includeInherited = true);
    explicit FieldWatcher(Il2CppObject* obj, bool includeInherited = true);
    ~FieldWatcher() noexcept;

    FieldWatcher(const FieldWatcher&)            = delete;
    FieldWatcher& operator=(const FieldWatcher&) = delete;

    FieldWatcher(FieldWatcher&& other) noexcept;
    FieldWatcher& operator=(FieldWatcher&& other) noexcept;

    // Retarget watcher (clears previously captured tags).
    void Reset(const Sx::Object& obj, bool includeInherited = true) noexcept;
    void Reset(Il2CppObject* obj = nullptr, bool includeInherited = true) noexcept;

    // Snapshot every instance field of the target object under `tag`.
    bool Capture(std::string_view tag = "default");

    // Diff current live field values against the snapshot captured under `tag`.
    [[nodiscard]] std::vector<FieldDiff> Diff(std::string_view tag = "default") const;

    [[nodiscard]] bool          IsAlive() const noexcept;
    [[nodiscard]] bool          HasTag(std::string_view tag) const noexcept;
    void                        ClearSnapshots() noexcept;
    [[nodiscard]] Il2CppObject* TargetRaw() const noexcept;

private:
    GcWeakRef<Il2CppObject>    target_{};
    Il2CppObject*              fallbackRaw_      = nullptr; // Used only if il2cpp_gchandle_new_weakref is null
    bool                       usesWeakHandle_   = false;
    bool                       includeInherited_ = true;
    Detail::FieldWatcherState* state_            = nullptr;
};

// -----------------------------------------------------------------------------
// WatchManager: Tier 1 field polling + Tier 2 4-platform write-trap manager
// -----------------------------------------------------------------------------
class WatchManager {
public:
    // Tier 1: Poll-based single-field watch (universal, zero root/JB).
    // Returns a non-zero watch ID on success, or 0 on invalid arguments.
    [[nodiscard]] static uint64_t WatchField(const Sx::Object&   obj,
                                             const Sx::Field&    field,
                                             FieldChangeCallback cb,
                                             void*               userData = nullptr);
    [[nodiscard]] static uint64_t WatchField(Il2CppObject*       obj,
                                             FieldInfo*          field,
                                             FieldChangeCallback cb,
                                             void*               userData = nullptr);
    static bool                   UnwatchField(uint64_t watchId) noexcept;

    // Poll all active Tier 1 field watches (call manually or via Lifecycle::OnFrame).
    // Returns the number of change callbacks dispatched.
    static size_t PollAll() noexcept;

    // Tier 2: Exact-writer attribution watchpoint:
    //   * Windows:       DR0-DR3 hardware watchpoints + VEH STATUS_SINGLE_STEP.
    //   * Linux/Android: Non-root one-shot mprotect(PROT_READ) page trap with
    //                    hot-page rate throttle (never user-mode ARM64 PSTATE.SS).
    //   * iOS:           ARM64 arm_debug_state64_t (__wvr/__wcr) attributing via
    //                    faultingPc + x29 (fp), never FastStackWalk on Mach thread.
    // Returns a non-zero watch ID on success, or 0 on failure / slots exhausted.
    [[nodiscard]] static uint64_t InstallDataWatch(void*            addr,
                                                   size_t           size,
                                                   WriteHitCallback cb,
                                                   void*            userData = nullptr);
    static bool                   RemoveDataWatch(uint64_t watchId) noexcept;

    // Remove all Tier 1 and Tier 2 watches (also registered with CacheRegistry).
    static void ClearAll() noexcept;

    [[nodiscard]] static size_t ActiveFieldWatchCount() noexcept;
    [[nodiscard]] static size_t ActiveDataWatchCount() noexcept;
};

#else

class FieldWatcher {
public:
    constexpr FieldWatcher() noexcept = default;
    explicit FieldWatcher(const Sx::Object&, bool = true) noexcept {}
    explicit FieldWatcher(Il2CppObject*, bool = true) noexcept {}
    ~FieldWatcher() noexcept = default;

    FieldWatcher(const FieldWatcher&)            = delete;
    FieldWatcher& operator=(const FieldWatcher&) = delete;
    FieldWatcher(FieldWatcher&&) noexcept            = default;
    FieldWatcher& operator=(FieldWatcher&&) noexcept = default;

    void Reset(const Sx::Object&, bool = true) noexcept {}
    void Reset(Il2CppObject* = nullptr, bool = true) noexcept {}

    bool                                 Capture(std::string_view = "default") noexcept { return false; }
    [[nodiscard]] std::vector<FieldDiff> Diff(std::string_view = "default") const { return {}; }
    [[nodiscard]] bool                   IsAlive() const noexcept { return false; }
    [[nodiscard]] bool                   HasTag(std::string_view) const noexcept { return false; }
    void                                 ClearSnapshots() noexcept {}
    [[nodiscard]] Il2CppObject*          TargetRaw() const noexcept { return nullptr; }
};

class WatchManager {
public:
    [[nodiscard]] static inline uint64_t WatchField(const Sx::Object&,
                                                    const Sx::Field&,
                                                    FieldChangeCallback,
                                                    void* = nullptr) noexcept { return 0u; }
    [[nodiscard]] static inline uint64_t WatchField(Il2CppObject*,
                                                    FieldInfo*,
                                                    FieldChangeCallback,
                                                    void* = nullptr) noexcept { return 0u; }
    static inline bool   UnwatchField(uint64_t) noexcept { return false; }
    static inline size_t PollAll() noexcept { return 0u; }

    [[nodiscard]] static inline uint64_t InstallDataWatch(void*,
                                                          size_t,
                                                          WriteHitCallback,
                                                          void* = nullptr) noexcept { return 0u; }
    static inline bool   RemoveDataWatch(uint64_t) noexcept { return false; }
    static inline void   ClearAll() noexcept {}
    [[nodiscard]] static inline size_t ActiveFieldWatchCount() noexcept { return 0u; }
    [[nodiscard]] static inline size_t ActiveDataWatchCount() noexcept { return 0u; }
};

#endif

} // namespace Sx::Watch
