#include "../../include/SxIL2CPP/Hooking/VTableHook.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if SX_COMPILER_MSVC && !(defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L)
    #include <intrin.h>
#endif

namespace Sx::Hook {

namespace {

constexpr std::string_view kLogTag          = "VTableHook";
constexpr size_t           kInvalidOffset   = static_cast<size_t>(-1);
constexpr size_t           kMaxVTableSlots  = 4096u;
constexpr size_t           kMinValidAddr    = 0x10000u;

// Cached byte offsets inside Il2CppClass, dynamically probed once via corlib types.
std::atomic<size_t> g_vtableBaseOffset{kInvalidOffset};
std::atomic<size_t> g_vtableCountOffset{kInvalidOffset};
std::atomic<bool>   g_vtableProbed{false};
std::atomic<bool>   g_shutdownRegistered{false};

void ResetVTableProbe() {
    g_vtableBaseOffset.store(kInvalidOffset, std::memory_order_release);
    g_vtableCountOffset.store(kInvalidOffset, std::memory_order_release);
    g_vtableProbed.store(false, std::memory_order_release);
}

struct VirtualInvokeDataView {
    void*             methodPtr;
    const MethodInfo* method;
};

struct VTableLayout {
    size_t vtableOffset      = kInvalidOffset;
    size_t vtableCountOffset = kInvalidOffset;
};

// -----------------------------------------------------------------------------
// arm64e Pointer Authentication (PAC) helpers (delegates to Platform.hpp)
// -----------------------------------------------------------------------------
void* StripPac(void* ptr) noexcept {
    return SX_STRIP_PAC(ptr);
}

void* NormalizeCodePtr(void* ptr) noexcept {
    if (ptr == nullptr) {
        return nullptr;
    }
    void* stripped = StripPac(ptr);
#if SX_ARCH_ARM32
    stripped = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(stripped) & ~static_cast<uintptr_t>(1u));
#endif
    return stripped;
}

void* SignPacFn(void* ptr) noexcept {
    return SX_SIGN_PAC_FN(ptr);
}

template <typename T>
bool SafeRead(const void* src, T& out) noexcept {
    return Platform::SafeMem::ReadNoFault(src, out);
}

bool IsAlignedPtr(const void* p) noexcept {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return addr >= kMinValidAddr && (addr & (alignof(void*) - 1u)) == 0u;
}

bool IsPlausibleCodePtr(void* p) noexcept {
    if (p == nullptr) {
        return false;
    }
    const uintptr_t addr = reinterpret_cast<uintptr_t>(StripPac(p));
    if (addr < kMinValidAddr) {
        return false;
    }
#if SX_ARCH_ARM64
    if ((addr & 0x3u) != 0u) {
        return false;
    }
#endif
    return true;
}

// -----------------------------------------------------------------------------
// MethodInfo layout probing (Unity <2021.2 vs Unity >=2021.2 virtualMethodPointer)
// -----------------------------------------------------------------------------
struct MethodPointers {
    void* methodPtr        = nullptr;
    void* virtualMethodPtr = nullptr;
    bool  hasVirtualSlot   = false;
};

MethodPointers InspectMethodInfo(const MethodInfo* method) noexcept {
    MethodPointers out{};
    if (method == nullptr) {
        return out;
    }

    void* slots[5]{};
    if (!Platform::SafeMem::ReadNoFault(method, slots, sizeof(void*) * 2u)) {
        return out;
    }
    out.methodPtr = slots[0];
    if (out.methodPtr == nullptr) {
        return out;
    }

    const bool readFive = Platform::SafeMem::ReadNoFault(method, slots, sizeof(slots));
    const Exports& ex   = GetExports();
    const char* namePtr = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(method) : nullptr;
    Il2CppClass* decl   = ex.il2cpp_method_get_declaring_type ? ex.il2cpp_method_get_declaring_type(method) : nullptr;

    if (readFive) {
        // Unity < 2021.2 (IL2CPP <= v27):
        //   slot[0] = methodPointer, slot[1] = invoker_method, slot[2] = name, slot[3] = klass
        const bool isPre2021 =
            (namePtr != nullptr && slots[2] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[3] == static_cast<const void*>(decl));

        // Unity >= 2021.2 (IL2CPP v29+):
        //   slot[0] = methodPointer, slot[1] = virtualMethodPointer, slot[2] = invoker_method,
        //   slot[3] = name, slot[4] = klass
        const bool is2021Plus =
            (namePtr != nullptr && slots[3] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[4] == static_cast<const void*>(decl));

        if (is2021Plus && !isPre2021) {
            out.hasVirtualSlot   = true;
            out.virtualMethodPtr = slots[1];
            return out;
        }
        if (isPre2021) {
            out.hasVirtualSlot = false;
            return out;
        }
    }

    // Fallback if exports could not disambiguate: only treat slot[1] as virtualMethodPointer
    // when it holds the exact same normalized code pointer as methodPointer.
    if (slots[1] != nullptr && NormalizeCodePtr(slots[1]) == NormalizeCodePtr(slots[0])) {
        out.hasVirtualSlot   = true;
        out.virtualMethodPtr = slots[1];
    }
    return out;
}

// -----------------------------------------------------------------------------
// Bounded Il2CppClass::vtable & Il2CppClass::vtable_count probing
// -----------------------------------------------------------------------------
size_t CountContiguousVTableSlots(const Il2CppClass* klass, size_t vtableOffset, size_t maxProbe) noexcept {
    if (klass == nullptr || vtableOffset == kInvalidOffset) {
        return 0u;
    }

    const auto* base  = reinterpret_cast<const uint8_t*>(klass);
    size_t      count = 0u;
    for (size_t i = 0u; i < maxProbe; ++i) {
        VirtualInvokeDataView entry{};
        if (!SafeRead(base + vtableOffset + i * sizeof(VirtualInvokeDataView), entry)) {
            break;
        }
        if (!IsAlignedPtr(entry.method)) {
            break;
        }
        if (entry.methodPtr != nullptr && !IsPlausibleCodePtr(entry.methodPtr)) {
            break;
        }
        // Verify entry.method points to readable memory (a MethodInfo header).
        void* firstWord = nullptr;
        if (!SafeRead(entry.method, firstWord)) {
            break;
        }
        ++count;
    }
    return count;
}

VTableLayout ProbeVTableLayout() noexcept {
    if (g_vtableProbed.load(std::memory_order_acquire)) {
        return VTableLayout{
            g_vtableBaseOffset.load(std::memory_order_acquire),
            g_vtableCountOffset.load(std::memory_order_acquire),
        };
    }

    if (!g_shutdownRegistered.exchange(true, std::memory_order_acq_rel)) {
        Sx::RegisterShutdownHook(&ResetVTableProbe);
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_get_corlib || !ex.il2cpp_class_from_name || !ex.il2cpp_class_get_method_from_name) {
        g_vtableProbed.store(true, std::memory_order_release);
        return {};
    }

    const Il2CppImage* corlib = ex.il2cpp_get_corlib();
    if (corlib == nullptr) {
        return {};
    }

    Il2CppClass* objectClass = ex.il2cpp_class_from_name(corlib, "System", "Object");
    if (objectClass == nullptr) {
        g_vtableProbed.store(true, std::memory_order_release);
        return {};
    }

    // Collect System.Object's exact virtual methods (typically 4: Equals, Finalize, GetHashCode, ToString).
    constexpr size_t kMaxObjVirtuals = 16u;
    const MethodInfo* objVirtuals[kMaxObjVirtuals]{};
    void*             objStrippedPtrs[kMaxObjVirtuals]{};
    size_t            objVirtualCount = 0u;

    auto addCandidate = [&](const MethodInfo* m) {
        if (m == nullptr || objVirtualCount >= kMaxObjVirtuals) {
            return;
        }
        for (size_t i = 0u; i < objVirtualCount; ++i) {
            if (objVirtuals[i] == m) {
                return;
            }
        }
        const MethodPointers mp = InspectMethodInfo(m);
        void* p = mp.virtualMethodPtr != nullptr ? mp.virtualMethodPtr : mp.methodPtr;
        objVirtuals[objVirtualCount]     = m;
        objStrippedPtrs[objVirtualCount] = NormalizeCodePtr(p);
        ++objVirtualCount;
    };

    if (ex.il2cpp_class_get_methods && ex.il2cpp_method_get_flags) {
        void* iter = nullptr;
        while (const MethodInfo* m = ex.il2cpp_class_get_methods(objectClass, &iter)) {
            const uint32_t flags = ex.il2cpp_method_get_flags(m, nullptr);
            if ((flags & MethodAttr::Virtual) != 0u) {
                addCandidate(m);
            }
        }
    }
    addCandidate(ex.il2cpp_class_get_method_from_name(objectClass, "Equals", 1));
    addCandidate(ex.il2cpp_class_get_method_from_name(objectClass, "GetHashCode", 0));
    addCandidate(ex.il2cpp_class_get_method_from_name(objectClass, "ToString", 0));
    addCandidate(ex.il2cpp_class_get_method_from_name(objectClass, "Finalize", 0));

    if (objVirtualCount == 0u) {
        g_vtableProbed.store(true, std::memory_order_release);
        return {};
    }

    // Arch-tight upper bound for Il2CppClass header before flexible vtable[] array:
    // 64-bit IL2CPP sits around 0x80..0x150 (cap 0x180); 32-bit around 0x40..0xB0 (cap 0xC0).
    const size_t minScanOffset = sizeof(void*) * 4u;
    const size_t maxScanOffset = sizeof(void*) * 48u;
    const auto*  objBase       = reinterpret_cast<const uint8_t*>(objectClass);
    size_t       vtableOffset  = kInvalidOffset;

    for (size_t off = minScanOffset; off <= maxScanOffset; off += sizeof(void*)) {
        VirtualInvokeDataView entry{};
        if (!SafeRead(objBase + off, entry)) {
            break;
        }
        if (!IsAlignedPtr(entry.method) || entry.methodPtr == nullptr) {
            continue;
        }
        void* strippedEntryPtr = NormalizeCodePtr(entry.methodPtr);
        for (size_t i = 0u; i < objVirtualCount; ++i) {
            if (entry.method == objVirtuals[i] &&
                objStrippedPtrs[i] != nullptr &&
                strippedEntryPtr == objStrippedPtrs[i]) {
                vtableOffset = off;
                break;
            }
        }
        if (vtableOffset != kInvalidOffset) {
            break; // Stop immediately on the first match!
        }
    }

    // Walk backwards at most objVirtualCount slots to reach exact vtable[0].
    if (vtableOffset != kInvalidOffset) {
        size_t stepsBack = 0u;
        while (vtableOffset >= sizeof(VirtualInvokeDataView) && stepsBack < objVirtualCount) {
            const size_t prevOff = vtableOffset - sizeof(VirtualInvokeDataView);
            VirtualInvokeDataView prev{};
            if (!SafeRead(objBase + prevOff, prev)) {
                break;
            }
            bool isObjVirtual = false;
            if (IsAlignedPtr(prev.method)) {
                for (size_t i = 0u; i < objVirtualCount; ++i) {
                    if (prev.method == objVirtuals[i]) {
                        isObjVirtual = true;
                        break;
                    }
                }
            }
            if (!isObjVirtual) {
                break;
            }
            vtableOffset = prevOff;
            ++stepsBack;
        }
    }

    // Probe Il2CppClass::vtable_count (uint16_t) in the header strictly before vtable[0].
    // Cross-validate against System.Object and at least one larger corlib class (String / Exception / Type).
    size_t vtableCountOffset = kInvalidOffset;
    if (vtableOffset != kInvalidOffset) {
        const size_t objSlotCount = CountContiguousVTableSlots(objectClass, vtableOffset, objVirtualCount + 4u);

        Il2CppClass* probeClasses[2]{};
        size_t       probeCounts[2]{};
        size_t       numProbes = 0u;

        const char* probeNames[3] = {"String", "Exception", "Type"};
        for (const char* pName : probeNames) {
            if (numProbes >= 2u) {
                break;
            }
            Il2CppClass* cls = ex.il2cpp_class_from_name(corlib, "System", pName);
            if (cls == nullptr || cls == objectClass) {
                continue;
            }
            const size_t cnt = CountContiguousVTableSlots(cls, vtableOffset, 128u);
            if (cnt > objSlotCount && cnt < 128u) {
                probeClasses[numProbes] = cls;
                probeCounts[numProbes]  = cnt;
                ++numProbes;
            }
        }

        if (objSlotCount > 0u && numProbes > 0u) {
            const size_t searchStart = vtableOffset > 0x60u ? (vtableOffset - 0x60u) : 0u;
            size_t       matchCount  = 0u;
            size_t       matchedOff  = kInvalidOffset;

            for (size_t off = searchStart; off + sizeof(uint16_t) <= vtableOffset; off += sizeof(uint16_t)) {
                uint16_t objVal = 0u;
                if (!SafeRead(objBase + off, objVal) || objVal != static_cast<uint16_t>(objSlotCount)) {
                    continue;
                }
                bool allMatch = true;
                for (size_t p = 0u; p < numProbes; ++p) {
                    uint16_t val = 0u;
                    const auto* pBase = reinterpret_cast<const uint8_t*>(probeClasses[p]);
                    if (!SafeRead(pBase + off, val) || val != static_cast<uint16_t>(probeCounts[p])) {
                        allMatch = false;
                        break;
                    }
                }
                if (allMatch) {
                    matchedOff = off;
                    ++matchCount;
                }
            }

            if (matchCount == 1u) {
                vtableCountOffset = matchedOff;
            }
        }
    }

    g_vtableBaseOffset.store(vtableOffset, std::memory_order_release);
    g_vtableCountOffset.store(vtableCountOffset, std::memory_order_release);
    g_vtableProbed.store(true, std::memory_order_release);
    return VTableLayout{vtableOffset, vtableCountOffset};
}

// Conservative upper bound on a class's vtable length when vtable_count offset is unknown
// (e.g., synthetic mock classes). Counts virtual methods across parent chain + interfaces.
size_t EstimateMaxVTableSlots(const Exports& ex, Il2CppClass* klass) noexcept {
    size_t totalVirtuals = 0u;
    if (ex.il2cpp_class_get_methods && ex.il2cpp_method_get_flags) {
        Il2CppClass* cur = klass;
        for (int depth = 0; cur != nullptr && depth < 32; ++depth) {
            void* iter = nullptr;
            while (const MethodInfo* m = ex.il2cpp_class_get_methods(cur, &iter)) {
                if ((ex.il2cpp_method_get_flags(m, nullptr) & MethodAttr::Virtual) != 0u) {
                    ++totalVirtuals;
                }
            }
            if (ex.il2cpp_class_get_interfaces) {
                void* ifIter = nullptr;
                while (Il2CppClass* iface = ex.il2cpp_class_get_interfaces(cur, &ifIter)) {
                    void* mIter = nullptr;
                    while (const MethodInfo* m = ex.il2cpp_class_get_methods(iface, &mIter)) {
                        (void)m;
                        ++totalVirtuals;
                    }
                }
            }
            cur = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
        }
    }
    const size_t bound = totalVirtuals + 8u;
    if (bound < 8u) return 8u;
    if (bound > 256u) return 256u;
    return bound;
}

struct SlotMatch {
    void** slot      = nullptr;
    void*  original  = nullptr;
    size_t slotIndex = kInvalidOffset;
};

bool MethodNameMatches(const char* candidateName, const char* targetName, bool allowExplicitInterfaceSuffix) noexcept {
    if (candidateName == nullptr || targetName == nullptr) {
        return false;
    }
    if (std::strcmp(candidateName, targetName) == 0) {
        return true;
    }
    if (!allowExplicitInterfaceSuffix) {
        return false;
    }
    // Handle C# explicit interface implementation names such as "Game.IDamageable.TakeDamage".
    const size_t cLen = std::strlen(candidateName);
    const size_t tLen = std::strlen(targetName);
    return cLen > tLen &&
           candidateName[cLen - tLen - 1u] == '.' &&
           std::strcmp(candidateName + (cLen - tLen), targetName) == 0;
}

bool TypesMatchNoAlloc(const Exports& ex, const Il2CppType* a, const Il2CppType* b) noexcept {
    if (a == b) {
        return true;
    }
    if (a == nullptr || b == nullptr) {
        return false;
    }
    if (ex.il2cpp_type_equals != nullptr) {
        return ex.il2cpp_type_equals(a, b);
    }
    if (ex.il2cpp_type_get_type != nullptr &&
        ex.il2cpp_type_get_type(a) != ex.il2cpp_type_get_type(b)) {
        return false;
    }
    if (ex.il2cpp_type_is_byref != nullptr &&
        ex.il2cpp_type_is_byref(a) != ex.il2cpp_type_is_byref(b)) {
        return false;
    }
    if (ex.il2cpp_class_from_type != nullptr) {
        Il2CppClass* clsA = ex.il2cpp_class_from_type(a);
        Il2CppClass* clsB = ex.il2cpp_class_from_type(b);
        if (clsA != nullptr && clsB != nullptr && clsA != clsB) {
            return false;
        }
    }
    return true;
}

bool MethodMatchesOverrideSignature(const Exports&    ex,
                                    const MethodInfo* candidate,
                                    const MethodInfo* target,
                                    bool              allowExplicitInterfaceSuffix) noexcept {
    if (candidate == nullptr || target == nullptr) {
        return false;
    }
    if (candidate == target) {
        return true;
    }
    if (ex.il2cpp_method_get_name == nullptr || ex.il2cpp_method_get_param_count == nullptr) {
        return false;
    }

    const char* targetName    = ex.il2cpp_method_get_name(target);
    const char* candidateName = ex.il2cpp_method_get_name(candidate);
    if (!MethodNameMatches(candidateName, targetName, allowExplicitInterfaceSuffix)) {
        return false;
    }

    const uint32_t paramCount = ex.il2cpp_method_get_param_count(target);
    if (ex.il2cpp_method_get_param_count(candidate) != paramCount) {
        return false;
    }

    if (ex.il2cpp_method_get_return_type != nullptr) {
        const Il2CppType* retA = ex.il2cpp_method_get_return_type(candidate);
        const Il2CppType* retB = ex.il2cpp_method_get_return_type(target);
        if (!TypesMatchNoAlloc(ex, retA, retB)) {
            return false;
        }
    }

    if (ex.il2cpp_method_get_param != nullptr) {
        for (uint32_t p = 0u; p < paramCount; ++p) {
            const Il2CppType* pA = ex.il2cpp_method_get_param(candidate, p);
            const Il2CppType* pB = ex.il2cpp_method_get_param(target, p);
            if (!TypesMatchNoAlloc(ex, pA, pB)) {
                return false;
            }
        }
    }
    return true;
}

void CollectClassVTableSlots(const Exports&          ex,
                             const VTableLayout&     layout,
                             Il2CppClass*            klass,
                             const MethodInfo*       targetMethod,
                             void*                   strippedOrig,
                             void*                   strippedOrigVirt,
                             bool                    allowOverrideMatch,
                             bool                    baseIsInterface,
                             size_t                  hintSlotIndex,
                             std::vector<SlotMatch>& outMatches) noexcept {
    if (klass == nullptr || targetMethod == nullptr || layout.vtableOffset == kInvalidOffset) {
        return;
    }

    auto* base = reinterpret_cast<uint8_t*>(klass);
    size_t slotLimit = 0u;

    if (layout.vtableCountOffset != kInvalidOffset) {
        uint16_t vtCount = 0u;
        if (!SafeRead(base + layout.vtableCountOffset, vtCount)) {
            return;
        }
        if (vtCount == 0u || vtCount > kMaxVTableSlots) {
            return;
        }
        slotLimit = static_cast<size_t>(vtCount);
    } else {
        slotLimit = EstimateMaxVTableSlots(ex, klass);
    }

    for (size_t i = 0u; i < slotLimit; ++i) {
        const size_t offset = layout.vtableOffset + i * sizeof(VirtualInvokeDataView);
        VirtualInvokeDataView view{};
        if (!SafeRead(base + offset, view)) {
            break;
        }

        // Stop immediately on null/unaligned/bogus MethodInfo entries.
        if (!IsAlignedPtr(view.method)) {
            break;
        }
        if (view.methodPtr != nullptr && !IsPlausibleCodePtr(view.methodPtr)) {
            break;
        }

        // In fallback mode (no vtable_count), verify view.method points to readable memory
        // so we never walk into an adjacent Il2CppClass header.
        if (layout.vtableCountOffset == kInvalidOffset) {
            void* probeWord = nullptr;
            if (!SafeRead(view.method, probeWord)) {
                break;
            }
        }

        if (view.methodPtr == nullptr) {
            continue;
        }

        bool matched = false;
        void* const normSlotPtr = NormalizeCodePtr(view.methodPtr);
        const bool hasKnownBasePtr = (strippedOrig != nullptr || strippedOrigVirt != nullptr);
        const bool sameUnderlyingImpl =
            !hasKnownBasePtr ||
            (normSlotPtr == strippedOrig) ||
            (strippedOrigVirt != nullptr && normSlotPtr == strippedOrigVirt);

        if (view.method == targetMethod) {
            matched = sameUnderlyingImpl;
        } else if (allowOverrideMatch && sameUnderlyingImpl) {
            // Only propagate into derived/implementer vtable slots whose normalized
            // pre-hook methodPtr still equals the base method's pre-hook methodPtr
            // (non-overridden inherited slot), never hijacking distinct overriding
            // subclass implementations into a single-original detour!
            const bool slotIndexHit =
                (!baseIsInterface && hintSlotIndex != kInvalidOffset && i == hintSlotIndex);
            if (slotIndexHit || baseIsInterface || hintSlotIndex == kInvalidOffset) {
                matched = MethodMatchesOverrideSignature(ex, view.method, targetMethod, baseIsInterface);
            }
        }

        if (matched) {
            auto* liveSlot = reinterpret_cast<VirtualInvokeDataView*>(base + offset);
            void** ptrAddr = &liveSlot->methodPtr;

            bool duplicate = false;
            for (const SlotMatch& existing : outMatches) {
                if (existing.slot == ptrAddr) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                SX_TRY {
                    outMatches.push_back(SlotMatch{ptrAddr, view.methodPtr, i});
                } SX_CATCH_ALL {
                    return;
                }
            }
        }
    }
}

// Check if `candidate` derives from `baseClass` WITHOUT triggering lazy class initialization.
bool IsDerivedClassNoInit(const Exports& ex, Il2CppClass* candidate, Il2CppClass* baseClass, bool baseIsInterface) noexcept {
    if (candidate == nullptr || baseClass == nullptr || candidate == baseClass) {
        return false;
    }

    if (!baseIsInterface) {
        if (!ex.il2cpp_class_get_parent) {
            return false;
        }
        Il2CppClass* cur = ex.il2cpp_class_get_parent(candidate);
        for (int depth = 0; cur != nullptr && depth < 64; ++depth) {
            if (cur == baseClass) {
                return true;
            }
            Il2CppClass* next = ex.il2cpp_class_get_parent(cur);
            if (next == cur) {
                break;
            }
            cur = next;
        }
        return false;
    }

    if (ex.il2cpp_class_is_assignable_from) {
        return ex.il2cpp_class_is_assignable_from(baseClass, candidate);
    }
    return false;
}

struct SubclassScanCtx {
    const Exports*          ex               = nullptr;
    VTableLayout            layout{};
    Il2CppClass*            baseClass        = nullptr;
    bool                    baseIsInterface  = false;
    const MethodInfo*       targetMethod     = nullptr;
    void*                   strippedOrig     = nullptr;
    void*                   strippedOrigVirt = nullptr;
    size_t                  hintSlotIndex    = kInvalidOffset;
    std::vector<SlotMatch>* outMatches       = nullptr;
};

void SubclassForEachCallback(Il2CppClass* candidate, void* userData) noexcept {
    auto* ctx = static_cast<SubclassScanCtx*>(userData);
    if (ctx == nullptr || candidate == nullptr || candidate == ctx->baseClass) {
        return;
    }
    if (!IsDerivedClassNoInit(*ctx->ex, candidate, ctx->baseClass, ctx->baseIsInterface)) {
        return;
    }
    CollectClassVTableSlots(*ctx->ex,
                            ctx->layout,
                            candidate,
                            ctx->targetMethod,
                            ctx->strippedOrig,
                            ctx->strippedOrigVirt,
                            true,
                            ctx->baseIsInterface,
                            ctx->hintSlotIndex,
                            *ctx->outMatches);
}

void AtomicStorePtr(void** slot, void* value) noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    std::atomic_ref<void*> ref(*slot);
    ref.store(value, std::memory_order_release);
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    __atomic_store_n(slot, value, __ATOMIC_RELEASE);
#elif SX_COMPILER_MSVC
    _InterlockedExchangePointer(slot, value);
#else
    std::atomic_thread_fence(std::memory_order_release);
    *slot = value;
    std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}

} // namespace

