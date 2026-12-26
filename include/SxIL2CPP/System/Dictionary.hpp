#pragma once

#include "Array.hpp"
#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Field.hpp"
#include "../API/Method.hpp"
#include "../API/Object.hpp"
#include "../API/Property.hpp"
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
#include <type_traits>
#include <utility>

namespace Sx {

// Forward declaration from Core/CacheRegistry.hpp (avoids pulling <functional> into Dictionary.hpp).
using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

} // namespace Sx

namespace Sx::System {

namespace Detail {

struct CachedDictMethods {
    static constexpr size_t kSlotCount = 8u;

    const MethodInfo* setItem       = nullptr;
    const MethodInfo* remove        = nullptr;
    const MethodInfo* clear         = nullptr;
    const MethodInfo* containsKey   = nullptr;
    const MethodInfo* tryGetValue   = nullptr;
    const MethodInfo* getEnumerator = nullptr;
    const MethodInfo* ctorCap       = nullptr;
    const MethodInfo* ctorDefault   = nullptr;

    void StoreRelaxed(std::array<std::atomic<const MethodInfo*>, kSlotCount>& dst) const noexcept {
        dst[0].store(setItem, std::memory_order_relaxed);
        dst[1].store(remove, std::memory_order_relaxed);
        dst[2].store(clear, std::memory_order_relaxed);
        dst[3].store(containsKey, std::memory_order_relaxed);
        dst[4].store(tryGetValue, std::memory_order_relaxed);
        dst[5].store(getEnumerator, std::memory_order_relaxed);
        dst[6].store(ctorCap, std::memory_order_relaxed);
        dst[7].store(ctorDefault, std::memory_order_relaxed);
    }

    static CachedDictMethods LoadRelaxed(
        const std::array<std::atomic<const MethodInfo*>, kSlotCount>& src) noexcept {
        CachedDictMethods m{};
        m.setItem       = src[0].load(std::memory_order_relaxed);
        m.remove        = src[1].load(std::memory_order_relaxed);
        m.clear         = src[2].load(std::memory_order_relaxed);
        m.containsKey   = src[3].load(std::memory_order_relaxed);
        m.tryGetValue   = src[4].load(std::memory_order_relaxed);
        m.getEnumerator = src[5].load(std::memory_order_relaxed);
        m.ctorCap       = src[6].load(std::memory_order_relaxed);
        m.ctorDefault   = src[7].load(std::memory_order_relaxed);
        return m;
    }
};

// Lock-free per-Il2CppClass* method cache for Dictionary<K, V>, cleared on Sx::Shutdown().
class DictMethodCache {
public:
    static constexpr size_t kCapacity  = 128u;
    static constexpr size_t kMask      = kCapacity - 1u;
    static constexpr size_t kMaxProbes = 16u;

    static DictMethodCache& Instance() noexcept {
        static DictMethodCache cache;
        return cache;
    }

    [[nodiscard]] CachedDictMethods Get(Sx::Class cls) const {
        if (!cls.Valid()) return {};

        CachedDictMethods out{};
        if (FindFast(cls.Raw(), out)) {
            return out;
        }

        out = ResolveUncached(cls);
        const_cast<DictMethodCache*>(this)->Insert(cls.Raw(), out);
        return out;
    }

