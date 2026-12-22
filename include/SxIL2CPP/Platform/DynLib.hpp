#pragma once

#include "Platform.hpp"

#include <cstdint>
#include <string_view>

namespace Sx::Platform {

struct ModuleHandle {
    void*     native = nullptr;
    uintptr_t base   = 0;

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return native != nullptr || base != 0;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return Valid();
    }
};

// Look up an already-loaded module by name (e.g. "GameAssembly.dll", "libil2cpp.so", "UnityFramework").
// Does NOT increment OS refcount in a way that leaks handles.
[[nodiscard]] ModuleHandle GetLoadedModule(std::string_view name) noexcept;

// Poll until the named module is loaded or timeoutMs elapses.
[[nodiscard]] ModuleHandle WaitForModule(std::string_view name,
                                         uint32_t timeoutMs = SX_INIT_TIMEOUT_MS) noexcept;

// Resolve an exported symbol by exact name from the module.
[[nodiscard]] void* GetSymbol(const ModuleHandle& mod, std::string_view symbolName) noexcept;

// Callback for EnumerateExports(). Return true to continue enumeration, false to stop early.
// Note: `name` is only guaranteed valid for the duration of the callback invocation.
using ExportEnumCallback = bool (*)(std::string_view name, void* addr, void* userData);

// Walk the module's export table in a single O(S) pass (PE on Windows, ELF DT_SYMTAB /
// DT_GNU_HASH on Linux/Android, Mach-O LC_DYLD_EXPORTS_TRIE + LC_SYMTAB fallback on iOS).
// Returns true if the export table was successfully inspected, false on invalid module/callback
// or unreadable export metadata.
[[nodiscard]] bool EnumerateExports(ModuleHandle       mod,
                                    ExportEnumCallback cb,
                                    void*              userData) noexcept;

// Walk the module's export table (PE on Windows, ELF on Linux/Android, Mach-O on iOS)
// and return the first exported symbol whose name contains `substr`.
[[nodiscard]] void* FindExportContaining(const ModuleHandle& mod, std::string_view substr) noexcept;

// ARM32 Thumb interworking bit helpers.
// On ARM32, Thumb function pointers set bit 0; strip it before inspecting code bytes
// or computing relative offsets. Zero-cost no-op on non-ARM32 architectures.
[[nodiscard]] constexpr bool IsThumbAddress(uintptr_t addr) noexcept {
#if SX_ARCH_ARM32
    return (addr & static_cast<uintptr_t>(1u)) != 0u;
#else
    (void)addr;
    return false;
#endif
}

[[nodiscard]] constexpr uintptr_t StripThumbBit(uintptr_t addr) noexcept {
#if SX_ARCH_ARM32
    return addr & ~static_cast<uintptr_t>(1u);
#else
    return addr;
#endif
}

// Return the runtime base address of the module.
[[nodiscard]] uintptr_t GetModuleBase(const ModuleHandle& mod) noexcept;

// Return an OS-level unique identifier for the calling thread.
[[nodiscard]] uint64_t CurrentThreadId() noexcept;

} // namespace Sx::Platform
