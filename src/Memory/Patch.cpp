#include "../../include/SxIL2CPP/Memory/Patch.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <libkern/OSCacheControl.h>
    #include <mach/mach.h>
    #if defined(__has_include)
        #if __has_include(<mach/mach_vm.h>)
            #include <mach/mach_vm.h>
            #define SX_PATCH_HAS_MACH_VM_H 1
        #else
            #define SX_PATCH_HAS_MACH_VM_H 0
        #endif
    #else
        #define SX_PATCH_HAS_MACH_VM_H 0
    #endif
    #include <unistd.h>
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <sys/mman.h>
    #include <unistd.h>
#endif

namespace Sx::Memory {

namespace {

// -----------------------------------------------------------------------------
// Instruction-Cache Flush (4-Platform)
// -----------------------------------------------------------------------------
void FlushICache(void* addr, size_t size) noexcept {
    if (addr == nullptr || size == 0u) {
        return;
    }
#if SX_PLATFORM_WINDOWS
    ::FlushInstructionCache(::GetCurrentProcess(), addr, size);
#elif SX_PLATFORM_IOS
    ::sys_icache_invalidate(addr, size);
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    char* begin = static_cast<char*>(addr);
    __builtin___clear_cache(begin, begin + size);
#endif
}

// -----------------------------------------------------------------------------
// Portable Lock-Free Atomic Primitives (Apple Clang 14-18 libc++ lacks std::atomic_ref)
// -----------------------------------------------------------------------------
template <typename T>
constexpr bool IsAtomicWidthLockFree() noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    return std::atomic_ref<T>::is_always_lock_free;
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    return __atomic_always_lock_free(sizeof(T), nullptr);
#else
    return sizeof(T) <= sizeof(void*);
#endif
}

template <typename T>
T AtomicLoadAcquire(T* ptr) noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    return std::atomic_ref<T>(*ptr).load(std::memory_order_acquire);
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    return __atomic_load_n(ptr, __ATOMIC_ACQUIRE);
#else
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const T val = *ptr;
    std::atomic_thread_fence(std::memory_order_acquire);
    return val;
#endif
}

template <typename T>
void AtomicExchangeSeqCst(T* ptr, T val) noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    (void)std::atomic_ref<T>(*ptr).exchange(val, std::memory_order_seq_cst);
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    (void)__atomic_exchange_n(ptr, val, __ATOMIC_SEQ_CST);
#else
    std::atomic_thread_fence(std::memory_order_seq_cst);
    *ptr = val;
    std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}

template <typename T>
bool AtomicCompareExchangeWeak(T* ptr, T& expected, T desired) noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    return std::atomic_ref<T>(*ptr).compare_exchange_weak(
        expected, desired, std::memory_order_seq_cst, std::memory_order_acquire);
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    return __atomic_compare_exchange_n(
        ptr, &expected, desired, true, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE);
#else
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (*ptr == expected) {
        *ptr = desired;
        std::atomic_thread_fence(std::memory_order_seq_cst);
        return true;
    }
    expected = *ptr;
    std::atomic_thread_fence(std::memory_order_acquire);
    return false;
#endif
}

// -----------------------------------------------------------------------------
// Atomic Write Range Calculation & Tear-Free <=8B Exchange
// -----------------------------------------------------------------------------
struct AtomicWritePlan {
    uintptr_t protectStart = 0u;
    size_t    protectLen   = 0u;
    uint8_t   atomicWidth  = 0u; // 0 = memcpy fallback, 1/2/4/8 = aligned atomic exchange
    size_t    laneOffset   = 0u;
};

AtomicWritePlan BuildAtomicWritePlan(void* addr, size_t size) noexcept {
    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(addr);
    AtomicWritePlan plan{};
    plan.protectStart = uAddr;
    plan.protectLen   = size;
    plan.atomicWidth  = 0u;
    plan.laneOffset   = 0u;

    if (size == 0u || size > 8u) {
        return plan;
    }

    if (size == 1u) {
        plan.atomicWidth = 1u;
        return plan;
    }

    if (size == 2u && (uAddr & 1u) == 0u) {
        plan.atomicWidth = 2u;
        return plan;
    }

    if (size == 4u && (uAddr & 3u) == 0u) {
        plan.atomicWidth = 4u;
        return plan;
    }

    if constexpr (IsAtomicWidthLockFree<uint64_t>()) {
        if (size == 8u && (uAddr & 7u) == 0u) {
            plan.atomicWidth = 8u;
            return plan;
        }
    }

    // Sub-word or unaligned patch fitting wholly inside one aligned 4B word
    // (guaranteed same OS page because 4 divides page size).
    const size_t off4 = static_cast<size_t>(uAddr & 3u);
    if (off4 + size <= 4u) {
        plan.protectStart = uAddr & ~static_cast<uintptr_t>(3u);
        plan.protectLen   = 4u;
        plan.atomicWidth  = 4u;
        plan.laneOffset   = off4;
        return plan;
    }

    // Sub-word or unaligned patch fitting wholly inside one aligned 8B word
    // (guaranteed same OS page because 8 divides page size).
    if constexpr (IsAtomicWidthLockFree<uint64_t>()) {
        const size_t off8 = static_cast<size_t>(uAddr & 7u);
        if (off8 + size <= 8u) {
            plan.protectStart = uAddr & ~static_cast<uintptr_t>(7u);
            plan.protectLen   = 8u;
            plan.atomicWidth  = 8u;
            plan.laneOffset   = off8;
            return plan;
        }
    }

    return plan;
}

