#pragma once

#include "../Core/Types.hpp"
#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#ifndef SX_ENABLE_TRACER
    #define SX_ENABLE_TRACER 0
#endif

namespace Sx {
class Class;
class Method;
} // namespace Sx

namespace Sx::Tracer {

// -----------------------------------------------------------------------------
// TraceFilter: Method selection and event ring-buffer cap for TraceClass()
// -----------------------------------------------------------------------------
struct TraceFilter {
    std::string_view namePrefix    = {};
    std::string_view nameContains  = {};
    bool             includeStatic = true;
    size_t           maxEvents     = 65536u;
};

// -----------------------------------------------------------------------------
// TraceEvent: Single traced managed invocation record
// -----------------------------------------------------------------------------
struct TraceEvent {
    const MethodInfo* method      = nullptr;
    uint64_t          timestampNs = 0u;
    uint64_t          durationNs  = 0u;
    uint32_t          threadId    = 0u;
    uintptr_t         callerVa    = 0u;
};

// -----------------------------------------------------------------------------
// MethodProfileStat: Per-method aggregated latency & call-count statistics
// -----------------------------------------------------------------------------
struct MethodProfileStat {
    const MethodInfo* method    = nullptr;
    uint64_t          callCount = 0u;
    uint64_t          totalNs   = 0u;
    uint64_t          maxNs     = 0u;
};

#if defined(SX_ENABLE_TRACER) && SX_ENABLE_TRACER

// Hook MethodInfo::invoker_method with a zero-ASM, zero-HW-slot static
// dispatcher. Works across Unity <2021.2, 2021.2+, and Unity 2022.2+/Unity 6
// without patching executable .text pages or consuming Titanox HW slots.
[[nodiscard]] bool TraceMethod(const Sx::Method& method);
[[nodiscard]] bool TraceMethod(const MethodInfo* method);

// Restore a previously traced method's original invoker_method pointer.
bool UntraceMethod(const Sx::Method& method) noexcept;
bool UntraceMethod(const MethodInfo* method) noexcept;

// Trace all matching non-abstract, non-generic-definition methods on `klass`.
// Returns the number of methods actively traced.
size_t TraceClass(const Sx::Class& klass, const TraceFilter& filter = {});
size_t TraceClass(Il2CppClass* klass, const TraceFilter& filter = {});

// Restore all hooked invoker_method pointers (preserves recorded events/stats
// for post-stop inspection and Perfetto JSON export). Automatically registered
// with CacheRegistry for cleanup on Sx::Shutdown().
void StopAll() noexcept;

// Discard all recorded TraceEvents and accumulated MethodProfileStats.
void Clear() noexcept;

// Configure the bounded TraceEvent ring-buffer capacity.
void SetMaxEvents(size_t maxEvents) noexcept;

// Query tracing state
[[nodiscard]] bool   IsTracing(const Sx::Method& method) noexcept;
[[nodiscard]] bool   IsTracing(const MethodInfo* method) noexcept;
[[nodiscard]] size_t TracedMethodCount() noexcept;

// Snapshot recorded events & aggregated per-method profile statistics.
[[nodiscard]] std::vector<TraceEvent>        GetEvents();
[[nodiscard]] std::vector<MethodProfileStat> GetStats();
[[nodiscard]] std::vector<MethodProfileStat> GetTopMethods(size_t limit = 32u);

// Format or export recorded TraceEvents in Chrome Tracing / Perfetto UI JSON format.
[[nodiscard]] std::string FormatPerfettoJson();
[[nodiscard]] bool        ExportPerfettoJson(std::string_view outputPath);

#else

[[nodiscard]] inline bool   TraceMethod(const Sx::Method&) noexcept { return false; }
[[nodiscard]] inline bool   TraceMethod(const MethodInfo*) noexcept { return false; }
inline bool                 UntraceMethod(const Sx::Method&) noexcept { return false; }
inline bool                 UntraceMethod(const MethodInfo*) noexcept { return false; }
inline size_t               TraceClass(const Sx::Class&, const TraceFilter& = {}) noexcept { return 0u; }
inline size_t               TraceClass(Il2CppClass*, const TraceFilter& = {}) noexcept { return 0u; }
inline void                 StopAll() noexcept {}
inline void                 Clear() noexcept {}
inline void                 SetMaxEvents(size_t) noexcept {}
[[nodiscard]] inline bool   IsTracing(const Sx::Method&) noexcept { return false; }
[[nodiscard]] inline bool   IsTracing(const MethodInfo*) noexcept { return false; }
[[nodiscard]] inline size_t TracedMethodCount() noexcept { return 0u; }
[[nodiscard]] inline std::vector<TraceEvent>        GetEvents() { return {}; }
[[nodiscard]] inline std::vector<MethodProfileStat> GetStats() { return {}; }
[[nodiscard]] inline std::vector<MethodProfileStat> GetTopMethods(size_t = 32u) { return {}; }
[[nodiscard]] inline std::string FormatPerfettoJson() { return {}; }
[[nodiscard]] inline bool        ExportPerfettoJson(std::string_view) noexcept { return false; }

#endif

} // namespace Sx::Tracer