bool VTableHook::Install(const MethodInfo* method, void* detour) noexcept {
    Restore();

    if (method == nullptr || detour == nullptr) {
        return false;
    }

    const MethodPointers mp = InspectMethodInfo(method);
    if (mp.methodPtr == nullptr) {
        SX_LOG_WARN(kLogTag, "MethodInfo %p has null methodPointer", static_cast<const void*>(method));
        return false;
    }

    auto* mutableSlots = reinterpret_cast<void**>(const_cast<MethodInfo*>(method));
    void* signedDetour = SignPacFn(detour);

    methodPtrSlot_ = &mutableSlots[0];
    originalPtr_   = mp.methodPtr;

    if (mp.hasVirtualSlot && mp.virtualMethodPtr != nullptr) {
        virtualPtrSlot_     = &mutableSlots[1];
        originalVirtualPtr_ = mp.virtualMethodPtr;
        AtomicStorePtr(virtualPtrSlot_, signedDetour);
    }

    AtomicStorePtr(methodPtrSlot_, signedDetour);
    installed_ = true;
    return true;
}

bool VTableHook::Install(Il2CppClass*      klass,
                         const MethodInfo* method,
                         void*             detour,
                         bool              propagateSubclasses) noexcept {
    // Restore any previously patched slots BEFORE probing MethodInfo or vtables
    // so re-installing on an already-active VTableHook never captures an old detour
    // as the saved original function pointer.
    Restore();

    if (klass == nullptr || method == nullptr || detour == nullptr) {
        return false;
    }

    const MethodPointers mp = InspectMethodInfo(method);
    const Exports&       ex = GetExports();
    const bool baseIsInterface =
        ex.il2cpp_class_is_interface ? ex.il2cpp_class_is_interface(klass) : false;

    const VTableLayout layout           = ProbeVTableLayout();
    void* const        strippedOrig     = mp.methodPtr != nullptr ? NormalizeCodePtr(mp.methodPtr) : nullptr;
    void* const        strippedOrigVirt = (mp.hasVirtualSlot && mp.virtualMethodPtr != nullptr)
                                              ? NormalizeCodePtr(mp.virtualMethodPtr)
                                              : nullptr;

    std::vector<SlotMatch> matches;
    if (layout.vtableOffset != kInvalidOffset) {
        if (!baseIsInterface) {
            CollectClassVTableSlots(ex,
                                    layout,
                                    klass,
                                    method,
                                    strippedOrig,
                                    strippedOrigVirt,
                                    mp.methodPtr == nullptr,
                                    false,
                                    kInvalidOffset,
                                    matches);
        }

        const size_t hintSlotIndex = (!matches.empty()) ? matches[0].slotIndex : kInvalidOffset;

        if (propagateSubclasses && ex.il2cpp_class_for_each != nullptr) {
            SubclassScanCtx scanCtx{};
            scanCtx.ex               = &ex;
            scanCtx.layout           = layout;
            scanCtx.baseClass        = klass;
            scanCtx.baseIsInterface  = baseIsInterface;
            scanCtx.targetMethod     = method;
            scanCtx.strippedOrig     = strippedOrig;
            scanCtx.strippedOrigVirt = strippedOrigVirt;
            scanCtx.hintSlotIndex    = hintSlotIndex;
            scanCtx.outMatches       = &matches;
            ex.il2cpp_class_for_each(&SubclassForEachCallback, &scanCtx);
        }
    }

    // For concrete methods, patch MethodInfo::methodPointer (and virtualMethodPointer).
    // For abstract/interface methods where MethodInfo::methodPointer is null, succeed
    // iff all matched concrete vtable slots share one identical target implementation
    // (never redirecting multiple distinct concrete implementations into a single-original detour).
    if (mp.methodPtr != nullptr) {
        if (!Install(method, detour)) {
            return false;
        }
    } else {
        if (matches.empty()) {
            SX_LOG_WARN(kLogTag, "MethodInfo %p has null methodPointer and matched 0 vtable slots",
                        static_cast<const void*>(method));
            return false;
        }
        void* const canonicalAbstractImpl = NormalizeCodePtr(matches[0].original);
        for (size_t i = 1u; i < matches.size(); ++i) {
            if (NormalizeCodePtr(matches[i].original) != canonicalAbstractImpl) {
                SX_LOG_WARN(kLogTag,
                            "Abstract/interface MethodInfo %p matched multiple distinct implementations; "
                            "hook concrete implementer classes individually to avoid type confusion",
                            static_cast<const void*>(method));
                return false;
            }
        }
    }

    if (!matches.empty()) {
        void* signedDetour = SignPacFn(detour);

        primaryVTableSlot_ = PatchedSlot{matches[0].slot, matches[0].original};
        AtomicStorePtr(primaryVTableSlot_.slot, signedDetour);

        if (matches.size() > 1u) {
            SX_TRY {
                extraVTableSlots_.reserve(matches.size() - 1u);
                for (size_t i = 1u; i < matches.size(); ++i) {
                    extraVTableSlots_.push_back(PatchedSlot{matches[i].slot, matches[i].original});
                    AtomicStorePtr(matches[i].slot, signedDetour);
                }
            } SX_CATCH_ALL {
                // Keep already-recorded slots safely restorable.
            }
        }

        if (!installed_) {
            originalPtr_ = primaryVTableSlot_.original;
            installed_   = true;
        }
    }

    return true;
}