void WriteBytesAtomic(void* addr, std::span<const uint8_t> bytes, const AtomicWritePlan& plan) noexcept {
    if (plan.atomicWidth == 1u) {
        auto* p = static_cast<uint8_t*>(addr);
        AtomicExchangeSeqCst(p, bytes[0]);
        return;
    }

    if (plan.atomicWidth == 2u) {
        uint16_t val = 0u;
        std::memcpy(&val, bytes.data(), sizeof(val));
        auto* p = static_cast<uint16_t*>(addr);
        AtomicExchangeSeqCst(p, val);
        return;
    }

    if (plan.atomicWidth == 4u) {
        auto* p = reinterpret_cast<uint32_t*>(plan.protectStart);
        if (bytes.size() == 4u && plan.laneOffset == 0u) {
            uint32_t val = 0u;
            std::memcpy(&val, bytes.data(), sizeof(val));
            AtomicExchangeSeqCst(p, val);
        } else {
            uint32_t cur = AtomicLoadAcquire(p);
            for (;;) {
                uint32_t next = cur;
                std::memcpy(reinterpret_cast<uint8_t*>(&next) + plan.laneOffset, bytes.data(), bytes.size());
                if (AtomicCompareExchangeWeak(p, cur, next)) {
                    break;
                }
            }
        }
        return;
    }

    if constexpr (IsAtomicWidthLockFree<uint64_t>()) {
        if (plan.atomicWidth == 8u) {
            auto* p = reinterpret_cast<uint64_t*>(plan.protectStart);
            if (bytes.size() == 8u && plan.laneOffset == 0u) {
                uint64_t val = 0u;
                std::memcpy(&val, bytes.data(), sizeof(val));
                AtomicExchangeSeqCst(p, val);
            } else {
                uint64_t cur = AtomicLoadAcquire(p);
                for (;;) {
                    uint64_t next = cur;
                    std::memcpy(reinterpret_cast<uint8_t*>(&next) + plan.laneOffset, bytes.data(), bytes.size());
                    if (AtomicCompareExchangeWeak(p, cur, next)) {
                        break;
                    }
                }
            }
            return;
        }
    }

    std::atomic_thread_fence(std::memory_order_seq_cst);
    std::memcpy(addr, bytes.data(), bytes.size());
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

// -----------------------------------------------------------------------------
// Platform-Specific Protected Patch Application
// -----------------------------------------------------------------------------
#if SX_PLATFORM_WINDOWS

bool IsExecutableWinProtect(DWORD prot) noexcept {
    const DWORD base = prot & 0xFFu;
    return base == PAGE_EXECUTE ||
           base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE ||
           base == PAGE_EXECUTE_WRITECOPY;
}

PatchStatus ApplyPatchPlatform(void* addr, std::span<const uint8_t> bytes) noexcept {
    const AtomicWritePlan plan = BuildAtomicWritePlan(addr, bytes.size());

    const uintptr_t start = plan.protectStart;
    if (start > (std::numeric_limits<uintptr_t>::max)() - plan.protectLen) {
        return PatchStatus::InvalidArgument;
    }
    const uintptr_t end = start + plan.protectLen;

    struct SavedRegion {
        void*  base    = nullptr;
        size_t len     = 0u;
        DWORD  oldProt = 0u;
    };

    SavedRegion saved[4]{};
    size_t      savedCount = 0u;
    std::vector<SavedRegion> extraSaved;

    auto recordSaved = [&](void* base, size_t len, DWORD oldProt) -> bool {
        if (savedCount < 4u) {
            saved[savedCount++] = SavedRegion{base, len, oldProt};
            return true;
        }
        try {
            extraSaved.push_back(SavedRegion{base, len, oldProt});
            return true;
        } catch (...) {
            return false;
        }
    };

    auto restoreAll = [&]() noexcept {
        for (size_t i = extraSaved.size(); i > 0u; --i) {
            DWORD dummy = 0u;
            const SavedRegion& r = extraSaved[i - 1u];
            (void)::VirtualProtect(r.base, r.len, r.oldProt, &dummy);
        }
        for (size_t i = savedCount; i > 0u; --i) {
            DWORD dummy = 0u;
            const SavedRegion& r = saved[i - 1u];
            (void)::VirtualProtect(r.base, r.len, r.oldProt, &dummy);
        }
    };

    uintptr_t cur = start;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0 ||
            mbi.State != MEM_COMMIT ||
            mbi.RegionSize == 0u) {
            restoreAll();
            return PatchStatus::ProtectFailed;
        }

        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t regEnd  = (regBase > (std::numeric_limits<uintptr_t>::max)() - mbi.RegionSize)
                                      ? end
                                      : (regBase + mbi.RegionSize);
        if (regEnd <= cur) {
            restoreAll();
            return PatchStatus::ProtectFailed;
        }

        const uintptr_t segEnd = (regEnd < end) ? regEnd : end;
        const size_t    segLen = static_cast<size_t>(segEnd - cur);
        const DWORD     newProt = IsExecutableWinProtect(mbi.Protect)
                                      ? PAGE_EXECUTE_READWRITE
                                      : PAGE_READWRITE;

        DWORD oldProt = 0u;
        if (!::VirtualProtect(reinterpret_cast<LPVOID>(cur), segLen, newProt, &oldProt)) {
            restoreAll();
            return PatchStatus::ProtectFailed;
        }
        if (!recordSaved(reinterpret_cast<void*>(cur), segLen, oldProt)) {
            DWORD dummy = 0u;
            (void)::VirtualProtect(reinterpret_cast<LPVOID>(cur), segLen, oldProt, &dummy);
            restoreAll();
            return PatchStatus::ProtectFailed;
        }

        cur = segEnd;
    }

    WriteBytesAtomic(addr, bytes, plan);
    restoreAll();
    FlushICache(reinterpret_cast<void*>(plan.protectStart), plan.protectLen);
    return PatchStatus::Ok;
}

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