    void Clear() noexcept {
        Lock();
        epoch_.fetch_add(1u, std::memory_order_acq_rel);
        const CachedDictMethods empty{};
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
        std::array<std::atomic<const MethodInfo*>, CachedDictMethods::kSlotCount> methods{};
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

    static CachedDictMethods ResolveUncached(Sx::Class cls) {
        CachedDictMethods m{};
        m.setItem       = cls.Method("set_Item", 2).Raw();
        m.remove        = cls.Method("Remove", 1).Raw();
        m.clear         = cls.Method("Clear", 0).Raw();
        m.containsKey   = cls.Method("ContainsKey", 1).Raw();
        m.tryGetValue   = cls.Method("TryGetValue", 2).Raw();
        m.getEnumerator = cls.Method("GetEnumerator", 0).Raw();
        m.ctorDefault   = cls.Method(".ctor", 0).Raw();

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

    [[nodiscard]] bool FindFast(Il2CppClass* klass, CachedDictMethods& out) const noexcept {
        const uint32_t e1 = epoch_.load(std::memory_order_acquire);
        if ((e1 & 1u) != 0u) return false;

        size_t idx = HashPtr(klass) & kMask;
        for (size_t probe = 0u; probe < kMaxProbes; ++probe) {
            const Slot& slot = slots_[idx];
            Il2CppClass* k   = slot.key.load(std::memory_order_acquire);
            if (k == klass) {
                const CachedDictMethods copy = CachedDictMethods::LoadRelaxed(slot.methods);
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

    void Insert(Il2CppClass* klass, const CachedDictMethods& methods) noexcept {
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
// Dictionary<K, V>: Trivially copyable non-owning handle wrapping
// System.Collections.Generic.Dictionary`2<K, V>
// -----------------------------------------------------------------------------
template <typename K, typename V>
class Dictionary : public Sx::ManagedHandleTag {
public:
    struct Entry {
        int32_t hashCode = -1;
        int32_t next     = -1;
        K       key{};
        V       value{};
    };

    // Ergonomic read/write subscript proxy: supports `myDict["key"] = u8"val";`
    // and implicit reads `V v = myDict["key"];` while keeping Dictionary<K,V>
    // trivially copyable and pointer-sized.
    class ValueProxy {
    public:
        constexpr ValueProxy(Dictionary<K, V> dict, K key) noexcept
            : dict_(dict)
            , key_(std::move(key)) {}

        constexpr ValueProxy(const ValueProxy&)     = default;
        constexpr ValueProxy(ValueProxy&&) noexcept = default;

        // Write: exact V
        const ValueProxy& operator=(const V& value) const {
            dict_.Set(key_, value);
            return *this;
        }

        // Write: proxy-to-proxy copy (e.g., myDict["a"] = myDict["b"])
        const ValueProxy& operator=(const ValueProxy& other) const {
            dict_.Set(key_, other.Get());
            return *this;
        }

        // Write: ergonomic ManagedArg<V> conversion when V == Sx::Object
        // (handles u8"val", "str", primitives, structs, nullptr, etc.)
        template <typename U>
            requires std::is_same_v<V, Sx::Object> &&
                     (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ValueProxy>) &&
                     requires(U&& u) { ManagedArg<V>(std::forward<U>(u)); }
        const ValueProxy& operator=(U&& value) const {
            dict_.Set(key_, std::forward<U>(value));
            return *this;
        }

        // Write: ergonomic conversion when V != Sx::Object
        // (e.g., u8"val" -> ByteArray, "str" -> String, int -> int32_t)
        template <typename U>
            requires (!std::is_same_v<V, Sx::Object>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, V>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ValueProxy>) &&
                     std::is_convertible_v<U, V>
        const ValueProxy& operator=(U&& value) const {
            dict_.Set(key_, static_cast<V>(std::forward<U>(value)));
            return *this;
        }

        // Read: returns V{} when absent
        [[nodiscard]] V Get() const {
            V out{};
            (void)dict_.TryGet(key_, out);
            return out;
        }

        [[nodiscard]] bool TryGet(V& outValue) const {
            return dict_.TryGet(key_, outValue);
        }

        [[nodiscard]] bool Exists() const {
            return dict_.ContainsKey(key_);
        }

        [[nodiscard]] operator V() const {
            return Get();
        }

        [[nodiscard]] bool operator==(const V& rhs) const {
            V out{};
            return dict_.TryGet(key_, out) && (out == rhs);
        }

        [[nodiscard]] bool operator==(const ValueProxy& rhs) const {
            V lhsVal{};
            V rhsVal{};
            return dict_.TryGet(key_, lhsVal) && rhs.dict_.TryGet(rhs.key_, rhsVal) && (lhsVal == rhsVal);
        }

        template <typename U>
            requires (!std::is_same_v<std::remove_cvref_t<U>, V>) &&
                     (!std::is_same_v<std::remove_cvref_t<U>, ValueProxy>) &&
                     requires(const V& v, const U& u) {
                         { v == u };
                         requires std::is_convertible_v<decltype(v == u), bool>;
                     }
        [[nodiscard]] bool operator==(const U& rhs) const {
            V out{};
            return dict_.TryGet(key_, out) && static_cast<bool>(out == rhs);
        }

    private:
        Dictionary<K, V> dict_{};
        K                key_{};
    };

    constexpr Dictionary() noexcept = default;
    constexpr Dictionary(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Dictionary(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Dictionary(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    // C#-style ergonomic initializer list constructor (defined in ManagedArg.hpp)
    Dictionary(std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>> values);

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Dictionary& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    // Ergonomic read/write subscript access: myDict["key"] = u8"val"; / V v = myDict["key"];
    [[nodiscard]] ValueProxy operator[](const K& key) const {
        return ValueProxy(*this, key);
    }

    template <typename KeyU>
        requires std::is_same_v<K, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<KeyU>, Sx::Object>) &&
                 requires(KeyU&& u) { ManagedArg<K>(std::forward<KeyU>(u)); }
    [[nodiscard]] ValueProxy operator[](KeyU&& key) const {
        return ValueProxy(*this, ManagedArg<K>(std::forward<KeyU>(key)).Get());
    }

    // Bug-free live entry count: _count - max(0, _freeCount)
    [[nodiscard]] int32_t Count() const noexcept {
        if (!raw_) return 0;
        const int32_t total = ReadRawCount();
        if (total <= 0) return 0;
        const int32_t rawFreed = ReadFreeCount();
        const int32_t freed    = rawFreed > 0 ? rawFreed : 0;
        return total > freed ? (total - freed) : 0;
    }

    [[nodiscard]] bool Empty() const noexcept { return Count() == 0; }

    // GC-pinned, CoreFX/Mono-aware entry iteration:
    // - Pins _entries across user callbacks (BoehmGC runs with GC_all_interior_pointers = 0)
    // - Honors Layout().dictionary.entryFreeUsesNext (CoreFX next < -1 vs Mono hashCode < 0)
    // - Validates Entry stride against il2cpp_class_array_element_size when available,
    //   falling back to managed GetEnumerator() if custom K/V struct layout differs.
    template <typename Fn>
    void ForEach(Fn&& callback) const {
        if (!raw_) return;
        const int32_t rawCount = ReadRawCount();
        if (rawCount <= 0) return;

        const Array<Entry> rawEntries = ReadEntries();
        if (!rawEntries.Valid()) return;

        const Exports& ex = GetExports();
        if (ex.il2cpp_object_get_class && ex.il2cpp_class_array_element_size) {
            if (Il2CppClass* arrCls = ex.il2cpp_object_get_class(reinterpret_cast<Il2CppObject*>(rawEntries.Raw()))) {
                const int elemSz = ex.il2cpp_class_array_element_size(arrCls);
                if (elemSz > 0 && static_cast<size_t>(elemSz) != sizeof(Entry)) {
                    ForEachViaEnumerator(std::forward<Fn>(callback));
                    return;
                }
            }
        }

        const Sx::GcPinned<Il2CppArray> pin(rawEntries.Raw());
        const Array<Entry> entries(pin.Valid() ? pin.Get() : rawEntries.Raw());
        const Entry* data = entries.Data();
        if (!data) return;

        const bool freeUsesNext = Layout().dictionary.entryFreeUsesNext;
        const size_t limit = (std::min)(static_cast<size_t>(rawCount), entries.Length());
        for (size_t i = 0; i < limit; ++i) {
            Entry slot{};
            std::memcpy(&slot, data + i, sizeof(Entry));
            if (freeUsesNext ? (slot.next < -1) : (slot.hashCode < 0)) {
                continue;
            }
            if constexpr (std::is_convertible_v<decltype(callback(slot.key, slot.value)), bool>) {
                if (!callback(slot.key, slot.value)) {
                    break;
                }
            } else {
                callback(slot.key, slot.value);
            }
        }
    }

    // Managed lookups & mutators (per-Il2CppClass* lock-free cached methods)
    [[nodiscard]] bool TryGet(const K& key, V& outValue) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::DictMethodCache::Instance().Get(cls).tryGetValue);
        if (!m.Valid()) return false;

        const Exports& ex = GetExports();
        if (!ex.il2cpp_runtime_invoke) return false;

        K keyCopy = key;
        Il2CppException* exc = nullptr;
        Il2CppObject* retObj = nullptr;

        if constexpr (Sx::ManagedHandle<V>) {
            Il2CppObject* outRaw = nullptr;
            void* params[2] = {Detail::MarshalRawInvokeParam(keyCopy), &outRaw};
            retObj = ex.il2cpp_runtime_invoke(m.Raw(), raw_, params, &exc);
            if (exc || !retObj || !ex.il2cpp_object_unbox) return false;
            bool found = false;
            if (void* unboxed = ex.il2cpp_object_unbox(retObj)) {
                std::memcpy(&found, unboxed, sizeof(bool));
            }
            if (found) {
                using RawPtr = decltype(std::declval<const V&>().Raw());
                outValue = V(reinterpret_cast<RawPtr>(outRaw));
            }
            return found;
        } else {
            V outCopy{};
            void* params[2] = {Detail::MarshalRawInvokeParam(keyCopy), &outCopy};
            retObj = ex.il2cpp_runtime_invoke(m.Raw(), raw_, params, &exc);
            if (exc || !retObj || !ex.il2cpp_object_unbox) return false;
            bool found = false;
            if (void* unboxed = ex.il2cpp_object_unbox(retObj)) {
                std::memcpy(&found, unboxed, sizeof(bool));
            }
            if (found) {
                outValue = outCopy;
            }
            return found;
        }
    }

    [[nodiscard]] bool ContainsKey(const K& key) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::DictMethodCache::Instance().Get(cls).containsKey);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(key));
    }

    void Set(const K& key, const V& value) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::DictMethodCache::Instance().Get(cls).setItem);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_, Detail::MarshalInvokeValue(key), Detail::MarshalInvokeValue(value));
    }

    template <typename U>
        requires std::is_same_v<V, Sx::Object> &&
                 (!std::is_same_v<std::remove_cvref_t<U>, Sx::Object>) &&
                 requires(U&& u) { ManagedArg<V>(std::forward<U>(u)); }
    void Set(const K& key, U&& value) const {
        Set(key, ManagedArg<V>(std::forward<U>(value)).Get());
    }

    bool Remove(const K& key) const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::DictMethodCache::Instance().Get(cls).remove);
        if (!m.Valid()) return false;
        return m.RuntimeInvoke<bool>(raw_, Detail::MarshalInvokeValue(key));
    }

