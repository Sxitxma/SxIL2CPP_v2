#pragma once

#include "Array.hpp"
#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Method.hpp"
#include "../API/Object.hpp"
#include "../API/Type.hpp"
#include "../Core/Exports.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx {

// Forward declaration from Core/CacheRegistry.hpp (avoids pulling <functional> into List.hpp).
using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

} // namespace Sx

namespace Sx::System {

namespace Detail {

struct CachedListMethods {
    static constexpr size_t kSlotCount = 6u;

    const MethodInfo* add         = nullptr;
    const MethodInfo* clear       = nullptr;
    const MethodInfo* removeAt    = nullptr;
    const MethodInfo* contains    = nullptr;
    const MethodInfo* ctorCap     = nullptr;
    const MethodInfo* ctorDefault = nullptr;

    void StoreRelaxed(std::array<std::atomic<const MethodInfo*>, kSlotCount>& dst) const noexcept {
        dst[0].store(add, std::memory_order_relaxed);
        dst[1].store(clear, std::memory_order_relaxed);
        dst[2].store(removeAt, std::memory_order_relaxed);
        dst[3].store(contains, std::memory_order_relaxed);
        dst[4].store(ctorCap, std::memory_order_relaxed);
        dst[5].store(ctorDefault, std::memory_order_relaxed);
    }

    static CachedListMethods LoadRelaxed(
        const std::array<std::atomic<const MethodInfo*>, kSlotCount>& src) noexcept {
        CachedListMethods m{};
        m.add         = src[0].load(std::memory_order_relaxed);
        m.clear       = src[1].load(std::memory_order_relaxed);
        m.removeAt    = src[2].load(std::memory_order_relaxed);
        m.contains    = src[3].load(std::memory_order_relaxed);
        m.ctorCap     = src[4].load(std::memory_order_relaxed);
        m.ctorDefault = src[5].load(std::memory_order_relaxed);
        return m;
    }
};

// Lock-free per-Il2CppClass* method cache for List<T>, cleared on Sx::Shutdown().
class ListMethodCache {
public:
    static constexpr size_t kCapacity  = 128u;
    static constexpr size_t kMask      = kCapacity - 1u;
    static constexpr size_t kMaxProbes = 16u;

    static ListMethodCache& Instance() noexcept {
        static ListMethodCache cache;
        return cache;
    }

    [[nodiscard]] CachedListMethods Get(Sx::Class cls) const {
        if (!cls.Valid()) return {};

        CachedListMethods out{};
        if (FindFast(cls.Raw(), out)) {
            return out;
        }

        // Resolve outside any lock so IL2CPP metadata queries never contend with cache lock.
        out = ResolveUncached(cls);
        const_cast<ListMethodCache*>(this)->Insert(cls.Raw(), out);
        return out;
    }

    void Clear() noexcept {
        Lock();
        epoch_.fetch_add(1u, std::memory_order_acq_rel);
        const CachedListMethods empty{};
        for (size_t i = 0u; i < kCapacity; ++i) {
            slots_[i].key.store(nullptr, std::memory_order_relaxed);
            empty.StoreRelaxed(slots_[i].methods);
        }
        count_ = 0u;
        epoch_.fetch_add(1u, std::memory_order_release);
        Unlock();
    }

private:
    struct Slot {
        std::atomic<Il2CppClass*>                                                 key{nullptr};
        std::array<std::atomic<const MethodInfo*>, CachedListMethods::kSlotCount> methods{};
    };

    static size_t HashPtr(const void* ptr) noexcept {
        uintptr_t x = reinterpret_cast<uintptr_t>(ptr);
#if SIZE_MAX > 0xFFFFFFFFULL
        x ^= x >> 33;
        x *= static_cast<uintptr_t>(0xff51afd7ed558ccdULL);
        x ^= x >> 33;
        x *= static_cast<uintptr_t>(0xc4ceb9fe1a85ec53ULL);
        x ^= x >> 33;
#else
        x ^= x >> 16;
        x *= static_cast<uintptr_t>(0x7feb352du);
        x ^= x >> 15;
        x *= static_cast<uintptr_t>(0x846ca68bu);
        x ^= x >> 16;
#endif
        return static_cast<size_t>(x);
    }

