#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Query.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace Sx {

namespace {

// =============================================================================
// Lock-Free FlatClassTable & Immutable ClassMetadataSlab
// =============================================================================
// Once a class's metadata slab is populated, readers observe immutable arrays via
// acquire loads with ZERO mutex locks, ZERO atomic RMWs, ZERO vector copies, and
// ZERO per-call heap allocations. Retired table buffers and slabs remain live
// until Sx::Shutdown() invokes ClearClassCaches(), guaranteeing returned spans
// remain valid for the full lifetime of the active runtime session.

struct ClassMetadataSlab {
    Il2CppClass*                         klass = nullptr;

    std::unique_ptr<FieldInfo*[]>        fields;
    std::unique_ptr<std::string_view[]>  fieldNames;
    size_t                               fieldCount = 0;

    std::unique_ptr<const MethodInfo*[]> methods;
    std::unique_ptr<std::string_view[]>  methodNames;
    std::unique_ptr<uint32_t[]>          methodParamCounts;
    size_t                               methodCount = 0;

    std::atomic<bool>                    fieldsLoaded{false};
    std::atomic<bool>                    methodsLoaded{false};
    std::mutex                           loadMutex;
};

[[nodiscard]] size_t HashClassPtr(const void* ptr) noexcept {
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

class FlatClassTable {
public:
    static constexpr size_t kInitialCapacity = 256u;

    [[nodiscard]] ClassMetadataSlab* Find(Il2CppClass* klass) const noexcept {
        if (!klass) return nullptr;
        const TableBuffer* tbl = current_.load(std::memory_order_acquire);
        if (!tbl) return nullptr;

        size_t idx = HashClassPtr(klass) & tbl->mask;
        for (size_t probe = 0; probe <= tbl->mask; ++probe) {
            const Slot& slot = tbl->slots[idx];
            Il2CppClass* k = slot.key.load(std::memory_order_acquire);
            if (k == klass) {
                return slot.value.load(std::memory_order_acquire);
            }
            if (k == nullptr) {
                return nullptr;
            }
            idx = (idx + 1u) & tbl->mask;
        }
        return nullptr;
    }

    [[nodiscard]] ClassMetadataSlab* GetOrCreate(Il2CppClass* klass) {
        if (!klass) return nullptr;

        // Lock-free fast path
        if (ClassMetadataSlab* existing = Find(klass)) {
            return existing;
        }

        std::lock_guard lock(writeMutex_);
        if (ClassMetadataSlab* existing = Find(klass)) {
            return existing;
        }

        TableBuffer* tbl = active_.get();
        if (!tbl) {
            auto initial = CreateBuffer(kInitialCapacity);
            tbl = initial.get();
            active_ = std::move(initial);
            current_.store(tbl, std::memory_order_release);
        } else if ((count_ + 1u) * 10u >= tbl->capacity * 7u) {
            auto grown = CreateBuffer(tbl->capacity * 2u);
            CopyEntries(*tbl, *grown);
            TableBuffer* grownPtr = grown.get();
            retired_.push_back(std::move(active_));
            active_ = std::move(grown);
            current_.store(grownPtr, std::memory_order_release);
            tbl = grownPtr;
        }

        auto slab = std::make_unique<ClassMetadataSlab>();
        slab->klass = klass;
        ClassMetadataSlab* slabPtr = slab.get();
        ownedSlabs_.push_back(std::move(slab));

        InsertUnlocked(*tbl, klass, slabPtr);
        ++count_;
        return slabPtr;
    }

    void Clear() noexcept {
        std::lock_guard lock(writeMutex_);
        current_.store(nullptr, std::memory_order_release);
        active_.reset();
        retired_.clear();
        ownedSlabs_.clear();
        count_ = 0;
    }

private:
    struct Slot {
        std::atomic<Il2CppClass*>       key{nullptr};
        std::atomic<ClassMetadataSlab*> value{nullptr};
    };

    struct TableBuffer {
        size_t                capacity = 0;
        size_t                mask     = 0;
        std::unique_ptr<Slot[]> slots;
    };

    static std::unique_ptr<TableBuffer> CreateBuffer(size_t capacity) {
        auto buf = std::make_unique<TableBuffer>();
        buf->capacity = capacity;
        buf->mask     = capacity - 1u;
        buf->slots    = std::make_unique<Slot[]>(capacity);
        return buf;
    }

    static void InsertUnlocked(TableBuffer& tbl, Il2CppClass* klass, ClassMetadataSlab* slab) noexcept {
        size_t idx = HashClassPtr(klass) & tbl.mask;
        for (size_t probe = 0; probe <= tbl.mask; ++probe) {
            Slot& slot = tbl.slots[idx];
            if (slot.key.load(std::memory_order_relaxed) == nullptr) {
                // Store value BEFORE key with release so lock-free readers acquiring key see value.
                slot.value.store(slab, std::memory_order_relaxed);
                slot.key.store(klass, std::memory_order_release);
                return;
            }
            idx = (idx + 1u) & tbl.mask;
        }
    }

    static void CopyEntries(const TableBuffer& src, TableBuffer& dst) noexcept {
        for (size_t i = 0; i < src.capacity; ++i) {
            Il2CppClass* k = src.slots[i].key.load(std::memory_order_relaxed);
            if (k != nullptr) {
                ClassMetadataSlab* v = src.slots[i].value.load(std::memory_order_relaxed);
                InsertUnlocked(dst, k, v);
            }
        }
    }

    std::atomic<TableBuffer*>                    current_{nullptr};
    std::mutex                                   writeMutex_;
    std::unique_ptr<TableBuffer>                 active_;
    std::vector<std::unique_ptr<TableBuffer>>    retired_;
    std::vector<std::unique_ptr<ClassMetadataSlab>> ownedSlabs_;
    size_t                                       count_ = 0;
};

struct InflateClassKey {
    Il2CppClass*              genericDef = nullptr;
    std::vector<Il2CppClass*> args;

    bool operator==(const InflateClassKey& other) const noexcept {
        return genericDef == other.genericDef && args == other.args;
    }
};

struct InflateClassKeyHash {
    size_t operator()(const InflateClassKey& key) const noexcept {
        size_t h = HashClassPtr(key.genericDef);
        for (Il2CppClass* c : key.args) {
            const size_t hc = HashClassPtr(c);
            constexpr size_t kGoldenRatio = static_cast<size_t>(0x9e3779b97f4a7c15ULL);
            h ^= hc + kGoldenRatio + (h << 6) + (h >> 2);
        }
        return h;
    }
};

constexpr size_t kWellKnownCount = 24;

FlatClassTable g_classTable;
std::shared_mutex g_inflateCacheMutex;
std::unordered_map<InflateClassKey, Il2CppClass*, InflateClassKeyHash> g_classInflateCache;
std::atomic<Il2CppClass*> g_wellKnown[kWellKnownCount]{};
std::once_flag g_classHookOnce;

void ClearClassCaches() {
    g_classTable.Clear();
    {
        std::unique_lock lock(g_inflateCacheMutex);
        g_classInflateCache.clear();
    }
    for (auto& slot : g_wellKnown) {
        slot.store(nullptr, std::memory_order_release);
    }
}

void EnsureClassShutdownHook() {
    std::call_once(g_classHookOnce, []() {
        RegisterShutdownHook(&ClearClassCaches);
    });
}

void EnsureSlabFieldsLoaded(ClassMetadataSlab* slab) {
    if (!slab || slab->fieldsLoaded.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard lock(slab->loadMutex);
    if (slab->fieldsLoaded.load(std::memory_order_relaxed)) {
        return;
    }

    std::vector<FieldInfo*> temp;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_get_fields) {
        void* iter = nullptr;
        while (FieldInfo* f = ex.il2cpp_class_get_fields(slab->klass, &iter)) {
            temp.push_back(f);
        }
    }

    const size_t n = temp.size();
    if (n > 0) {
        auto fieldArr = std::make_unique<FieldInfo*[]>(n);
        auto nameArr  = std::make_unique<std::string_view[]>(n);
        for (size_t i = 0; i < n; ++i) {
            fieldArr[i] = temp[i];
            const char* nm = ex.il2cpp_field_get_name ? ex.il2cpp_field_get_name(temp[i]) : nullptr;
            nameArr[i] = nm ? std::string_view(nm) : std::string_view{};
        }
        slab->fields     = std::move(fieldArr);
        slab->fieldNames = std::move(nameArr);
        slab->fieldCount = n;
    }

    slab->fieldsLoaded.store(true, std::memory_order_release);
}

void EnsureSlabMethodsLoaded(ClassMetadataSlab* slab) {
    if (!slab || slab->methodsLoaded.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard lock(slab->loadMutex);
    if (slab->methodsLoaded.load(std::memory_order_relaxed)) {
        return;
    }

    std::vector<const MethodInfo*> temp;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_get_methods) {
        void* iter = nullptr;
        while (const MethodInfo* m = ex.il2cpp_class_get_methods(slab->klass, &iter)) {
            temp.push_back(m);
        }
    }

    const size_t n = temp.size();
    if (n > 0) {
        auto methodArr = std::make_unique<const MethodInfo*[]>(n);
        auto nameArr   = std::make_unique<std::string_view[]>(n);
        auto argcArr   = std::make_unique<uint32_t[]>(n);
        for (size_t i = 0; i < n; ++i) {
            methodArr[i] = temp[i];
            const char* nm = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(temp[i]) : nullptr;
            nameArr[i] = nm ? std::string_view(nm) : std::string_view{};
            argcArr[i] = ex.il2cpp_method_get_param_count ? ex.il2cpp_method_get_param_count(temp[i]) : 0u;
        }
        slab->methods           = std::move(methodArr);
        slab->methodNames       = std::move(nameArr);
        slab->methodParamCounts = std::move(argcArr);
        slab->methodCount       = n;
    }

    slab->methodsLoaded.store(true, std::memory_order_release);
}

[[nodiscard]] ClassMetadataSlab* GetSlabWithFields(Il2CppClass* klass) noexcept {
    if (!klass) return nullptr;
    SX_TRY {
        EnsureClassShutdownHook();
        ClassMetadataSlab* slab = g_classTable.GetOrCreate(klass);
        if (!slab) return nullptr;
        if (!slab->fieldsLoaded.load(std::memory_order_acquire)) {
            EnsureSlabFieldsLoaded(slab);
        }
        return slab;
    } SX_CATCH_ALL {
        return nullptr;
    }
}

[[nodiscard]] ClassMetadataSlab* GetSlabWithMethods(Il2CppClass* klass) noexcept {
    if (!klass) return nullptr;
    SX_TRY {
        EnsureClassShutdownHook();
        ClassMetadataSlab* slab = g_classTable.GetOrCreate(klass);
        if (!slab) return nullptr;
        if (!slab->methodsLoaded.load(std::memory_order_acquire)) {
            EnsureSlabMethodsLoaded(slab);
        }
        return slab;
    } SX_CATCH_ALL {
        return nullptr;
    }
}

Method ApplyMethodOffset(std::span<const MethodInfo* const> methods, size_t idx, int additionalIndex) noexcept {
    const int64_t target = static_cast<int64_t>(idx) + static_cast<int64_t>(additionalIndex);
    if (target < 0 || target >= static_cast<int64_t>(methods.size())) {
        return {};
    }
    return Method(methods[static_cast<size_t>(target)]);
}

Class ResolveWellKnown(size_t slotIndex, std::string_view ns, std::string_view name) {
    EnsureClassShutdownHook();
    if (Il2CppClass* cached = g_wellKnown[slotIndex].load(std::memory_order_acquire)) {
        return Class(cached);
    }
    Image corlib = Image::Corlib();
    if (!corlib.Valid()) return {};
    Class cls = corlib.GetClass(ns, name);
    if (cls.Valid()) {
        g_wellKnown[slotIndex].store(cls.Raw(), std::memory_order_release);
    }
    return cls;
}

bool ClassImplementsImpl(const Exports& ex,
                         Il2CppClass* cls,
                         Il2CppClass* targetIface,
                         int depth) noexcept {
    if (!cls || !targetIface || depth > 32) return false;
    Il2CppClass* cur = cls;
    for (int hop = depth; cur != nullptr && hop <= 32; ++hop) {
        void* iter = nullptr;
        while (Il2CppClass* candidate = ex.il2cpp_class_get_interfaces(cur, &iter)) {
            if (candidate == targetIface) return true;
            if (candidate != cur && ClassImplementsImpl(ex, candidate, targetIface, hop + 1)) {
                return true;
            }
        }
        Il2CppClass* parent = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!parent || parent == cur) break;
        cur = parent;
    }
    return false;
}

FieldInfo* LookupFieldFallbackExport(const Exports& ex, Il2CppClass* klass, std::string_view name) {
    if (!ex.il2cpp_class_get_field_from_name) return nullptr;
    if (name.size() < 256u) {
        char stackBuf[256];
        std::memcpy(stackBuf, name.data(), name.size());
        stackBuf[name.size()] = '\0';
        return ex.il2cpp_class_get_field_from_name(klass, stackBuf);
    }
    std::string heapBuf(name);
    return ex.il2cpp_class_get_field_from_name(klass, heapBuf.c_str());
}

const MethodInfo* LookupMethodFallbackExport(const Exports& ex,
                                             Il2CppClass* klass,
                                             std::string_view name,
                                             int argCount) {
    if (!ex.il2cpp_class_get_method_from_name) return nullptr;
    if (name.size() < 256u) {
        char stackBuf[256];
        std::memcpy(stackBuf, name.data(), name.size());
        stackBuf[name.size()] = '\0';
        return ex.il2cpp_class_get_method_from_name(klass, stackBuf, argCount);
    }
    std::string heapBuf(name);
    return ex.il2cpp_class_get_method_from_name(klass, heapBuf.c_str(), argCount);
}

} // namespace

