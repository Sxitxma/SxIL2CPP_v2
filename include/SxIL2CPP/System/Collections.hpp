#pragma once

#include "Array.hpp"
#include "ManagedArg.hpp"
#include "String.hpp"
#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Field.hpp"
#include "../API/Image.hpp"
#include "../API/Method.hpp"
#include "../API/Object.hpp"
#include "../API/Type.hpp"
#include "../Core/Exports.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx {

// Forward declaration from Core/CacheRegistry.hpp (keeps Collections.hpp free of <functional>).
using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

} // namespace Sx

namespace Sx::System {

namespace Detail {

// -----------------------------------------------------------------------------
// Generic BCL Collection Definition Cache (Unity 2018-6000+, Mono & CoreFX)
// Resolves HashSet`1, Queue`1, Stack`1 across mscorlib, System.Core, System,
// System.Collections, netstandard, or any loaded assembly. Cleared on Shutdown.
// -----------------------------------------------------------------------------
class GenericCollectionDefs {
public:
    static GenericCollectionDefs& Instance() noexcept {
        static GenericCollectionDefs defs;
        return defs;
    }

    [[nodiscard]] Sx::Class HashSetDef() {
        return ResolveSlot(hashSetDef_, "HashSet`1");
    }

    [[nodiscard]] Sx::Class QueueDef() {
        return ResolveSlot(queueDef_, "Queue`1");
    }

    [[nodiscard]] Sx::Class StackDef() {
        return ResolveSlot(stackDef_, "Stack`1");
    }

    void Clear() noexcept {
        hashSetDef_.store(nullptr, std::memory_order_release);
        queueDef_.store(nullptr, std::memory_order_release);
        stackDef_.store(nullptr, std::memory_order_release);
    }

private:
    static void OnShutdown() {
        Instance().Clear();
    }

    Sx::Class ResolveSlot(std::atomic<Il2CppClass*>& slot, std::string_view typeName) {
        if (Il2CppClass* cached = slot.load(std::memory_order_acquire)) {
            return Sx::Class(cached);
        }

        if (!hookRegistered_.exchange(true, std::memory_order_acq_rel)) {
            ::Sx::RegisterShutdownHook(&OnShutdown);
        }

        constexpr std::string_view kNs = "System.Collections.Generic";
        Sx::Class found{};

        if (const Sx::Image corlib = Sx::Image::Corlib(); corlib.Valid()) {
            found = corlib.GetClass(kNs, typeName);
        }
        if (!found.Valid()) {
            constexpr std::string_view kKnownImages[] = {
                "System.Core.dll",
                "System.dll",
                "System.Collections.dll",
                "netstandard.dll",
            };
            for (const std::string_view imgName : kKnownImages) {
                if (const Sx::Image img = Sx::Image::Find(imgName); img.Valid()) {
                    found = img.GetClass(kNs, typeName);
                    if (found.Valid()) break;
                }
            }
        }
        if (!found.Valid()) {
            for (const Sx::Image& img : Sx::Image::All()) {
                found = img.GetClass(kNs, typeName);
                if (found.Valid()) break;
            }
        }

        if (found.Valid()) {
            slot.store(found.Raw(), std::memory_order_release);
        }
        return found;
    }

    std::atomic<Il2CppClass*> hashSetDef_{nullptr};
    std::atomic<Il2CppClass*> queueDef_{nullptr};
    std::atomic<Il2CppClass*> stackDef_{nullptr};
    std::atomic<bool>         hookRegistered_{false};
};

// -----------------------------------------------------------------------------
// Reusable Lock-Free Per-Il2CppClass* Method Cache (cleared on Sx::Shutdown())
// -----------------------------------------------------------------------------
template <typename CachedMethodsT, typename ResolverT>
class PerClassMethodCache {
public:
    static constexpr size_t kCapacity  = 128u;
    static constexpr size_t kMask      = kCapacity - 1u;
    static constexpr size_t kMaxProbes = 16u;

    static PerClassMethodCache& Instance() noexcept {
        static PerClassMethodCache cache;
        return cache;
    }

