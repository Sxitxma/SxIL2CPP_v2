# Remote Live Explorer (`Sx::DevBridge`)

`Sx::DevBridge` embeds a lightweight HTTP/1.1 and WebSocket server (default `127.0.0.1:9229`) with a built-in browser UI, JSON-RPC 2.0 API, and streaming dump endpoint. Use it to search classes, inspect or edit live objects, tail logs, and stream `dump.json` from Android or iOS straight to your PC over USB.

- **Include:** `#include "./SxIL2CPP_v2/devbridge.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_DEVBRIDGE 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/DevBridge/DevBridge.hpp`

> [!WARNING]
> Development tool only — never ship `SX_ENABLE_DEVBRIDGE=1` in Release builds. The header emits a compile-time warning whenever `NDEBUG` is defined.

## Quick Examples

### 1. Start the server, register a live object, and push an event

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_DEVBRIDGE
void StartDevServer(Sx::Object player) {
    Sx::Unity::Lifecycle::Start(); // Enables main-thread RPCs (scenes, inspect, setField)
    Sx::DevBridge::Options opts{};
    opts.bindAddress = "127.0.0.1";
    opts.port        = 9229;
    opts.authToken   = "local-dev-token";

    if (Sx::DevBridge::Start(opts)) {
        std::string id = Sx::DevBridge::RegisterObject(player.Raw());
        Sx::DevBridge::BroadcastEvent("playerReady", "{\"handle\":\"" + id + "\"}");
    }
}
#endif
```

### 2. Inspect server status or use an OS-assigned free port

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_DEVBRIDGE
void StartOnFreePort() {
    Sx::DevBridge::Options opts{};
    opts.port        = 0;     // Let the OS pick an open port
    opts.allowWrites = false; // Read-only inspection mode
    if (Sx::DevBridge::Start(opts)) {
        Sx::DevBridge::Status st = Sx::DevBridge::GetStatus();
        SX_LOG_INFO("DevBridge", "Listening on %s (port %u, clients=%u)",
                    Sx::DevBridge::EndpointUrl().c_str(), st.boundPort, st.activeClients);
    }
}
#endif
```

### 3. Forward USB ports from Android or iOS and connect

```bash
adb forward tcp:9229 tcp:9229                                         # Android (non-root USB)
iproxy 9229 9229                                                      # iOS (sideloaded USB)
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token # Or open http://127.0.0.1:9229
```

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::DevBridge::Start(opts)` / `Stop()` / `IsRunning()` | Starts or cleanly stops the HTTP/WebSocket server thread |
| `Options` | `bindAddress` (`"127.0.0.1"`, `"::1"` / `"[::1]"`, `"localhost"`, or `"0.0.0.0"` / `"::"`), `port` (`9229`), `authToken`, `maxClients` (`16`), `maxHandles` (`2048`), `dispatchTimeoutMs` (`3000`), `allowWrites` (`true`) |
| `BoundPort()` / `AuthToken()` / `EndpointUrl()` / `GetStatus()` | Queries bound port, active/generated token, URL (brackets IPv6 automatically, e.g. `http://[::1]:9229`), and `Status` counts (`activeClients`, `wsClients`, `activeHandles`, `requestsServed`) |
| `RegisterObject(Il2CppObject* obj)` | Registers a live object in a bounded weak-GC table and returns a safe handle ID (`"h_1"`, `"h_2"`, ...) |
| `BroadcastEvent(eventName, jsonPayload)` | Pushes an `event.<eventName>` JSON-RPC 2.0 notification to all connected WebSocket clients |
| Routes (`GET /`, `POST /rpc`, `GET /dump`, `GET /ws`) | Built-in web UI, 13 JSON-RPC methods (`ping`, `info`, `logs.recent`, `hooks.list`, `hooks.telemetry`, `images.list`, `classes.search`, `class.inspect`, `query.run`, `scenes.list`, `handles.list`, `object.inspect`, `object.setField`), streamed dump, and WebSocket events |

## Good to Know

- Loopback binding (`127.0.0.1`, `::1` / `[::1]`, or `localhost` on port `9229`) enforces strict `Host` and `Origin` validation (blocking DNS-rebinding spoofing like `127.evil.com` or `[::1].evil.com`, invalid `:port` suffixes, and unauthenticated cross-origin browser requests with `403`) while working out of the box with `adb forward tcp:9229 tcp:9229` on Android and `iproxy 9229 9229` on iOS; binding to `"0.0.0.0"` or `"::"` requires authentication (if `authToken` is empty, a random hex token is generated and logged).
- Remote clients can never send raw memory pointers over RPC — they only reference opaque `"h_*"` handle IDs.
- `Stop()` is registered automatically with `Sx::Shutdown()`, closing sockets and releasing all handles cleanly.

## See Also

- [OfflineCLI](OfflineCLI.md) — `tools/sx_cli.py connect` REPL, one-shot RPC, and USB dump downloader
- [Dumper](Dumper.md) — streaming JSON dumper behind `GET /dump`
- [ObjectInspector](ObjectInspector.md) — local object inspection API
- [ConfigAndUmbrellas](../platform/ConfigAndUmbrellas.md) — how `SX_ENABLE_*` macros work in `config.h`
- [Android Setup](../../setup/Android.md) · [iOS Setup](../../setup/iOS.md) · [Back to All Features](../../APIReference.md)