struct MapsSegment {
    uintptr_t start = 0u;
    uintptr_t end   = 0u;
    int       prot  = 0;
};

size_t GetOsPageSize() noexcept {
    const long ps = ::sysconf(_SC_PAGESIZE);
    return (ps > 0) ? static_cast<size_t>(ps) : 4096u;
}

bool ParseProcSelfMapsForRange(uintptr_t                 rangeStart,
                               uintptr_t                 rangeEnd,
                               std::vector<MapsSegment>& outSegments) noexcept {
    FILE* f = std::fopen("/proc/self/maps", "r");
    if (f == nullptr) {
        return false;
    }

    char line[512]{};
    while (std::fgets(line, sizeof(line), f) != nullptr) {
        char* pEnd1 = nullptr;
        const unsigned long long segStart = std::strtoull(line, &pEnd1, 16);
        if (pEnd1 == line || *pEnd1 != '-') {
            continue;
        }
        char* pEnd2 = nullptr;
        const unsigned long long segEnd = std::strtoull(pEnd1 + 1, &pEnd2, 16);
        if (pEnd2 == pEnd1 + 1 || *pEnd2 != ' ') {
            continue;
        }

        const char* perms = pEnd2 + 1;
        if (perms[0] == '\0' || perms[1] == '\0' || perms[2] == '\0') {
            continue;
        }

        const uintptr_t s = static_cast<uintptr_t>(segStart);
        const uintptr_t e = static_cast<uintptr_t>(segEnd);
        if (e <= rangeStart || s >= rangeEnd) {
            continue;
        }

        int prot = PROT_NONE;
        if (perms[0] == 'r') prot |= PROT_READ;
        if (perms[1] == 'w') prot |= PROT_WRITE;
        if (perms[2] == 'x') prot |= PROT_EXEC;

        const uintptr_t clipStart = (s > rangeStart) ? s : rangeStart;
        const uintptr_t clipEnd   = (e < rangeEnd) ? e : rangeEnd;
        try {
            outSegments.push_back(MapsSegment{clipStart, clipEnd, prot});
        } catch (...) {
            std::fclose(f);
            return false;
        }
    }

    std::fclose(f);
    if (outSegments.empty()) {
        return false;
    }

    // Verify complete contiguous coverage of [rangeStart, rangeEnd).
    uintptr_t covered = rangeStart;
    for (const MapsSegment& seg : outSegments) {
        if (seg.start > covered) {
            return false;
        }
        if (seg.end > covered) {
            covered = seg.end;
        }
    }
    return covered >= rangeEnd;
}