// =============================================================================
// Metadata & Hierarchy
// =============================================================================

std::string_view Class::Name() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_name) return {};
    const char* n = ex.il2cpp_class_get_name(raw_);
    return n ? std::string_view(n) : std::string_view{};
}

std::string_view Class::Namespace() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_namespace) return {};
    const char* ns = ex.il2cpp_class_get_namespace(raw_);
    return ns ? std::string_view(ns) : std::string_view{};
}

std::string Class::FullName() const {
    if (!raw_) return {};

    std::vector<std::string_view> chain;
    chain.reserve(4);
    Class cur = *this;
    Class outermost = *this;
    for (int depth = 0; depth < 32 && cur.Valid(); ++depth) {
        outermost = cur;
        const std::string_view n = cur.Name();
        if (!n.empty()) chain.push_back(n);
        Class decl = cur.DeclaringType();
        if (!decl.Valid() || decl == cur) break;
        cur = decl;
    }

    std::string out;
    const std::string_view ns = outermost.Namespace();
    if (!ns.empty()) {
        out.append(ns);
        out.push_back('.');
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (it != chain.rbegin()) out.push_back('.');
        out.append(*it);
    }
    return out;
}

Class Class::Parent() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_parent) return {};
    return Class(ex.il2cpp_class_get_parent(raw_));
}

