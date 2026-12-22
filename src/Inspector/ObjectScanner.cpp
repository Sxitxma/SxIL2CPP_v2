#include "../../include/SxIL2CPP/Inspector/ObjectScanner.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <cstdint>
#include <cstring>

namespace Sx::Inspector {

namespace {

constexpr std::string_view kLogTag = "ObjectScanner";

// Compact open-addressed pointer hash set (zero per-node allocations).
// Never dereferences stored or queried pointers — safe for testing arbitrary
// word-0 values from raw BoehmGC (GC_malloc_atomic) blocks.
class FlatPtrSet {
public:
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

    void Insert(const void* key) {
        if (key == nullptr) {
            return;
        }
        if (slots_.empty() || (count_ + 1u) * 10u >= slots_.size() * 7u) {
            Rehash(slots_.empty() ? 32u : slots_.size() * 2u);
        }

        const size_t mask = slots_.size() - 1u;
        size_t       idx  = Hash(key) & mask;
        for (;;) {
            if (slots_[idx] == nullptr) {
                slots_[idx] = key;
                ++count_;
                return;
            }
            if (slots_[idx] == key) {
                return;
            }
            idx = (idx + 1u) & mask;
        }
    }

    [[nodiscard]] bool Contains(const void* key) const noexcept {
        if (key == nullptr || slots_.empty()) {
            return false;
        }
        const size_t mask = slots_.size() - 1u;
        size_t       idx  = Hash(key) & mask;
        for (;;) {
            const void* slot = slots_[idx];
            if (slot == nullptr) {
                return false;
            }
            if (slot == key) {
                return true;
            }
            idx = (idx + 1u) & mask;
        }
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
        std::vector<const void*> old = std::move(slots_);
        slots_.assign(newCap, nullptr);
        count_ = 0u;
        const size_t mask = newCap - 1u;
        for (const void* k : old) {
            if (k == nullptr) {
                continue;
            }
            size_t idx = Hash(k) & mask;
            while (slots_[idx] != nullptr) {
                idx = (idx + 1u) & mask;
            }
            slots_[idx] = k;
            ++count_;
        }
    }