PatchStatus ApplyPatchPlatform(void* addr, std::span<const uint8_t> bytes) noexcept {
    const AtomicWritePlan plan = BuildAtomicWritePlan(addr, bytes.size());

    const uintptr_t start = plan.protectStart;
    if (start > (std::numeric_limits<uintptr_t>::max)() - plan.protectLen) {
        return PatchStatus::InvalidArgument;
    }
    const uintptr_t end      = start + plan.protectLen;
    const size_t    pageSize = GetOsPageSize();
    const uintptr_t pageMask = static_cast<uintptr_t>(pageSize) - 1u;

    const uintptr_t pageStart = start & ~pageMask;
    const uintptr_t pageEnd   = (end + pageMask) & ~pageMask;
    if (pageEnd <= pageStart) {
        return PatchStatus::InvalidArgument;
    }

    std::vector<MapsSegment> segments;
    if (!ParseProcSelfMapsForRange(pageStart, pageEnd, segments)) {
        return PatchStatus::ProtectFailed;
    }

    size_t changedCount = 0u;
    for (size_t i = 0u; i < segments.size(); ++i) {
        const MapsSegment& seg = segments[i];
        const size_t segLen = static_cast<size_t>(seg.end - seg.start);
        const int targetProt = (seg.prot & PROT_EXEC) != 0
                                   ? (PROT_READ | PROT_WRITE | PROT_EXEC)
                                   : (seg.prot | PROT_READ | PROT_WRITE);
        if (::mprotect(reinterpret_cast<void*>(seg.start), segLen, targetProt) != 0) {
            for (size_t j = changedCount; j > 0u; --j) {
                const MapsSegment& prev = segments[j - 1u];
                (void)::mprotect(reinterpret_cast<void*>(prev.start),
                                 static_cast<size_t>(prev.end - prev.start),
                                 prev.prot);
            }
            return PatchStatus::ProtectFailed;
        }
        ++changedCount;
    }

    WriteBytesAtomic(addr, bytes, plan);

    for (size_t i = changedCount; i > 0u; --i) {
        const MapsSegment& seg = segments[i - 1u];
        (void)::mprotect(reinterpret_cast<void*>(seg.start),
                         static_cast<size_t>(seg.end - seg.start),
                         seg.prot);
    }

    FlushICache(reinterpret_cast<void*>(plan.protectStart), plan.protectLen);
    return PatchStatus::Ok;
}

#elif SX_PLATFORM_IOS

struct IosRegionInfo {
    uintptr_t start   = 0u;
    uintptr_t end     = 0u;
    vm_prot_t curProt = VM_PROT_NONE;
    vm_prot_t maxProt = VM_PROT_NONE;
};

size_t GetOsPageSize() noexcept {
    const long ps = ::sysconf(_SC_PAGESIZE);
    return (ps > 0) ? static_cast<size_t>(ps) : 16384u;
}

bool QueryIosRegions(uintptr_t rangeStart, uintptr_t rangeEnd, std::vector<IosRegionInfo>& out) noexcept {
    const mach_port_t task = mach_task_self();
    uintptr_t cur = rangeStart;

    while (cur < rangeEnd) {
#if SX_PATCH_HAS_MACH_VM_H
        mach_vm_address_t        regAddr = static_cast<mach_vm_address_t>(cur);
        mach_vm_size_t           regSize = 0u;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t   infoCnt = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t              objName = MACH_PORT_NULL;

        const kern_return_t kr = mach_vm_region(
            task,
            &regAddr,
            &regSize,
            VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info),
            &infoCnt,
            &objName);
#else
        vm_address_t             regAddr = static_cast<vm_address_t>(cur);
        vm_size_t                regSize = 0u;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t   infoCnt = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t              objName = MACH_PORT_NULL;

        const kern_return_t kr = vm_region_64(
            task,
            &regAddr,
            &regSize,
            VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info),
            &infoCnt,
            &objName);
#endif
        if (objName != MACH_PORT_NULL) {
            mach_port_deallocate(task, objName);
        }
        if (kr != KERN_SUCCESS || regSize == 0u) {
            return false;
        }

        const uintptr_t rStart = static_cast<uintptr_t>(regAddr);
        const uintptr_t rEnd   = rStart + static_cast<uintptr_t>(regSize);
        if (rStart > cur || rEnd <= cur) {
            return false;
        }

        const uintptr_t segEnd = (rEnd < rangeEnd) ? rEnd : rangeEnd;
        try {
            out.push_back(IosRegionInfo{cur, segEnd, info.protection, info.max_protection});
        } catch (...) {
            return false;
        }
        cur = segEnd;
    }
    return !out.empty();
}

