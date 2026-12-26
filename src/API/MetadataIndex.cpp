#include "../../include/SxIL2CPP/API/MetadataIndex.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <vector>

namespace Sx {

namespace {

constexpr uint32_t kInvalidClassId = (std::numeric_limits<uint32_t>::max)();
constexpr int      kMaxTypeDepth   = 8;

// Stable internal ABI views matching Type.cpp (strictly .cpp-local)
struct IndexTypeView {
    const void* data;
    uint32_t    bits;
};

struct IndexGenericInstView {
    uint32_t                 argc;
    const Il2CppType* const* argv;
};

struct IndexGenericClassView {
    const void*                 definition;
    const IndexGenericInstView* classInst;
    const IndexGenericInstView* methodInst;
    Il2CppClass*                cachedClass;
};

struct IndexArrayTypeView {
    const Il2CppType* elementType;
    uint8_t           rank;
};

[[nodiscard]] size_t HashPtr(const void* ptr) noexcept {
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

[[nodiscard]] size_t NextPow2(size_t n) noexcept {
    size_t p = 64u;
    while (p < n && p < (std::numeric_limits<size_t>::max)() / 2u) {
        p <<= 1u;
    }
    return p;
}

// =============================================================================
// Compact CSR Table (offsets[N + 1] + flat edges[E])
// =============================================================================
struct CsrTable {
    std::vector<uint32_t> offsets;
    std::vector<uint32_t> edges;

    [[nodiscard]] std::span<const uint32_t> Neighbors(uint32_t nodeId) const noexcept {
        if (static_cast<size_t>(nodeId) + 1u >= offsets.size()) {
            return {};
        }
        const uint32_t begin = offsets[nodeId];
        const uint32_t end   = offsets[nodeId + 1u];
        if (end <= begin || end > edges.size()) {
            return {};
        }
        return std::span<const uint32_t>(edges.data() + begin, end - begin);
    }

    [[nodiscard]] size_t ApproxBytes() const noexcept {
        return offsets.capacity() * sizeof(uint32_t) + edges.capacity() * sizeof(uint32_t);
    }
};

struct EdgePair {
    uint32_t targetId;
    uint32_t sourceId;
};

CsrTable BuildCsrFromPairs(size_t nodeCount, const std::vector<EdgePair>& pairs) {
    CsrTable csr;
    csr.offsets.assign(nodeCount + 1u, 0u);
    for (const EdgePair& e : pairs) {
        if (e.targetId < nodeCount) {
            ++csr.offsets[static_cast<size_t>(e.targetId) + 1u];
        }
    }
    for (size_t i = 0; i < nodeCount; ++i) {
        csr.offsets[i + 1u] += csr.offsets[i];
    }

    csr.edges.resize(csr.offsets[nodeCount]);
    std::vector<uint32_t> cursor(csr.offsets.begin(), csr.offsets.begin() + static_cast<ptrdiff_t>(nodeCount));
    for (const EdgePair& e : pairs) {
        if (e.targetId < nodeCount) {
            csr.edges[cursor[e.targetId]++] = e.sourceId;
        }
    }
    csr.edges.shrink_to_fit();
    csr.offsets.shrink_to_fit();
    return csr;
}

// =============================================================================
// Immutable Flat-Arena IndexSnapshot
// =============================================================================
struct IndexSnapshot {
    std::vector<Il2CppClass*>    classes;

    // Split parallel open-addressed hash table (12B/slot on x64, 8B/slot on x86 — zero padding!)
    size_t                       hashCapacity = 0;
    size_t                       hashMask     = 0;
    std::unique_ptr<Il2CppClass*[]> hashKeys;
    std::unique_ptr<uint32_t[]>     hashIds;

    CsrTable                     derived;       // parentId    -> direct child classIds
    CsrTable                     implementers;  // ifaceId     -> implementing classIds
    CsrTable                     fieldRefs;     // fieldTypeId -> owner classIds holding field of that type
    CsrTable                     nested;        // declaringId -> direct nested classIds

    [[nodiscard]] uint32_t FindId(Il2CppClass* klass) const noexcept {
        if (!klass || hashCapacity == 0u || !hashKeys) {
            return kInvalidClassId;
        }
        size_t idx = HashPtr(klass) & hashMask;
        for (size_t probe = 0; probe <= hashMask; ++probe) {
            Il2CppClass* k = hashKeys[idx];
            if (k == klass) {
                return hashIds[idx];
            }
            if (k == nullptr) {
                return kInvalidClassId;
            }
            idx = (idx + 1u) & hashMask;
        }
        return kInvalidClassId;
    }

    [[nodiscard]] size_t ApproxBytes() const noexcept {
        return sizeof(IndexSnapshot) +
               classes.capacity() * sizeof(Il2CppClass*) +
               hashCapacity * (sizeof(Il2CppClass*) + sizeof(uint32_t)) +
               derived.ApproxBytes() +
               implementers.ApproxBytes() +
               fieldRefs.ApproxBytes() +
               nested.ApproxBytes();
    }
};

// Dynamic open-addressed table used only while collecting unique classIds during build
class BuildPtrMap {
public:
    explicit BuildPtrMap(size_t initialCap = 1024u) {
        Resize(NextPow2(initialCap));
    }

    [[nodiscard]] uint32_t Find(Il2CppClass* key) const noexcept {
        if (!key || cap_ == 0u) return kInvalidClassId;
        size_t idx = HashPtr(key) & mask_;
        for (size_t probe = 0; probe <= mask_; ++probe) {
            Il2CppClass* k = keys_[idx];
            if (k == key) return ids_[idx];
            if (k == nullptr) return kInvalidClassId;
            idx = (idx + 1u) & mask_;
        }
        return kInvalidClassId;
    }

    bool Insert(Il2CppClass* key, uint32_t id) {
        if (!key) return false;
        if ((count_ + 1u) * 10u >= cap_ * 6u) {
            Resize(cap_ * 2u);
        }
        size_t idx = HashPtr(key) & mask_;
        for (size_t probe = 0; probe <= mask_; ++probe) {
            Il2CppClass* k = keys_[idx];
            if (k == key) return false;
            if (k == nullptr) {
                keys_[idx] = key;
                ids_[idx]  = id;
                ++count_;
                return true;
            }
            idx = (idx + 1u) & mask_;
        }
        return false;
    }

    void MoveIntoSnapshot(IndexSnapshot& snap) noexcept {
        snap.hashCapacity = cap_;
        snap.hashMask     = mask_;
        snap.hashKeys     = std::move(keys_);
        snap.hashIds      = std::move(ids_);
        cap_ = mask_ = count_ = 0u;
    }

private:
    void Resize(size_t newCap) {
        auto newKeys = std::make_unique<Il2CppClass*[]>(newCap);
        auto newIds  = std::make_unique<uint32_t[]>(newCap);
        const size_t newMask = newCap - 1u;

        if (keys_) {
            for (size_t i = 0; i < cap_; ++i) {
                Il2CppClass* k = keys_[i];
                if (!k) continue;
                size_t idx = HashPtr(k) & newMask;
                while (newKeys[idx] != nullptr) {
                    idx = (idx + 1u) & newMask;
                }
                newKeys[idx] = k;
                newIds[idx]  = ids_[i];
            }
        }

        keys_ = std::move(newKeys);
        ids_  = std::move(newIds);
        cap_  = newCap;
        mask_ = newMask;
    }

    std::unique_ptr<Il2CppClass*[]> keys_;
    std::unique_ptr<uint32_t[]>     ids_;
    size_t                          cap_   = 0u;
    size_t                          mask_  = 0u;
    size_t                          count_ = 0u;
};

void CollectReferencedTypeIds(const IndexSnapshot& snap,
                              Type type,
                              std::vector<uint32_t>& outIds,
                              int depth) {
    if (!type.Valid() || depth > kMaxTypeDepth) return;

    const TypeEnum kind = type.Kind();
    // Never call GetClass() on open generic type parameters (Var/MVar).
    if (kind == TypeEnum::Var || kind == TypeEnum::MVar) return;

    const auto* view = reinterpret_cast<const IndexTypeView*>(type.Raw());

    if (kind == TypeEnum::SzArray || kind == TypeEnum::Ptr) {
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(IndexTypeView))) {
            CollectReferencedTypeIds(snap, Type(reinterpret_cast<const Il2CppType*>(view->data)), outIds, depth + 1);
        }
        const Class cls = type.GetClass();
        if (cls.Valid()) {
            const uint32_t directId = snap.FindId(cls.Raw());
            if (directId != kInvalidClassId) outIds.push_back(directId);
            const Class elem = cls.ElementClass();
            if (elem.Valid() && elem != cls) {
                const uint32_t elemId = snap.FindId(elem.Raw());
                if (elemId != kInvalidClassId) outIds.push_back(elemId);
            }
        }
        return;
    }