Class Class::DeclaringType() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_declaring_type) return {};
    return Class(ex.il2cpp_class_get_declaring_type(raw_));
}

Image Class::GetImage() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_image) return {};
    return Image(ex.il2cpp_class_get_image(raw_));
}

std::vector<Class> Class::Parents() const {
    std::vector<Class> result;
    if (!raw_) return result;
    Class cur = Parent();
    for (int depth = 0; depth < 64 && cur.Valid(); ++depth) {
        result.push_back(cur);
        Class next = cur.Parent();
        if (next == cur) break;
        cur = next;
    }
    return result;
}

std::vector<Class> Class::Interfaces() const {
    std::vector<Class> result;
    if (!raw_) return result;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_interfaces) return result;
    void* iter = nullptr;
    while (Il2CppClass* iface = ex.il2cpp_class_get_interfaces(raw_, &iter)) {
        result.emplace_back(iface);
    }
    return result;
}

std::vector<Class> Class::NestedClasses() const {
    std::vector<Class> result;
    if (!raw_) return result;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_nested_types) return result;
    void* iter = nullptr;
    while (Il2CppClass* nested = ex.il2cpp_class_get_nested_types(raw_, &iter)) {
        result.emplace_back(nested);
    }
    return result;
}

Class Class::NestedClass(std::string_view name) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_nested_types) return {};
    void* iter = nullptr;
    while (Il2CppClass* nested = ex.il2cpp_class_get_nested_types(raw_, &iter)) {
        Class cls(nested);
        if (cls.Name() == name) {
            return cls;
        }
    }
    return {};
}