    std::vector<const void*> slots_;
    size_t                   count_ = 0u;
};

// RAII guard disabling IL2CPP's BoehmGC across [il2cpp_gc_foreach_heap .. GcRoot creation]
// so matched objects cannot be collected before GCHandles root them.
// Graceful no-op when il2cpp_gc_disable / il2cpp_gc_enable are not exported.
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

struct ClassCollectContext {
    const Exports* ex                = nullptr;
    Il2CppClass*   targetClass       = nullptr;
    bool           targetIsInterface = false;
    FlatPtrSet*    validClasses      = nullptr;
};

bool ClassMatchesTarget(const ClassCollectContext& ctx, Il2CppClass* candidate) noexcept {
    if (candidate == nullptr) {
        return false;
    }
    if (candidate == ctx.targetClass) {
        return true;
    }

    const Exports& ex = *ctx.ex;
    if (ctx.targetIsInterface) {
        if (ex.il2cpp_class_is_assignable_from) {
            return ex.il2cpp_class_is_assignable_from(ctx.targetClass, candidate);
        }
        return false;
    }

    if (ex.il2cpp_class_is_subclass_of) {
        return ex.il2cpp_class_is_subclass_of(candidate, ctx.targetClass, false);
    }

    if (ex.il2cpp_class_get_parent) {
        Il2CppClass* cur = ex.il2cpp_class_get_parent(candidate);
        for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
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

void CollectClassCallback(Il2CppClass* candidate, void* userData) {
    auto* ctx = static_cast<ClassCollectContext*>(userData);
    if (ctx == nullptr || candidate == nullptr) {
        return;
    }
    if (ClassMatchesTarget(*ctx, candidate)) {
        ctx->validClasses->Insert(candidate);
    }
}

void PopulateValidClasses(const Exports& ex,
                          Il2CppClass*   targetClass,
                          bool           includeSubclasses,
                          FlatPtrSet&    validClasses) {
    validClasses.Insert(targetClass);
    if (!includeSubclasses) {
        return;
    }

    ClassCollectContext collectCtx{};
    collectCtx.ex                = &ex;
    collectCtx.targetClass       = targetClass;
    collectCtx.targetIsInterface = ex.il2cpp_class_is_interface ? ex.il2cpp_class_is_interface(targetClass) : false;
    collectCtx.validClasses      = &validClasses;

    if (ex.il2cpp_class_for_each) {
        ex.il2cpp_class_for_each(&CollectClassCallback, &collectCtx);
        return;
    }

    // Fallback when il2cpp_class_for_each is absent: enumerate all loaded image classes.
    if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies || !ex.il2cpp_assembly_get_image ||
        !ex.il2cpp_image_get_class_count || !ex.il2cpp_image_get_class) {
        return;
    }

    Il2CppDomain* domain = ex.il2cpp_domain_get();
    if (domain == nullptr) {
        return;
    }

    size_t assemblyCount = 0u;
    const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &assemblyCount);
    if (assemblies == nullptr) {
        return;
    }

    for (size_t a = 0u; a < assemblyCount; ++a) {
        const Il2CppImage* img = assemblies[a] ? ex.il2cpp_assembly_get_image(assemblies[a]) : nullptr;
        if (img == nullptr) {
            continue;
        }
        const size_t classCount = ex.il2cpp_image_get_class_count(img);
        for (size_t c = 0u; c < classCount; ++c) {
            auto* candidate = const_cast<Il2CppClass*>(ex.il2cpp_image_get_class(img, c));
            if (candidate != nullptr && ClassMatchesTarget(collectCtx, candidate)) {
                validClasses.Insert(candidate);
            }
        }
    }
}

struct HeapScanContext {
    const FlatPtrSet*          validClasses = nullptr;
    size_t                     maxResults   = 0u;
    std::vector<Il2CppObject*> rawMatches;
};

// GC heap callback: MUST perform zero managed allocations, zero GCHandle allocations,
// and MUST NOT dereference word-0 (raw BoehmGC GC_malloc_atomic blocks are non-objects).
void HeapObjectCallback(void* objPtr, void* userData) noexcept {
    if (objPtr == nullptr || userData == nullptr) {
        return;
    }

    auto* ctx = static_cast<HeapScanContext*>(userData);
    if (ctx->rawMatches.size() >= ctx->maxResults) {
        return;
    }

    // Read word-0 (Il2CppObject::klass) as a raw pointer value and test membership
    // in our pre-collected valid class set without ever dereferencing rawKlass.
    const void* rawKlass = nullptr;
    std::memcpy(&rawKlass, objPtr, sizeof(rawKlass));
    if (!ctx->validClasses->Contains(rawKlass)) {
        return;
    }

    // rawMatches was pre-reserved to maxResults before the heap walk began.
    ctx->rawMatches.push_back(static_cast<Il2CppObject*>(objPtr));
}

} // namespace

std::vector<GcRoot<Il2CppObject>> FindHeapObjects(Il2CppClass* klass,
                                                  bool         includeSubclasses,
                                                  size_t       maxResults) {
    std::vector<GcRoot<Il2CppObject>> results;
    if (klass == nullptr || maxResults == 0u) {
        return results;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_gc_foreach_heap) {
        SX_LOG_WARN(kLogTag, "il2cpp_gc_foreach_heap export is unavailable on this runtime");
        return results;
    }

    FlatPtrSet validClasses;
    PopulateValidClasses(ex, klass, includeSubclasses, validClasses);

    HeapScanContext ctx{};
    ctx.validClasses = &validClasses;
    ctx.maxResults   = maxResults;
    ctx.rawMatches.reserve(maxResults);

    {
        // Keep GC disabled from heap walk through GcRoot handle creation so no
        // matched object can be collected before it is rooted.
        ScopedGcDisable gcGuard(ex);
        ex.il2cpp_gc_foreach_heap(&HeapObjectCallback, &ctx);

        results.reserve(ctx.rawMatches.size());
        for (Il2CppObject* obj : ctx.rawMatches) {
            GcRoot<Il2CppObject> root(obj);
            if (root.Valid()) {
                results.push_back(std::move(root));
            }
        }
    }

    return results;
}

} // namespace Sx::Inspector
