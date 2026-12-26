#include "../../include/SxIL2CPP/Inspector/ObjectScanner.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/ThreadGuard.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace Sx::Inspector {

namespace {

constexpr std::string_view kLogTag          = "ObjectScanner";
constexpr size_t           kHblkSize        = 4096u;
constexpr size_t           kMaxSmallObjSize = kHblkSize / 2u; // BoehmGC MAXOBJBYTES (2048)
constexpr uintptr_t        kMinValidMonitor = 0x10000u;
constexpr int              kMaxParentDepth  = 64;
constexpr size_t           kMaxScanResults  = 1u << 20;       // 1M safety ceiling for reserve()

// Exact Unity IL2CPP / BoehmGC il2cpp_heap_chunk ABI (Unity 2019 through 6000.5):
//   64-bit: start @ +0 (8B), size @ +8 (4B), 4B tail pad (sizeof == 16)
//   32-bit: start @ +0 (4B), size @ +4 (4B)              (sizeof == 8)
struct Il2CppHeapChunk {
    void*    start;
    uint32_t size;
};

struct ClassSizeInfo {
    uint32_t minInstanceSize = 0u;
    bool     isVariableSize  = false; // System.String, arrays (rank > 0), or unknown instance_size
};

// Compact open-addressed pointer -> ClassSizeInfo hash table (zero per-node allocations).
// Never dereferences stored or queried pointers — safe for testing arbitrary
// word-0 values from raw BoehmGC (GC_malloc_atomic) blocks while the world is stopped.
class FlatClassTable {
public:
    struct Slot {
        const void*   key = nullptr;
        ClassSizeInfo info{};
    };

    void Reserve(size_t expected) {
        size_t cap = 16u;
        const size_t needed = (expected * 10u) / 7u + 1u;
        while (cap < needed) {
            cap *= 2u;
        }
        if (cap > slots_.size()) {
            Rehash(cap);
        }
    }

    void Insert(const void* key, ClassSizeInfo info) {
        if (key == nullptr) {
            return;
        }
        if (slots_.empty() || (count_ + 1u) * 10u >= slots_.size() * 7u) {
            Rehash(slots_.empty() ? 32u : slots_.size() * 2u);
        }

        const size_t mask = slots_.size() - 1u;
        size_t       idx  = Hash(key) & mask;
        for (;;) {
            if (slots_[idx].key == nullptr) {
                slots_[idx].key  = key;
                slots_[idx].info = info;
                ++count_;
                return;
            }
            if (slots_[idx].key == key) {
                return;
            }
            idx = (idx + 1u) & mask;
        }
    }

    [[nodiscard]] bool Lookup(const void* key, ClassSizeInfo& outInfo) const noexcept {
        if (key == nullptr || slots_.empty()) {
            return false;
        }
        const size_t mask = slots_.size() - 1u;
        size_t       idx  = Hash(key) & mask;
        for (;;) {
            const Slot& slot = slots_[idx];
            if (slot.key == nullptr) {
                return false;
            }
            if (slot.key == key) {
                outInfo = slot.info;
                return true;
            }
            idx = (idx + 1u) & mask;
        }
    }

    [[nodiscard]] bool Contains(const void* key) const noexcept {
        ClassSizeInfo unused{};
        return Lookup(key, unused);
    }

    [[nodiscard]] bool Empty() const noexcept {
        return count_ == 0u;
    }

private:
    static size_t Hash(const void* key) noexcept {
        uint64_t x = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(key));
        x >>= 3;
        x ^= x >> 30;
        x *= 0xbf58476d1ce4e5b9ull;
        x ^= x >> 27;
        x *= 0x94d049bb133111ebull;
        x ^= x >> 31;
        return static_cast<size_t>(x);
    }

    void Rehash(size_t newCap) {
        std::vector<Slot> old = std::move(slots_);
        slots_.assign(newCap, Slot{});
        count_ = 0u;
        const size_t mask = newCap - 1u;
        for (const Slot& s : old) {
            if (s.key == nullptr) {
                continue;
            }
            size_t idx = Hash(s.key) & mask;
            while (slots_[idx].key != nullptr) {
                idx = (idx + 1u) & mask;
            }
            slots_[idx] = s;
            ++count_;
        }
    }