bool Class::IsAssignableFrom(Class other) const noexcept {
    if (!raw_ || !other.Valid()) return false;
    if (raw_ == other.raw_) return true;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_is_assignable_from) {
        return ex.il2cpp_class_is_assignable_from(raw_, other.raw_);
    }
    return other.IsSubclassOf(*this, true);
}

bool Class::IsSubclassOf(Class base, bool checkInterfaces) const noexcept {
    if (!raw_ || !base.Valid()) return false;
    if (raw_ == base.raw_) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_is_subclass_of) {
        return ex.il2cpp_class_is_subclass_of(raw_, base.raw_, checkInterfaces);
    }
    Class cur = Parent();
    for (int depth = 0; cur.Valid() && depth < 64; ++depth) {
        if (cur == base) return true;
        Class next = cur.Parent();
        if (next == cur) break;
        cur = next;
    }
    if (checkInterfaces) {
        return Implements(base);
    }
    return false;
}

bool Class::Implements(Class iface) const noexcept {
    if (!raw_ || !iface.Valid()) return false;
    if (raw_ == iface.raw_) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_interfaces) return false;
    return ClassImplementsImpl(ex, raw_, iface.raw_, 0);
}

uint32_t Class::Flags() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_get_flags ? static_cast<uint32_t>(ex.il2cpp_class_get_flags(raw_)) : 0;
}