    static CachedListMethods ResolveUncached(Sx::Class cls) {
        CachedListMethods m{};
        m.add         = cls.Method("Add", 1).Raw();
        m.clear       = cls.Method("Clear", 0).Raw();
        m.removeAt    = cls.Method("RemoveAt", 1).Raw();
        m.contains    = cls.Method("Contains", 1).Raw();
        m.ctorDefault = cls.Method(".ctor", 0).Raw();

        for (const MethodInfo* rawMethod : cls.MethodsSpan()) {
            const Sx::Method method(rawMethod);
            if (method.Name() == ".ctor" && method.ParamCount() == 1u &&
                method.ParamType(0u).Kind() == TypeEnum::I4) {
                m.ctorCap = rawMethod;
                break;
            }
        }
        return m;
    }

    [[nodiscard]] bool FindFast(Il2CppClass* klass, CachedListMethods& out) const noexcept {
        const uint32_t e1 = epoch_.load(std::memory_order_acquire);
        if ((e1 & 1u) != 0u) return false;

        size_t idx = HashPtr(klass) & kMask;
        for (size_t probe = 0u; probe < kMaxProbes; ++probe) {
            const Slot& slot = slots_[idx];
            Il2CppClass* k   = slot.key.load(std::memory_order_acquire);
            if (k == klass) {
                const CachedListMethods copy = CachedListMethods::LoadRelaxed(slot.methods);
                const uint32_t e2 = epoch_.load(std::memory_order_acquire);
                if (e1 == e2) {
                    out = copy;
                    return true;
                }
                return false;
            }
            if (k == nullptr) {
                return false;
            }
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    void Insert(Il2CppClass* klass, const CachedListMethods& methods) noexcept {
        bool needHook = false;
        Lock();
        if (!shutdownHookRegistered_) {
            shutdownHookRegistered_ = true;
            needHook                = true;
        }
        const size_t homeIdx = HashPtr(klass) & kMask;
        bool inserted        = false;
        if (count_ < (kCapacity * 3u) / 4u) {
            size_t idx = homeIdx;
            for (size_t probe = 0u; probe < kMaxProbes; ++probe) {
                Slot& slot     = slots_[idx];
                Il2CppClass* k = slot.key.load(std::memory_order_relaxed);
                if (k == klass) {
                    inserted = true;
                    break;
                }
                if (k == nullptr) {
                    methods.StoreRelaxed(slot.methods);
                    slot.key.store(klass, std::memory_order_release);
                    ++count_;
                    inserted = true;
                    break;
                }
                idx = (idx + 1u) & kMask;
            }
        }
        if (!inserted) {
            const size_t victimIdx = (homeIdx + (evictCursor_++ & (kMaxProbes - 1u))) & kMask;
            Slot& victim           = slots_[victimIdx];
            const bool wasEmpty    = (victim.key.load(std::memory_order_relaxed) == nullptr);
            epoch_.fetch_add(1u, std::memory_order_acq_rel);
            victim.key.store(nullptr, std::memory_order_relaxed);
            methods.StoreRelaxed(victim.methods);
            victim.key.store(klass, std::memory_order_release);
            if (wasEmpty) ++count_;
            epoch_.fetch_add(1u, std::memory_order_release);
        }
        Unlock();

        if (needHook) {
            ::Sx::RegisterShutdownHook(&OnShutdown);
        }
    }

    void Lock() noexcept {
        while (lock_.test_and_set(std::memory_order_acquire)) {
            while (lock_.test(std::memory_order_relaxed)) {}
        }
    }

    void Unlock() noexcept {
        lock_.clear(std::memory_order_release);
    }

    static void OnShutdown() {
        Instance().Clear();
    }

    Slot                  slots_[kCapacity]{};
    std::atomic<uint32_t> epoch_{0u};
    std::atomic_flag      lock_{};
    size_t                count_                  = 0u;
    size_t                evictCursor_            = 0u;
    bool                  shutdownHookRegistered_ = false;
};

} // namespace Detail

// -----------------------------------------------------------------------------
// PinnedListView<T>: Move-only RAII pinned snapshot over List<T>'s backing array.
// Pins the backing Il2CppArray* with a GC handle so callers can safely iterate
// across heavy work without GC moving or collecting the backing buffer.
// -----------------------------------------------------------------------------
template <typename T>
class PinnedListView {
public:
    using value_type   = T;
    using SpanElementT = std::conditional_t<Detail::IsManagedRefSlotV<T>, const T, T>;