    std::vector<Slot> slots_;
    size_t            count_ = 0u;
};

struct ValidClassSummary {
    FlatClassTable classes;
    uint32_t       objHeaderSize         = static_cast<uint32_t>(2u * sizeof(void*));
    uint32_t       minObjectSize         = (std::numeric_limits<uint32_t>::max)();
    uint32_t       maxObjectSize         = 0u;
    bool           hasVariableSizeTarget = false;
};

// RAII guard disabling IL2CPP's BoehmGC across [StopWorld .. GcRoot creation]
// so matched objects cannot be collected before GCHandles root them.
// Must be acquired BEFORE ScopedStopGcWorld and released AFTER ScopedStopGcWorld
// (calling GC_disable/GC_enable while world is stopped would self-deadlock on GC_allocate_ml).
class ScopedGcDisable {
public:
    explicit ScopedGcDisable(const Exports& ex) noexcept : ex_(ex) {
        if (ex_.il2cpp_gc_disable && ex_.il2cpp_gc_enable) {
            ex_.il2cpp_gc_disable();
            disabled_ = true;
        }
    }

    ~ScopedGcDisable() noexcept {
        if (disabled_ && ex_.il2cpp_gc_enable) {
            ex_.il2cpp_gc_enable();
        }
    }

    ScopedGcDisable(const ScopedGcDisable&)            = delete;
    ScopedGcDisable& operator=(const ScopedGcDisable&) = delete;

private:
    const Exports& ex_;
    bool           disabled_ = false;
};

// RAII guard acquiring BoehmGC's allocation lock and stopping GC mutator threads
// via il2cpp_stop_gc_world / il2cpp_start_gc_world around il2cpp_gc_foreach_heap.
// Inside this scope, ZERO allocations, ZERO locks, ZERO logging, and ZERO IL2CPP API calls!
class ScopedStopGcWorld {
public:
    explicit ScopedStopGcWorld(const Exports& ex) noexcept : ex_(ex) {
        if (ex_.il2cpp_stop_gc_world && ex_.il2cpp_start_gc_world) {
            ex_.il2cpp_stop_gc_world();
            stopped_ = true;
        }
    }

    ~ScopedStopGcWorld() noexcept {
        if (stopped_ && ex_.il2cpp_start_gc_world) {
            ex_.il2cpp_start_gc_world();
        }
    }

    ScopedStopGcWorld(const ScopedStopGcWorld&)            = delete;
    ScopedStopGcWorld& operator=(const ScopedStopGcWorld&) = delete;

private:
    const Exports& ex_;
    bool           stopped_ = false;
};

constexpr bool IsPowerOfTwo(size_t v) noexcept {
    return v != 0u && (v & (v - 1u)) == 0u;
}

constexpr size_t AlignUpPow2(size_t value, size_t align) noexcept {
    return (value + align - 1u) & ~(align - 1u);
}

constexpr bool IsHblkAligned(uintptr_t addr) noexcept {
    return (addr & (kHblkSize - 1u)) == 0u;
}

constexpr bool IsHblkMultiple(size_t sz) noexcept {
    return sz > 0u && (sz & (kHblkSize - 1u)) == 0u;
}

struct ClassFilterContext {
    const Exports* ex                = nullptr;
    Il2CppClass*   targetClass       = nullptr;
    bool           targetIsInterface = false;
};

bool ClassImplementsInterfaceFallback(const Exports& ex, Il2CppClass* candidate, Il2CppClass* targetIface) noexcept {
    if (!ex.il2cpp_class_get_interfaces) {
        return false;
    }
    Il2CppClass* cur = candidate;
    for (int depth = 0; cur != nullptr && depth < kMaxParentDepth; ++depth) {
        void* iter = nullptr;
        while (Il2CppClass* iface = ex.il2cpp_class_get_interfaces(cur, &iter)) {
            if (iface == targetIface) {
                return true;
            }
        }
        if (!ex.il2cpp_class_get_parent) {
            break;
        }
        Il2CppClass* next = ex.il2cpp_class_get_parent(cur);
        if (next == cur) {
            break;
        }
        cur = next;
    }
    return false;
}

