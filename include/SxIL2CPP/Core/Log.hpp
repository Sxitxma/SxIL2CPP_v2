#pragma once

#include "../Platform/Platform.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Sx::Log {

enum class Level : uint8_t {
    Trace = 0,
    Debug = 1,
    Info  = 2,
    Warn  = 3,
    Error = 4,
    Off   = 5,
};

struct LogEntry {
    uint64_t    timestampMs = 0;
    Level       level       = Level::Info;
    std::string tag;
    std::string message;
};

using SinkFn = void (*)(Level level, std::string_view tag, std::string_view message, void* userData);

void  SetLevel(Level level) noexcept;
[[nodiscard]] Level GetLevel() noexcept;

// Backwards-compatible primary sink override.
// Pass nullptr to restore the default platform sink.
void  SetSink(SinkFn sink, void* userData = nullptr) noexcept;

// Multi-sink registry (fixed-capacity, thread-safe, up to 8 additional concurrent sinks).
// Returns a non-zero token on success, or 0 if sink is null or registry is full.
[[nodiscard]] uint32_t AddSink(SinkFn sink, void* userData = nullptr) noexcept;
bool                   RemoveSink(uint32_t token) noexcept;

// Returns a chronological snapshot of up to the last 64 log entries.
[[nodiscard]] std::vector<LogEntry> GetRecentLogs();
void                                ClearRecentLogs() noexcept;

void  Write(Level level, std::string_view tag, std::string_view message) noexcept;
void  WriteFormatted(Level level, std::string_view tag, const char* fmt, ...) noexcept;

} // namespace Sx::Log

#if SX_ENABLE_LOGGING
    #if defined(_MSVC_TRADITIONAL) && _MSVC_TRADITIONAL
        #define SX_LOG_TRACE(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Trace, (tag), (fmt), __VA_ARGS__)
        #define SX_LOG_DEBUG(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Debug, (tag), (fmt), __VA_ARGS__)
        #define SX_LOG_INFO(tag, fmt, ...)  ::Sx::Log::WriteFormatted(::Sx::Log::Level::Info,  (tag), (fmt), __VA_ARGS__)
        #define SX_LOG_WARN(tag, fmt, ...)  ::Sx::Log::WriteFormatted(::Sx::Log::Level::Warn,  (tag), (fmt), __VA_ARGS__)
        #define SX_LOG_ERROR(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Error, (tag), (fmt), __VA_ARGS__)
    #else
        #define SX_LOG_TRACE(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Trace, (tag), (fmt) __VA_OPT__(,) __VA_ARGS__)
        #define SX_LOG_DEBUG(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Debug, (tag), (fmt) __VA_OPT__(,) __VA_ARGS__)
        #define SX_LOG_INFO(tag, fmt, ...)  ::Sx::Log::WriteFormatted(::Sx::Log::Level::Info,  (tag), (fmt) __VA_OPT__(,) __VA_ARGS__)
        #define SX_LOG_WARN(tag, fmt, ...)  ::Sx::Log::WriteFormatted(::Sx::Log::Level::Warn,  (tag), (fmt) __VA_OPT__(,) __VA_ARGS__)
        #define SX_LOG_ERROR(tag, fmt, ...) ::Sx::Log::WriteFormatted(::Sx::Log::Level::Error, (tag), (fmt) __VA_OPT__(,) __VA_ARGS__)
    #endif
#else
    #define SX_LOG_TRACE(tag, fmt, ...) ((void)0)
    #define SX_LOG_DEBUG(tag, fmt, ...) ((void)0)
    #define SX_LOG_INFO(tag, fmt, ...)  ((void)0)
    #define SX_LOG_WARN(tag, fmt, ...)  ((void)0)
    #define SX_LOG_ERROR(tag, fmt, ...) ((void)0)
#endif
