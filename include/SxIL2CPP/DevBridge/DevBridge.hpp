#pragma once

#include "../Core/Types.hpp"
#include "../Platform/Platform.hpp"

#include <cstdint>
#include <string>
#include <string_view>

#ifndef SX_ENABLE_DEVBRIDGE
    #define SX_ENABLE_DEVBRIDGE 0
#endif

#if defined(SX_ENABLE_DEVBRIDGE) && SX_ENABLE_DEVBRIDGE && defined(NDEBUG)
    #if defined(__clang__)
        #pragma clang diagnostic push
        #pragma clang diagnostic ignored "-W#pragma-messages"
    #endif
    #pragma message("SxIL2CPP WARNING: SX_ENABLE_DEVBRIDGE is enabled in a Release (NDEBUG) build! Do NOT ship DevBridge in production.")
    #if defined(__clang__)
        #pragma clang diagnostic pop
    #endif
#endif

namespace Sx::DevBridge {

struct Options {
    // Bind address. Defaults to "127.0.0.1" (loopback — works seamlessly over
    // `adb forward tcp:9229 tcp:9229` on Android and `iproxy 9229 9229` on iOS).
    // Binding to a non-loopback address (e.g. "0.0.0.0") requires authentication.
    std::string bindAddress       = "127.0.0.1";

    // TCP port to listen on. Pass 0 to let the OS assign an ephemeral port
    // (queryable via BoundPort() after Start() succeeds).
    uint16_t    port              = 9229;

    // Optional bearer/query auth token on loopback; REQUIRED on non-loopback
    // (auto-generated random hex token and logged if left empty on "0.0.0.0").
    std::string authToken         = {};

    // Server resource bounds.
    uint32_t    maxClients        = 16;
    uint32_t    maxHandles        = 2048; // Bounded GC-safe HandleTable capacity (FIFO eviction)
    uint32_t    dispatchTimeoutMs = 3000; // Unity main-thread Dispatcher::RunSync timeout

    // Allow remote object.setField mutations (set false for read-only inspection).
    bool        allowWrites       = true;
};

struct Status {
    bool        running        = false;
    std::string bindAddress;
    uint16_t    boundPort      = 0;
    bool        authRequired   = false;
    uint32_t    activeClients  = 0;
    uint32_t    wsClients      = 0;
    uint32_t    activeHandles  = 0;
    uint64_t    requestsServed = 0;
};

#if defined(SX_ENABLE_DEVBRIDGE) && SX_ENABLE_DEVBRIDGE

// Starts the single-thread non-blocking HTTP/1.1 + RFC 6455 WebSocket server.
// Automatically registers DevBridge::Stop() with CacheRegistry so Sx::Shutdown()
// cleanly closes sockets, joins the server thread, and releases the HandleTable.
[[nodiscard]] bool Start(const Options& options = {});

// Cleanly stops the server, closes all sockets, joins the background thread,
// unregisters the log sink, and releases all weak GC handles in HandleTable.
void Stop() noexcept;

[[nodiscard]] bool        IsRunning() noexcept;
[[nodiscard]] uint16_t    BoundPort() noexcept;
[[nodiscard]] std::string AuthToken();
[[nodiscard]] std::string EndpointUrl();
[[nodiscard]] Status      GetStatus();

// Registers a managed object on the server side in the bounded GC-safe HandleTable
// and returns its opaque handle ID ("h_1", "h_2", ...) for remote inspection/editing.
// Clients can NEVER pass raw memory pointers over RPC.
[[nodiscard]] std::string RegisterObject(Il2CppObject* obj);

// Broadcasts a JSON-RPC 2.0 event notification ("event.<eventName>") to all
// connected WebSocket clients. `jsonPayload` must be a valid JSON value (e.g. "{...}").
void BroadcastEvent(std::string_view eventName, std::string_view jsonPayload);

#else

[[nodiscard]] inline bool        Start(const Options& = {}) noexcept { return false; }
inline void                      Stop() noexcept {}
[[nodiscard]] inline bool        IsRunning() noexcept { return false; }
[[nodiscard]] inline uint16_t    BoundPort() noexcept { return 0; }
[[nodiscard]] inline std::string AuthToken() { return {}; }
[[nodiscard]] inline std::string EndpointUrl() { return {}; }
[[nodiscard]] inline Status      GetStatus() { return {}; }
[[nodiscard]] inline std::string RegisterObject(Il2CppObject*) { return {}; }
inline void                      BroadcastEvent(std::string_view, std::string_view) noexcept {}

#endif

} // namespace Sx::DevBridge