bool ClassMatchesTarget(const ClassFilterContext& ctx, Il2CppClass* candidate) noexcept {
    if (candidate == nullptr) {
        return false;
    }

    const Exports& ex = *ctx.ex;

    // Interfaces can never be the concrete runtime klass of a heap object.
    if (ex.il2cpp_class_is_interface && ex.il2cpp_class_is_interface(candidate)) {
        return false;
    }

    if (candidate == ctx.targetClass) {
        return true;
    }

    if (ctx.targetIsInterface) {
        if (ex.il2cpp_class_is_assignable_from) {
            return ex.il2cpp_class_is_assignable_from(ctx.targetClass, candidate);
        }
        if (ex.il2cpp_class_is_subclass_of) {
            return ex.il2cpp_class_is_subclass_of(candidate, ctx.targetClass, true);
        }
        return ClassImplementsInterfaceFallback(ex, candidate, ctx.targetClass);
    }

    if (ex.il2cpp_class_is_subclass_of) {
        return ex.il2cpp_class_is_subclass_of(candidate, ctx.targetClass, false);
    }

    if (ex.il2cpp_class_get_parent) {
        Il2CppClass* cur = ex.il2cpp_class_get_parent(candidate);
        for (int depth = 0; cur != nullptr && depth < kMaxParentDepth; ++depth) {
            if (cur == ctx.targetClass) {
                return true;
            }
            Il2CppClass* next = ex.il2cpp_class_get_parent(cur);
            if (next == cur) {
                break;
            }
            cur = next;
        }
    }

    return false;
}

ClassSizeInfo ComputeClassSizeInfo(const Exports& ex, Il2CppClass* klass, uint32_t objHeaderSize) noexcept {
    ClassSizeInfo info{};
    info.minInstanceSize = objHeaderSize;
    info.isVariableSize  = false;

    if (ex.il2cpp_class_instance_size) {
        const int32_t instSize = ex.il2cpp_class_instance_size(klass);
        if (instSize > static_cast<int32_t>(objHeaderSize)) {
            info.minInstanceSize = static_cast<uint32_t>(instSize);
        }
    } else {
        // Without instance_size metadata, stay conservative for large-object hblks.
        info.isVariableSize = true;
    }

    if (ex.il2cpp_class_get_rank && ex.il2cpp_class_get_rank(klass) > 0) {
        info.isVariableSize = true;
    }

    if (!info.isVariableSize && ex.il2cpp_class_get_type && ex.il2cpp_type_get_type) {
        if (const Il2CppType* t = ex.il2cpp_class_get_type(klass)) {
            const auto te = static_cast<TypeEnum>(ex.il2cpp_type_get_type(t) & 0xFF);
            if (te == TypeEnum::String || te == TypeEnum::Array || te == TypeEnum::SzArray) {
                info.isVariableSize = true;
            }
        }
    }

    return info;
}

void RecordValidClass(const Exports& ex, Il2CppClass* klass, ValidClassSummary& summary) {
    if (klass == nullptr || summary.classes.Contains(klass)) {
        return;
    }
    const ClassSizeInfo info = ComputeClassSizeInfo(ex, klass, summary.objHeaderSize);
    summary.classes.Insert(klass, info);
    if (info.minInstanceSize < summary.minObjectSize) {
        summary.minObjectSize = info.minInstanceSize;
    }
    if (info.minInstanceSize > summary.maxObjectSize) {
        summary.maxObjectSize = info.minInstanceSize;
    }
    if (info.isVariableSize) {
        summary.hasVariableSizeTarget = true;
    }
}

// Phase 1 callback for il2cpp_class_for_each: MUST perform ZERO IL2CPP API calls
// while Unity's internal metadata/generic/array mutexes & iterators are active!
void CollectRawClassCallback(Il2CppClass* candidate, void* userData) {
    if (candidate == nullptr || userData == nullptr) {
        return;
    }
    auto* rawClasses = static_cast<std::vector<Il2CppClass*>*>(userData);
    rawClasses->push_back(candidate);
}