#if SX_IOS_JAILBROKEN

bool RemapIosCowPatch(uintptr_t                pageStart,
                      size_t                   pageLen,
                      uintptr_t                patchAddr,
                      std::span<const uint8_t> bytes,
                      vm_prot_t                restoreProt) noexcept {
    const mach_port_t task = mach_task_self();
    const size_t      off  = static_cast<size_t>(patchAddr - pageStart);

#if SX_PATCH_HAS_MACH_VM_H
    mach_vm_address_t scratch = 0u;
    if (mach_vm_allocate(task, &scratch, static_cast<mach_vm_size_t>(pageLen), VM_FLAGS_ANYWHERE) != KERN_SUCCESS) {
        return false;
    }

    std::memcpy(reinterpret_cast<void*>(scratch), reinterpret_cast<const void*>(pageStart), pageLen);
    std::memcpy(reinterpret_cast<uint8_t*>(scratch) + off, bytes.data(), bytes.size());

    if (mach_vm_protect(task, scratch, static_cast<mach_vm_size_t>(pageLen), FALSE, restoreProt) != KERN_SUCCESS) {
        mach_vm_deallocate(task, scratch, static_cast<mach_vm_size_t>(pageLen));
        return false;
    }

    mach_vm_address_t target  = static_cast<mach_vm_address_t>(pageStart);
    vm_prot_t         curProt = VM_PROT_NONE;
    vm_prot_t         maxProt = VM_PROT_NONE;
    const kern_return_t kr = mach_vm_remap(
        task,
        &target,
        static_cast<mach_vm_size_t>(pageLen),
        0u,
        VM_FLAGS_OVERWRITE | VM_FLAGS_FIXED,
        task,
        scratch,
        FALSE,
        &curProt,
        &maxProt,
        VM_INHERIT_COPY);

    mach_vm_deallocate(task, scratch, static_cast<mach_vm_size_t>(pageLen));
    return kr == KERN_SUCCESS;
#else
    vm_address_t scratch = 0u;
    if (vm_allocate(task, &scratch, static_cast<vm_size_t>(pageLen), VM_FLAGS_ANYWHERE) != KERN_SUCCESS) {
        return false;
    }

    std::memcpy(reinterpret_cast<void*>(scratch), reinterpret_cast<const void*>(pageStart), pageLen);
    std::memcpy(reinterpret_cast<uint8_t*>(scratch) + off, bytes.data(), bytes.size());

    if (vm_protect(task, scratch, static_cast<vm_size_t>(pageLen), FALSE, restoreProt) != KERN_SUCCESS) {
        vm_deallocate(task, scratch, static_cast<vm_size_t>(pageLen));
        return false;
    }

    vm_address_t target  = static_cast<vm_address_t>(pageStart);
    vm_prot_t    curProt = VM_PROT_NONE;
    vm_prot_t    maxProt = VM_PROT_NONE;
    const kern_return_t kr = vm_remap(
        task,
        &target,
        static_cast<vm_size_t>(pageLen),
        0u,
        VM_FLAGS_OVERWRITE | VM_FLAGS_FIXED,
        task,
        scratch,
        FALSE,
        &curProt,
        &maxProt,
        VM_INHERIT_COPY);

    vm_deallocate(task, scratch, static_cast<vm_size_t>(pageLen));
    return kr == KERN_SUCCESS;
#endif
}

#endif // SX_IOS_JAILBROKEN