    if (kind == TypeEnum::Array) {
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(IndexArrayTypeView))) {
            const auto* arr = reinterpret_cast<const IndexArrayTypeView*>(view->data);
            if (arr->elementType) {
                CollectReferencedTypeIds(snap, Type(arr->elementType), outIds, depth + 1);
            }
        }
        const Class cls = type.GetClass();
        if (cls.Valid()) {
            const Class elem = cls.ElementClass();
            if (elem.Valid() && elem != cls) {
                const uint32_t elemId = snap.FindId(elem.Raw());
                if (elemId != kInvalidClassId) outIds.push_back(elemId);
            }
        }
        return;
    }

    const Class cls = type.GetClass();
    if (cls.Valid()) {
        const uint32_t id = snap.FindId(cls.Raw());
        if (id != kInvalidClassId) {
            outIds.push_back(id);
        }
    }

    if (kind == TypeEnum::GenericInst && view && view->data &&
        Platform::SafeMem::IsReadable(view->data, sizeof(IndexGenericClassView))) {
        const auto* genClass = reinterpret_cast<const IndexGenericClassView*>(view->data);
        const IndexGenericInstView* inst = genClass->classInst;
        if (inst && Platform::SafeMem::IsReadable(inst, sizeof(IndexGenericInstView))) {
            if (inst->argv && inst->argc > 0u && inst->argc <= 32u &&
                Platform::SafeMem::IsReadable(inst->argv, inst->argc * sizeof(const Il2CppType*))) {
                for (uint32_t i = 0; i < inst->argc; ++i) {
                    if (inst->argv[i]) {
                        CollectReferencedTypeIds(snap, Type(inst->argv[i]), outIds, depth + 1);
                    }
                }
            }
        }
    }
}