    void Clear() const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::DictMethodCache::Instance().Get(cls).clear);
        if (!m.Valid()) return;
        m.RuntimeInvoke<void>(raw_);
    }

    // Factory: invokes cached .ctor(Int32) / .ctor() directly via Class
    [[nodiscard]] static Dictionary<K, V> New(int32_t capacity = 0) {
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_new) return {};

        const Sx::Class dictCls = ToIl2CppClass<Dictionary<K, V>>();
        if (!dictCls.Valid()) return {};

        const Detail::CachedDictMethods cached = Detail::DictMethodCache::Instance().Get(dictCls);

        Il2CppObject* obj = ex.il2cpp_object_new(dictCls.Raw());
        if (!obj) return {};

        const Sx::GcRoot<Il2CppObject> objRoot(obj);
        Il2CppObject* liveObj = objRoot.Valid() ? objRoot.Get() : obj;

        if (capacity > 0 && cached.ctorCap) {
            Sx::Method(cached.ctorCap).RuntimeInvoke<void>(liveObj, capacity);
            return Dictionary<K, V>(objRoot.Valid() ? objRoot.Get() : liveObj);
        }

        if (cached.ctorDefault) {
            Sx::Method(cached.ctorDefault).RuntimeInvoke<void>(liveObj);
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(liveObj);
        }
        return Dictionary<K, V>(objRoot.Valid() ? objRoot.Get() : liveObj);
    }