    [[nodiscard]] CachedMethodsT Get(Sx::Class cls) const {
        if (!cls.Valid()) return {};

        CachedMethodsT out{};
        if (FindFast(cls.Raw(), out)) {
            return out;
        }

        out = ResolverT::Resolve(cls);
        const_cast<PerClassMethodCache*>(this)->Insert(cls.Raw(), out);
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
        CachedMethodsT            methods{};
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

    [[nodiscard]] bool FindFast(Il2CppClass* klass, CachedMethodsT& out) const noexcept {
        const uint32_t e1 = epoch_.load(std::memory_order_acquire);
        if ((e1 & 1u) != 0u) return false;

        size_t idx = HashPtr(klass) & kMask;
        for (size_t probe = 0u; probe < kMaxProbes; ++probe) {
            const Slot& slot = slots_[idx];
            Il2CppClass* k   = slot.key.load(std::memory_order_acquire);
            if (k == klass) {
                const CachedMethodsT copy = slot.methods;
                const uint32_t e2         = epoch_.load(std::memory_order_acquire);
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

    void Insert(Il2CppClass* klass, const CachedMethodsT& methods) noexcept {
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

[[nodiscard]] inline const MethodInfo* FindCapacityCtor(Sx::Class cls) {
    for (const MethodInfo* rawMethod : cls.MethodsSpan()) {
        const Sx::Method method(rawMethod);
        if (method.Name() == ".ctor" && method.ParamCount() == 1u &&
            method.ParamType(0u).Kind() == TypeEnum::I4) {
            return rawMethod;
        }
    }
    return nullptr;
}

[[nodiscard]] inline size_t FindInt32FieldOffset(Sx::Class cls,
                                                 std::string_view primary,
                                                 std::string_view secondary = {}) {
    if (const Sx::Field f = cls.Field(primary, false); f.Valid() && !f.IsStatic()) {
        return f.Offset();
    }
    if (!secondary.empty()) {
        if (const Sx::Field f = cls.Field(secondary, false); f.Valid() && !f.IsStatic()) {
            return f.Offset();
        }
    }
    return RuntimeLayout::kInvalidOffset;
}

template <typename T>
[[nodiscard]] inline bool InvokeSingleOutBool(Il2CppObject* inst,
                                              const MethodInfo* method,
                                              T& outValue) {
    if (!inst || !method) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke || !ex.il2cpp_object_unbox) return false;

    Il2CppException* exc = nullptr;
    Il2CppObject* retObj = nullptr;

    if constexpr (Sx::ManagedHandle<T>) {
        Il2CppObject* outRaw = nullptr;
        void* params[1]      = { &outRaw };
        retObj = ex.il2cpp_runtime_invoke(method, inst, params, &exc);
        if (exc || !retObj) return false;
        bool ok = false;
        if (void* unboxed = ex.il2cpp_object_unbox(retObj)) {
            std::memcpy(&ok, unboxed, sizeof(bool));
        }
        if (ok) {
            using RawPtr = decltype(std::declval<const T&>().Raw());
            outValue = T(reinterpret_cast<RawPtr>(outRaw));
        }
        return ok;
    } else {
        T outCopy{};
        void* params[1] = { &outCopy };
        retObj = ex.il2cpp_runtime_invoke(method, inst, params, &exc);
        if (exc || !retObj) return false;
        bool ok = false;
        if (void* unboxed = ex.il2cpp_object_unbox(retObj)) {
            std::memcpy(&ok, unboxed, sizeof(bool));
        }
        if (ok) {
            outValue = outCopy;
        }
        return ok;
    }
}

struct CachedHashSetMethods {
    const MethodInfo* getCount      = nullptr;
    const MethodInfo* contains      = nullptr;
    const MethodInfo* add           = nullptr;
    const MethodInfo* remove        = nullptr;
    const MethodInfo* clear         = nullptr;
    const MethodInfo* copyTo1       = nullptr;
    const MethodInfo* getEnumerator = nullptr;
    const MethodInfo* ctorCap       = nullptr;
    const MethodInfo* ctorDefault   = nullptr;
    size_t            countOffset   = RuntimeLayout::kInvalidOffset;
};

struct HashSetMethodResolver {
    static CachedHashSetMethods Resolve(Sx::Class cls) {
        CachedHashSetMethods m{};
        m.getCount      = cls.Method("get_Count", 0).Raw();
        m.contains      = cls.Method("Contains", 1).Raw();
        m.add           = cls.Method("Add", 1).Raw();
        m.remove        = cls.Method("Remove", 1).Raw();
        m.clear         = cls.Method("Clear", 0).Raw();
        m.getEnumerator = cls.Method("GetEnumerator", 0).Raw();
        m.ctorDefault   = cls.Method(".ctor", 0).Raw();
        m.ctorCap       = FindCapacityCtor(cls);
        m.countOffset   = FindInt32FieldOffset(cls, "_count", "m_count");

        for (const MethodInfo* rawMethod : cls.MethodsSpan()) {
            const Sx::Method method(rawMethod);
            if (method.Name() == "CopyTo" && method.ParamCount() == 1u &&
                method.ParamType(0u).IsSzArray()) {
                m.copyTo1 = rawMethod;
                break;
            }
        }
        if (!m.copyTo1) {
            m.copyTo1 = cls.Method("CopyTo", 1).Raw();
        }
        return m;
    }
};

using HashSetMethodCache = PerClassMethodCache<CachedHashSetMethods, HashSetMethodResolver>;

struct CachedQueueMethods {
    const MethodInfo* getCount    = nullptr;
    const MethodInfo* enqueue     = nullptr;
    const MethodInfo* dequeue     = nullptr;
    const MethodInfo* tryDequeue  = nullptr;
    const MethodInfo* peek        = nullptr;
    const MethodInfo* tryPeek     = nullptr;
    const MethodInfo* contains    = nullptr;
    const MethodInfo* clear       = nullptr;
    const MethodInfo* ctorCap     = nullptr;
    const MethodInfo* ctorDefault = nullptr;
    size_t            sizeOffset  = RuntimeLayout::kInvalidOffset;
};

struct QueueMethodResolver {
    static CachedQueueMethods Resolve(Sx::Class cls) {
        CachedQueueMethods m{};
        m.getCount    = cls.Method("get_Count", 0).Raw();
        m.enqueue     = cls.Method("Enqueue", 1).Raw();
        m.dequeue     = cls.Method("Dequeue", 0).Raw();
        m.tryDequeue  = cls.Method("TryDequeue", 1).Raw();
        m.peek        = cls.Method("Peek", 0).Raw();
        m.tryPeek     = cls.Method("TryPeek", 1).Raw();
        m.contains    = cls.Method("Contains", 1).Raw();
        m.clear       = cls.Method("Clear", 0).Raw();
        m.ctorDefault = cls.Method(".ctor", 0).Raw();
        m.ctorCap     = FindCapacityCtor(cls);
        m.sizeOffset  = FindInt32FieldOffset(cls, "_size", "m_size");
        return m;
    }
};

using QueueMethodCache = PerClassMethodCache<CachedQueueMethods, QueueMethodResolver>;

struct CachedStackMethods {
    const MethodInfo* getCount    = nullptr;
    const MethodInfo* push        = nullptr;
    const MethodInfo* pop         = nullptr;
    const MethodInfo* tryPop      = nullptr;
    const MethodInfo* peek        = nullptr;
    const MethodInfo* tryPeek     = nullptr;
    const MethodInfo* contains    = nullptr;
    const MethodInfo* clear       = nullptr;
    const MethodInfo* ctorCap     = nullptr;
    const MethodInfo* ctorDefault = nullptr;
    size_t            sizeOffset  = RuntimeLayout::kInvalidOffset;
};

struct StackMethodResolver {
    static CachedStackMethods Resolve(Sx::Class cls) {
        CachedStackMethods m{};
        m.getCount    = cls.Method("get_Count", 0).Raw();
        m.push        = cls.Method("Push", 1).Raw();
        m.pop         = cls.Method("Pop", 0).Raw();
        m.tryPop      = cls.Method("TryPop", 1).Raw();
        m.peek        = cls.Method("Peek", 0).Raw();
        m.tryPeek     = cls.Method("TryPeek", 1).Raw();
        m.contains    = cls.Method("Contains", 1).Raw();
        m.clear       = cls.Method("Clear", 0).Raw();
        m.ctorDefault = cls.Method(".ctor", 0).Raw();
        m.ctorCap     = FindCapacityCtor(cls);
        m.sizeOffset  = FindInt32FieldOffset(cls, "_size", "m_size");
        return m;
    }
};

using StackMethodCache = PerClassMethodCache<CachedStackMethods, StackMethodResolver>;

} // namespace Detail

// -----------------------------------------------------------------------------
// HashSet<T>: Trivially copyable non-owning handle wrapping
// System.Collections.Generic.HashSet`1<T>
// -----------------------------------------------------------------------------
template <typename T>
class HashSet : public Sx::ManagedHandleTag {
public:
    using value_type = T;

    constexpr HashSet() noexcept = default;
    constexpr HashSet(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit HashSet(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit HashSet(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    // C#-style ergonomic initializer list constructor: HashSet<String> s = { "a", "b" };
    HashSet(std::initializer_list<ManagedArg<T>> values) {
        int32_t cap = 0;
        if (!Detail::CheckedManagedCapacity(values.size(), cap)) return;
        HashSet<T> created = HashSet<T>::New(cap);
        if (!created.Valid()) return;
        for (const auto& item : values) {
            (void)created.Add(item.Get());
        }
        raw_ = created.Raw();
    }

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const HashSet& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] int32_t Count() const {
        if (!raw_) return 0;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return 0;
        const auto cached = Detail::HashSetMethodCache::Instance().Get(cls);
        if (cached.getCount) {
            const int32_t c = Sx::Method(cached.getCount).RuntimeInvoke<int32_t>(raw_);
            return c > 0 ? c : 0;
        }
        if (cached.countOffset != RuntimeLayout::kInvalidOffset) {
            int32_t c = 0;
            std::memcpy(&c, reinterpret_cast<const uint8_t*>(raw_) + cached.countOffset, sizeof(int32_t));
            return c > 0 ? c : 0;
        }
        return 0;
    }

    [[nodiscard]] bool Empty() const { return Count() == 0; }

    [[nodiscard]] bool Contains(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::HashSetMethodCache::Instance().Get(cls).contains);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    [[nodiscard]] bool Contains(U&& value) const {
        return Contains(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    bool Add(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::HashSetMethodCache::Instance().Get(cls).add);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    bool Add(U&& value) const {
        return Add(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    bool Remove(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::HashSetMethodCache::Instance().Get(cls).remove);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    bool Remove(U&& value) const {
        return Remove(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    void Clear() const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::HashSetMethodCache::Instance().Get(cls).clear);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_);
    }

    // Layout-independent element iteration (works across Mono 4.x & CoreFX/Unity 6).
    // Supports void-returning callbacks or bool-returning callbacks (return false to stop early).
    template <typename Fn>
    void ForEach(Fn&& callback) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const auto cached = Detail::HashSetMethodCache::Instance().Get(cls);

        const int32_t count = Count();
        if (count <= 0) return;

        // Fast path: single CopyTo(T[]) call avoids per-element runtime_invoke and struct-layout fragility.
        if (cached.copyTo1) {
            Array<T> buf = Array<T>::New(static_cast<size_t>(count));
            if (buf.Valid()) {
                const auto copyRes = Sx::Method(cached.copyTo1).TryRuntimeInvoke<void>(raw_, buf.Raw());
                if (copyRes.Ok()) {
                    const size_t limit = buf.Length();
                    for (size_t i = 0u; i < limit; ++i) {
                        T elem = buf.At(i);
                        if constexpr (std::is_convertible_v<decltype(callback(elem)), bool>) {
                            if (!callback(elem)) {
                                break;
                            }
                        } else {
                            callback(elem);
                        }
                    }
                    return;
                }
            }
        }

        // Fallback: managed GetEnumerator() -> MoveNext() / get_Current().
        if (!cached.getEnumerator) return;
        const Exports& ex = GetExports();
        if (!ex.il2cpp_runtime_invoke) return;

        Il2CppException* exc = nullptr;
        Il2CppObject* enumBox = ex.il2cpp_runtime_invoke(cached.getEnumerator, raw_, nullptr, &exc);
        if (exc || !enumBox) return;

        Sx::GcRoot<Il2CppObject> enumRoot(enumBox);
        Il2CppObject* liveBox = enumRoot.Valid() ? enumRoot.Get() : enumBox;
        const Sx::Class enumCls = Sx::Object(liveBox).GetClass();
        if (!enumCls.Valid()) return;

        void* enumInst = liveBox;
        if (enumCls.IsValueType()) {
            if (!ex.il2cpp_object_unbox) return;
            enumInst = ex.il2cpp_object_unbox(liveBox);
            if (!enumInst) return;
        }

        const Sx::Method moveNext   = enumCls.Method("MoveNext", 0);
        const Sx::Method getCurrent = enumCls.Method("get_Current", 0);
        const Sx::Method dispose    = enumCls.Method("Dispose", 0);
        if (!moveNext.Valid() || !getCurrent.Valid()) return;

        while (moveNext.RuntimeInvoke<bool>(enumInst)) {
            T elem = getCurrent.RuntimeInvoke<T>(enumInst);
            if constexpr (std::is_convertible_v<decltype(callback(elem)), bool>) {
                if (!callback(elem)) {
                    break;
                }
            } else {
                callback(elem);
            }
        }

        if (dispose.Valid()) {
            dispose.RuntimeInvoke<void>(enumInst);
        }
    }

    // Factory: invokes cached .ctor(Int32) / .ctor() directly via Class
    [[nodiscard]] static HashSet<T> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class setCls = ToIl2CppClass<HashSet<T>>();
        if (!setCls.Valid()) return {};

        Il2CppObject* obj = ex.il2cpp_object_new(setCls.Raw());
        if (!obj) return {};

        const auto cached = Detail::HashSetMethodCache::Instance().Get(setCls);

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(obj, capacity);
            return HashSet<T>(obj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(obj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(obj);
        }
        return HashSet<T>(obj);
    }

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Queue<T>: Trivially copyable non-owning handle wrapping
// System.Collections.Generic.Queue`1<T>
// -----------------------------------------------------------------------------
template <typename T>
class Queue : public Sx::ManagedHandleTag {
public:
    using value_type = T;

    constexpr Queue() noexcept = default;
    constexpr Queue(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Queue(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Queue(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    // C#-style ergonomic initializer list constructor: Queue<int> q = { 1, 2, 3 };
    Queue(std::initializer_list<ManagedArg<T>> values) {
        int32_t cap = 0;
        if (!Detail::CheckedManagedCapacity(values.size(), cap)) return;
        Queue<T> created = Queue<T>::New(cap);
        if (!created.Valid()) return;
        for (const auto& item : values) {
            created.Enqueue(item.Get());
        }
        raw_ = created.Raw();
    }

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Queue& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] int32_t Count() const {
        if (!raw_) return 0;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return 0;
        const auto cached = Detail::QueueMethodCache::Instance().Get(cls);
        if (cached.getCount) {
            const int32_t c = Sx::Method(cached.getCount).RuntimeInvoke<int32_t>(raw_);
            return c > 0 ? c : 0;
        }
        if (cached.sizeOffset != RuntimeLayout::kInvalidOffset) {
            int32_t c = 0;
            std::memcpy(&c, reinterpret_cast<const uint8_t*>(raw_) + cached.sizeOffset, sizeof(int32_t));
            return c > 0 ? c : 0;
        }
        return 0;
    }

    [[nodiscard]] bool Empty() const { return Count() == 0; }

    void Enqueue(const T& value) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::QueueMethodCache::Instance().Get(cls).enqueue);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_, Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    void Enqueue(U&& value) const {
        Enqueue(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    [[nodiscard]] T Dequeue() const {
        if (!raw_ || Empty()) return T{};
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return T{};
        const Sx::Method m(Detail::QueueMethodCache::Instance().Get(cls).dequeue);
        if (!m.Valid()) return T{};
        return m.RuntimeInvoke<T>(raw_);
    }

    [[nodiscard]] bool TryDequeue(T& outValue) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const auto cached = Detail::QueueMethodCache::Instance().Get(cls);
        if (cached.tryDequeue) {
            return Detail::InvokeSingleOutBool(raw_, cached.tryDequeue, outValue);
        }
        if (Count() <= 0 || !cached.dequeue) return false;
        auto res = Sx::Method(cached.dequeue).TryRuntimeInvoke<T>(raw_);
        if (!res.Ok()) return false;
        outValue = std::move(res.Value());
        return true;
    }

    [[nodiscard]] T Peek() const {
        if (!raw_ || Empty()) return T{};
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return T{};
        const Sx::Method m(Detail::QueueMethodCache::Instance().Get(cls).peek);
        if (!m.Valid()) return T{};
        return m.RuntimeInvoke<T>(raw_);
    }

    [[nodiscard]] bool TryPeek(T& outValue) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const auto cached = Detail::QueueMethodCache::Instance().Get(cls);
        if (cached.tryPeek) {
            return Detail::InvokeSingleOutBool(raw_, cached.tryPeek, outValue);
        }
        if (Count() <= 0 || !cached.peek) return false;
        auto res = Sx::Method(cached.peek).TryRuntimeInvoke<T>(raw_);
        if (!res.Ok()) return false;
        outValue = std::move(res.Value());
        return true;
    }

    [[nodiscard]] bool Contains(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::QueueMethodCache::Instance().Get(cls).contains);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    void Clear() const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::QueueMethodCache::Instance().Get(cls).clear);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_);
    }

    [[nodiscard]] static Queue<T> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class queueCls = ToIl2CppClass<Queue<T>>();
        if (!queueCls.Valid()) return {};

        Il2CppObject* obj = ex.il2cpp_object_new(queueCls.Raw());
        if (!obj) return {};

        const auto cached = Detail::QueueMethodCache::Instance().Get(queueCls);

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(obj, capacity);
            return Queue<T>(obj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(obj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(obj);
        }
        return Queue<T>(obj);
    }

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Stack<T>: Trivially copyable non-owning handle wrapping
// System.Collections.Generic.Stack`1<T>
// -----------------------------------------------------------------------------
template <typename T>
class Stack : public Sx::ManagedHandleTag {
public:
    using value_type = T;

    constexpr Stack() noexcept = default;
    constexpr Stack(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Stack(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Stack(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    // C#-style ergonomic initializer list constructor: Stack<int> st = { 1, 2, 3 };
    Stack(std::initializer_list<ManagedArg<T>> values) {
        int32_t cap = 0;
        if (!Detail::CheckedManagedCapacity(values.size(), cap)) return;
        Stack<T> created = Stack<T>::New(cap);
        if (!created.Valid()) return;
        for (const auto& item : values) {
            created.Push(item.Get());
        }
        raw_ = created.Raw();
    }

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Stack& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] int32_t Count() const {
        if (!raw_) return 0;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return 0;
        const auto cached = Detail::StackMethodCache::Instance().Get(cls);
        if (cached.getCount) {
            const int32_t c = Sx::Method(cached.getCount).RuntimeInvoke<int32_t>(raw_);
            return c > 0 ? c : 0;
        }
        if (cached.sizeOffset != RuntimeLayout::kInvalidOffset) {
            int32_t c = 0;
            std::memcpy(&c, reinterpret_cast<const uint8_t*>(raw_) + cached.sizeOffset, sizeof(int32_t));
            return c > 0 ? c : 0;
        }
        return 0;
    }

    [[nodiscard]] bool Empty() const { return Count() == 0; }

    void Push(const T& value) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::StackMethodCache::Instance().Get(cls).push);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_, Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<T, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<Sx::Object>(std::forward<U>(u)); }
    void Push(U&& value) const {
        Push(ManagedArg<Sx::Object>(std::forward<U>(value)).Get());
    }

    [[nodiscard]] T Pop() const {
        if (!raw_ || Empty()) return T{};
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return T{};
        const Sx::Method m(Detail::StackMethodCache::Instance().Get(cls).pop);
        if (!m.Valid()) return T{};
        return m.RuntimeInvoke<T>(raw_);
    }

    [[nodiscard]] bool TryPop(T& outValue) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const auto cached = Detail::StackMethodCache::Instance().Get(cls);
        if (cached.tryPop) {
            return Detail::InvokeSingleOutBool(raw_, cached.tryPop, outValue);
        }
        if (Count() <= 0 || !cached.pop) return false;
        auto res = Sx::Method(cached.pop).TryRuntimeInvoke<T>(raw_);
        if (!res.Ok()) return false;
        outValue = std::move(res.Value());
        return true;
    }

    [[nodiscard]] T Peek() const {
        if (!raw_ || Empty()) return T{};
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return T{};
        const Sx::Method m(Detail::StackMethodCache::Instance().Get(cls).peek);
        if (!m.Valid()) return T{};
        return m.RuntimeInvoke<T>(raw_);
    }

    [[nodiscard]] bool TryPeek(T& outValue) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const auto cached = Detail::StackMethodCache::Instance().Get(cls);
        if (cached.tryPeek) {
            return Detail::InvokeSingleOutBool(raw_, cached.tryPeek, outValue);
        }
        if (Count() <= 0 || !cached.peek) return false;
        auto res = Sx::Method(cached.peek).TryRuntimeInvoke<T>(raw_);
        if (!res.Ok()) return false;
        outValue = std::move(res.Value());
        return true;
    }

    [[nodiscard]] bool Contains(const T& value) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::StackMethodCache::Instance().Get(cls).contains);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(value));
    }

    void Clear() const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::StackMethodCache::Instance().Get(cls).clear);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_);
    }