    class ElementProxy {
    public:
        constexpr ElementProxy(const PinnedListView<T>* view, size_t index) noexcept
            : view_(view), index_(index) {}

        constexpr ElementProxy(const ElementProxy&) noexcept = default;
        constexpr ElementProxy(ElementProxy&&) noexcept      = default;

        const ElementProxy& operator=(const T& value) const noexcept {
            if (view_) view_->Set(index_, value);
            return *this;
        }

        const ElementProxy& operator=(const ElementProxy& other) const noexcept {
            if (view_) view_->Set(index_, other.Get());
            return *this;
        }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     std::is_convertible_v<U, T>
        const ElementProxy& operator=(U&& value) const {
            if (view_) view_->Set(index_, static_cast<T>(std::forward<U>(value)));
            return *this;
        }

        [[nodiscard]] T Get() const noexcept { return view_ ? view_->At(index_) : T{}; }
        [[nodiscard]] operator T() const noexcept { return Get(); }
        [[nodiscard]] explicit operator bool() const noexcept {
            return Detail::ToRawManagedPtr(Get()) != nullptr;
        }

        [[nodiscard]] bool operator==(const T& rhs) const noexcept { return Get() == rhs; }
        [[nodiscard]] bool operator==(const ElementProxy& rhs) const noexcept { return Get() == rhs.Get(); }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     requires(const T& lhs, const U& u) {
                         requires std::is_convertible_v<decltype(lhs == u), bool>;
                     }
        [[nodiscard]] bool operator==(const U& rhs) const noexcept {
            return static_cast<bool>(Get() == rhs);
        }

    private:
        const PinnedListView<T>* view_  = nullptr;
        size_t                   index_ = 0;
    };

    constexpr PinnedListView() noexcept = default;

    PinnedListView(Sx::GcPinned<Il2CppArray> root, std::span<T> slice) noexcept
        : root_(std::move(root))
        , span_(root_.Valid() ? slice : std::span<T>{}) {}

    ~PinnedListView() noexcept = default;

    PinnedListView(const PinnedListView&)            = delete;
    PinnedListView& operator=(const PinnedListView&) = delete;

    PinnedListView(PinnedListView&& other) noexcept
        : root_(std::move(other.root_))
        , span_(std::exchange(other.span_, std::span<T>{})) {}

    PinnedListView& operator=(PinnedListView&& other) noexcept {
        if (this != &other) {
            root_ = std::move(other.root_);
            span_ = std::exchange(other.span_, std::span<T>{});
        }
        return *this;
    }

    [[nodiscard]] SpanElementT* begin() const noexcept { return span_.data(); }
    [[nodiscard]] SpanElementT* end() const noexcept { return span_.data() + span_.size(); }
    [[nodiscard]] SpanElementT* Data() const noexcept { return span_.data(); }
    [[nodiscard]] std::span<SpanElementT> Span() const noexcept {
        return std::span<SpanElementT>(span_.data(), span_.size());
    }
    [[nodiscard]] size_t Size() const noexcept { return span_.size(); }
    [[nodiscard]] size_t size() const noexcept { return span_.size(); }
    [[nodiscard]] bool Empty() const noexcept { return span_.empty(); }
    [[nodiscard]] bool Valid() const noexcept { return root_.Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] decltype(auto) operator[](size_t index) const noexcept {
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            return ElementProxy(this, index);
        } else {
            return (span_[index]);
        }
    }

