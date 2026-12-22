#include "../../include/SxIL2CPP/Hooking/Quiescence.hpp"

#include <chrono>
#include <thread>

#if SX_COMPILER_MSVC && (SX_ARCH_X64 || SX_ARCH_X86)
    #include <intrin.h>
#elif (SX_COMPILER_CLANG || SX_COMPILER_GCC) && (SX_ARCH_X64 || SX_ARCH_X86)
    #include <immintrin.h>
#endif

namespace Sx::Hook {

namespace {

SX_FORCEINLINE void CpuRelax() noexcept {
#if SX_COMPILER_MSVC && (SX_ARCH_X64 || SX_ARCH_X86)
    _mm_pause();
#elif (SX_COMPILER_CLANG || SX_COMPILER_GCC) && (SX_ARCH_X64 || SX_ARCH_X86)
    _mm_pause();
#elif (SX_COMPILER_CLANG || SX_COMPILER_GCC) && SX_ARCH_ARM64
    __asm__ __volatile__("yield" ::: "memory");
#elif SX_COMPILER_MSVC && SX_ARCH_ARM64
    __yield();
#else
    std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}

bool AllSlotsQuiescent(QuiescenceSlot* const* slots, size_t count) noexcept {
    for (size_t i = 0u; i < count; ++i) {
        if (slots[i] != nullptr && !slots[i]->IsQuiescentForCaller()) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace Detail {

size_t AllocateQuiescenceStripe() noexcept {
    static std::atomic<size_t> nextStripe{0u};
    return nextStripe.fetch_add(1u, std::memory_order_relaxed) & (kQuiescenceStripes - 1u);
}

} // namespace Detail

bool WaitForQuiescenceBatch(QuiescenceSlot* const* slots,
                            size_t                 count,
                            uint32_t               timeoutMs) noexcept {
    if (slots == nullptr || count == 0u) {
        return true;
    }

    // Dekker fence: publish prior hook-disable / RCU-swap stores before observing
    // any stripe counters so no thread entering a detour can be missed.
    std::atomic_thread_fence(std::memory_order_seq_cst);

    // Fast path: 0 in-flight detours -> returns immediately with zero syscalls.
    if (AllSlotsQuiescent(slots, count)) {
        return true;
    }

    if (timeoutMs == 0u) {
        return false;
    }

    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);

    // Phase 1: Brief spin with CPU pause (catches short nanosecond/microsecond detours).
    for (int spin = 0; spin < 64; ++spin) {
        CpuRelax();
        if (AllSlotsQuiescent(slots, count)) {
            return true;
        }
    }

    // Phase 2: Cooperative thread yield.
    for (int y = 0; y < 32; ++y) {
        std::this_thread::yield();
        if (AllSlotsQuiescent(slots, count)) {
            return true;
        }
        if (Clock::now() >= deadline) {
            return AllSlotsQuiescent(slots, count);
        }
    }

    // Phase 3: Progressive backoff sleep until quiescent or deadline reached.
    uint32_t sleepUs = 100u;
    for (;;) {
        const auto now = Clock::now();
        if (now >= deadline) {
            return AllSlotsQuiescent(slots, count);
        }

        const auto remainingUs =
            std::chrono::duration_cast<std::chrono::microseconds>(deadline - now).count();
        const int64_t waitUs = remainingUs < static_cast<int64_t>(sleepUs)
                                   ? remainingUs
                                   : static_cast<int64_t>(sleepUs);
        if (waitUs > 0) {
            std::this_thread::sleep_for(std::chrono::microseconds(waitUs));
        } else {
            std::this_thread::yield();
        }

        if (AllSlotsQuiescent(slots, count)) {
            return true;
        }

        if (sleepUs < 1000u) {
            sleepUs *= 2u;
            if (sleepUs > 1000u) {
                sleepUs = 1000u;
            }
        }
    }
}

bool WaitForQuiescence(QuiescenceSlot& slot, uint32_t timeoutMs) noexcept {
    QuiescenceSlot* ptr = &slot;
    return WaitForQuiescenceBatch(&ptr, 1u, timeoutMs);
}

} // namespace Sx::Hook