void PopulateValidClasses(const Exports&     ex,
                          Il2CppClass*       targetClass,
                          bool               includeSubclasses,
                          ValidClassSummary& summary) {
    uint32_t hdrSize = static_cast<uint32_t>(2u * sizeof(void*));
    if (ex.il2cpp_object_header_size) {
        const uint32_t reported = ex.il2cpp_object_header_size();
        if (reported >= hdrSize) {
            hdrSize = reported;
        }
    }
    summary.objHeaderSize = hdrSize;

    const bool targetIsInterface =
        ex.il2cpp_class_is_interface ? ex.il2cpp_class_is_interface(targetClass) : false;

    if (!targetIsInterface) {
        RecordValidClass(ex, targetClass, summary);
    }

    if (!includeSubclasses) {
        return;
    }

    // Two-phase class discovery:
    // Phase 1 collects raw Il2CppClass* pointers without invoking ANY IL2CPP API
    // inside il2cpp_class_for_each (prevents reentrant g_MetadataLock / hash-table rehash).
    std::vector<Il2CppClass*> allClasses;
    allClasses.reserve(4096u);

    if (ex.il2cpp_class_for_each) {
        ex.il2cpp_class_for_each(&CollectRawClassCallback, &allClasses);
    } else if (ex.il2cpp_domain_get && ex.il2cpp_domain_get_assemblies &&
               ex.il2cpp_assembly_get_image && ex.il2cpp_image_get_class_count &&
               ex.il2cpp_image_get_class) {
        // Fallback when il2cpp_class_for_each is absent: enumerate all loaded image classes.
        if (Il2CppDomain* domain = ex.il2cpp_domain_get()) {
            size_t assemblyCount = 0u;
            const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &assemblyCount);
            if (assemblies != nullptr) {
                for (size_t a = 0u; a < assemblyCount; ++a) {
                    const Il2CppImage* img = assemblies[a] ? ex.il2cpp_assembly_get_image(assemblies[a]) : nullptr;
                    if (img == nullptr) {
                        continue;
                    }
                    const size_t classCount = ex.il2cpp_image_get_class_count(img);
                    for (size_t c = 0u; c < classCount; ++c) {
                        if (auto* cls = const_cast<Il2CppClass*>(ex.il2cpp_image_get_class(img, c))) {
                            allClasses.push_back(cls);
                        }
                    }
                }
            }
        }
    }

    // Phase 2: filter outside il2cpp_class_for_each.
    ClassFilterContext filterCtx{};
    filterCtx.ex                = &ex;
    filterCtx.targetClass       = targetClass;
    filterCtx.targetIsInterface = targetIsInterface;

    for (Il2CppClass* candidate : allClasses) {
        if (ClassMatchesTarget(filterCtx, candidate)) {
            RecordValidClass(ex, candidate, summary);
        }
    }
}

size_t ResolveAllocationGranularity(const Exports& ex) noexcept {
    constexpr size_t kDefaultGranularity = 2u * sizeof(void*);
    if (ex.il2cpp_allocation_granularity) {
        const size_t gran = static_cast<size_t>(ex.il2cpp_allocation_granularity());
        if (gran >= sizeof(void*) && IsPowerOfTwo(gran)) {
            return gran;
        }
    }
    return kDefaultGranularity;
}

struct HeapScanContext {
    const ValidClassSummary*   summary     = nullptr;
    size_t                     granularity = 2u * sizeof(void*);
    size_t                     maxResults  = 0u;
    size_t                     chunksSeen  = 0u;
    bool                       hasPending  = false;
    Il2CppHeapChunk            pending{nullptr, 0u};
    std::vector<Il2CppObject*> rawMatches;
};

// Lightweight word-1 (Il2CppObject::monitor) validation without dereferencing unknown memory.
// In Unity IL2CPP (vm/Monitor.cpp), monitor is either nullptr (common) or a native C++ heap
// MonitorData* pointer — always pointer-aligned, >= 0x10000, never an Il2CppClass*, and never
// pointing inside the GC heap chunk being scanned.
bool IsPlausibleMonitor(uintptr_t             monitorVal,
                        const FlatClassTable& validClasses,
                        uintptr_t             regionStart,
                        uintptr_t             regionEnd) noexcept {
    if (monitorVal == 0u) {
        return true;
    }
    if ((monitorVal & (alignof(void*) - 1u)) != 0u) {
        return false;
    }
    if (monitorVal < kMinValidMonitor) {
        return false;
    }
    if (regionStart < regionEnd && monitorVal >= regionStart && monitorVal < regionEnd) {
        return false;
    }
    if (validClasses.Contains(reinterpret_cast<const void*>(monitorVal))) {
        return false;
    }
    return true;
}