void CollectInterfacesRecursive(const Exports& ex,
                                const IndexSnapshot& snap,
                                Il2CppClass* rawCls,
                                std::vector<uint32_t>& outIfaceIds,
                                int depth) {
    if (!rawCls || !ex.il2cpp_class_get_interfaces || depth > 32) return;

    Il2CppClass* cur = rawCls;
    for (int hop = depth; cur != nullptr && hop <= 32; ++hop) {
        void* iter = nullptr;
        while (Il2CppClass* iface = ex.il2cpp_class_get_interfaces(cur, &iter)) {
            if (iface == cur) continue;
            const uint32_t id = snap.FindId(iface);
            if (id != kInvalidClassId) {
                if (std::find(outIfaceIds.begin(), outIfaceIds.end(), id) != outIfaceIds.end()) {
                    // Already visited this interface (and its base interfaces) for this owner class.
                    continue;
                }
                outIfaceIds.push_back(id);
            }
            CollectInterfacesRecursive(ex, snap, iface, outIfaceIds, hop + 1);
        }
        Il2CppClass* parent = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        if (!parent || parent == cur) break;
        cur = parent;
    }
}

std::unique_ptr<IndexSnapshot> BuildSnapshotImpl() {
    auto snap = std::make_unique<IndexSnapshot>();
    const std::vector<Image> images = Image::All();

    size_t estimatedClasses = 0;
    for (const Image& img : images) {
        estimatedClasses += img.ClassCount();
    }
    if (estimatedClasses == 0u) {
        return snap;
    }

    snap->classes.reserve(estimatedClasses);
    BuildPtrMap idMap(estimatedClasses * 2u);

    auto registerClass = [&](Il2CppClass* raw) {
        if (!raw) return;
        const uint32_t nextId = static_cast<uint32_t>(snap->classes.size());
        if (idMap.Insert(raw, nextId)) {
            snap->classes.push_back(raw);
        }
    };

    // Pass 1: Collect every class across all loaded assemblies.
    for (const Image& img : images) {
        const size_t count = img.ClassCount();
        for (size_t i = 0; i < count; ++i) {
            registerClass(img.ClassAt(i).Raw());
        }
    }

    // Also include any nested classes not enumerated directly by il2cpp_image_get_class.
    for (size_t i = 0; i < snap->classes.size(); ++i) {
        const Class cls(snap->classes[i]);
        const std::vector<Class> nested = cls.NestedClasses();
        for (const Class& n : nested) {
            registerClass(n.Raw());
        }
    }

    snap->classes.shrink_to_fit();
    idMap.MoveIntoSnapshot(*snap);

    const size_t nodeCount = snap->classes.size();

    // Pass 2: Build compact CSR reverse-edge tables using zero-copy FieldsSpan().
    // 2a. Direct derived & nested CSRs (at most 1 parent & 1 declaring type per class).
    std::vector<uint32_t> parentIds(nodeCount, kInvalidClassId);
    std::vector<uint32_t> declaringIds(nodeCount, kInvalidClassId);

    snap->derived.offsets.assign(nodeCount + 1u, 0u);
    snap->nested.offsets.assign(nodeCount + 1u, 0u);

    std::vector<EdgePair> implPairs;
    std::vector<EdgePair> fieldRefPairs;
    implPairs.reserve(nodeCount / 2u);
    fieldRefPairs.reserve(nodeCount * 2u);

    std::vector<uint32_t> scratch;
    scratch.reserve(32u);
    const Exports& ex = GetExports();

    for (size_t i = 0; i < nodeCount; ++i) {
        const uint32_t cid = static_cast<uint32_t>(i);
        const Class cls(snap->classes[i]);

        // Direct parent edge
        const Class parent = cls.Parent();
        if (parent.Valid() && parent != cls) {
            const uint32_t pid = snap->FindId(parent.Raw());
            if (pid != kInvalidClassId) {
                parentIds[i] = pid;
                ++snap->derived.offsets[static_cast<size_t>(pid) + 1u];
            }
        }

        // Direct declaring-type -> nested edge
        const Class decl = cls.DeclaringType();
        if (decl.Valid() && decl != cls) {
            const uint32_t did = snap->FindId(decl.Raw());
            if (did != kInvalidClassId) {
                declaringIds[i] = did;
                ++snap->nested.offsets[static_cast<size_t>(did) + 1u];
            }
        }

        // Interface implementer edges (deduplicated per class, zero per-hop std::vector allocs)
        scratch.clear();
        CollectInterfacesRecursive(ex, *snap, cls.Raw(), scratch, 0);
        if (!scratch.empty()) {
            std::sort(scratch.begin(), scratch.end());
            scratch.erase(std::unique(scratch.begin(), scratch.end()), scratch.end());
            for (uint32_t ifaceId : scratch) {
                implPairs.push_back(EdgePair{ifaceId, cid});
            }
        }

        // Field-type reverse edges via zero-copy FieldsSpan() (deduplicated per owner).
        // Skip an enum's own literal constant fields (whose field type is the enum itself).
        scratch.clear();
        const bool isEnumCls = cls.IsEnum();
        const auto rawFields = cls.FieldsSpan();
        for (FieldInfo* rawField : rawFields) {
            const Field f(rawField);
            if (isEnumCls && f.IsLiteral()) continue;
            CollectReferencedTypeIds(*snap, f.GetType(), scratch, 0);
        }
        if (!scratch.empty()) {
            std::sort(scratch.begin(), scratch.end());
            scratch.erase(std::unique(scratch.begin(), scratch.end()), scratch.end());
            for (uint32_t typeId : scratch) {
                fieldRefPairs.push_back(EdgePair{typeId, cid});
            }
        }
    }

    // Finalize derived CSR
    for (size_t i = 0; i < nodeCount; ++i) {
        snap->derived.offsets[i + 1u] += snap->derived.offsets[i];
    }
    snap->derived.edges.resize(snap->derived.offsets[nodeCount]);
    {
        std::vector<uint32_t> cursor(snap->derived.offsets.begin(),
                                     snap->derived.offsets.begin() + static_cast<ptrdiff_t>(nodeCount));
        for (size_t i = 0; i < nodeCount; ++i) {
            const uint32_t pid = parentIds[i];
            if (pid != kInvalidClassId) {
                snap->derived.edges[cursor[pid]++] = static_cast<uint32_t>(i);
            }
        }
    }
    snap->derived.offsets.shrink_to_fit();
    snap->derived.edges.shrink_to_fit();

    // Finalize nested CSR
    for (size_t i = 0; i < nodeCount; ++i) {
        snap->nested.offsets[i + 1u] += snap->nested.offsets[i];
    }
    snap->nested.edges.resize(snap->nested.offsets[nodeCount]);
    {
        std::vector<uint32_t> cursor(snap->nested.offsets.begin(),
                                     snap->nested.offsets.begin() + static_cast<ptrdiff_t>(nodeCount));
        for (size_t i = 0; i < nodeCount; ++i) {
            const uint32_t did = declaringIds[i];
            if (did != kInvalidClassId) {
                snap->nested.edges[cursor[did]++] = static_cast<uint32_t>(i);
            }
        }
    }
    snap->nested.offsets.shrink_to_fit();
    snap->nested.edges.shrink_to_fit();

    // Finalize implementers & fieldRefs CSRs
    snap->implementers = BuildCsrFromPairs(nodeCount, implPairs);
    snap->fieldRefs    = BuildCsrFromPairs(nodeCount, fieldRefPairs);

    return snap;
}