bool Class::IsValueType() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_valuetype ? ex.il2cpp_class_is_valuetype(raw_) : false;
}

bool Class::IsEnum() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_enum ? ex.il2cpp_class_is_enum(raw_) : false;
}

bool Class::IsInterface() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_interface ? ex.il2cpp_class_is_interface(raw_) : false;
}

bool Class::IsAbstract() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_abstract ? ex.il2cpp_class_is_abstract(raw_) : false;
}

bool Class::IsGeneric() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_generic ? ex.il2cpp_class_is_generic(raw_) : false;
}

bool Class::IsInflated() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_is_inflated ? ex.il2cpp_class_is_inflated(raw_) : false;
}

int32_t Class::InstanceSize() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_instance_size ? ex.il2cpp_class_instance_size(raw_) : 0;
}

Class Class::ElementClass() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    return ex.il2cpp_class_get_element_class ? Class(ex.il2cpp_class_get_element_class(raw_)) : Class{};
}

Sx::Type Class::GetType() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    return ex.il2cpp_class_get_type ? Sx::Type(ex.il2cpp_class_get_type(raw_)) : Sx::Type{};
}

void* Class::StaticFieldData() const noexcept {
    if (!raw_) return nullptr;
    const Exports& ex = GetExports();
    return ex.il2cpp_class_get_static_field_data ? ex.il2cpp_class_get_static_field_data(raw_) : nullptr;
}

void Class::EnsureStaticInit() const noexcept {
    if (!raw_) return;
    const Exports& ex = GetExports();
    if (ex.il2cpp_runtime_class_init) {
        ex.il2cpp_runtime_class_init(raw_);
    }
}

// =============================================================================
// Zero-Copy Lock-Free Spans & Member Enumeration
// =============================================================================

std::span<FieldInfo* const> Class::FieldsSpan() const noexcept {
    const ClassMetadataSlab* slab = GetSlabWithFields(raw_);
    if (!slab || slab->fieldCount == 0) return {};
    return std::span<FieldInfo* const>(slab->fields.get(), slab->fieldCount);
}

std::span<const MethodInfo* const> Class::MethodsSpan() const noexcept {
    const ClassMetadataSlab* slab = GetSlabWithMethods(raw_);
    if (!slab || slab->methodCount == 0) return {};
    return std::span<const MethodInfo* const>(slab->methods.get(), slab->methodCount);
}

std::vector<Sx::Field> Class::Fields() const {
    std::vector<Sx::Field> result;
    const auto rawFields = FieldsSpan();
    result.reserve(rawFields.size());
    for (FieldInfo* f : rawFields) {
        result.emplace_back(f);
    }
    return result;
}

std::vector<Sx::Method> Class::Methods() const {
    std::vector<Sx::Method> result;
    const auto rawMethods = MethodsSpan();
    result.reserve(rawMethods.size());
    for (const MethodInfo* m : rawMethods) {
        result.emplace_back(m);
    }
    return result;
}

std::vector<Sx::Property> Class::Properties() const {
    std::vector<Sx::Property> result;
    if (!raw_) return result;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_properties) return result;
    void* iter = nullptr;
    while (const PropertyInfo* p = ex.il2cpp_class_get_properties(raw_, &iter)) {
        result.emplace_back(p);
    }
    return result;
}

std::vector<Sx::Event> Class::Events() const {
    std::vector<Sx::Event> result;
    if (!raw_) return result;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_events) return result;
    void* iter = nullptr;
    while (const EventInfo* e = ex.il2cpp_class_get_events(raw_, &iter)) {
        result.emplace_back(e);
    }
    return result;
}

Sx::Field Class::Field(std::string_view name, bool includeInherited) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();

    Il2CppClass* cur = raw_;
    for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
        const ClassMetadataSlab* slab = GetSlabWithFields(cur);
        if (slab && slab->fieldCount > 0) {
            for (size_t i = 0; i < slab->fieldCount; ++i) {
                if (slab->fieldNames[i] == name) {
                    return Sx::Field(slab->fields[i]);
                }
            }
        } else if (FieldInfo* f = LookupFieldFallbackExport(ex, cur, name)) {
            return Sx::Field(f);
        }

        if (!includeInherited) break;
        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }
    return {};
}