// Inspects a single pre-verified readable candidate object header (ZERO allocs/locks/API calls).
bool TryRecordCandidate(HeapScanContext& ctx,
                        const uint8_t*   objAddr,
                        size_t           availableBytes,
                        uintptr_t        regionStart,
                        uintptr_t        regionEnd,
                        bool             requireLargeOrVariable,
                        uint32_t*        outMatchedMinSize = nullptr) noexcept {
    if (ctx.rawMatches.size() >= ctx.maxResults) {
        return false;
    }
    const ValidClassSummary& sum = *ctx.summary;
    if (availableBytes < sum.objHeaderSize) {
        return false;
    }

    const void* rawKlass = nullptr;
    std::memcpy(&rawKlass, objAddr, sizeof(rawKlass));

    ClassSizeInfo info{};
    if (!sum.classes.Lookup(rawKlass, info)) {
        return false;
    }
    if (info.minInstanceSize > availableBytes) {
        return false;
    }
    if (requireLargeOrVariable && !info.isVariableSize && info.minInstanceSize < kHblkSize) {
        return false;
    }

    uintptr_t monitorVal = 0u;
    std::memcpy(&monitorVal, objAddr + sizeof(void*), sizeof(monitorVal));
    if (!IsPlausibleMonitor(monitorVal, sum.classes, regionStart, regionEnd)) {
        return false;
    }

    if (outMatchedMinSize != nullptr) {
        *outMatchedMinSize = info.minInstanceSize;
    }

    // rawMatches was pre-reserved to maxResults BEFORE StopWorld — push_back NEVER allocates.
    ctx.rawMatches.push_back(reinterpret_cast<Il2CppObject*>(const_cast<uint8_t*>(objAddr)));
    return true;
}

// Scans a used BoehmGC small-object hblk whose exact slot stride is slotSize (<= 2048).
// Inspects ONLY slot boundaries (blockStart + k * slotSize) — zero interior-offset probing!
void ScanSmallObjectHblk(HeapScanContext& ctx, void* blockStart, size_t slotSize) noexcept {
    const ValidClassSummary& sum = *ctx.summary;
    if (slotSize < sum.minObjectSize || slotSize < sum.objHeaderSize) {
        return;
    }
    if (!Platform::SafeMem::IsReadable(blockStart, kHblkSize)) {
        return;
    }

    const auto*     base     = static_cast<const uint8_t*>(blockStart);
    const uintptr_t blkStart = reinterpret_cast<uintptr_t>(blockStart);
    const uintptr_t blkEnd   = blkStart + kHblkSize;

    for (size_t off = 0u; off + slotSize <= kHblkSize && ctx.rawMatches.size() < ctx.maxResults; off += slotSize) {
        (void)TryRecordCandidate(ctx, base + off, slotSize, blkStart, blkEnd, false);
    }
}

// Scans a used BoehmGC large-object hblk (> 2048B) followed by trailing slack.
// Only offset 0 (blockStart) can contain an object; trailing slack is skipped completely.
void ScanLargeObjectHblk(HeapScanContext& ctx,
                         void*            blockStart,
                         size_t           objBytes,
                         size_t           totalRegionBytes) noexcept {
    const ValidClassSummary& sum = *ctx.summary;
    if (objBytes < sum.minObjectSize || objBytes < sum.objHeaderSize) {
        return;
    }
    if (!sum.hasVariableSizeTarget && sum.maxObjectSize <= kMaxSmallObjSize) {
        return;
    }
    if (!Platform::SafeMem::IsReadable(blockStart, sum.objHeaderSize)) {
        return;
    }

    const auto*     base     = static_cast<const uint8_t*>(blockStart);
    const uintptr_t regStart = reinterpret_cast<uintptr_t>(blockStart);
    const uintptr_t regEnd   = regStart + totalRegionBytes;
    (void)TryRecordCandidate(ctx, base, objBytes, regStart, regEnd, false);
}