// =============================================================================
// Global Thread-Safe Lazy State (Cleared on Sx::Shutdown() via CacheRegistry)
// =============================================================================
std::atomic<bool>                                       g_hasActiveSnapshot{false};
std::mutex                                              g_buildMutex;
std::shared_ptr<const IndexSnapshot>                    g_ownedActive;
std::vector<std::shared_ptr<const IndexSnapshot>>       g_retiredSnapshots;
std::once_flag                                          g_indexHookOnce;

void ClearIndexOnShutdown() {
    MetadataIndex::Clear();
}

void EnsureIndexShutdownHook() {
    std::call_once(g_indexHookOnce, []() {
        RegisterShutdownHook(&ClearIndexOnShutdown);
    });
}

[[nodiscard]] std::shared_ptr<const IndexSnapshot> AcquireSnapshot() noexcept {
    SX_TRY {
        if (!g_hasActiveSnapshot.load(std::memory_order_acquire)) {
            MetadataIndex::EnsureBuilt();
        }
        std::lock_guard lock(g_buildMutex);
        return g_ownedActive;
    } SX_CATCH_ALL {
        return nullptr;
    }
}

[[nodiscard]] std::vector<Class> GatherClasses(const IndexSnapshot& snap,
                                               std::span<const uint32_t> ids) {
    std::vector<Class> out;
    out.reserve(ids.size());
    for (uint32_t id : ids) {
        if (id < snap.classes.size()) {
            out.emplace_back(snap.classes[id]);
        }
    }
    return out;
}

} // namespace