Sx::Field Class::Field(size_t index) const {
    const auto rawFields = FieldsSpan();
    if (index >= rawFields.size()) return {};
    return Sx::Field(rawFields[index]);
}

Sx::Field Class::FieldByOffset(size_t offset, bool isStatic) const {
    const auto rawFields = FieldsSpan();
    for (FieldInfo* rawField : rawFields) {
        Sx::Field f(rawField);
        if (isStatic) {
            if (!f.IsStatic() || f.IsLiteral() || f.HasFieldRva() || f.IsThreadStatic()) {
                continue;
            }
        } else if (f.IsStatic()) {
            continue;
        }
        if (f.Offset() == offset) {
            return f;
        }
    }
    return {};
}

Sx::Field Class::FieldByPattern(std::string_view pattern) const {
    if (!raw_ || pattern.empty()) return {};
    const auto rawFields = FieldsSpan();
    for (FieldInfo* rawField : rawFields) {
        Sx::Field f(rawField);
        if (f.Pattern() == pattern) {
            return f;
        }
    }
    return {};
}

Sx::Field Class::FieldByPatternContains(std::string_view fragment) const {
    if (!raw_ || fragment.empty()) return {};
    const auto rawFields = FieldsSpan();
    for (FieldInfo* rawField : rawFields) {
        Sx::Field f(rawField);
        if (f.Pattern().find(fragment) != std::string::npos) {
            return f;
        }
    }
    return {};
}

Sx::Field Class::FindField(const FieldQuery& query) const {
    const auto rawFields = FieldsSpan();
    for (FieldInfo* rawField : rawFields) {
        Sx::Field f(rawField);
        if (query.Matches(f)) {
            return f;
        }
    }
    return {};
}

std::string Class::FieldPattern() const {
    if (!raw_) return {};
    const auto rawFields = FieldsSpan();
    std::string out;
    out.push_back('{');
    for (size_t i = 0; i < rawFields.size(); ++i) {
        if (i > 0) out.append(", ");
        out.append(Sx::Field(rawFields[i]).Pattern());
    }
    out.push_back('}');
    return out;
}

Sx::Method Class::Method(std::string_view name, int argCount, bool includeInherited) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();

    Il2CppClass* cur = raw_;
    for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
        const ClassMetadataSlab* slab = GetSlabWithMethods(cur);
        if (slab && slab->methodCount > 0) {
            for (size_t i = 0; i < slab->methodCount; ++i) {
                if (slab->methodNames[i] == name &&
                    (argCount < 0 || static_cast<int>(slab->methodParamCounts[i]) == argCount)) {
                    return Sx::Method(slab->methods[i]);
                }
            }
        } else if (const MethodInfo* m = LookupMethodFallbackExport(ex, cur, name, argCount)) {
            return Sx::Method(m);
        }

        if (!includeInherited) break;
        Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!next || next == cur) break;
        cur = next;
    }
    return {};
}

Sx::Method Class::Method(size_t index) const {
    const auto rawMethods = MethodsSpan();
    if (index >= rawMethods.size()) return {};
    return Sx::Method(rawMethods[index]);
}

Sx::Method Class::MethodByPattern(std::string_view pattern, int additionalIndex) const {
    if (!raw_ || pattern.empty()) return {};
    const auto rawMethods = MethodsSpan();
    for (size_t i = 0; i < rawMethods.size(); ++i) {
        Sx::Method m(rawMethods[i]);
        if (m.Pattern() == pattern) {
            return ApplyMethodOffset(rawMethods, i, additionalIndex);
        }
    }
    return {};
}

Sx::Method Class::MethodByPatternContains(std::string_view fragment, int additionalIndex) const {
    if (!raw_ || fragment.empty()) return {};
    const auto rawMethods = MethodsSpan();
    for (size_t i = 0; i < rawMethods.size(); ++i) {
        Sx::Method m(rawMethods[i]);
        if (m.Pattern().find(fragment) != std::string::npos) {
            return ApplyMethodOffset(rawMethods, i, additionalIndex);
        }
    }
    return {};
}

Sx::Method Class::FindMethod(const MethodQuery& query) const {
    const auto rawMethods = MethodsSpan();
    for (const MethodInfo* rawMethod : rawMethods) {
        Sx::Method m(rawMethod);
        if (query.Matches(m)) {
            return m;
        }
    }
    return {};
}

