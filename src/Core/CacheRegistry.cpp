#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace Sx {

namespace {

struct HookEntry {
    uint64_t                          id      = 0;
    ShutdownHookFn                    rawFn   = nullptr;
    std::shared_ptr<ShutdownCallback> fn      = nullptr;
    bool                              oneShot = false;
};

struct RegistryState {
    std::mutex             mutex;
    std::vector<HookEntry> hooks;
    uint64_t               nextId = 1;
};

RegistryState& State() noexcept {
    static RegistryState instance;
    return instance;
}

} // namespace

void RegisterShutdownHook(ShutdownHookFn fn) noexcept {
    if (!fn) return;
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
    try {
#endif
        auto& st = State();
        std::lock_guard lock(st.mutex);
        for (const auto& entry : st.hooks) {
            if (entry.rawFn == fn) {
                return; // already registered
            }
        }
        HookEntry entry{};
        entry.id      = st.nextId++;
        entry.rawFn   = fn;
        entry.oneShot = false;
        st.hooks.push_back(std::move(entry));
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
    } catch (...) {
        SX_LOG_ERROR("CacheRegistry", "Exception while registering raw shutdown hook.");
    }
#endif
}

uint64_t RegisterShutdownHook(ShutdownCallback callback, bool oneShot) {
    if (!callback) return 0;
    auto sharedCb = std::make_shared<ShutdownCallback>(std::move(callback));
    auto& st = State();
    std::lock_guard lock(st.mutex);
    const uint64_t id = st.nextId++;
    HookEntry entry{};
    entry.id      = id;
    entry.fn      = std::move(sharedCb);
    entry.oneShot = oneShot;
    st.hooks.push_back(std::move(entry));
    return id;
}

void UnregisterShutdownHook(uint64_t token) noexcept {
    if (token == 0) return;
    auto& st = State();
    std::lock_guard lock(st.mutex);
    auto it = std::remove_if(st.hooks.begin(), st.hooks.end(),
                             [token](const HookEntry& e) { return e.id == token; });
    st.hooks.erase(it, st.hooks.end());
}

void RunShutdownHooks() noexcept {
    std::vector<HookEntry> snapshot;
    {
        auto& st = State();
        std::lock_guard lock(st.mutex);
        snapshot = st.hooks;
        auto it = std::remove_if(st.hooks.begin(), st.hooks.end(),
                                 [](const HookEntry& e) { return e.oneShot; });
        st.hooks.erase(it, st.hooks.end());
    }

    // Run in LIFO order so higher-level caches clear before lower-level subsystems
    for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
#endif
            if (it->rawFn) {
                it->rawFn();
            } else if (it->fn && *it->fn) {
                (*it->fn)();
            }
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        } catch (...) {
            SX_LOG_ERROR("CacheRegistry", "Exception thrown inside shutdown hook #%llu.",
                         static_cast<unsigned long long>(it->id));
        }
#endif
    }
}

} // namespace Sx