// =============================================================================
// MetadataIndex Public API
// =============================================================================

void MetadataIndex::EnsureBuilt() {
    if (g_hasActiveSnapshot.load(std::memory_order_acquire)) {
        return;
    }

    EnsureIndexShutdownHook();
    std::lock_guard lock(g_buildMutex);
    if (g_ownedActive != nullptr) {
        g_hasActiveSnapshot.store(true, std::memory_order_release);
        return;
    }

    auto built = BuildSnapshotImpl();
    if (!built || built->classes.empty()) {
        return;
    }
    g_ownedActive = std::shared_ptr<const IndexSnapshot>(std::move(built));
    g_hasActiveSnapshot.store(true, std::memory_order_release);
}

bool MetadataIndex::IsBuilt() noexcept {
    return g_hasActiveSnapshot.load(std::memory_order_acquire);
}

bool MetadataIndex::IsIndexed(Class cls) noexcept {
    if (!cls.Valid()) return false;
    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    return snap && snap->FindId(cls.Raw()) != kInvalidClassId;
}

void MetadataIndex::Rebuild() {
    EnsureIndexShutdownHook();
    std::lock_guard lock(g_buildMutex);

    auto built = BuildSnapshotImpl();
    if (g_ownedActive) {
        // Keep retired snapshots alive until Clear()/Shutdown() so AllClasses() spans remain valid.
        g_retiredSnapshots.push_back(std::move(g_ownedActive));
    }
    if (built && !built->classes.empty()) {
        g_ownedActive = std::shared_ptr<const IndexSnapshot>(std::move(built));
        g_hasActiveSnapshot.store(true, std::memory_order_release);
    } else {
        g_ownedActive.reset();
        g_hasActiveSnapshot.store(false, std::memory_order_release);
    }
}