    [[nodiscard]] T At(size_t index) const noexcept {
        if (index >= span_.size()) return T{};
        T out{};
        std::memcpy(&out, span_.data() + index, sizeof(T));
        return out;
    }

    void Set(size_t index, const T& value) const noexcept {
        if (index >= span_.size() || !root_.Valid()) return;
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            GcWriteField(root_.Get(),
                         reinterpret_cast<void**>(span_.data() + index),
                         Detail::ToRawManagedPtr(value));
        } else {
            std::memcpy(span_.data() + index, &value, sizeof(T));
        }
    }

    void Release() noexcept {
        span_ = {};
        root_.Reset();
    }

private:
    Sx::GcPinned<Il2CppArray> root_{};
    std::span<T>              span_{};
};

// -----------------------------------------------------------------------------
// List<T>: Trivially copyable non-owning handle wrapping System.Collections.Generic.List`1<T>
// -----------------------------------------------------------------------------
template <typename T>
class List : public Sx::ManagedHandleTag {
public:
    using value_type   = T;
    using PinnedView   = PinnedListView<T>;
    using SpanElementT = std::conditional_t<Detail::IsManagedRefSlotV<T>, const T, T>;

    class ElementProxy {
    public:
        constexpr ElementProxy(List<T> list, int32_t index) noexcept
            : list_(list), index_(index) {}

        constexpr ElementProxy(const ElementProxy&) noexcept = default;
        constexpr ElementProxy(ElementProxy&&) noexcept      = default;

        const ElementProxy& operator=(const T& value) const noexcept {
            list_.Set(index_, value);
            return *this;
        }

        const ElementProxy& operator=(const ElementProxy& other) const noexcept {
            list_.Set(index_, other.Get());
            return *this;
        }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     std::is_convertible_v<U, T>
        const ElementProxy& operator=(U&& value) const {
            list_.Set(index_, static_cast<T>(std::forward<U>(value)));
            return *this;
        }

        [[nodiscard]] T Get() const noexcept { return list_.At(index_); }
        [[nodiscard]] operator T() const noexcept { return Get(); }
        [[nodiscard]] explicit operator bool() const noexcept {
            return Detail::ToRawManagedPtr(Get()) != nullptr;
        }

        [[nodiscard]] bool operator==(const T& rhs) const noexcept { return Get() == rhs; }
        [[nodiscard]] bool operator==(const ElementProxy& rhs) const noexcept { return Get() == rhs.Get(); }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, T>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ElementProxy>) &&
                     requires(const T& lhs, const U& u) {
                         requires std::is_convertible_v<decltype(lhs == u), bool>;
                     }
        [[nodiscard]] bool operator==(const U& rhs) const noexcept {
            return static_cast<bool>(Get() == rhs);
        }

    private:
        List<T> list_{};
        int32_t index_ = 0;
    };

    struct EndSentinel {};

    class Iterator {
    public:
        using difference_type   = std::ptrdiff_t;
        using value_type        = T;
        using pointer           = SpanElementT*;
        using reference         = SpanElementT&;
        using iterator_category = std::forward_iterator_tag;

        constexpr Iterator() noexcept = default;
        constexpr Iterator(SpanElementT* cur, SpanElementT* end, Il2CppArray* holdArray = nullptr) noexcept
            : cur_(cur), end_(end), holdArray_(holdArray) {}

        [[nodiscard]] constexpr SpanElementT& operator*() const noexcept { return *cur_; }
        [[nodiscard]] constexpr SpanElementT* operator->() const noexcept { return cur_; }

        constexpr Iterator& operator++() noexcept {
            ++cur_;
            return *this;
        }
        constexpr Iterator operator++(int) noexcept {
            Iterator tmp = *this;
            ++cur_;
            return tmp;
        }