Sx::Property Class::Property(std::string_view name, bool includeInherited) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();
    char stackBuf[256];
    std::string heapBuf;
    const char* nameCStr = nullptr;
    if (ex.il2cpp_class_get_property_from_name) {
        if (name.size() < sizeof(stackBuf)) {
            std::memcpy(stackBuf, name.data(), name.size());
            stackBuf[name.size()] = '\0';
            nameCStr = stackBuf;
        } else {
            heapBuf.assign(name);
            nameCStr = heapBuf.c_str();
        }
    }

    Class cur = *this;
    for (int depth = 0; cur.Valid() && depth < 64; ++depth) {
        if (nameCStr) {
            if (const PropertyInfo* p = ex.il2cpp_class_get_property_from_name(cur.Raw(), nameCStr)) {
                return Sx::Property(p);
            }
        } else if (ex.il2cpp_class_get_properties) {
            void* iter = nullptr;
            while (const PropertyInfo* p = ex.il2cpp_class_get_properties(cur.Raw(), &iter)) {
                Sx::Property prop(p);
                if (prop.Name() == name) return prop;
            }
        }
        if (!includeInherited) break;
        Class next = cur.Parent();
        if (!next.Valid() || next == cur) break;
        cur = next;
    }
    return {};
}

Sx::Event Class::Event(std::string_view name, bool includeInherited) const {
    if (!raw_ || name.empty()) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_get_events) return {};
    Class cur = *this;
    for (int depth = 0; cur.Valid() && depth < 64; ++depth) {
        void* iter = nullptr;
        while (const EventInfo* e = ex.il2cpp_class_get_events(cur.Raw(), &iter)) {
            Sx::Event ev(e);
            if (ev.Name() == name) return ev;
        }
        if (!includeInherited) break;
        Class next = cur.Parent();
        if (!next.Valid() || next == cur) break;
        cur = next;
    }
    return {};
}

// =============================================================================
// Instantiation & Generic Inflation
// =============================================================================

Sx::Object Class::Instantiate(bool callCtor) const {
    Sx::Exception ignored{};
    return Instantiate(callCtor, ignored);
}

Sx::Object Class::Instantiate(bool callCtor, Sx::Exception& outException) const {
    outException = {};
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_new) return {};

    Il2CppObject* obj = ex.il2cpp_object_new(raw_);
    if (!obj) return {};

    if (callCtor) {
        if (ex.il2cpp_runtime_object_init_exception) {
            Il2CppException* exc = nullptr;
            ex.il2cpp_runtime_object_init_exception(obj, &exc);
            if (exc != nullptr) {
                outException = Sx::Exception(exc);
                const std::string clsName = FullName();
                const std::string errText = outException.Format();
                SX_LOG_ERROR("Class", "Constructor threw while instantiating '%s': %s",
                             clsName.c_str(), errText.c_str());
                return {};
            }
        } else if (ex.il2cpp_runtime_object_init) {
            ex.il2cpp_runtime_object_init(obj);
        } else {
            const Sx::Method ctor = Method(".ctor", 0, false);
            if (ctor.Valid()) {
                auto res = ctor.TryRuntimeInvoke<void>(obj);
                if (!res.Ok()) {
                    outException = res.Exception();
                    const std::string clsName = FullName();
                    const std::string errText = outException.Valid() ? outException.Format() : "unknown error";
                    SX_LOG_ERROR("Class", "Constructor failed while instantiating '%s': %s",
                                 clsName.c_str(), errText.c_str());
                    return {};
                }
            }
        }
    }

    return Sx::Object(obj);
}