private:
    template <typename Fn>
    void ForEachViaEnumerator(Fn&& callback) const {
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const auto cached = Detail::DictMethodCache::Instance().Get(cls);
        if (!cached.getEnumerator) return;

        const Exports& ex = GetExports();
        if (!ex.il2cpp_runtime_invoke) return;

        Il2CppException* exc = nullptr;
        Il2CppObject* enumBox = ex.il2cpp_runtime_invoke(cached.getEnumerator, raw_, nullptr, &exc);
        if (exc || !enumBox) return;

        const Sx::GcRoot<Il2CppObject> enumRoot(enumBox);
        Il2CppObject* liveBox = enumRoot.Valid() ? enumRoot.Get() : enumBox;
        const Sx::Class enumCls = Sx::Object(liveBox).GetClass();
        if (!enumCls.Valid()) return;

        // il2cpp_runtime_invoke ALWAYS expects the boxed Il2CppObject* for value-type
        // instance methods (its invoker unboxes liveBox + kObjectHeaderSize in place).
        const Sx::Method moveNext   = enumCls.Method("MoveNext", 0);
        const Sx::Method getCurrent = enumCls.Method("get_Current", 0);
        const Sx::Method dispose    = enumCls.Method("Dispose", 0);
        if (!moveNext.Valid() || !getCurrent.Valid()) return;

        while (moveNext.RuntimeInvoke<bool>(liveBox)) {
            Il2CppException* curExc = nullptr;
            Il2CppObject* kvBox = ex.il2cpp_runtime_invoke(getCurrent.Raw(), liveBox, nullptr, &curExc);
            if (curExc || !kvBox) continue;

            const Sx::GcRoot<Il2CppObject> kvRoot(kvBox);
            const Sx::Object kvObj(kvRoot.Valid() ? kvRoot.Get() : kvBox);
            const Sx::Class kvCls = kvObj.GetClass();
            if (!kvCls.Valid()) continue;

            const Sx::Field fKey = kvCls.Field("key", false).Valid() ? kvCls.Field("key", false) : kvCls.Field("<Key>k__BackingField", false);
            const Sx::Field fVal = kvCls.Field("value", false).Valid() ? kvCls.Field("value", false) : kvCls.Field("<Value>k__BackingField", false);
            if (!fKey.Valid() || !fVal.Valid()) break;

            K kVal = fKey.Get<K>(kvObj);
            V vVal = fVal.Get<V>(kvObj);
            if constexpr (std::is_convertible_v<decltype(callback(kVal, vVal)), bool>) {
                if (!callback(kVal, vVal)) {
                    break;
                }
            } else {
                callback(kVal, vVal);
            }
        }

        if (dispose.Valid()) {
            dispose.RuntimeInvoke<void>(liveBox);
        }
    }
    [[nodiscard]] Array<Entry> ReadEntries() const noexcept {
        const size_t off = Layout().dictionary.entries;
        if (off == RuntimeLayout::kInvalidOffset) return {};
        Il2CppArray* arr = nullptr;
        std::memcpy(&arr, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(Il2CppArray*));
        return Array<Entry>(arr);
    }

    [[nodiscard]] int32_t ReadRawCount() const noexcept {
        const size_t off = Layout().dictionary.count;
        if (off == RuntimeLayout::kInvalidOffset) return 0;
        int32_t c = 0;
        std::memcpy(&c, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(int32_t));
        return c;
    }

    [[nodiscard]] int32_t ReadFreeCount() const noexcept {
        const size_t off = Layout().dictionary.freeCount;
        if (off == RuntimeLayout::kInvalidOffset) return 0;
        int32_t fc = 0;
        std::memcpy(&fc, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(int32_t));
        return fc;
    }

    Il2CppObject* raw_ = nullptr;
};

static_assert(std::is_trivially_copyable_v<Dictionary<int32_t, int32_t>>, "Dictionary<K,V> must be trivially copyable");
static_assert(sizeof(Dictionary<int32_t, int32_t>) == sizeof(void*), "Dictionary<K,V> must be pointer-sized");
static_assert(Sx::ManagedHandle<Dictionary<int32_t, int32_t>>, "Dictionary<K,V> must satisfy Sx::ManagedHandle");

} // namespace Sx::System