    [[nodiscard]] static Stack<T> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class stackCls = ToIl2CppClass<Stack<T>>();
        if (!stackCls.Valid()) return {};

        Il2CppObject* obj = ex.il2cpp_object_new(stackCls.Raw());
        if (!obj) return {};

        const auto cached = Detail::StackMethodCache::Instance().Get(stackCls);

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(obj, capacity);
            return Stack<T>(obj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(obj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(obj);
        }
        return Stack<T>(obj);
    }

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Seamless TypeMapTraits Specializations (enables Dictionary<String, HashSet<int>>,
// Array<Queue<T>>, List<Stack<T>>, ToIl2CppClass<HashSet<T>>(), etc.)
// -----------------------------------------------------------------------------
template <typename T>
struct TypeMapTraits<HashSet<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class elemCls = ToIl2CppClass<T>();
        const Sx::Class defCls  = Detail::GenericCollectionDefs::Instance().HashSetDef();
        if (!elemCls.Valid() || !defCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

template <typename T>
struct TypeMapTraits<Queue<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class elemCls = ToIl2CppClass<T>();
        const Sx::Class defCls  = Detail::GenericCollectionDefs::Instance().QueueDef();
        if (!elemCls.Valid() || !defCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

template <typename T>
struct TypeMapTraits<Stack<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class elemCls = ToIl2CppClass<T>();
        const Sx::Class defCls  = Detail::GenericCollectionDefs::Instance().StackDef();
        if (!elemCls.Valid() || !defCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

// -----------------------------------------------------------------------------
// Seamless ManagedArg Specializations (enables nested C#-style literals such as
// Dictionary<String, HashSet<int>> d = { { "a", { 1, 2 } } };)
// -----------------------------------------------------------------------------
template <typename T>
class ManagedArg<HashSet<T>> {
public:
    using Item = ManagedArg<T>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(HashSet<T> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    [[nodiscard]] constexpr HashSet<T> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator HashSet<T>() const noexcept { return value_; }

private:
    HashSet<T> value_{};
};

template <typename T>
class ManagedArg<Queue<T>> {
public:
    using Item = ManagedArg<T>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(Queue<T> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    [[nodiscard]] constexpr Queue<T> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator Queue<T>() const noexcept { return value_; }

private:
    Queue<T> value_{};
};

template <typename T>
class ManagedArg<Stack<T>> {
public:
    using Item = ManagedArg<T>;

    constexpr ManagedArg() noexcept = default;
    constexpr ManagedArg(std::nullptr_t) noexcept : value_(nullptr) {}
    constexpr ManagedArg(Stack<T> value) noexcept : value_(value) {}
    constexpr ManagedArg(Il2CppObject* raw) noexcept : value_(raw) {}
    ManagedArg(std::initializer_list<Item> values) : value_(values) {}

    [[nodiscard]] constexpr Stack<T> Get() const noexcept { return value_; }
    [[nodiscard]] constexpr operator Stack<T>() const noexcept { return value_; }

private:
    Stack<T> value_{};
};

static_assert(std::is_trivially_copyable_v<HashSet<int32_t>>, "HashSet<T> must be trivially copyable");
static_assert(sizeof(HashSet<int32_t>) == sizeof(void*), "HashSet<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<HashSet<int32_t>>, "HashSet<T> must satisfy Sx::ManagedHandle");

static_assert(std::is_trivially_copyable_v<Queue<int32_t>>, "Queue<T> must be trivially copyable");
static_assert(sizeof(Queue<int32_t>) == sizeof(void*), "Queue<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<Queue<int32_t>>, "Queue<T> must satisfy Sx::ManagedHandle");

static_assert(std::is_trivially_copyable_v<Stack<int32_t>>, "Stack<T> must be trivially copyable");
static_assert(sizeof(Stack<int32_t>) == sizeof(void*), "Stack<T> must be pointer-sized");
static_assert(Sx::ManagedHandle<Stack<int32_t>>, "Stack<T> must satisfy Sx::ManagedHandle");

} // namespace Sx::System