// Fallback linear scanner for non-standard chunks that are not 4 KB BoehmGC hblks.
void ScanFallbackChunk(HeapScanContext& ctx, const Il2CppHeapChunk& chunk) noexcept {
    const ValidClassSummary& sum  = *ctx.summary;
    const size_t             size = static_cast<size_t>(chunk.size);
    if (size < sum.minObjectSize || size < sum.objHeaderSize) {
        return;
    }
    if (!Platform::SafeMem::IsReadable(chunk.start, size)) {
        return;
    }

    const auto*     base     = static_cast<const uint8_t*>(chunk.start);
    const uintptr_t regStart = reinterpret_cast<uintptr_t>(chunk.start);
    const uintptr_t regEnd   = regStart + size;

    const uintptr_t alignedStart = AlignUpPow2(regStart, alignof(void*));
    if (alignedStart >= regEnd) {
        return;
    }

    size_t off = static_cast<size_t>(alignedStart - regStart);
    while (off + sum.objHeaderSize <= size && ctx.rawMatches.size() < ctx.maxResults) {
        uint32_t matchedMinSize = 0u;
        if (TryRecordCandidate(ctx, base + off, size - off, regStart, regEnd, false, &matchedMinSize)) {
            const size_t step = AlignUpPow2(static_cast<size_t>(matchedMinSize), ctx.granularity);
            off += (step >= ctx.granularity) ? step : ctx.granularity;
        } else {
            off += ctx.granularity;
        }
    }
}

void ProcessStandaloneChunk(HeapScanContext& ctx, const Il2CppHeapChunk& chunk) noexcept {
    if (chunk.start == nullptr || chunk.size == 0u || ctx.rawMatches.size() >= ctx.maxResults) {
        return;
    }

    const uintptr_t addr = reinterpret_cast<uintptr_t>(chunk.start);
    const size_t    size = static_cast<size_t>(chunk.size);

    if (IsHblkAligned(addr) && IsHblkMultiple(size)) {
        // Unsplit 4 KB-multiple BoehmGC chunk: either a FREE hblk (unzeroed stale memory!)
        // or an exact-4096-multiple large object (zero trailing slack).
        // Skip completely unless a target class can legitimately be >= 4096 bytes.
        const ValidClassSummary& sum = *ctx.summary;
        if (!sum.hasVariableSizeTarget && sum.maxObjectSize < kHblkSize) {
            return;
        }
        if (!Platform::SafeMem::IsReadable(chunk.start, sum.objHeaderSize)) {
            return;
        }
        const auto* base = static_cast<const uint8_t*>(chunk.start);
        (void)TryRecordCandidate(ctx, base, size, addr, addr + size, /*requireLargeOrVariable=*/true);
        return;
    }

    ScanFallbackChunk(ctx, chunk);
}

void FlushPendingChunk(HeapScanContext& ctx) noexcept {
    if (ctx.hasPending) {
        const Il2CppHeapChunk pending = ctx.pending;
        ctx.hasPending                = false;
        ctx.pending                   = {nullptr, 0u};
        ProcessStandaloneChunk(ctx, pending);
    }
}