bool VTableHook::Install(Il2CppObject*     instance,
                         const MethodInfo* virtualMethod,
                         void*             detour,
                         bool              propagateSubclasses) noexcept {
    if (instance == nullptr || virtualMethod == nullptr || detour == nullptr) {
        return false;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_class) {
        return false;
    }

    Il2CppClass* klass = ex.il2cpp_object_get_class(instance);
    if (klass == nullptr) {
        return false;
    }

    const MethodInfo* resolved = virtualMethod;
    if (ex.il2cpp_object_get_virtual_method) {
        if (const MethodInfo* concrete = ex.il2cpp_object_get_virtual_method(instance, virtualMethod)) {
            resolved = concrete;
        }
    }

    return Install(klass, resolved, detour, propagateSubclasses);
}

void VTableHook::Restore() noexcept {
    if (!installed_) {
        return;
    }

    for (const PatchedSlot& extra : extraVTableSlots_) {
        if (extra.slot != nullptr) {
            AtomicStorePtr(extra.slot, extra.original);
        }
    }
    extraVTableSlots_.clear();

    if (primaryVTableSlot_.slot != nullptr) {
        AtomicStorePtr(primaryVTableSlot_.slot, primaryVTableSlot_.original);
    }
    primaryVTableSlot_ = PatchedSlot{};

    if (virtualPtrSlot_ != nullptr) {
        AtomicStorePtr(virtualPtrSlot_, originalVirtualPtr_);
    }
    if (methodPtrSlot_ != nullptr) {
        AtomicStorePtr(methodPtrSlot_, originalPtr_);
    }

    methodPtrSlot_      = nullptr;
    virtualPtrSlot_     = nullptr;
    originalPtr_        = nullptr;
    originalVirtualPtr_ = nullptr;
    installed_          = false;
}

} // namespace Sx::Hook
