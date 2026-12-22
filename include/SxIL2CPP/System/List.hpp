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
    const MethodInfo* add         = nullptr;
    const MethodInfo* clear       = nullptr;
    const MethodInfo* removeAt    = nullptr;
    const MethodInfo* contains    = nullptr;
    const MethodInfo* ctorCap     = nullptr;
    const MethodInfo* ctorDefault = nullptr;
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
        for (size_t i = 0u; i < kCapacity; ++i) {
            slots_[i].key.store(nullptr, std::memory_order_relaxed);
            slots_[i].methods = {};
        }
        count_ = 0u;
        epoch_.fetch_add(1u, std::memory_order_release);
        Unlock();
    }

private:
    struct Slot {
        std::atomic<Il2CppClass*> key{nullptr};
        CachedListMethods         methods{};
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
                const CachedListMethods copy = slot.methods;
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
        if (count_ < (kCapacity * 3u) / 4u) {
            size_t idx = HashPtr(klass) & kMask;
            for (size_t probe = 0u; probe < kMaxProbes; ++probe) {
                Slot& slot     = slots_[idx];
                Il2CppClass* k = slot.key.load(std::memory_order_relaxed);
                if (k == klass) {
                    break;
                }
                if (k == nullptr) {
                    slot.methods = methods;
                    slot.key.store(klass, std::memory_order_release);
                    ++count_;
                    break;
                }
                idx = (idx + 1u) & kMask;
            }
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
    using value_type = T;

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

    [[nodiscard]] T* begin() const noexcept { return span_.data(); }
    [[nodiscard]] T* end() const noexcept { return span_.data() + span_.size(); }
    [[nodiscard]] T* Data() const noexcept { return span_.data(); }
    [[nodiscard]] std::span<T> Span() const noexcept { return span_; }
    [[nodiscard]] size_t Size() const noexcept { return span_.size(); }
    [[nodiscard]] size_t size() const noexcept { return span_.size(); }
    [[nodiscard]] bool Empty() const noexcept { return span_.empty(); }
    [[nodiscard]] bool Valid() const noexcept { return root_.Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] T& operator[](size_t index) const noexcept {
        return span_[index];
    }

    [[nodiscard]] T At(size_t index) const noexcept {
        if (index >= span_.size()) return T{};
        T out{};
        std::memcpy(&out, span_.data() + index, sizeof(T));
        return out;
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
    using value_type = T;
    using PinnedView = PinnedListView<T>;

    struct EndSentinel {};

    class Iterator {
    public:
        using difference_type   = std::ptrdiff_t;
        using value_type        = T;
        using pointer           = T*;
        using reference         = T&;
        using iterator_category = std::forward_iterator_tag;

        constexpr Iterator() noexcept = default;
        constexpr Iterator(T* cur, T* end) noexcept : cur_(cur), end_(end) {}

        [[nodiscard]] constexpr T& operator*() const noexcept { return *cur_; }
        [[nodiscard]] constexpr T* operator->() const noexcept { return cur_; }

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

    private:
        T* cur_ = nullptr;
        T* end_ = nullptr;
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
    [[nodiscard]] std::span<T> AsSpan() const noexcept {
        if (!raw_) return {};
        const Array<T> items = Items();
        T* d = items.Data();
        if (!d) return {};
        const int32_t count = Count();
        if (count <= 0) return {};
        const size_t n = (std::min)(static_cast<size_t>(count), items.Length());
        return n > 0 ? std::span<T>(d, n) : std::span<T>{};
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
        const std::span<T> s = AsSpan();
        if (static_cast<size_t>(index) >= s.size()) return T{};
        T out{};
        std::memcpy(&out, s.data() + static_cast<size_t>(index), sizeof(T));
        return out;
    }

    // Unchecked element reference (caller ensures valid index < Count())
    [[nodiscard]] T& operator[](int32_t index) const noexcept {
        return Items()[static_cast<size_t>(index)];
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
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    void Add(U&& value) const {
        Add(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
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
    // snapshot and end() returns a lightweight sentinel (immune to _items resize).
    [[nodiscard]] Iterator begin() const noexcept {
        const std::span<T> s = AsSpan();
        return Iterator(s.data(), s.data() + s.size());
    }

    [[nodiscard]] constexpr EndSentinel end() const noexcept {
        return {};
    }

    [[nodiscard]] std::vector<T> ToVector() const {
        const std::span<T> s = AsSpan();
        if (s.empty()) return {};
        return std::vector<T>(s.begin(), s.end());
    }

    // Factory: invokes cached .ctor(Int32) / .ctor() directly via Class
    [[nodiscard]] static List<T> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class listCls = ToIl2CppClass<List<T>>();
        if (!listCls.Valid()) return {};

        Il2CppObject* obj = ex.il2cpp_object_new(listCls.Raw());
        if (!obj) return {};

        const Detail::CachedListMethods cached = Detail::ListMethodCache::Instance().Get(listCls);

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(obj, capacity);
            return List<T>(obj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(obj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(obj);
        }
        return List<T>(obj);
    }

private:
    void BumpVersion() const noexcept {
        const size_t off = Layout().list.version;
        if (off == RuntimeLayout::kInvalidOffset) return;
        int32_t ver = 0;
        uint8_t* ptr = reinterpret_cast<uint8_t*>(raw_) + off;
        std::memcpy(&ver, ptr, sizeof(int32_t));
        ++ver;
        std::memcpy(ptr, &ver, sizeof(int32_t));
    }

    Il2CppObject* raw_ = nullptr;
};

static_assert(std::is_trivially_copyable_v<List<int32_t>>, "List<T> must be trivially copyable");
static_assert(sizeof(List<int32_t>) == sizeof(void*), "List<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<List<int32_t>>, "List<T> must satisfy Sx::ManagedHandle");

} // namespace Sx::System
