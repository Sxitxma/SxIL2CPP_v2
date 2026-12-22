#pragma once

#include "Types.hpp"

namespace Sx {

// RAII guard that attaches the current OS thread to the IL2CPP domain if it is
// not already attached, and detaches it on scope exit ONLY if this guard performed
// the attach (and SxIL2CPP is still initialized).
class ThreadGuard {
public:
    ThreadGuard() noexcept;
    ~ThreadGuard() noexcept;

    ThreadGuard(const ThreadGuard&)            = delete;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
    ThreadGuard(ThreadGuard&&)                 = delete;
    ThreadGuard& operator=(ThreadGuard&&)      = delete;

    [[nodiscard]] bool          AttachedByGuard() const noexcept { return attached_; }
    [[nodiscard]] Il2CppThread* Thread() const noexcept          { return thread_; }
    [[nodiscard]] explicit operator bool() const noexcept        { return thread_ != nullptr; }

private:
    Il2CppThread* thread_   = nullptr;
    bool          attached_ = false;
};

[[nodiscard]] bool IsThreadAttached() noexcept;

} // namespace Sx