Class Class::Inflate(std::span<const Class> typeArgs) const {
    if (!raw_) return {};
    if (typeArgs.empty()) return *this;

    EnsureClassShutdownHook();

    InflateClassKey key;
    key.genericDef = raw_;
    key.args.reserve(typeArgs.size());
    for (const Class& cls : typeArgs) {
        if (!cls.Valid()) return {};
        key.args.push_back(cls.Raw());
    }

    {
        std::shared_lock lock(g_inflateCacheMutex);
        if (auto it = g_classInflateCache.find(key); it != g_classInflateCache.end()) {
            return Class(it->second);
        }
    }

    // Perform IL2CPP reflection MakeGenericType outside unique lock
    const Exports& ex = GetExports();
    if (!ex.il2cpp_array_new || !ex.il2cpp_class_from_system_type) {
        return {};
    }

    Sx::Object defTypeObj = GetType().ReflectionObject();
    if (!defTypeObj.Valid()) return {};

    const GcRoot<Il2CppObject> defRoot(defTypeObj.Raw());

    Class systemTypeClass = WellKnown::Type();
    if (!systemTypeClass.Valid()) return {};

    const Sx::Object liveDefForCls(defRoot.Valid() ? defRoot.Get() : defTypeObj.Raw());
    Sx::Method makeGenericType = liveDefForCls.GetClass().Method("MakeGenericType", 1);
    if (!makeGenericType.Valid()) {
        makeGenericType = systemTypeClass.Method("MakeGenericType", 1);
    }
    if (!makeGenericType.Valid()) return {};

    Il2CppArray* arr = ex.il2cpp_array_new(systemTypeClass.Raw(), static_cast<Il2CppArraySize>(typeArgs.size()));
    if (!arr) return {};

    const GcRoot<Il2CppArray> arrRoot(arr);
    const uint32_t headerSize = Layout().arrayHeaderSize;
    for (size_t i = 0; i < typeArgs.size(); ++i) {
        Sx::Object argTypeObj = typeArgs[i].GetType().ReflectionObject();
        if (!argTypeObj.Valid()) return {};
        Il2CppArray* liveArr = arrRoot.Valid() ? arrRoot.Get() : arr;
        auto** elems = reinterpret_cast<Il2CppObject**>(reinterpret_cast<uint8_t*>(liveArr) + headerSize);
        GcWriteField(liveArr, reinterpret_cast<void**>(&elems[i]), argTypeObj.Raw());
    }

    const Sx::Object liveDef(defRoot.Valid() ? defRoot.Get() : defTypeObj.Raw());
    Il2CppArray* liveArr = arrRoot.Valid() ? arrRoot.Get() : arr;
    auto res = makeGenericType.TryRuntimeInvoke<Il2CppReflectionType*>(liveDef, liveArr);
    if (!res.Ok() || !res.Value()) return {};

    Il2CppClass* inflated = ex.il2cpp_class_from_system_type(res.Value());
    if (inflated) {
        std::unique_lock lock(g_inflateCacheMutex);
        g_classInflateCache.emplace(std::move(key), inflated);
    }
    return Class(inflated);
}

// =============================================================================
// Class::WellKnown
// =============================================================================

Class Class::WellKnown::Void()              { return ResolveWellKnown(0,  "System", "Void"); }
Class Class::WellKnown::Int32()             { return ResolveWellKnown(1,  "System", "Int32"); }
Class Class::WellKnown::UInt32()            { return ResolveWellKnown(2,  "System", "UInt32"); }
Class Class::WellKnown::Int64()             { return ResolveWellKnown(3,  "System", "Int64"); }
Class Class::WellKnown::UInt64()            { return ResolveWellKnown(4,  "System", "UInt64"); }
Class Class::WellKnown::Int16()             { return ResolveWellKnown(5,  "System", "Int16"); }
Class Class::WellKnown::UInt16()            { return ResolveWellKnown(6,  "System", "UInt16"); }
Class Class::WellKnown::SByte()             { return ResolveWellKnown(7,  "System", "SByte"); }
Class Class::WellKnown::Byte()              { return ResolveWellKnown(8,  "System", "Byte"); }
Class Class::WellKnown::Char()              { return ResolveWellKnown(9,  "System", "Char"); }
Class Class::WellKnown::Single()            { return ResolveWellKnown(10, "System", "Single"); }
Class Class::WellKnown::Double()            { return ResolveWellKnown(11, "System", "Double"); }
Class Class::WellKnown::Boolean()           { return ResolveWellKnown(12, "System", "Boolean"); }
Class Class::WellKnown::IntPtr()            { return ResolveWellKnown(13, "System", "IntPtr"); }
Class Class::WellKnown::UIntPtr()           { return ResolveWellKnown(14, "System", "UIntPtr"); }
Class Class::WellKnown::String()            { return ResolveWellKnown(15, "System", "String"); }
Class Class::WellKnown::Object()            { return ResolveWellKnown(16, "System", "Object"); }
Class Class::WellKnown::Type()              { return ResolveWellKnown(17, "System", "Type"); }
Class Class::WellKnown::List()              { return ResolveWellKnown(18, "System.Collections.Generic", "List`1"); }
Class Class::WellKnown::Dictionary()        { return ResolveWellKnown(19, "System.Collections.Generic", "Dictionary`2"); }
Class Class::WellKnown::Delegate()          { return ResolveWellKnown(20, "System", "Delegate"); }
Class Class::WellKnown::MulticastDelegate() { return ResolveWellKnown(21, "System", "MulticastDelegate"); }
Class Class::WellKnown::Array()             { return ResolveWellKnown(22, "System", "Array"); }
Class Class::WellKnown::Exception()         { return ResolveWellKnown(23, "System", "Exception"); }

} // namespace Sx