PatchStatus ApplyPatchPlatform(void* addr, std::span<const uint8_t> bytes) noexcept {
    const AtomicWritePlan plan = BuildAtomicWritePlan(addr, bytes.size());

    const uintptr_t start = plan.protectStart;
    if (start > (std::numeric_limits<uintptr_t>::max)() - plan.protectLen) {
        return PatchStatus::InvalidArgument;
    }
    const uintptr_t end      = start + plan.protectLen;
    const size_t    pageSize = GetOsPageSize();
    const uintptr_t pageMask = static_cast<uintptr_t>(pageSize) - 1u;

    const uintptr_t pageStart = start & ~pageMask;
    const uintptr_t pageEnd   = (end + pageMask) & ~pageMask;
    if (pageEnd <= pageStart) {
        return PatchStatus::InvalidArgument;
    }

    std::vector<IosRegionInfo> regions;
    if (!QueryIosRegions(pageStart, pageEnd, regions)) {
        return PatchStatus::ProtectFailed;
    }

#if !SX_IOS_JAILBROKEN
    // Non-jailbroken iOS: never attempt to make signed/executable code pages writable
    // (causes immediate SIGBUS / codesign kill). Check both curProt and maxProt so
    // __TEXT pages whose VM_PROT_EXECUTE was temporarily stripped by Titanox
    // TITANOX_ENGINE_PAGE (leaving curProt == VM_PROT_READ, maxProt == RX) still
    // report CodesignForbidden instead of failing vm_protect with ProtectFailed.
    for (const IosRegionInfo& r : regions) {
        if ((r.curProt & VM_PROT_EXECUTE) != 0 ||
            (r.maxProt & VM_PROT_EXECUTE) != 0 ||
            (r.maxProt & VM_PROT_WRITE) == 0) {
            return PatchStatus::CodesignForbidden;
        }
    }

    const mach_port_t task = mach_task_self();
    size_t changedCount = 0u;
    for (const IosRegionInfo& r : regions) {
        if ((r.curProt & VM_PROT_WRITE) == 0) {
            const kern_return_t kr = vm_protect(
                task,
                static_cast<vm_address_t>(r.start),
                static_cast<vm_size_t>(r.end - r.start),
                FALSE,
                r.curProt | VM_PROT_READ | VM_PROT_WRITE);
            if (kr != KERN_SUCCESS) {
                for (size_t j = changedCount; j > 0u; --j) {
                    const IosRegionInfo& prev = regions[j - 1u];
                    if ((prev.curProt & VM_PROT_WRITE) == 0) {
                        (void)vm_protect(task,
                                         static_cast<vm_address_t>(prev.start),
                                         static_cast<vm_size_t>(prev.end - prev.start),
                                         FALSE,
                                         prev.curProt);
                    }
                }
                return PatchStatus::ProtectFailed;
            }
        }
        ++changedCount;
    }

    WriteBytesAtomic(addr, bytes, plan);

    for (size_t i = changedCount; i > 0u; --i) {
        const IosRegionInfo& r = regions[i - 1u];
        if ((r.curProt & VM_PROT_WRITE) == 0) {
            (void)vm_protect(task,
                             static_cast<vm_address_t>(r.start),
                             static_cast<vm_size_t>(r.end - r.start),
                             FALSE,
                             r.curProt);
        }
    }
    return PatchStatus::Ok;
#else
    // Jailbroken iOS: attempt direct vm_protect with VM_PROT_COPY first; if
    // Darwin denies direct CoW promotion on signed code pages, fall back to
    // atomic mach_vm_remap CoW page replacement.
    const mach_port_t task = mach_task_self();
    bool directOk = true;
    size_t changedCount = 0u;

    for (const IosRegionInfo& r : regions) {
        const kern_return_t kr = vm_protect(
            task,
            static_cast<vm_address_t>(r.start),
            static_cast<vm_size_t>(r.end - r.start),
            FALSE,
            VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
        if (kr != KERN_SUCCESS) {
            directOk = false;
            break;
        }
        ++changedCount;
    }

    if (directOk) {
        WriteBytesAtomic(addr, bytes, plan);
        for (size_t i = changedCount; i > 0u; --i) {
            const IosRegionInfo& r = regions[i - 1u];
            (void)vm_protect(task,
                             static_cast<vm_address_t>(r.start),
                             static_cast<vm_size_t>(r.end - r.start),
                             FALSE,
                             r.curProt);
        }
        FlushICache(reinterpret_cast<void*>(plan.protectStart), plan.protectLen);
        return PatchStatus::Ok;
    }

    // Roll back partial direct protections before attempting mach_vm_remap bypass.
    for (size_t i = changedCount; i > 0u; --i) {
        const IosRegionInfo& r = regions[i - 1u];
        (void)vm_protect(task,
                         static_cast<vm_address_t>(r.start),
                         static_cast<vm_size_t>(r.end - r.start),
                         FALSE,
                         r.curProt);
    }

    const vm_prot_t restoreProt = regions[0].curProt;
    const size_t    totalPages  = static_cast<size_t>(pageEnd - pageStart);
    if (!RemapIosCowPatch(pageStart,
                          totalPages,
                          reinterpret_cast<uintptr_t>(addr),
                          bytes,
                          restoreProt)) {
        return PatchStatus::ProtectFailed;
    }

    FlushICache(reinterpret_cast<void*>(plan.protectStart), plan.protectLen);
    return PatchStatus::Ok;
#endif
}

#else

PatchStatus ApplyPatchPlatform(void*, std::span<const uint8_t>) noexcept {
    return PatchStatus::ProtectFailed;
}

#endif

#if SX_ARCH_ARM64 || SX_ARCH_ARM32
void AppendU32LE(std::vector<uint8_t>& out, uint32_t insn) {
    out.push_back(static_cast<uint8_t>(insn & 0xFFu));
    out.push_back(static_cast<uint8_t>((insn >> 8u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((insn >> 16u) & 0xFFu));
    out.push_back(static_cast<uint8_t>((insn >> 24u) & 0xFFu));
}
#endif

} // namespace

// -----------------------------------------------------------------------------
// Patch Lifecycle & Operations
// -----------------------------------------------------------------------------
Patch::~Patch() noexcept {
    if (active_) {
        (void)Disable();
    }
}

PatchStatus Patch::Enable() noexcept {
    if (address_ == nullptr || patchedBytes_.empty() || originalBytes_.size() != patchedBytes_.size()) {
        lastStatus_ = PatchStatus::InvalidArgument;
        return lastStatus_;
    }
    if (active_) {
        lastStatus_ = PatchStatus::AlreadyActive;
        return lastStatus_;
    }

    const PatchStatus st = ApplyPatchPlatform(address_, patchedBytes_);
    lastStatus_ = st;
    if (st == PatchStatus::Ok) {
        active_ = true;
    }
    return st;
}

PatchStatus Patch::Disable() noexcept {
    if (address_ == nullptr || originalBytes_.empty()) {
        lastStatus_ = PatchStatus::NotActive;
        return lastStatus_;
    }
    if (!active_) {
        lastStatus_ = PatchStatus::NotActive;
        return lastStatus_;
    }

    const PatchStatus st = ApplyPatchPlatform(address_, originalBytes_);
    lastStatus_ = st;
    if (st == PatchStatus::Ok) {
        active_ = false;
    }
    return st;
}

// -----------------------------------------------------------------------------
// Cross-Architecture Factories
// -----------------------------------------------------------------------------
Patch Patch::Create(void* addr, std::span<const uint8_t> bytes, bool autoEnable) {
    Patch patch;
    if (addr == nullptr || bytes.empty()) {
        patch.lastStatus_ = PatchStatus::InvalidArgument;
        return patch;
    }

    void* const strippedAddr = SX_STRIP_PAC(addr);

    patch.originalBytes_.resize(bytes.size());
    if (!Platform::SafeMem::ReadNoFault(strippedAddr, patch.originalBytes_.data(), bytes.size())) {
        patch.originalBytes_.clear();
        patch.lastStatus_ = PatchStatus::ProtectFailed;
        return patch;
    }

    patch.address_ = strippedAddr;
    patch.patchedBytes_.assign(bytes.begin(), bytes.end());
    patch.lastStatus_ = PatchStatus::NotActive;

    if (autoEnable) {
        (void)patch.Enable();
    } else {
        patch.lastStatus_ = PatchStatus::Ok;
    }
    return patch;
}

Patch Patch::Nop(void* addr, size_t byteCount, bool autoEnable) {
    if (addr == nullptr || byteCount == 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }

    std::vector<uint8_t> buf;
#if SX_ARCH_X64 || SX_ARCH_X86
    buf.assign(byteCount, 0x90u);
#elif SX_ARCH_ARM64
    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr));
    if ((byteCount % 4u) != 0u || (uAddr & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    buf.reserve(byteCount);
    for (size_t i = 0u; i < byteCount; i += 4u) {
        AppendU32LE(buf, 0xD503201Fu); // ARM64 NOP
    }
#elif SX_ARCH_ARM32
    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(addr);
    if ((byteCount % 4u) != 0u || (uAddr & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    buf.reserve(byteCount);
    for (size_t i = 0u; i < byteCount; i += 4u) {
        AppendU32LE(buf, 0xE320F000u); // ARM32 NOP
    }
#endif
    return Create(addr, buf, autoEnable);
}

Patch Patch::ReturnVoid(void* addr, bool autoEnable) {
    if (addr == nullptr) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }

#if SX_ARCH_X64 || SX_ARCH_X86
    const uint8_t bytes[1] = {0xC3u}; // ret
    return Create(addr, bytes, autoEnable);
#elif SX_ARCH_ARM64
    if ((reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr)) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    std::vector<uint8_t> buf;
    buf.reserve(4u);
    AppendU32LE(buf, 0xD65F03C0u); // RET
    return Create(addr, buf, autoEnable);
#elif SX_ARCH_ARM32
    if ((reinterpret_cast<uintptr_t>(addr) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    std::vector<uint8_t> buf;
    buf.reserve(4u);
    AppendU32LE(buf, 0xE12FFF1Eu); // BX LR
    return Create(addr, buf, autoEnable);
#endif
}

Patch Patch::ReturnBool(void* addr, bool val, bool autoEnable) {
    if (addr == nullptr) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }

#if SX_ARCH_X64 || SX_ARCH_X86
    const uint8_t bytesTrue[3]  = {0xB0u, 0x01u, 0xC3u}; // mov al, 1; ret
    const uint8_t bytesFalse[3] = {0x30u, 0xC0u, 0xC3u}; // xor al, al; ret
    return Create(addr, val ? std::span<const uint8_t>(bytesTrue) : std::span<const uint8_t>(bytesFalse), autoEnable);
#elif SX_ARCH_ARM64
    if ((reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr)) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    std::vector<uint8_t> buf;
    buf.reserve(8u);
    AppendU32LE(buf, val ? 0x52800020u : 0x52800000u); // MOV W0, #1 / #0
    AppendU32LE(buf, 0xD65F03C0u);                     // RET
    return Create(addr, buf, autoEnable);
#elif SX_ARCH_ARM32
    if ((reinterpret_cast<uintptr_t>(addr) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    std::vector<uint8_t> buf;
    buf.reserve(8u);
    AppendU32LE(buf, val ? 0xE3A00001u : 0xE3A00000u); // MOV R0, #1 / #0
    AppendU32LE(buf, 0xE12FFF1Eu);                     // BX LR
    return Create(addr, buf, autoEnable);
#endif
}

Patch Patch::ReturnInt(void* addr, int32_t val, bool autoEnable) {
    if (addr == nullptr) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }

    const uint32_t u = static_cast<uint32_t>(val);
#if SX_ARCH_X64 || SX_ARCH_X86
    const uint8_t bytes[6] = {
        0xB8u, // mov eax, imm32
        static_cast<uint8_t>(u & 0xFFu),
        static_cast<uint8_t>((u >> 8u) & 0xFFu),
        static_cast<uint8_t>((u >> 16u) & 0xFFu),
        static_cast<uint8_t>((u >> 24u) & 0xFFu),
        0xC3u, // ret
    };
    return Create(addr, bytes, autoEnable);
#elif SX_ARCH_ARM64
    if ((reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr)) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    const uint16_t lo = static_cast<uint16_t>(u & 0xFFFFu);
    const uint16_t hi = static_cast<uint16_t>((u >> 16u) & 0xFFFFu);

    std::vector<uint8_t> buf;
    buf.reserve(12u);
    if (hi == 0u) {
        AppendU32LE(buf, 0x52800000u | (static_cast<uint32_t>(lo) << 5u)); // MOVZ W0, #lo
    } else if (hi == 0xFFFFu) {
        const uint16_t inv = static_cast<uint16_t>(~lo);
        AppendU32LE(buf, 0x12800000u | (static_cast<uint32_t>(inv) << 5u)); // MOVN W0, #~lo
    } else {
        AppendU32LE(buf, 0x52800000u | (static_cast<uint32_t>(lo) << 5u)); // MOVZ W0, #lo
        AppendU32LE(buf, 0x72A00000u | (static_cast<uint32_t>(hi) << 5u)); // MOVK W0, #hi, LSL #16
    }
    AppendU32LE(buf, 0xD65F03C0u); // RET
    return Create(addr, buf, autoEnable);
#elif SX_ARCH_ARM32
    if ((reinterpret_cast<uintptr_t>(addr) & 3u) != 0u) {
        Patch invalid;
        invalid.lastStatus_ = PatchStatus::InvalidArgument;
        return invalid;
    }
    const uint16_t lo = static_cast<uint16_t>(u & 0xFFFFu);
    const uint16_t hi = static_cast<uint16_t>((u >> 16u) & 0xFFFFu);

    std::vector<uint8_t> buf;
    buf.reserve(12u);
    if (u <= 0xFFu) {
        AppendU32LE(buf, 0xE3A00000u | u); // MOV R0, #imm8
    } else {
        // MOVW R0, #lo
        AppendU32LE(buf, 0xE3000000u | ((static_cast<uint32_t>(lo) & 0xF000u) << 4u) | (static_cast<uint32_t>(lo) & 0x0FFFu));
        if (hi != 0u) {
            // MOVT R0, #hi
            AppendU32LE(buf, 0xE3400000u | ((static_cast<uint32_t>(hi) & 0xF000u) << 4u) | (static_cast<uint32_t>(hi) & 0x0FFFu));
        }
    }
    AppendU32LE(buf, 0xE12FFF1Eu); // BX LR
    return Create(addr, buf, autoEnable);
#endif
}

} // namespace Sx::Memory