        [[nodiscard]] constexpr bool operator==(const Iterator& other) const noexcept {
            return cur_ == other.cur_;
        }
        [[nodiscard]] constexpr bool operator==(EndSentinel) const noexcept {
            return cur_ == end_;
        }

        [[nodiscard]] constexpr Il2CppArray* BackingArrayRaw() const noexcept { return holdArray_; }

    private:
        SpanElementT* cur_       = nullptr;
        SpanElementT* end_       = nullptr;
        // Retains the base Il2CppArray* object pointer on the stack for the duration of
        // range-for iteration (BoehmGC runs with GC_all_interior_pointers = 0).
        Il2CppArray*  holdArray_ = nullptr;
    };

    constexpr List() noexcept = default;
    constexpr List(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit List(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit List(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    // C#-style ergonomic initializer list constructor (defined in ManagedArg.hpp)
    List(std::initializer_list<ManagedArg<T>> values);

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const List& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    // Internal storage access via dynamically probed RuntimeLayout::Layout().list
    [[nodiscard]] Array<T> Items() const noexcept {
        if (!raw_) return {};
        const size_t off = Layout().list.items;
        if (off == RuntimeLayout::kInvalidOffset) return {};
        Il2CppArray* arr = nullptr;
        std::memcpy(&arr, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(Il2CppArray*));
        return Array<T>(arr);
    }

    [[nodiscard]] int32_t Count() const noexcept {
        if (!raw_) return 0;
        const size_t off = Layout().list.size;
        if (off == RuntimeLayout::kInvalidOffset) return 0;
        int32_t sz = 0;
        std::memcpy(&sz, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(int32_t));
        return sz > 0 ? sz : 0;
    }

    [[nodiscard]] int32_t Capacity() const noexcept {
        const Array<T> items = Items();
        return items.Valid() ? static_cast<int32_t>(items.Length()) : 0;
    }

    [[nodiscard]] bool Empty() const noexcept { return Count() == 0; }

    // Single-snapshot consistent view over the live backing slice (never torn).
    [[nodiscard]] std::span<SpanElementT> AsSpan() const noexcept {
        if (!raw_) return {};
        const Array<T> items = Items();
        SpanElementT* d      = items.Data();
        if (!d) return {};
        const int32_t count = Count();
        if (count <= 0) return {};
        const size_t n = (std::min)(static_cast<size_t>(count), items.Length());
        return n > 0 ? std::span<SpanElementT>(d, n) : std::span<SpanElementT>{};
    }

    // RAII GC-pinned view over the backing array (safe across heavy work & GC cycles).
    [[nodiscard]] PinnedListView<T> Pin() const noexcept {
        if (!raw_) return {};
        const Array<T> items = Items();
        if (!items.Valid()) return {};

        Sx::GcPinned<Il2CppArray> pin(items.Raw());
        if (!pin.Valid()) return {};

        const Array<T> pinnedItems(pin.Get());
        T* d = pinnedItems.Data();
        const int32_t count = Count();
        std::span<T> slice{};
        if (d && count > 0) {
            const size_t n = (std::min)(static_cast<size_t>(count), pinnedItems.Length());
            if (n > 0u) {
                slice = std::span<T>(d, n);
            }
        }
        return PinnedListView<T>(std::move(pin), slice);
    }

    // Bounds-checked element read
    [[nodiscard]] T At(int32_t index) const noexcept {
        if (index < 0) return T{};
        const auto s = AsSpan();
        if (static_cast<size_t>(index) >= s.size()) return T{};
        T out{};
        std::memcpy(&out, s.data() + static_cast<size_t>(index), sizeof(T));
        return out;
    }

    // Element subscript (returns GC-write-barrier + _version-bumping proxy for managed refs, T& for values)
    [[nodiscard]] decltype(auto) operator[](int32_t index) const noexcept {
        if constexpr (Detail::IsManagedRefSlotV<T>) {
            return ElementProxy(*this, index);
        } else {
            return (Items()[static_cast<size_t>(index)]);
        }
    }

    // Bounds-checked element write (GC write barrier + _version bump)
    void Set(int32_t index, const T& value) const noexcept {
        if (index < 0 || index >= Count()) return;
        const Array<T> items = Items();
        if (!items.Valid()) return;
        items.Set(static_cast<size_t>(index), value);
        BumpVersion();
    }

    // Managed mutators & queries (per-Il2CppClass* lock-free cached methods)
    void Add(const T& value) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::ListMethodCache::Instance().Get(cls).add);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_, Detail::MarshalInvokeValue(value));
    }

