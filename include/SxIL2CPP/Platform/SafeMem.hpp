#pragma once

#include "Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Sx::Platform::SafeMem {

// Kernel-checked, non-signaling memory read.
// Never raises SIGSEGV/SIGBUS or SEH exceptions (safe under debuggers,
// Titanox Mach exception handlers, and Android libsigchain).
//   Windows:       ReadProcessMemory(GetCurrentProcess(), ...)
//   Linux/Android: process_vm_readv (with non-signaling pipe fallback under seccomp)
//   iOS:           mach_vm_read_overwrite / vm_read_overwrite
[[nodiscard]] bool ReadNoFault(const void* addr, void* out, size_t size) noexcept;

template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] inline bool ReadNoFault(const void* addr, T& out) noexcept {
    return ReadNoFault(addr, &out, sizeof(T));
}

// Fast trap-guarded memory read.
//   Windows: SEH __try / __except (EXCEPTION_ACCESS_VIOLATION / EXCEPTION_IN_PAGE_ERROR)
//   POSIX:   Chained thread-local sigaction(SIGSEGV/SIGBUS) + sigsetjmp/siglongjmp
//            (chains non-guarded faults cleanly to previous handlers such as IL2CPP,
//            Android libsigchain, and Titanox).
[[nodiscard]] bool TryReadBytes(const void* addr, void* out, size_t size) noexcept;

template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] inline bool TryRead(const void* addr, T& out) noexcept {
    return TryReadBytes(addr, &out, sizeof(T));
}

// Execute a trivial/leaf callable inside a hardware fault guard.
// Returns true if `fn(ctx)` ran to completion without faulting, or false on fault / null `fn`.
//
// SAFETY CONTRACT (MANDATORY):
//   `fn` MUST be a trivial / leaf callable ONLY.
//   NEVER acquire C++ RAII locks, allocate heap memory, construct non-trivial C++ objects
//   with destructors, throw C++ exceptions, or invoke reentrant runtime APIs inside `fn`.
//   On hardware fault, control unwinds via SEH / siglongjmp without running C++ destructors.
[[nodiscard]] bool SafeCall(void (*fn)(void*), void* ctx) noexcept;

// Async-signal-safe / VEH-safe query returning true when the calling thread
// is currently executing inside a TryReadBytes / TryRead / SafeCall fault guard.
[[nodiscard]] bool IsInSafeGuard() noexcept;

// Non-signaling readability probe over the full byte range [addr, addr + size).
// Returns true only if every page spanned by the range is currently readable.
[[nodiscard]] bool IsReadable(const void* addr, size_t size) noexcept;

} // namespace Sx::Platform::SafeMem
