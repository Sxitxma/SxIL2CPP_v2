#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_ANDROID
    #include <android/log.h>
#endif

namespace Sx::Log {

namespace {

constexpr size_t kMaxSinks       = 8;
constexpr size_t kRingCapacity   = 64;
constexpr size_t kRingTagCap     = 64;
constexpr size_t kRingMessageCap = 512;

struct SinkSlot {
    uint32_t token    = 0;
    SinkFn   fn       = nullptr;
    void*    userData = nullptr;
};

struct RingSlot {
    uint64_t timestampMs = 0;
    Level    level       = Level::Info;
    uint16_t tagLen      = 0;
    uint16_t msgLen      = 0;
    char     tag[kRingTagCap]{};
    char     message[kRingMessageCap]{};
};

std::atomic<uint8_t> g_level{static_cast<uint8_t>(Level::Info)};

std::mutex g_sinkMutex;
SinkSlot   g_primarySink{};
SinkSlot   g_sinks[kMaxSinks]{};
uint32_t   g_nextToken = 0;

std::mutex g_ringMutex;
RingSlot   g_ring[kRingCapacity]{};
size_t     g_ringHead  = 0;
size_t     g_ringCount = 0;

uint64_t NowMs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

[[maybe_unused]] const char* LevelToString(Level level) noexcept {
    switch (level) {
        case Level::Trace: return "TRACE";
        case Level::Debug: return "DEBUG";
        case Level::Info:  return "INFO";
        case Level::Warn:  return "WARN";
        case Level::Error: return "ERROR";
        default:           return "OFF";
    }
}

void RecordRingEntry(Level level, std::string_view tag, std::string_view message) noexcept {
    std::lock_guard lock(g_ringMutex);
    RingSlot& slot = g_ring[g_ringHead];
    slot.timestampMs = NowMs();
    slot.level = level;

    const size_t tLen = (tag.size() < kRingTagCap) ? tag.size() : kRingTagCap;
    if (tLen > 0 && tag.data()) {
        std::memcpy(slot.tag, tag.data(), tLen);
    }
    slot.tagLen = static_cast<uint16_t>(tLen);

    const size_t mLen = (message.size() < kRingMessageCap) ? message.size() : kRingMessageCap;
    if (mLen > 0 && message.data()) {
        std::memcpy(slot.message, message.data(), mLen);
    }
    slot.msgLen = static_cast<uint16_t>(mLen);

    g_ringHead = (g_ringHead + 1) % kRingCapacity;
    if (g_ringCount < kRingCapacity) {
        ++g_ringCount;
    }
}

void DefaultSink(Level level, std::string_view tag, std::string_view message) noexcept {
#if SX_PLATFORM_ANDROID
    int prio = ANDROID_LOG_INFO;
    switch (level) {
        case Level::Trace: prio = ANDROID_LOG_VERBOSE; break;
        case Level::Debug: prio = ANDROID_LOG_DEBUG; break;
        case Level::Info:  prio = ANDROID_LOG_INFO; break;
        case Level::Warn:  prio = ANDROID_LOG_WARN; break;
        case Level::Error: prio = ANDROID_LOG_ERROR; break;
        default:           return;
    }

    char tagBuf[64];
    const size_t tagLen = (tag.size() < sizeof(tagBuf) - 1) ? tag.size() : (sizeof(tagBuf) - 1);
    if (tagLen > 0 && tag.data()) {
        std::memcpy(tagBuf, tag.data(), tagLen);
    }
    tagBuf[tagLen] = '\0';

    if (message.empty() || !message.data()) {
        __android_log_write(prio, tagBuf, "");
        return;
    }

    constexpr size_t kChunkMax = 1023;
    char chunkBuf[kChunkMax + 1];
    size_t offset = 0;
    while (offset < message.size()) {
        const size_t rem = message.size() - offset;
        const size_t chunk = (rem < kChunkMax) ? rem : kChunkMax;
        std::memcpy(chunkBuf, message.data() + offset, chunk);
        chunkBuf[chunk] = '\0';
        __android_log_write(prio, tagBuf, chunkBuf);
        offset += chunk;
    }
#else
    char stackBuf[2048];
    const int tagLen = static_cast<int>((tag.size() < sizeof(stackBuf)) ? tag.size() : sizeof(stackBuf));
    const int msgLen = static_cast<int>((message.size() < sizeof(stackBuf)) ? message.size() : sizeof(stackBuf));
    const int n = std::snprintf(
        stackBuf, sizeof(stackBuf), "[SxIL2CPP][%s][%.*s] %.*s\n",
        LevelToString(level),
        tagLen, tag.data() ? tag.data() : "",
        msgLen, message.data() ? message.data() : "");

    if (n > 0) {
        if (static_cast<size_t>(n) >= sizeof(stackBuf)) {
            stackBuf[sizeof(stackBuf) - 2] = '\n';
            stackBuf[sizeof(stackBuf) - 1] = '\0';
        }
#if SX_PLATFORM_WINDOWS
        ::OutputDebugStringA(stackBuf);
#endif
        std::fputs(stackBuf, stderr);
    }
#endif
}

} // namespace

void SetLevel(Level level) noexcept {
    g_level.store(static_cast<uint8_t>(level), std::memory_order_release);
}

Level GetLevel() noexcept {
    return static_cast<Level>(g_level.load(std::memory_order_acquire));
}

void SetSink(SinkFn sink, void* userData) noexcept {
    std::lock_guard lock(g_sinkMutex);
    g_primarySink.fn = sink;
    g_primarySink.userData = sink ? userData : nullptr;
}

uint32_t AddSink(SinkFn sink, void* userData) noexcept {
    if (!sink) return 0;
    std::lock_guard lock(g_sinkMutex);
    for (size_t i = 0; i < kMaxSinks; ++i) {
        if (g_sinks[i].fn == nullptr) {
            uint32_t tok = ++g_nextToken;
            if (tok == 0) {
                tok = ++g_nextToken;
            }
            g_sinks[i] = SinkSlot{tok, sink, userData};
            return tok;
        }
    }
    return 0;
}

bool RemoveSink(uint32_t token) noexcept {
    if (token == 0) return false;
    std::lock_guard lock(g_sinkMutex);
    for (size_t i = 0; i < kMaxSinks; ++i) {
        if (g_sinks[i].token == token && g_sinks[i].fn != nullptr) {
            g_sinks[i] = SinkSlot{};
            return true;
        }
    }
    return false;
}

std::vector<LogEntry> GetRecentLogs() {
    std::vector<LogEntry> out;
    std::lock_guard lock(g_ringMutex);
    if (g_ringCount == 0) return out;

    out.reserve(g_ringCount);
    const size_t start = (g_ringCount == kRingCapacity) ? g_ringHead : 0;
    for (size_t i = 0; i < g_ringCount; ++i) {
        const RingSlot& slot = g_ring[(start + i) % kRingCapacity];
        LogEntry entry;
        entry.timestampMs = slot.timestampMs;
        entry.level = slot.level;
        entry.tag.assign(slot.tag, slot.tagLen);
        entry.message.assign(slot.message, slot.msgLen);
        out.push_back(std::move(entry));
    }
    return out;
}

void ClearRecentLogs() noexcept {
    std::lock_guard lock(g_ringMutex);
    g_ringHead = 0;
    g_ringCount = 0;
}

void Write(Level level, std::string_view tag, std::string_view message) noexcept {
#if !SX_ENABLE_LOGGING
    (void)level;
    (void)tag;
    (void)message;
    return;
#else
    const auto current = static_cast<Level>(g_level.load(std::memory_order_acquire));
    if (level < current || current == Level::Off || level == Level::Off) {
        return;
    }

    RecordRingEntry(level, tag, message);

    SinkSlot primary{};
    SinkSlot extra[kMaxSinks]{};
    size_t extraCount = 0;
    {
        std::lock_guard lock(g_sinkMutex);
        primary = g_primarySink;
        for (size_t i = 0; i < kMaxSinks; ++i) {
            if (g_sinks[i].fn != nullptr) {
                extra[extraCount++] = g_sinks[i];
            }
        }
    }

    auto invokeSinkSafe = [&](const SinkSlot& slot) noexcept {
        if (slot.fn == nullptr) return;
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            slot.fn(level, tag, message, slot.userData);
        } catch (...) {
        }
#else
        slot.fn(level, tag, message, slot.userData);
#endif
    };

    if (primary.fn != nullptr) {
        invokeSinkSafe(primary);
    } else {
        DefaultSink(level, tag, message);
    }

    for (size_t i = 0; i < extraCount; ++i) {
        invokeSinkSafe(extra[i]);
    }
#endif
}

void WriteFormatted(Level level, std::string_view tag, const char* fmt, ...) noexcept {
#if !SX_ENABLE_LOGGING
    (void)level;
    (void)tag;
    (void)fmt;
    return;
#else
    const auto current = static_cast<Level>(g_level.load(std::memory_order_acquire));
    if (level < current || current == Level::Off || level == Level::Off || !fmt) {
        return;
    }

    char stackBuf[2048];
    va_list args;
    va_start(args, fmt);
    const int needed = std::vsnprintf(stackBuf, sizeof(stackBuf), fmt, args);
    va_end(args);

    if (needed < 0) {
        return;
    }

    const size_t len = (static_cast<size_t>(needed) < sizeof(stackBuf))
        ? static_cast<size_t>(needed)
        : (sizeof(stackBuf) - 1);
    Write(level, tag, std::string_view(stackBuf, len));
#endif
}

} // namespace Sx::Log
