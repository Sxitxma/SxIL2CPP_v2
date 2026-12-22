#pragma once

#include "../API/Method.hpp"

#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace Sx::System {

struct StackFrameInfo {
    std::string methodName;
    std::string className;
    std::string fileName;
    int32_t     lineNumber   = 0;
    int32_t     columnNumber = 0;
    int32_t     ilOffset     = 0;
    int32_t     nativeOffset = 0;
    Sx::Method  method{};
};

// -----------------------------------------------------------------------------
// FastStackWalk: Zero-allocation native managed stack walk via
// il2cpp_current_thread_walk_frame_stack
// -----------------------------------------------------------------------------
class FastStackWalk {
public:
    using RawCallback = bool (*)(Sx::Method method, void* userData);

    // Zero-allocation callback walk. Return false from callback to stop early.
    static void WalkRaw(RawCallback cb, void* userData) noexcept;

    // Convenience template wrapper (zero heap allocation; forwards stack lambda)
    template <typename Fn>
    static void Walk(Fn&& callback) noexcept {
        struct Context {
            Fn* fn;
        };
        Context ctx{&callback};
        WalkRaw(
            [](Sx::Method m, void* ud) noexcept -> bool {
                auto* c = static_cast<Context*>(ud);
                if constexpr (std::is_convertible_v<decltype((*c->fn)(m)), bool>) {
                    return (*c->fn)(m);
                } else {
                    (*c->fn)(m);
                    return true;
                }
            },
            &ctx);
    }
};

// -----------------------------------------------------------------------------
// StackTrace: Managed stack trace capture using System.Diagnostics.StackTrace
// and dynamically probed RuntimeLayout::Layout().stackFrame
// -----------------------------------------------------------------------------
class StackTrace {
public:
    [[nodiscard]] static std::vector<StackFrameInfo> Capture(bool needFileInfo = true);
};

} // namespace Sx::System