// Single-pass hblk-aware 1-chunk lookbehind callback for il2cpp_gc_foreach_heap.
// Runs while GC world is stopped: ZERO allocations, ZERO locks, ZERO logging, ZERO IL2CPP calls!
void HeapChunkCallback(void* chunkData, void* userData) noexcept {
    if (chunkData == nullptr || userData == nullptr) {
        return;
    }

    Il2CppHeapChunk curr{};
    std::memcpy(&curr, chunkData, sizeof(curr));
    if (curr.start == nullptr || curr.size == 0u) {
        return;
    }

    auto* ctx = static_cast<HeapScanContext*>(userData);
    ++ctx->chunksSeen;

    if (ctx->rawMatches.size() >= ctx->maxResults) {
        return;
    }

    if (!ctx->hasPending) {
        ctx->pending    = curr;
        ctx->hasPending = true;
        return;
    }

    const Il2CppHeapChunk prev     = ctx->pending;
    const uintptr_t       prevAddr = reinterpret_cast<uintptr_t>(prev.start);
    const uintptr_t       currAddr = reinterpret_cast<uintptr_t>(curr.start);
    const size_t          prevSize = static_cast<size_t>(prev.size);
    const size_t          currSize = static_cast<size_t>(curr.size);

    // Check BoehmGC heapsections.c:60-72 contiguous (Chunk A, Chunk B) hblk pair:
    //   prevAddr is 4 KB aligned, curr immediately follows prev, and total spans exact 4 KB pages.
    if (IsHblkAligned(prevAddr) &&
        prevAddr <= (std::numeric_limits<uintptr_t>::max)() - prevSize &&
        currAddr == prevAddr + prevSize &&
        currAddr <= (std::numeric_limits<uintptr_t>::max)() - currSize &&
        prevSize <= (std::numeric_limits<size_t>::max)() - currSize) {
        const size_t totalSpan = prevSize + currSize;

        // (1) Used small-object hblk: prev.size <= 2048 and prev.size + curr.size == 4096.
        if (prevSize <= kMaxSmallObjSize && totalSpan == kHblkSize) {
            ctx->hasPending = false;
            ctx->pending    = {nullptr, 0u};
            ScanSmallObjectHblk(*ctx, prev.start, prevSize);
            return;
        }

        // (2) Used large-object hblk: prev.size > 2048 (non-4KB-multiple) followed by
        //     trailing page slack (0 < curr.size < 4096) completing an exact 4 KB multiple.
        if (prevSize > kMaxSmallObjSize && !IsHblkMultiple(prevSize) &&
            currSize < kHblkSize && IsHblkMultiple(totalSpan)) {
            ctx->hasPending = false;
            ctx->pending    = {nullptr, 0u};
            ScanLargeObjectHblk(*ctx, prev.start, prevSize, totalSpan);
            return;
        }
    }

    // prev did not pair with curr -> process prev standalone, keep curr pending.
    ProcessStandaloneChunk(*ctx, prev);
    ctx->pending    = curr;
    ctx->hasPending = true;
}

// Callback for il2cpp_gchandle_foreach_get_target (runs OUTSIDE StopWorld, while GC is disabled).
// Receives individual Il2CppObject* targets directly.
void GcHandleTargetCallback(void* objPtr, void* userData) noexcept {
    if (objPtr == nullptr || userData == nullptr) {
        return;
    }

    auto* ctx = static_cast<HeapScanContext*>(userData);
    if (ctx->rawMatches.size() >= ctx->maxResults) {
        return;
    }

    const ValidClassSummary& sum = *ctx->summary;

    const void* rawKlass = nullptr;
    if (!Platform::SafeMem::ReadNoFault(objPtr, rawKlass)) {
        return;
    }

    ClassSizeInfo info{};
    if (!sum.classes.Lookup(rawKlass, info)) {
        return;
    }

    uintptr_t monitorVal = 0u;
    const auto* monitorAddr = static_cast<const uint8_t*>(objPtr) + sizeof(void*);
    if (!Platform::SafeMem::ReadNoFault(monitorAddr, monitorVal)) {
        return;
    }

    const uintptr_t objAddr = reinterpret_cast<uintptr_t>(objPtr);
    const uintptr_t objEnd  = (objAddr <= (std::numeric_limits<uintptr_t>::max)() - info.minInstanceSize)
                                  ? (objAddr + info.minInstanceSize)
                                  : (std::numeric_limits<uintptr_t>::max)();
    if (!IsPlausibleMonitor(monitorVal, sum.classes, objAddr, objEnd)) {
        return;
    }

    ctx->rawMatches.push_back(static_cast<Il2CppObject*>(objPtr));
}

std::vector<GcRoot<Il2CppObject>> DeduplicateAndRoot(std::vector<Il2CppObject*>& rawMatches) {
    std::vector<GcRoot<Il2CppObject>> results;
    if (rawMatches.empty()) {
        return results;
    }

    std::sort(rawMatches.begin(), rawMatches.end());
    rawMatches.erase(std::unique(rawMatches.begin(), rawMatches.end()), rawMatches.end());

    results.reserve(rawMatches.size());
    for (Il2CppObject* obj : rawMatches) {
        GcRoot<Il2CppObject> root(obj);
        if (root.Valid()) {
            results.push_back(std::move(root));
        }
    }
    return results;
}

} // namespace

