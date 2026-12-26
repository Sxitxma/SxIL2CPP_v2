---
title: DevBridge — Live Remote Explorer (Sx::DevBridge)
tags:
  - devbridge
  - tooling
  - http
  - websocket
  - json-rpc
  - debugging
  - opt-in
aliases:
  - Sx::DevBridge
  - Live Explorer
  - SxExplorer
layer: tooling
header: include/SxIL2CPP/DevBridge/DevBridge.hpp
namespace: Sx::DevBridge
toggle: SX_ENABLE_DEVBRIDGE (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# DevBridge (`Sx::DevBridge`)

## Plain-English Overview

`Sx::DevBridge` embeds a **zero-external-dependency, single-thread non-blocking HTTP/1.1 + RFC 6455 WebSocket server** directly inside a running Unity IL2CPP game. Open `http://127.0.0.1:9229` in any desktop browser — or connect from the terminal via [tools/sx_cli.py connect](Offline%20CLI%20%28sx_cli%29.md) — to live-search classes, execute [Sx::ClassQuery](../03%20-%20API%20&%20Reflection/Query%20v2.md) builders with instant [Sx::Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) C++20 codegen, inspect scenes and live objects, edit fields with GC write-barrier safety, watch live logs stream over WebSockets, inspect Titanox/hook telemetry, and download dumps directly over USB without touching device storage.

Security and GC safety are built into the protocol:
- **Loopback by default (IPv4 & IPv6) with DNS-rebinding & CSRF protection:** Binds to `127.0.0.1:9229` (also supports IPv6 `::1` / `[::1]`, working effortlessly over `adb forward tcp:9229 tcp:9229` on Android and `iproxy 9229 9229` on iOS), rejects wildcard CORS, and validates `Host` (strict IPv4 `127.0.0.1`, IPv6 `[::1]`, and `localhost` authority parsing, blocking `127.evil.com`, `[::1].evil.com`, and non-digit `:port` suffixes) and `Origin` (normalizing default `:80`/`:443` and returning HTTP `403` on unauthenticated cross-origin browser requests across `OPTIONS`/`/rpc`/`/dump`/`/ws`).
- **Mandatory non-loopback authentication:** Binding to `"0.0.0.0"`, `"::"`, or any non-loopback IP enforces constant-time `Authorization: Bearer <token>` / `?token=` authentication (auto-generating a 16-byte CSPRNG hex token and logging it if `authToken` is left empty).
- **Zero raw pointer exposure:** Clients **never** send raw memory addresses over RPC. Every managed object exposed to clients is stored in a bounded, GC-safe weak `HandleTable` (`GcWeakRef<Il2CppObject>`, FIFO eviction capped at `maxHandles <= 2048`) and referenced exclusively via opaque IDs (`"h_1"`, `"h_2"`, ...).
- **Unity main-thread marshaling:** Scene queries and live object reads/writes automatically route through [Dispatcher::RunSync](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) when the Unity main thread is attached (with configurable `dispatchTimeoutMs`), falling back to [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md) otherwise.

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/DevBridge/DevBridge.hpp` (included by `devbridge.h` and `include.h`)
> - **CMake Target:** `SxIL2CPP_DevBridge` (enabled when `-DSX_ENABLE_DEVBRIDGE=ON`)
> - **Toggle:** `SX_ENABLE_DEVBRIDGE` — defaults to **`0`** (`OFF`). When `0`, every API compiles to a zero-overhead inline no-op stub with zero socket headers (`<winsock2.h>` never leaks into public headers!).
> - **Shutdown & Exit Safety:** `DevBridgeServer::Instance()` uses a leak-on-exit heap singleton (eliminating Windows `LdrpLoaderLock` static-destructor `worker_.join()` deadlocks on process exit) while `Start()` registers `DevBridge::Stop()` with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), so explicit `Sx::Shutdown()` cleanly closes sockets, joins the background poll thread, unregisters the log sink, and releases every weak GC handle.
> - **Windows (`x64`/`x86`):** Uses `WSAPoll()` + Winsock2 (`#pragma comment(lib, "ws2_32.lib")` auto-linked in `DevBridge.cpp` on MSVC); `BCryptGenRandom` dynamically loaded for token generation.
> - **Linux (`x64`/`arm64`):** Uses POSIX `poll()`, `MSG_NOSIGNAL`, and `/dev/urandom`.
> - **Android (Root & Non-Root):** Loopback `127.0.0.1:9229` + `adb forward tcp:9229 tcp:9229` works on non-root stock devices and emulators without opening LAN firewalls.
> - **iOS (JB & Non-JB):** Loopback `127.0.0.1:9229` + `iproxy 9229 9229` uses `SO_NOSIGPIPE`, zero Objective-C, and streams dumps in 64 KiB chunks to stay Jetsam-safe.

> [!CAUTION]
> **Development Tool Only — Never Ship in Release Builds**
> Enabling `SX_ENABLE_DEVBRIDGE=1` in a Release (`NDEBUG`) build emits a compile-time `#pragma message` warning:
> `SxIL2CPP WARNING: SX_ENABLE_DEVBRIDGE is enabled in a Release (NDEBUG) build! Do NOT ship DevBridge in production.`
> Always keep `SX_ENABLE_DEVBRIDGE=0` in production/release configurations.

---

## Server Architecture

```mermaid
flowchart LR
    Browser["Browser SPA (GET /)<br/>or sx_cli.py connect"] <-->|"HTTP/1.1 + WS (RFC 6455)<br/>127.0.0.1:9229"| Loop["DevBridge Single-Thread<br/>WSAPoll / poll Event Loop"]
    Loop -->|"Metadata / Query / Hooks"| Meta["ThreadGuard + API/ & Hook/"]
    Loop -->|"Scenes / Object Inspect / SetField"| Main["UnityDispatcher::RunSync<br/>+ Opaque HandleTable (GcWeakRef)"]
    Loop -->|"GET /dump"| Dump["Sx::Dumper / Streamed JSON<br/>(64 KiB Chunked Pump)"]
    Log["Sx::Log Sink"] -->|"event.log"| Loop
```

---

## Complete C++ API Reference (`DevBridge.hpp`)

### `struct Options`

| Field | Type | Default | Description |
|---|---|---|---|
| `bindAddress` | `std::string` | `"127.0.0.1"` | IPv4 or IPv6 bind address (`"127.0.0.1"`, `"::1"` / `"[::1]"`, `"localhost"`, `"0.0.0.0"`, or `"::"`). Non-loopback enforces authentication. |
| `port` | `uint16_t` | `9229` | TCP listen port. Pass `0` for an OS-assigned ephemeral port (retrieve via `BoundPort()`). |
| `authToken` | `std::string` | `{}` | Optional on loopback; **required** on non-loopback (auto-generated 32-char hex CSPRNG token if empty). |
| `maxClients` | `uint32_t` | `16` | Maximum simultaneous HTTP/WS connections (clamped to `[1, 128]`; excess clients receive HTTP 503). |
| `maxHandles` | `uint32_t` | `2048` | Bounded GC-safe `HandleTable` capacity (clamped to `[16, 2048]`, FIFO eviction). |
| `dispatchTimeoutMs` | `uint32_t` | `3000` | Timeout in milliseconds for `Dispatcher::RunSync` main-thread RPCs (`scenes.list`, `handles.list`, `object.inspect`, `object.setField`). |
| `allowWrites` | `bool` | `true` | Allows remote `object.setField` mutations; set `false` for read-only inspection. |

### `struct Status`

| Field | Type | Default | Description |
|---|---|---|---|
| `running` | `bool` | `false` | `true` while the server event loop is active. |
| `bindAddress` | `std::string` | `{}` | Configured bind address. |
| `boundPort` | `uint16_t` | `0` | Actual bound TCP port (useful when `Options::port == 0`). |
| `authRequired` | `bool` | `false` | `true` when Bearer / `?token=` authentication is enforced. |
| `activeClients` | `uint32_t` | `0` | Currently connected HTTP + WebSocket client sockets. |
| `wsClients` | `uint32_t` | `0` | Currently upgraded WebSocket clients. |
| `activeHandles` | `uint32_t` | `0` | Live weak GC handles currently held in `HandleTable`. |
| `requestsServed` | `uint64_t` | `0` | Total HTTP requests and WebSocket RPC frames processed since `Start()`. |

### Functions

| Function | Signature | Description |
|---|---|---|
| `Start` | `[[nodiscard]] bool Start(const Options& options = {});` | Starts the background non-blocking server thread, subscribes to `Sx::Log`, and registers `Stop()` in `CacheRegistry`. Returns `true` if already running or started cleanly. |
| `Stop` | `void Stop() noexcept;` | Unregisters log sink, stops and joins worker thread, closes sockets, clears `HandleTable`, and cleans up Winsock on Windows. |
| `IsRunning` | `[[nodiscard]] bool IsRunning() noexcept;` | Lock-free running check. |
| `BoundPort` | `[[nodiscard]] uint16_t BoundPort() noexcept;` | Returns the OS-bound TCP port (`0` when stopped). |
| `AuthToken` | `[[nodiscard]] std::string AuthToken();` | Returns active auth token (including auto-generated token when bound to non-loopback). |
| `EndpointUrl` | `[[nodiscard]] std::string EndpointUrl();` | Returns `"http://<host>:<port>"` (brackets IPv6 addresses like `"http://[::1]:9229"` and maps `"0.0.0.0"` / `"::"` to loopback), or empty when stopped. |
| `GetStatus` | `[[nodiscard]] Status GetStatus();` | Returns a thread-safe snapshot of server metrics. |
| `RegisterObject` | `[[nodiscard]] std::string RegisterObject(Il2CppObject* obj);` | Registers `obj` in the weak `HandleTable` (deduplicating live entries) and returns its opaque ID (`"h_1"`, `"h_2"`, ...). Returns empty if server is stopped or `obj == nullptr`. |
| `BroadcastEvent` | `void BroadcastEvent(std::string_view eventName, std::string_view jsonPayload);` | Enqueues a JSON-RPC 2.0 WebSocket notification `{"jsonrpc":"2.0","method":"event.<eventName>","params":<jsonPayload>}` to all connected WS clients (bounded queue of 256 events; no-op when `wsClients == 0`). |

---

## HTTP, WebSocket & JSON-RPC 2.0 Protocol Reference

### HTTP Routes

| Route | Method | Description |
|---|---|---|
| `/` or `/index.html` | `GET` | Serves the self-contained ~14 KB **SxExplorer** single-page web app (zero CDN dependencies): Overview & Hooks, Class & Query Explorer, Live Logs, and Dump Download tabs. |
| `/rpc` | `POST` | JSON-RPC 2.0 endpoint supporting single requests, batch arrays, and notifications (`Content-Type: application/json`, up to 2 MiB body). |
| `/dump` | `GET` | Streams a live runtime dump with `?mode=advanced\|normal\|json` (default `advanced`), optional `&image=<substr>`, and optional `&module=<name>`. Uses 64 KiB chunked streaming and deletes its temporary file cleanly upon completion. |
| `/ws` | `GET` | RFC 6455 WebSocket upgrade (`Upgrade: websocket`, `Sec-WebSocket-Key`). Accepts JSON-RPC 2.0 requests over text frames and pushes `event.log` plus custom `BroadcastEvent` notifications. |
| `*` | `OPTIONS` | CORS preflight (`204 No Content`, allows `GET, POST, OPTIONS`, headers `Content-Type, Authorization`). |

### All 13 Supported JSON-RPC 2.0 Methods

| Method | Parameters (`params` object) | Response Highlights | Thread Context |
|---|---|---|---|
| `ping` | *(none)* | `{ pong: true, uptimeMs, timestampMs }` | Server thread |
| `info` | *(none)* | Platform, arch, `pointerSize`, `initialized`, `moduleBase`, `layoutSummary`, `mainThreadAttached`, feature toggles, and `devBridge` status | Server thread |
| `logs.recent` | `limit?` (uint), `minLevel?` (`trace`\|`debug`\|`info`\|`warn`\|`error`) | `{ entries: [{ timestampMs, level, tag, message }] }` from `Sx::Log::GetRecentLogs()` | Server thread |
| `hooks.list` | *(none)* | `{ backend, hooks: [{ name, target, detour, original, enabled }] }` | Server thread |
| `hooks.telemetry` | *(none)* | `{ backend, maxHooks, activeHooks, activeHwHooks, maxHwHooks, exceptionsHandled, strayBreakpoints, foreignBreakpoints, handlerBusyMs }` | Server thread |
| `images.list` | *(none)* | `{ images: [{ name, fileName, classCount }] }` | `ThreadGuard` |
| `classes.search` | `query?` (or `q`), `image?`, `namespace?`, `pattern?`, `limit?` (default 100, max 500), `offset?` | `{ total, returned, classes: [...] }` | `ThreadGuard` |
| `class.inspect` | `fullName` or `name`, optional `image`, `namespace` | Full class metadata, interfaces, fields (with offsets & canonical patterns), methods (with RVAs, VAs, params & patterns), properties, events, AND auto-generated `mirrorCode` (`Sx::Mirror` C++20 snippet!) | `ThreadGuard` |
| `query.run` | `image?`, `namespace?`, `name?`, `inherits?`, `implements?`, `fieldPattern?`, `fieldTypes?` (array or CSV), `fieldCount?` / `fieldCountMin?` / `fieldCountMax?`, `methodName?`, `methodPattern?`, `methodReturn?`, `isEnum?`, `isValueType?`, `isInterface?`, `isAbstract?`, `limit?` (default 50, max 200) | Executes live `Sx::ClassQuery`, returning `{ count, matches, mirrorCode }` | `ThreadGuard` |
| `scenes.list` | *(none)* | Enumerates up to 64 loaded Unity scenes and up to 256 root `GameObject`s per scene, issuing opaque `"h_*"` handles for each root | `RunOnUnityOrAttached` |
| `handles.list` | *(none)* | `{ handles: [{ handle, class, alive: true }] }` for all live weak entries in `HandleTable` | `RunOnUnityOrAttached` |
| `object.inspect` | `handle` (required, e.g. `"h_1"`), `maxDepth?` (1–6, default 2), `includeStatic?` (bool), `includeInherited?` (bool, default `true`) | `{ handle, class, dumpText, fields: [...] }` with `editable` flags and newly issued `childHandle` IDs for nested reference fields | `RunOnUnityOrAttached` |
| `object.setField` | `handle` (required), `field` (required), `value` (required), `static?` (optional bool check) | Type-checked mutation of primitives, enums, strings, or assignable opaque `"h_*"` reference handles (using `GcWriteField` write barriers!). Fails with `-32003` if `allowWrites == false`. | `RunOnUnityOrAttached` |

### JSON-RPC Error Codes

| Code | Meaning |
|---|---|
| `-32700` | JSON parse error |
| `-32600` | Invalid Request (missing `method` or empty batch) |
| `-32601` | Method not found |
| `-32602` | Invalid params / type mismatch / missing class or field / read-only field |
| `-32603` | Internal unhandled exception |
| `-32001` | SxIL2CPP runtime not initialized |
| `-32002` | Invalid or expired opaque object handle |
| `-32003` | Writes disabled (`Options::allowWrites == false`) |
| `-32004` | Unity main-thread dispatch timed out |

---

## Real-World C++20 & Mobile Workflow Example

```cpp
#include "./SxIL2CPP_v2/include.h"

void StartDevTools() {
#if SX_ENABLE_DEVBRIDGE
    Sx::DevBridge::Options opts{};
    opts.bindAddress       = "127.0.0.1"; // Forward via adb forward or iproxy
    opts.port              = 9229;
    opts.authToken         = "local-dev-token";
    opts.allowWrites       = true;
    opts.dispatchTimeoutMs = 3000;

    if (Sx::DevBridge::Start(opts)) {
        SX_LOG_INFO("Boot", "DevBridge UI ready at %s", Sx::DevBridge::EndpointUrl().c_str());
    }
#endif
}

void ExposeLocalPlayerToExplorer(Sx::Object localPlayer) {
#if SX_ENABLE_DEVBRIDGE
    if (localPlayer.Valid()) {
        std::string h = Sx::DevBridge::RegisterObject(localPlayer.Raw());
        Sx::DevBridge::BroadcastEvent("localPlayerReady",
            std::string("{\"handle\":\"") + h + "\"}");
    }
#endif
}
```

```bash
# Android USB forwarding
adb forward tcp:9229 tcp:9229
# iOS USB forwarding (libimobiledevice)
iproxy 9229 9229

# Open http://127.0.0.1:9229 in a browser, OR connect via CLI:
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Main-Thread Dispatch Requires `Lifecycle::Start()` or `Dispatcher::Tick()`**
> If `Dispatcher::HasMainThread()` is `true` (for example after `Dispatcher::AttachMainThread()`), `scenes.list`, `handles.list`, `object.inspect`, and `object.setField` block up to `dispatchTimeoutMs` waiting for the Unity main thread to drain the queue. Always pair `DevBridge` with [Unity::Lifecycle::Start()](../05%20-%20Unity%20Engine/Lifecycle.md) (which auto-pumps `Dispatcher::Tick()` every frame with 0 HW hook slots!).

> [!TIP]
> **Use `allowWrites = false` When Inspecting Sensitive Live State**
> Setting `opts.allowWrites = false` disables `object.setField` server-side and marks all fields `editable: false` in the Web UI while keeping full browsing, querying, and dumping enabled.

---

## Cross-References (XRefs)

- **CLI Client:** [Offline CLI (sx_cli)](Offline%20CLI%20%28sx_cli%29.md) (`connect` subcommand)
- **Internal Dependencies:** [ObjectInspector](ObjectInspector.md) · [Dumper Pipeline](Dumper%20Pipeline.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) · [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
- **Recipes:** [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
