#pragma once

#include "DynLib.hpp"

#include <cstdint>
#include <string_view>

namespace Sx::Platform {

struct ModuleWatchHandle {
    uint64_t id = 0;

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return id != 0;
    }
};

// Invoked when the watched module loads, or with an invalid ModuleHandle{}
// if a non-zero timeoutMs expires before the module appears.
// Guaranteed never to run after CancelModuleWatch(handle) returns.
using ModuleLoadedCallback = void (*)(ModuleHandle mod, void* userData);

// Watch for a module to load (e.g. "GameAssembly.dll", "libil2cpp.so", "UnityFramework").
//   - Fast path: if already loaded, invokes `cb(mod, userData)` immediately and returns
//     a valid handle whose cancellation is a safe no-op.
//   - Event-driven on Windows (LdrRegisterDllNotification) and iOS (_dyld_register_func_for_add_image),
//     adaptive backoff watcher on Linux/Android; callbacks always run outside OS loader locks.
//   - timeoutMs == 0 watches indefinitely until loaded or cancelled.
//   - Returns ModuleWatchHandle{0} only if moduleName is empty or cb is null.
[[nodiscard]] ModuleWatchHandle WatchModule(std::string_view     moduleName,
                                            ModuleLoadedCallback cb,
                                            void*                userData  = nullptr,
                                            uint32_t             timeoutMs = 0) noexcept;

// Cancel an active watch handle. If its callback is currently executing on a different thread,
// blocks until the callback returns so `userData` may be safely destroyed immediately afterward.
void CancelModuleWatch(ModuleWatchHandle handle) noexcept;

} // namespace Sx::Platform