    void push_back(const T& value) const { Add(value); }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<T>(std::forward<U>(u)); }
    void Add(U&& value) const {
        Add(ManagedArg<T>(std::forward<U>(value)).Get());
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<T>(std::forward<U>(u)); }
    void push_back(U&& value) const {
        Add(std::forward<U>(value));
    }

    void Clear() const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::ListMethodCache::Instance().Get(cls).clear);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_);
    }

    void RemoveAt(int32_t index) const {
        if (!raw_ || index < 0 || index >= Count()) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::ListMethodCache::Instance().Get(cls).removeAt);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_, index);
    }

    [[nodiscard]] bool Contains(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::ListMethodCache::Instance().Get(cls).contains);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    // Non-torn range-for iterators: begin() captures a single consistent span
    // snapshot + retains the backing Il2CppArray* base pointer on the stack.
    [[nodiscard]] Iterator begin() const noexcept {
        if (!raw_) return {};
        const Array<T> items = Items();
        SpanElementT* d      = items.Data();
        if (!d) return {};
        const int32_t count = Count();
        if (count <= 0) return {};
        const size_t n = (std::min)(static_cast<size_t>(count), items.Length());
        return n > 0 ? Iterator(d, d + n, items.Raw()) : Iterator{};
    }

    [[nodiscard]] constexpr EndSentinel end() const noexcept {
        return {};
    }

    [[nodiscard]] std::vector<T> ToVector() const {
        const auto s = AsSpan();
        if (s.empty()) return {};
        if constexpr (std::is_trivially_copyable_v<T>) {
            std::vector<T> out(s.size());
            std::memcpy(out.data(), s.data(), s.size() * sizeof(T));
            return out;
        } else {
            return std::vector<T>(s.begin(), s.end());
        }
    }

    // Factory: invokes cached .ctor(Int32) / .ctor() directly via Class
    [[nodiscard]] static List<T> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class listCls = ToIl2CppClass<List<T>>();
        if (!listCls.Valid()) return {};

        const Detail::CachedListMethods cached = Detail::ListMethodCache::Instance().Get(listCls);

        Il2CppObject* obj = ex.il2cpp_object_new(listCls.Raw());
        if (!obj) return {};

        const Sx::GcRoot<Il2CppObject> objRoot(obj);
        Il2CppObject* liveObj = objRoot.Valid() ? objRoot.Get() : obj;

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(liveObj, capacity);
            return List<T>(objRoot.Valid() ? objRoot.Get() : liveObj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(liveObj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(liveObj);
        }
        return List<T>(objRoot.Valid() ? objRoot.Get() : liveObj);
    }

private:
    void BumpVersion() const noexcept {
        const size_t off = Layout().list.version;
        if (off == RuntimeLayout::kInvalidOffset) return;
        uint32_t ver = 0u;
        uint8_t* ptr = reinterpret_cast<uint8_t*>(raw_) + off;
        std::memcpy(&ver, ptr, sizeof(uint32_t));
        ++ver;
        std::memcpy(ptr, &ver, sizeof(uint32_t));
    }

    Il2CppObject* raw_ = nullptr;
};

static_assert(std::is_trivially_copyable_v<List<int32_t>>, "List<T> must be trivially copyable");
static_assert(sizeof(List<int32_t>) == sizeof(void*), "List<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<List<int32_t>>, "List<T> must satisfy Sx::ManagedHandle");

} // namespace Sx::System
