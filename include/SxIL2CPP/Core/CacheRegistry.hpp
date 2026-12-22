#pragma once

#include <cstdint>
#include <functional>

namespace Sx {

using ShutdownHookFn = void (*)();

// Register a persistent C-style shutdown hook (deduplicated by function pointer).
// Invoked in LIFO order during Sx::Shutdown().
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

// Register a callable shutdown hook. Returns a non-zero token that can be passed to UnregisterShutdownHook.
// If oneShot is true, the hook is automatically removed after running once.
uint64_t RegisterShutdownHook(std::function<void()> callback, bool oneShot = false);

// Remove a previously registered callable shutdown hook.
void UnregisterShutdownHook(uint64_t token) noexcept;

// Internal: invoked by Sx::Shutdown() to clear all registered caches and subsystems.
void RunShutdownHooks() noexcept;

} // namespace Sx