void MetadataIndex::Clear() noexcept {
    std::lock_guard lock(g_buildMutex);
    g_hasActiveSnapshot.store(false, std::memory_order_release);
    g_ownedActive.reset();
    g_retiredSnapshots.clear();
}

std::vector<Class> MetadataIndex::DerivedClasses(Class parent, bool transitive) {
    std::vector<Class> out;
    if (!parent.Valid()) return out;

    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    if (!snap) return out;

    const uint32_t rootId = snap->FindId(parent.Raw());
    if (rootId == kInvalidClassId) return out;

    if (!transitive) {
        return GatherClasses(*snap, snap->derived.Neighbors(rootId));
    }

    // Iterative BFS over direct derived edges (visited bit-bytes guard against degenerate cycles).
    const size_t n = snap->classes.size();
    std::vector<uint8_t> visited(n, 0u);
    visited[rootId] = 1u;

    std::vector<uint32_t> queue;
    const auto direct = snap->derived.Neighbors(rootId);
    queue.reserve(direct.size() * 2u);
    for (uint32_t childId : direct) {
        if (childId < n && !visited[childId]) {
            visited[childId] = 1u;
            queue.push_back(childId);
        }
    }

    for (size_t head = 0; head < queue.size(); ++head) {
        const uint32_t cur = queue[head];
        for (uint32_t nextId : snap->derived.Neighbors(cur)) {
            if (nextId < n && !visited[nextId]) {
                visited[nextId] = 1u;
                queue.push_back(nextId);
            }
        }
    }

    return GatherClasses(*snap, queue);
}

std::vector<Class> MetadataIndex::Implementers(Class iface) {
    if (!iface.Valid()) return {};
    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    if (!snap) return {};
    const uint32_t id = snap->FindId(iface.Raw());
    if (id == kInvalidClassId) return {};
    return GatherClasses(*snap, snap->implementers.Neighbors(id));
}

std::vector<Class> MetadataIndex::ClassesWithFieldOfType(Class fieldType) {
    if (!fieldType.Valid()) return {};
    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    if (!snap) return {};
    const uint32_t id = snap->FindId(fieldType.Raw());
    if (id == kInvalidClassId) return {};
    return GatherClasses(*snap, snap->fieldRefs.Neighbors(id));
}

std::vector<Class> MetadataIndex::NestedClassesOf(Class declaring) {
    if (!declaring.Valid()) return {};
    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    if (!snap) return {};
    const uint32_t id = snap->FindId(declaring.Raw());
    if (id == kInvalidClassId) return {};
    return GatherClasses(*snap, snap->nested.Neighbors(id));
}

std::span<Il2CppClass* const> MetadataIndex::AllClasses() noexcept {
    const std::shared_ptr<const IndexSnapshot> snap = AcquireSnapshot();
    if (!snap || snap->classes.empty()) return {};
    return std::span<Il2CppClass* const>(snap->classes.data(), snap->classes.size());
}

size_t MetadataIndex::ClassCount() noexcept {
    return AllClasses().size();
}

size_t MetadataIndex::ApproxMemoryBytes() noexcept {
    std::lock_guard lock(g_buildMutex);
    return g_ownedActive ? g_ownedActive->ApproxBytes() : 0u;
}

} // namespace Sx