std::vector<GcRoot<Il2CppObject>> FindHeapObjects(Il2CppClass* klass,
                                                  bool         includeSubclasses,
                                                  size_t       maxResults) {
    std::vector<GcRoot<Il2CppObject>> results;
    if (klass == nullptr || maxResults == 0u || !IsInitialized()) {
        return results;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_gc_foreach_heap && !ex.il2cpp_gchandle_foreach_get_target) {
        SX_LOG_WARN(kLogTag, "Neither il2cpp_gc_foreach_heap nor il2cpp_gchandle_foreach_get_target is exported");
        return results;
    }

    // Ensure the calling thread is registered with IL2CPP & BoehmGC before
    // class enumeration, GC_stop_world, or GCHandle allocation.
    ThreadGuard threadGuard;

    ValidClassSummary summary{};
    PopulateValidClasses(ex, klass, includeSubclasses, summary);
    if (summary.classes.Empty()) {
        return results;
    }

    const size_t effectiveMax = (std::min)(maxResults, kMaxScanResults);

    HeapScanContext ctx{};
    ctx.summary     = &summary;
    ctx.granularity = ResolveAllocationGranularity(ex);
    ctx.maxResults  = effectiveMax;
    ctx.rawMatches.reserve(effectiveMax); // Pre-allocate BEFORE StopWorld!

    {
        // Keep GC disabled across [StopWorld .. GcRoot creation] so matched objects
        // cannot be collected between StartWorld and GcRoot construction.
        ScopedGcDisable gcGuard(ex);

        if (ex.il2cpp_gc_foreach_heap) {
            // Hold BoehmGC allocation lock + world-stop strictly around the heap walk.
            // ZERO allocations, ZERO locks, ZERO logging, ZERO IL2CPP calls inside!
            ScopedStopGcWorld worldGuard(ex);
            ex.il2cpp_gc_foreach_heap(&HeapChunkCallback, &ctx);
            FlushPendingChunk(ctx);
        }

        // GCHandle fallback (outside StopWorld since il2cpp_gchandle_foreach_get_target
        // acquires g_HandlesMutex; GC remains disabled so targets stay alive until rooted).
        if ((!ex.il2cpp_gc_foreach_heap || ctx.chunksSeen == 0u) &&
            ex.il2cpp_gchandle_foreach_get_target) {
            ex.il2cpp_gchandle_foreach_get_target(&GcHandleTargetCallback, &ctx);
        }

        results = DeduplicateAndRoot(ctx.rawMatches);
    }

    return results;
}

std::vector<GcRoot<Il2CppObject>> FindGCHandleObjects(Il2CppClass* klass,
                                                      bool         includeSubclasses,
                                                      size_t       maxResults) {
    std::vector<GcRoot<Il2CppObject>> results;
    if (klass == nullptr || maxResults == 0u || !IsInitialized()) {
        return results;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_gchandle_foreach_get_target) {
        SX_LOG_WARN(kLogTag, "il2cpp_gchandle_foreach_get_target export is unavailable on this runtime");
        return results;
    }

    ThreadGuard threadGuard;

    ValidClassSummary summary{};
    PopulateValidClasses(ex, klass, includeSubclasses, summary);
    if (summary.classes.Empty()) {
        return results;
    }

    const size_t effectiveMax = (std::min)(maxResults, kMaxScanResults);

    HeapScanContext ctx{};
    ctx.summary     = &summary;
    ctx.granularity = ResolveAllocationGranularity(ex);
    ctx.maxResults  = effectiveMax;
    ctx.rawMatches.reserve(effectiveMax);

    {
        ScopedGcDisable gcGuard(ex);
        ex.il2cpp_gchandle_foreach_get_target(&GcHandleTargetCallback, &ctx);
        results = DeduplicateAndRoot(ctx.rawMatches);
    }

    return results;
}

} // namespace Sx::Inspector
