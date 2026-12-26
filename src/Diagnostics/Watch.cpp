#include "../../include/SxIL2CPP/Diagnostics/Watch.hpp"

#if defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Core/ThreadGuard.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cinttypes>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
    #include <TlHelp32.h>
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <cerrno>
    #include <fcntl.h>
    #include <poll.h>
    #include <signal.h>
    #include <sys/mman.h>
    #include <ucontext.h>
    #include <unistd.h>
#elif SX_PLATFORM_IOS
    #if SX_ARCH_ARM64
        #include <mach/arm/exception.h>
        #include <mach/arm/thread_status.h>
    #endif
    #if defined(__has_feature)
        #if __has_feature(ptrauth_calls)
            #include <ptrauth.h>
            #define SX_WATCH_HAS_PTRAUTH 1
        #endif
    #endif
    #ifndef SX_WATCH_HAS_PTRAUTH
        #define SX_WATCH_HAS_PTRAUTH 0
    #endif
    #include <mach/mach.h>
    #include <pthread.h>
    #include <sys/sysctl.h>
#endif

#if defined(__cpp_lib_to_chars) && (__cpp_lib_to_chars >= 201611L) && \
    (!defined(__APPLE__) || \
     (defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED >= 160300) || \
     (defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 130300))
    #define SX_WATCH_HAS_FLOAT_TO_CHARS 1
#else
    #define SX_WATCH_HAS_FLOAT_TO_CHARS 0
#endif

namespace Sx::Watch {

namespace {

constexpr std::string_view kLogTag                  = "Watch";
constexpr size_t           kMaxStringPreviewLen     = 256u;
constexpr size_t           kMaxStructFormatBytes    = 64u;
constexpr size_t           kMaxStructSnapshotBytes  = 4096u;
constexpr int              kMaxHierarchyDepth       = 32;
constexpr size_t           kMinClassReadSpan        = 32u * sizeof(void*);

uint64_t NowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

bool IsPlausibleWatchClassPtr(const void* klass) noexcept {
    if (klass == nullptr) return false;
    const uintptr_t addr = reinterpret_cast<uintptr_t>(klass);
    if ((addr & (alignof(void*) - 1u)) != 0u) return false;
    return Platform::SafeMem::IsReadable(klass, kMinClassReadSpan);
}

bool ReadWatchCStringSafe(const char* src, char* out, size_t cap, size_t& outLen) noexcept {
    outLen = 0u;
    if (!out || cap == 0u) return false;
    out[0] = '\0';
    if (!src) return false;
    const size_t maxChars = cap - 1u;
    size_t       pos      = 0u;
    while (pos < maxChars) {
        constexpr size_t kStep = 32u;
        char             chunk[kStep]{};
        const size_t     rem  = maxChars - pos;
        const size_t     tryN = (rem < kStep) ? rem : kStep;
        if (Platform::SafeMem::ReadNoFault(src + pos, chunk, tryN)) {
            for (size_t i = 0u; i < tryN; ++i) {
                if (chunk[i] == '\0') {
                    out[pos] = '\0';
                    outLen   = pos;
                    return true;
                }
                out[pos++] = chunk[i];
            }
        } else {
            char ch = '\0';
            if (!Platform::SafeMem::ReadNoFault(src + pos, &ch, 1u)) {
                if (pos == 0u) {
                    out[0] = '\0';
                    return false;
                }
                break;
            }
            if (ch == '\0') {
                out[pos] = '\0';
                outLen   = pos;
                return true;
            }
            out[pos++] = ch;
        }
    }
    out[pos] = '\0';
    outLen   = pos;
    return true;
}

// -----------------------------------------------------------------------------
// Zero-Alloc / Zero-.cctor SafeMem Field Snapshot Formatter
// -----------------------------------------------------------------------------
struct FieldValueSnapshot {
    FieldInfo*           field  = nullptr;
    size_t               offset = 0u;
    std::vector<uint8_t> rawBytes;
    std::string          formatted;
    bool                 isString = false;
    bool                 readable = false;
};

void AppendHexPtr(std::string& out, uintptr_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%" PRIxPTR, v);
    out.append(buf);
}

void AppendFloatLocaleIndependent(std::string& out, double value, bool isFloat32) {
    char buf[64]{};
#if SX_WATCH_HAS_FLOAT_TO_CHARS
    const std::to_chars_result res = isFloat32
                                         ? std::to_chars(buf, buf + sizeof(buf), static_cast<float>(value))
                                         : std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc{}) {
        out.append(buf, static_cast<size_t>(res.ptr - buf));
        return;
    }
#else
    (void)isFloat32;
#endif
    const int n = std::snprintf(buf, sizeof(buf), "%.6g", value);
    if (n > 0) {
        const size_t len = (static_cast<size_t>(n) < sizeof(buf)) ? static_cast<size_t>(n) : (sizeof(buf) - 1u);
        for (size_t i = 0u; i < len; ++i) {
            if (buf[i] == ',') buf[i] = '.';
        }
        out.append(buf, len);
    }
}

void AppendEscapedUtf16Safe(std::string& out, const Il2CppChar* chars, size_t count, bool truncated) {
    out.push_back('"');
    for (size_t i = 0u; i < count; ++i) {
        const uint32_t u = static_cast<uint32_t>(chars[i]);
        if (u >= 0xD800u && u <= 0xDBFFu && (i + 1u) < count) {
            const uint32_t lo = static_cast<uint32_t>(chars[i + 1u]);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                const uint32_t cp = 0x10000u + (((u - 0xD800u) << 10u) | (lo - 0xDC00u));
                out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                ++i;
                continue;
            }
        }
        switch (u) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (u < 0x20u || u == 0x7Fu || (u >= 0xD800u && u <= 0xDFFFu)) {
                    char esc[12];
                    std::snprintf(esc, sizeof(esc), "\\u%04X", u);
                    out.append(esc);
                } else if (u < 0x80u) {
                    out.push_back(static_cast<char>(u));
                } else if (u < 0x800u) {
                    out.push_back(static_cast<char>(0xC0u | (u >> 6u)));
                    out.push_back(static_cast<char>(0x80u | (u & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (u >> 12u)));
                    out.push_back(static_cast<char>(0x80u | ((u >> 6u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (u & 0x3Fu)));
                }
                break;
        }
    }
    if (truncated) {
        out.append("...");
    }
    out.push_back('"');
}

size_t PrimitiveByteSize(TypeEnum kind) noexcept {
    switch (kind) {
        case TypeEnum::Boolean:
        case TypeEnum::I1:
        case TypeEnum::U1:    return 1u;
        case TypeEnum::Char:
        case TypeEnum::I2:
        case TypeEnum::U2:    return 2u;
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::R4:    return 4u;
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R8:    return 8u;
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr: return sizeof(void*);
        default:              return 0u;
    }
}

void FormatPrimitiveBytes(std::string& out, TypeEnum kind, const uint8_t* raw) {
    char buf[64]{};
    switch (kind) {
        case TypeEnum::Boolean:
            out.append(raw[0] != 0u ? "true" : "false");
            return;
        case TypeEnum::Char: {
            uint16_t ch = 0u;
            std::memcpy(&ch, raw, sizeof(ch));
            if (ch >= 0x20u && ch < 0x7Fu) {
                std::snprintf(buf, sizeof(buf), "'%c'", static_cast<char>(ch));
            } else {
                std::snprintf(buf, sizeof(buf), "'\\u%04X'", static_cast<unsigned int>(ch));
            }
            out.append(buf);
            return;
        }
        case TypeEnum::I1: {
            int8_t v = 0;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRId8, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U1:
            std::snprintf(buf, sizeof(buf), "%" PRIu8, raw[0]);
            out.append(buf);
            return;
        case TypeEnum::I2: {
            int16_t v = 0;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRId16, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U2: {
            uint16_t v = 0u;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRIu16, v);
            out.append(buf);
            return;
        }
        case TypeEnum::I4: {
            int32_t v = 0;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRId32, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U4: {
            uint32_t v = 0u;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRIu32, v);
            out.append(buf);
            return;
        }
        case TypeEnum::I8: {
            int64_t v = 0;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRId64, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U8: {
            uint64_t v = 0u;
            std::memcpy(&v, raw, sizeof(v));
            std::snprintf(buf, sizeof(buf), "%" PRIu64, v);
            out.append(buf);
            return;
        }
        case TypeEnum::R4: {
            float v = 0.0f;
            std::memcpy(&v, raw, sizeof(v));
            AppendFloatLocaleIndependent(out, static_cast<double>(v), true);
            return;
        }
        case TypeEnum::R8: {
            double v = 0.0;
            std::memcpy(&v, raw, sizeof(v));
            AppendFloatLocaleIndependent(out, v, false);
            return;
        }
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr: {
            uintptr_t p = 0u;
            std::memcpy(&p, raw, sizeof(p));
            AppendHexPtr(out, p);
            return;
        }
        default:
            out.append("<unsupported>");
            return;
    }
}

void ReadStringFieldSafe(const uint8_t* fieldAddr, FieldValueSnapshot& snap) {
    snap.isString = true;
    Il2CppString* strPtr = nullptr;
    if (!Platform::SafeMem::ReadNoFault(fieldAddr, strPtr)) {
        snap.readable  = false;
        snap.formatted = "<unreadable>";
        return;
    }

    snap.readable = true;
    snap.rawBytes.resize(sizeof(strPtr));
    std::memcpy(snap.rawBytes.data(), &strPtr, sizeof(strPtr));

    if (strPtr == nullptr) {
        snap.formatted = "null";
        return;
    }

    const RuntimeLayout& layout  = Layout();
    const auto*          strBase = reinterpret_cast<const uint8_t*>(strPtr);

    int32_t len = 0;
    if (!Platform::SafeMem::ReadNoFault(strBase + layout.stringLengthOffset, len) ||
        len < 0 || len > 10000000) {
        snap.formatted = "<string @ ";
        AppendHexPtr(snap.formatted, reinterpret_cast<uintptr_t>(strPtr));
        snap.formatted.push_back('>');
        return;
    }

    if (len == 0) {
        snap.formatted = "\"\"";
        return;
    }

    const size_t toRead    = (static_cast<size_t>(len) < kMaxStringPreviewLen)
                                 ? static_cast<size_t>(len)
                                 : kMaxStringPreviewLen;
    const bool   truncated = static_cast<size_t>(len) > toRead;

    Il2CppChar chars[kMaxStringPreviewLen]{};
    if (!Platform::SafeMem::ReadNoFault(strBase + layout.stringCharsOffset,
                                        chars,
                                        toRead * sizeof(Il2CppChar))) {
        snap.formatted = "<string @ ";
        AppendHexPtr(snap.formatted, reinterpret_cast<uintptr_t>(strPtr));
        snap.formatted.push_back('>');
        return;
    }

    AppendEscapedUtf16Safe(snap.formatted, chars, toRead, truncated);
}

FieldValueSnapshot ReadFieldSnapshotSafe(const Exports& ex,
                                         Il2CppObject*  obj,
                                         FieldInfo*     field) {
    FieldValueSnapshot snap{};
    snap.field = field;
    if (obj == nullptr || field == nullptr) {
        return snap;
    }

    const size_t offset = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(field) : 0u;
    snap.offset         = offset;

    const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(field) : nullptr;
    if (fType == nullptr || !ex.il2cpp_type_get_type) {
        snap.formatted = "<unknown-type>";
        return snap;
    }

    const auto*    fieldAddr = reinterpret_cast<const uint8_t*>(obj) + offset;
    const TypeEnum kind      = static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF);

    const size_t primSize = PrimitiveByteSize(kind);
    if (primSize > 0u) {
        uint8_t buf[16]{};
        if (!Platform::SafeMem::ReadNoFault(fieldAddr, buf, primSize)) {
            snap.formatted = "<unreadable>";
            return snap;
        }
        snap.readable = true;
        snap.rawBytes.assign(buf, buf + primSize);
        FormatPrimitiveBytes(snap.formatted, kind, buf);
        return snap;
    }

    if (kind == TypeEnum::String) {
        ReadStringFieldSafe(fieldAddr, snap);
        return snap;
    }

    if (kind == TypeEnum::ValueType || kind == TypeEnum::Enum || kind == TypeEnum::GenericInst) {
        Il2CppClass* valClass = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
        if (valClass != nullptr && ex.il2cpp_class_is_valuetype && ex.il2cpp_class_is_valuetype(valClass)) {
            if (ex.il2cpp_class_is_enum && ex.il2cpp_class_is_enum(valClass)) {
                TypeEnum baseKind = TypeEnum::I4;
                if (ex.il2cpp_class_enum_basetype) {
                    if (const Il2CppType* bt = ex.il2cpp_class_enum_basetype(valClass)) {
                        baseKind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(bt) & 0xFF);
                    }
                }
                const size_t bsz = PrimitiveByteSize(baseKind);
                const size_t rsz = (bsz > 0u) ? bsz : 4u;
                uint8_t buf[16]{};
                if (!Platform::SafeMem::ReadNoFault(fieldAddr, buf, rsz)) {
                    snap.formatted = "<unreadable>";
                    return snap;
                }
                snap.readable = true;
                snap.rawBytes.assign(buf, buf + rsz);
                const char* eName = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(valClass) : nullptr;
                char        eBuf[128]{};
                size_t      eLen = 0u;
                snap.formatted = (ReadWatchCStringSafe(eName, eBuf, sizeof(eBuf), eLen) && eLen > 0u)
                                     ? std::string(eBuf, eLen)
                                     : std::string("Enum");
                snap.formatted.push_back('(');
                FormatPrimitiveBytes(snap.formatted, (bsz > 0u) ? baseKind : TypeEnum::I4, buf);
                snap.formatted.push_back(')');
                return snap;
            }

            // Blittable / arbitrary value-type struct (captures up to 4 KB for diffing,
            // formats first 64 bytes in human-readable preview so >64B mutations are never missed).
            int32_t valSize = 0;
            if (ex.il2cpp_class_value_size) {
                uint32_t align = 0u;
                valSize = ex.il2cpp_class_value_size(valClass, &align);
            }
            if (valSize <= 0 && ex.il2cpp_class_instance_size) {
                const int32_t instSize = ex.il2cpp_class_instance_size(valClass);
                const int32_t hdr      = static_cast<int32_t>(Layout().objectHeaderSize);
                if (instSize > hdr) {
                    valSize = instSize - hdr;
                }
            }
            const size_t readSize = (valSize > 0)
                                        ? (std::min)(static_cast<size_t>(valSize), kMaxStructSnapshotBytes)
                                        : 16u;

            uint8_t stackBuf[kMaxStructFormatBytes]{};
            if (readSize <= sizeof(stackBuf)) {
                if (!Platform::SafeMem::ReadNoFault(fieldAddr, stackBuf, readSize)) {
                    snap.formatted = "<unreadable>";
                    return snap;
                }
                snap.rawBytes.assign(stackBuf, stackBuf + readSize);
            } else {
                snap.rawBytes.resize(readSize);
                if (!Platform::SafeMem::ReadNoFault(fieldAddr, snap.rawBytes.data(), readSize)) {
                    snap.rawBytes.clear();
                    snap.formatted = "<unreadable>";
                    return snap;
                }
            }
            snap.readable = true;

            const char* sName = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(valClass) : nullptr;
            char        sBuf[128]{};
            size_t      sLen = 0u;
            snap.formatted = (ReadWatchCStringSafe(sName, sBuf, sizeof(sBuf), sLen) && sLen > 0u)
                                 ? std::string(sBuf, sLen)
                                 : std::string("struct");
            snap.formatted.append("{ ");
            const size_t fmtBytes = (std::min)(readSize, kMaxStructFormatBytes);
            for (size_t i = 0u; i < fmtBytes; ++i) {
                if (i > 0u) snap.formatted.push_back(' ');
                char hx[4];
                std::snprintf(hx, sizeof(hx), "%02X", static_cast<unsigned int>(snap.rawBytes[i]));
                snap.formatted.append(hx);
            }
            if (readSize > fmtBytes) {
                snap.formatted.append(" ...");
            }
            snap.formatted.append(" }");
            return snap;
        }
    }

    // Reference type (Class, Object, SzArray, Array, reference GenericInst)
    void* refPtr = nullptr;
    if (!Platform::SafeMem::ReadNoFault(fieldAddr, refPtr)) {
        snap.formatted = "<unreadable>";
        return snap;
    }
    snap.readable = true;
    snap.rawBytes.resize(sizeof(refPtr));
    std::memcpy(snap.rawBytes.data(), &refPtr, sizeof(refPtr));

    if (refPtr == nullptr) {
        snap.formatted = "null";
    } else {
        Il2CppClass* refCls = nullptr;
        if (ex.il2cpp_object_get_class &&
            Platform::SafeMem::IsReadable(refPtr, Layout().objectHeaderSize)) {
            refCls = ex.il2cpp_object_get_class(static_cast<Il2CppObject*>(refPtr));
        }
        if (IsPlausibleWatchClassPtr(refCls) && ex.il2cpp_class_get_name) {
            const char* cn = ex.il2cpp_class_get_name(refCls);
            char        cnBuf[128]{};
            size_t      cnLen = 0u;
            if (ReadWatchCStringSafe(cn, cnBuf, sizeof(cnBuf), cnLen) && cnLen > 0u) {
                snap.formatted.append(cnBuf, cnLen);
                snap.formatted.append(" @ ");
            }
        }
        AppendHexPtr(snap.formatted, reinterpret_cast<uintptr_t>(refPtr));
    }
    return snap;
}

bool HasSnapshotChanged(const FieldValueSnapshot& prev, const FieldValueSnapshot& cur) noexcept {
    if (prev.readable != cur.readable) {
        return true;
    }
    if (prev.isString && cur.isString) {
        return prev.formatted != cur.formatted;
    }
    return prev.rawBytes != cur.rawBytes;
}

std::string EscapeCppStringLiteral(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char ch : sv) {
        if (ch == '\\' || ch == '"') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

std::string BuildSuggestedFieldQuery(FieldInfo* field, size_t offset) {
    const Sx::Field f(field);
    std::string     typeName = f.GetType().FullName();
    if (typeName.empty()) {
        typeName = f.GetType().RawName();
    }

    std::string query = "Sx::FieldQuery{}";
    if (!typeName.empty()) {
        query.append(".Type(\"");
        query.append(EscapeCppStringLiteral(typeName));
        query.append("\")");
    }
    char offBuf[32];
    std::snprintf(offBuf, sizeof(offBuf), ".Offset(0x%zX)", offset);
    query.append(offBuf);
    if (f.IsStatic()) {
        query.append(".IsStatic(true)");
    }
    return query;
}

std::vector<FieldValueSnapshot> CaptureAllInstanceFields(Il2CppObject* obj, bool includeInherited) {
    std::vector<FieldValueSnapshot> out;
    if (obj == nullptr) {
        return out;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_object_get_class || !ex.il2cpp_class_get_fields || !ex.il2cpp_field_get_flags) {
        return out;
    }
    if (!Platform::SafeMem::IsReadable(obj, Layout().objectHeaderSize)) {
        return out;
    }

    Il2CppClass* klass = ex.il2cpp_object_get_class(obj);
    if (!IsPlausibleWatchClassPtr(klass)) {
        return out;
    }

    Il2CppClass* cur = klass;
    for (int depth = 0; cur != nullptr && depth < kMaxHierarchyDepth; ++depth) {
        void* iter = nullptr;
        while (FieldInfo* field = ex.il2cpp_class_get_fields(cur, &iter)) {
            const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
            if ((flags & (FieldAttr::Static | FieldAttr::Literal)) != 0u) {
                continue;
            }
            out.push_back(ReadFieldSnapshotSafe(ex, obj, field));
        }
        if (!includeInherited || !ex.il2cpp_class_get_parent) {
            break;
        }
        Il2CppClass* parent = ex.il2cpp_class_get_parent(cur);
        if (parent == cur || (parent != nullptr && !IsPlausibleWatchClassPtr(parent))) {
            break;
        }
        cur = parent;
    }
    return out;
}

// -----------------------------------------------------------------------------
// Lock-Free Deferred WriteHit Queue (Async-Signal-Safe & Mach-Thread-Safe)
// -----------------------------------------------------------------------------
#if (SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID) || (SX_PLATFORM_IOS && SX_ARCH_ARM64)
constexpr size_t kDeferredHitCap = 64u;

struct DeferredHitSlot {
    // 0 = empty, 1 = writing, 2 = ready, 3 = claiming
    std::atomic<uint32_t> state{0u};
    WriteHit              hit{};
    WriteHitCallback      callback = nullptr;
    void*                 userData = nullptr;
};

DeferredHitSlot       g_deferredHits[kDeferredHitCap]{};
std::atomic<uint64_t> g_deferredWriteIdx{0u};

void EnqueueDeferredHitAsyncSafe(const WriteHit& hit, WriteHitCallback cb, void* ud) noexcept {
    if (cb == nullptr) return;
    const uint64_t ticket = g_deferredWriteIdx.fetch_add(1u, std::memory_order_relaxed);
    for (size_t probe = 0u; probe < kDeferredHitCap; ++probe) {
        DeferredHitSlot& slot = g_deferredHits[(ticket + probe) % kDeferredHitCap];
        uint32_t expected = 0u;
        if (slot.state.compare_exchange_strong(
                expected, 1u, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            std::atomic_thread_fence(std::memory_order_release);
            slot.hit      = hit;
            slot.callback = cb;
            slot.userData = ud;
            slot.state.store(2u, std::memory_order_release);
            return;
        }
    }
}

void DrainDeferredHitRing() noexcept {
    for (size_t i = 0u; i < kDeferredHitCap; ++i) {
        DeferredHitSlot& slot = g_deferredHits[i];
        uint32_t expected = 2u;
        if (!slot.state.compare_exchange_strong(
                expected, 3u, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            continue;
        }
        const WriteHit         hit = slot.hit;
        const WriteHitCallback cb  = slot.callback;
        void* const            ud  = slot.userData;
        slot.callback              = nullptr;
        slot.userData              = nullptr;
        slot.state.store(0u, std::memory_order_release);

        if (cb != nullptr) {
            SX_TRY {
                cb(hit, ud);
            } SX_CATCH_ALL {
            }
        }
    }
}
#endif

void ShutdownWatchManager() noexcept;

// -----------------------------------------------------------------------------
// Tier 1 WatchManager Field Polling State
// -----------------------------------------------------------------------------
struct PolledFieldWatch {
    uint64_t                id             = 0u;
    GcWeakRef<Il2CppObject> target{};
    Il2CppObject*           fallbackRaw    = nullptr;
    bool                    usesWeakHandle = false;
    FieldInfo*              field          = nullptr;
    FieldValueSnapshot      lastValue{};
    FieldChangeCallback     callback       = nullptr;
    void*                   userData       = nullptr;
};

std::mutex                    g_fieldWatchMutex;
std::vector<PolledFieldWatch> g_fieldWatches;
std::atomic<uint64_t>         g_nextWatchId{1u};
std::atomic<bool>             g_shutdownRegistered{false};

void EnsureShutdownHook() noexcept {
    if (!g_shutdownRegistered.exchange(true, std::memory_order_acq_rel)) {
        Sx::RegisterShutdownHook(&ShutdownWatchManager);
    }
}

Il2CppObject* ResolvePolledTarget(const PolledFieldWatch& w) noexcept {
    if (w.usesWeakHandle) {
        return w.target.Get();
    }
    return w.fallbackRaw;
}

// -----------------------------------------------------------------------------
// Tier 2 Exact-Writer Attribution Backends (4 Platforms)
// -----------------------------------------------------------------------------
#if SX_PLATFORM_WINDOWS

#if SX_ARCH_X64 || SX_ARCH_X86

constexpr size_t kWinMaxHwWatchSlots = 4u;

struct WinWatchSlot {
    std::atomic<bool>             active{false};
    std::atomic<uint64_t>         id{0u};
    std::atomic<uintptr_t>        watchAddr{0u};
    std::atomic<size_t>           watchSize{0u};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>            userData{nullptr};
};

std::mutex   g_winWatchMutex;
WinWatchSlot g_winSlots[kWinMaxHwWatchSlots]{};
PVOID        g_winVehHandle = nullptr;

thread_local bool g_winInVehCallback = false;

uint32_t PickWinDr7LengthBits(uintptr_t addr, size_t size) noexcept {
#if SX_ARCH_X64
    if (size >= 8u && (addr & 7u) == 0u) return 0x2u; // 8 bytes (x64)
#endif
    if (size >= 4u && (addr & 3u) == 0u) return 0x3u; // 4 bytes
    if (size >= 2u && (addr & 1u) == 0u) return 0x1u; // 2 bytes
    return 0x0u;                                      // 1 byte
}

bool ProgramWinDebugSlotOnHandle(HANDLE    hThread,
                                 size_t    slotIndex,
                                 bool      enable,
                                 uintptr_t addr,
                                 size_t    size) noexcept {
    if (slotIndex >= kWinMaxHwWatchSlots) {
        return false;
    }

    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!::GetThreadContext(hThread, &ctx)) {
        return false;
    }

#if SX_ARCH_X64
    using DrReg = DWORD64;
#else
    using DrReg = DWORD;
#endif

    const DrReg regAddr = enable ? static_cast<DrReg>(addr) : static_cast<DrReg>(0u);
    switch (slotIndex) {
        case 0u: ctx.Dr0 = regAddr; break;
        case 1u: ctx.Dr1 = regAddr; break;
        case 2u: ctx.Dr2 = regAddr; break;
        case 3u: ctx.Dr3 = regAddr; break;
        default: return false;
    }

    const DrReg enableMask = static_cast<DrReg>(static_cast<DrReg>(0x3u) << (slotIndex * 2u));
    const DrReg ctrlMask   = static_cast<DrReg>(static_cast<DrReg>(0xFu) << (16u + slotIndex * 4u));
    ctx.Dr7 &= ~enableMask;
    ctx.Dr7 &= ~ctrlMask;

    if (enable) {
        const uint32_t lenBits = PickWinDr7LengthBits(addr, size);
        // L_i = 1 (local enable), RW_i = 0b01 (data write only), LEN_i = lenBits.
        ctx.Dr7 |= static_cast<DrReg>(static_cast<DrReg>(1u) << (slotIndex * 2u));
        ctx.Dr7 |= static_cast<DrReg>(static_cast<DrReg>(0x1u) << (16u + slotIndex * 4u));
        ctx.Dr7 |= static_cast<DrReg>(static_cast<DrReg>(lenBits) << (18u + slotIndex * 4u));
    }

    // Clear stale status bit in Dr6 for this slot.
    ctx.Dr6 &= ~static_cast<DrReg>(static_cast<DrReg>(1u) << slotIndex);

    return ::SetThreadContext(hThread, &ctx) != 0;
}

// Programs DR0-DR3 across ALL threads in the process strictly while each target
// thread is suspended (never calling GetThreadContext/SetThreadContext on a running
// self-thread!). For the calling thread (when not already inside WinDataWatchVeh),
// a tiny zero-alloc helper thread suspends/updates/resumes the caller while the
// caller is deterministically parked in helper.join() (WaitForSingleObject).
bool ApplyWinDebugSlotAllThreads(size_t    slotIndex,
                                 bool      enable,
                                 uintptr_t addr,
                                 size_t    size,
                                 bool      skipSelfSuspend) noexcept {
    const DWORD curPid    = ::GetCurrentProcessId();
    const DWORD curTid    = ::GetCurrentThreadId();
    bool        anyApplied = false;

    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0u);
    if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te{};
        te.dwSize = sizeof(te);
        if (::Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID != curPid || te.th32ThreadID == curTid) {
                    continue;
                }
                HANDLE hThread = ::OpenThread(
                    THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME,
                    FALSE,
                    te.th32ThreadID);
                if (hThread == nullptr) continue;

                if (::SuspendThread(hThread) != static_cast<DWORD>(-1)) {
                    if (ProgramWinDebugSlotOnHandle(hThread, slotIndex, enable, addr, size)) {
                        anyApplied = true;
                    }
                    ::ResumeThread(hThread);
                }
                ::CloseHandle(hThread);
            } while (::Thread32Next(snap, &te));
        }
        ::CloseHandle(snap);
    }

    if (!skipSelfSuspend) {
        HANDLE hSelfReal = nullptr;
        if (::DuplicateHandle(::GetCurrentProcess(),
                              ::GetCurrentThread(),
                              ::GetCurrentProcess(),
                              &hSelfReal,
                              THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME,
                              FALSE,
                              0u) &&
            hSelfReal != nullptr) {
            bool selfOk = false;
            SX_TRY {
                std::thread helper([hSelfReal, slotIndex, enable, addr, size, &selfOk]() noexcept {
                    if (::SuspendThread(hSelfReal) != static_cast<DWORD>(-1)) {
                        selfOk = ProgramWinDebugSlotOnHandle(hSelfReal, slotIndex, enable, addr, size);
                        ::ResumeThread(hSelfReal);
                    }
                });
                helper.join();
            } SX_CATCH_ALL {
            }
            ::CloseHandle(hSelfReal);
            if (selfOk) {
                anyApplied = true;
            }
        }
    } else {
        anyApplied = true;
    }

    return anyApplied;
}

void ClearWinDebugSlotInContext(CONTEXT& ctx, size_t slotIndex) noexcept {
#if SX_ARCH_X64
    using DrReg = DWORD64;
#else
    using DrReg = DWORD;
#endif
    switch (slotIndex) {
        case 0u: ctx.Dr0 = 0u; break;
        case 1u: ctx.Dr1 = 0u; break;
        case 2u: ctx.Dr2 = 0u; break;
        case 3u: ctx.Dr3 = 0u; break;
        default: return;
    }
    const DrReg enableMask = static_cast<DrReg>(static_cast<DrReg>(0x3u) << (slotIndex * 2u));
    const DrReg ctrlMask   = static_cast<DrReg>(static_cast<DrReg>(0xFu) << (16u + slotIndex * 4u));
    ctx.Dr7 &= ~enableMask;
    ctx.Dr7 &= ~ctrlMask;
    ctx.Dr6 &= ~static_cast<DrReg>(static_cast<DrReg>(1u) << slotIndex);
}

LONG CALLBACK WinDataWatchVeh(EXCEPTION_POINTERS* ep) {
    if (ep == nullptr || ep->ExceptionRecord == nullptr || ep->ContextRecord == nullptr) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (ep->ExceptionRecord->ExceptionCode != STATUS_SINGLE_STEP) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const uint64_t dr6 = static_cast<uint64_t>(ep->ContextRecord->Dr6);
    if ((dr6 & 0xFu) == 0u) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD curTid  = ::GetCurrentThreadId();
    bool        handled = false;

    for (size_t i = 0u; i < kWinMaxHwWatchSlots; ++i) {
        if ((dr6 & (1ULL << i)) == 0u) {
            continue;
        }

        const WinWatchSlot& slot = g_winSlots[i];
        if (!slot.active.load(std::memory_order_acquire)) {
            // Stale hardware trap racing with RemoveDataWatch: clear Dr6 & Dr7 in ContextRecord.
            ClearWinDebugSlotInContext(*ep->ContextRecord, i);
            handled = true;
            continue;
        }

#if SX_ARCH_X64
        ep->ContextRecord->Dr6 &= ~static_cast<DWORD64>(1ULL << i);
#else
        ep->ContextRecord->Dr6 &= ~static_cast<DWORD>(1u << i);
#endif
        handled = true;

        WriteHitCallback cb = slot.callback.load(std::memory_order_acquire);
        void*            ud = slot.userData.load(std::memory_order_acquire);
        if (cb != nullptr && !g_winInVehCallback) {
            WriteHit hit{};
            hit.watchAddr = slot.watchAddr.load(std::memory_order_relaxed);
#if SX_ARCH_X64
            hit.faultingPc   = static_cast<uintptr_t>(ep->ContextRecord->Rip);
            hit.framePointer = static_cast<uintptr_t>(ep->ContextRecord->Rbp);
#elif SX_ARCH_X86
            hit.faultingPc   = static_cast<uintptr_t>(ep->ContextRecord->Eip);
            hit.framePointer = static_cast<uintptr_t>(ep->ContextRecord->Ebp);
#endif
            hit.threadId    = static_cast<uint32_t>(curTid);
            hit.timestampNs = NowNs();

            g_winInVehCallback = true;
            SX_TRY {
                cb(hit, ud);
            } SX_CATCH_ALL {
            }
            g_winInVehCallback = false;
        }
    }

    if (handled) {
        // Sync ALL inactive slots out of ContextRecord->Dr7 before NtContinue so a concurrent
        // or callback-triggered RemoveDataWatch can never be resurrected by ContextRecord!
        for (size_t k = 0u; k < kWinMaxHwWatchSlots; ++k) {
            if (!g_winSlots[k].active.load(std::memory_order_acquire)) {
                ClearWinDebugSlotInContext(*ep->ContextRecord, k);
            }
        }
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

uint64_t InstallDataWatchPlatform(void* addr, size_t size, WriteHitCallback cb, void* ud) noexcept {
    std::lock_guard lock(g_winWatchMutex);

    size_t freeIdx = kWinMaxHwWatchSlots;
    for (size_t i = 0u; i < kWinMaxHwWatchSlots; ++i) {
        if (!g_winSlots[i].active.load(std::memory_order_acquire)) {
            freeIdx = i;
            break;
        }
    }
    if (freeIdx >= kWinMaxHwWatchSlots) {
        SX_LOG_WARN(kLogTag, "All 4 Windows DR0-DR3 hardware watchpoint slots are in use");
        return 0u;
    }

    if (g_winVehHandle == nullptr) {
        g_winVehHandle = ::AddVectoredExceptionHandler(1u, &WinDataWatchVeh);
        if (g_winVehHandle == nullptr) {
            return 0u;
        }
    }

    const uint64_t  id    = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);
    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(addr);

    WinWatchSlot& slot = g_winSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.active.store(true, std::memory_order_release);

    if (!ApplyWinDebugSlotAllThreads(freeIdx, true, uAddr, size, g_winInVehCallback)) {
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
        slot.callback.store(nullptr, std::memory_order_relaxed);
        slot.userData.store(nullptr, std::memory_order_relaxed);
        return 0u;
    }

    return id;
}

bool RemoveDataWatchPlatform(uint64_t watchId) noexcept {
    std::lock_guard lock(g_winWatchMutex);
    bool   removed   = false;
    size_t remaining = 0u;

    for (size_t i = 0u; i < kWinMaxHwWatchSlots; ++i) {
        WinWatchSlot& slot = g_winSlots[i];
        if (!slot.active.load(std::memory_order_acquire)) {
            continue;
        }
        if (slot.id.load(std::memory_order_relaxed) == watchId) {
            // Mark inactive BEFORE suspending/clearing threads so racing VEH handlers
            // never re-arm this slot when resuming via ContextRecord.
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
            (void)ApplyWinDebugSlotAllThreads(i, false, 0u, 0u, g_winInVehCallback);
            removed = true;
        } else {
            ++remaining;
        }
    }

    if (remaining == 0u && g_winVehHandle != nullptr && !g_winInVehCallback) {
        ::RemoveVectoredExceptionHandler(g_winVehHandle);
        g_winVehHandle = nullptr;
    }
    return removed;
}

void ClearAllDataWatchesPlatform() noexcept {
    std::lock_guard lock(g_winWatchMutex);
    for (size_t i = 0u; i < kWinMaxHwWatchSlots; ++i) {
        WinWatchSlot& slot = g_winSlots[i];
        if (slot.active.load(std::memory_order_acquire)) {
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
            (void)ApplyWinDebugSlotAllThreads(i, false, 0u, 0u, g_winInVehCallback);
        }
    }
    if (g_winVehHandle != nullptr && !g_winInVehCallback) {
        ::RemoveVectoredExceptionHandler(g_winVehHandle);
        g_winVehHandle = nullptr;
    }
}

size_t ActiveDataWatchCountPlatform() noexcept {
    size_t count = 0u;
    for (size_t i = 0u; i < kWinMaxHwWatchSlots; ++i) {
        if (g_winSlots[i].active.load(std::memory_order_acquire)) {
            ++count;
        }
    }
    return count;
}

void DrainDeferredDataWatchHitsPlatform() noexcept {}
void ShutdownDataWatchPlatform() noexcept { ClearAllDataWatchesPlatform(); }

#else // Windows non-x86/x64

uint64_t InstallDataWatchPlatform(void*, size_t, WriteHitCallback, void*) noexcept { return 0u; }
bool     RemoveDataWatchPlatform(uint64_t) noexcept { return false; }
void     ClearAllDataWatchesPlatform() noexcept {}
size_t   ActiveDataWatchCountPlatform() noexcept { return 0u; }
void     DrainDeferredDataWatchHitsPlatform() noexcept {}
void     ShutdownDataWatchPlatform() noexcept {}

#endif

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

// Non-root Linux/Android one-shot mprotect(PROT_READ) page trap with hot-page
// rate throttle and lock-free async-signal-safe deferred callback dispatch.
constexpr size_t   kMaxPosixPageWatches = 16u;
constexpr uint64_t kHotPageThrottleNs   = 1000000ULL; // 1 ms hot-page rate throttle

struct PosixPageWatchSlot {
    std::atomic<bool>             active{false};
    std::atomic<bool>             armed{false};
    std::atomic<uint64_t>         id{0u};
    std::atomic<uintptr_t>        watchAddr{0u};
    std::atomic<size_t>           watchSize{0u};
    std::atomic<uintptr_t>        pageBase{0u};
    std::atomic<size_t>           pageLen{0u};
    std::atomic<int>              origProt{PROT_READ | PROT_WRITE};
    std::atomic<uint64_t>         lastHitNs{0u};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>            userData{nullptr};
};

constexpr size_t kPosixTombstoneCap = 32u;

struct PosixPageTombstone {
    std::atomic<uintptr_t> pageBase{0u};
    std::atomic<size_t>    pageLen{0u};
    std::atomic<int>       origProt{PROT_READ | PROT_WRITE};
};

std::mutex            g_posixWatchMutex;
PosixPageWatchSlot    g_posixSlots[kMaxPosixPageWatches]{};
PosixPageTombstone    g_posixTombstones[kPosixTombstoneCap]{};
std::atomic<uint32_t> g_posixTombstoneIdx{0u};
struct sigaction      g_prevSigsegv{};
bool                  g_sigHandlerInstalled = false;

int                   g_posixWakePipe[2]{-1, -1};
std::atomic<bool>     g_posixDrainStop{false};

// Leak-on-exit heap thread wrapper: prevents std::thread::~thread() std::terminate()
// if the host process exits without calling ClearAll() / Sx::Shutdown().
std::thread& PosixDrainThread() noexcept {
    static std::thread* t = new std::thread();
    return *t;
}

void RecordPosixPageTombstone(uintptr_t pBase, size_t pLen, int origProt) noexcept {
    if (pBase == 0u || pLen == 0u) return;
    const uint32_t idx    = g_posixTombstoneIdx.fetch_add(1u, std::memory_order_relaxed) % kPosixTombstoneCap;
    PosixPageTombstone& t = g_posixTombstones[idx];
    t.pageBase.store(0u, std::memory_order_release);
    t.origProt.store(origProt, std::memory_order_relaxed);
    t.pageLen.store(pLen, std::memory_order_relaxed);
    t.pageBase.store(pBase, std::memory_order_release);
}

size_t GetPosixPageSize() noexcept {
    const long ps = ::sysconf(_SC_PAGESIZE);
    return (ps > 0) ? static_cast<size_t>(ps) : 4096u;
}

// Validates via /proc/self/maps that [start, start + len) is completely backed by
// readable+writable (rw-) VMAs with ZERO executable (x) permission so stripping
// PROT_WRITE never clobbers code pages or makes .rodata/RELRO writable.
bool VerifyPosixWritableNonExecRange(uintptr_t start, size_t len, int& outOrigProt) noexcept {
    outOrigProt = PROT_READ | PROT_WRITE;
    if (len == 0u || start > (std::numeric_limits<uintptr_t>::max)() - len) {
        return false;
    }
    const uintptr_t targetEnd = start + len;
    uintptr_t       coveredTo = start;

    const int fd = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    auto parseHex = [](std::string_view sv, uintptr_t& out) noexcept -> bool {
        if (sv.empty()) return false;
        uintptr_t v = 0u;
        for (char c : sv) {
            uint32_t d = 0u;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = 10u + static_cast<uint32_t>(c - 'a');
            else if (c >= 'A' && c <= 'F') d = 10u + static_cast<uint32_t>(c - 'A');
            else return false;
            v = (v << 4u) | static_cast<uintptr_t>(d);
        }
        out = v;
        return true;
    };

    char   buf[4096];
    size_t carry = 0u;
    bool   failed = false;

    while (!failed && coveredTo < targetEnd) {
        const ssize_t r = ::read(fd, buf + carry, sizeof(buf) - carry);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        const size_t total = carry + static_cast<size_t>(r);
        if (total == 0u) break;

        size_t lineStart = 0u;
        for (size_t i = 0u; i < total; ++i) {
            if (buf[i] != '\n' && !(r == 0 && i + 1u == total)) continue;
            const size_t lineEnd = (buf[i] == '\n') ? i : (i + 1u);
            std::string_view line(buf + lineStart, lineEnd - lineStart);
            lineStart = i + 1u;

            const size_t dash = line.find('-');
            const size_t sp1  = line.find(' ');
            if (dash == std::string_view::npos || sp1 == std::string_view::npos || dash >= sp1) continue;
            if (sp1 + 4u >= line.size()) continue;

            uintptr_t lo = 0u, hi = 0u;
            if (!parseHex(line.substr(0u, dash), lo) ||
                !parseHex(line.substr(dash + 1u, sp1 - dash - 1u), hi) ||
                hi <= lo) {
                continue;
            }
            if (hi <= coveredTo) continue;
            if (lo > coveredTo) {
                failed = true; // Unmapped gap inside requested range
                break;
            }

            const std::string_view perms = line.substr(sp1 + 1u, 4u);
            const bool hasR = perms[0] == 'r';
            const bool hasW = perms[1] == 'w';
            const bool hasX = perms[2] == 'x';
            if (!hasR || !hasW || hasX) {
                failed = true;
                break;
            }
            coveredTo = (hi < targetEnd) ? hi : targetEnd;
            if (coveredTo >= targetEnd) break;
        }

        if (r == 0) break;
        carry = total - lineStart;
        if (carry >= sizeof(buf)) {
            carry = 0u;
        } else if (carry > 0u) {
            std::memmove(buf, buf + lineStart, carry);
        }
    }

    ::close(fd);
    return !failed && coveredTo >= targetEnd;
}

void ExtractPosixPcFp(void* uctx, uintptr_t& outPc, uintptr_t& outFp) noexcept {
    outPc = 0u;
    outFp = 0u;
    if (uctx == nullptr) return;
    const auto* uc = static_cast<const ucontext_t*>(uctx);
#if SX_ARCH_ARM64
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.pc);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.regs[29]);
#elif SX_ARCH_ARM32
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.arm_pc);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.arm_fp);
#elif SX_ARCH_X64
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RBP]);
#elif SX_ARCH_X86
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EIP]);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EBP]);
#else
    (void)uc;
#endif
}

void PosixDrainWorkerLoop() noexcept {
    while (!g_posixDrainStop.load(std::memory_order_acquire)) {
        struct pollfd pfd{};
        pfd.fd     = g_posixWakePipe[0];
        pfd.events = POLLIN;
        const int rc = ::poll(&pfd, 1u, 50);
        if (rc > 0 && (pfd.revents & POLLIN) != 0) {
            uint8_t drainBuf[64];
            while (::read(g_posixWakePipe[0], drainBuf, sizeof(drainBuf)) > 0) {
            }
        }
        DrainDeferredHitRing();
    }
    DrainDeferredHitRing();
}

void StartPosixDrainWorkerLocked() noexcept {
    if (g_posixWakePipe[0] >= 0) return;
    int fds[2]{-1, -1};
    if (::pipe(fds) != 0) return;
    for (int fd : fds) {
        const int fdFlags = ::fcntl(fd, F_GETFD, 0);
        if (fdFlags >= 0) (void)::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC);
        const int flFlags = ::fcntl(fd, F_GETFL, 0);
        if (flFlags >= 0) (void)::fcntl(fd, F_SETFL, flFlags | O_NONBLOCK);
    }
    g_posixWakePipe[0] = fds[0];
    g_posixWakePipe[1] = fds[1];
    g_posixDrainStop.store(false, std::memory_order_release);
    SX_TRY {
        PosixDrainThread() = std::thread(&PosixDrainWorkerLoop);
    } SX_CATCH_ALL {
        ::close(g_posixWakePipe[0]);
        ::close(g_posixWakePipe[1]);
        g_posixWakePipe[0] = -1;
        g_posixWakePipe[1] = -1;
    }
}

void StopPosixDrainWorker(std::thread& toJoin) noexcept {
    g_posixDrainStop.store(true, std::memory_order_release);
    if (g_posixWakePipe[1] >= 0) {
        const uint8_t b = 1u;
        (void)::write(g_posixWakePipe[1], &b, 1u);
    }
    std::thread& dt = PosixDrainThread();
    if (dt.joinable()) {
        if (dt.get_id() == std::this_thread::get_id()) {
            dt.detach();
        } else {
            toJoin = std::move(dt);
        }
    }
}

void ClosePosixWakePipeLocked() noexcept {
    if (g_posixWakePipe[0] >= 0) {
        ::close(g_posixWakePipe[0]);
        g_posixWakePipe[0] = -1;
    }
    if (g_posixWakePipe[1] >= 0) {
        ::close(g_posixWakePipe[1]);
        g_posixWakePipe[1] = -1;
    }
}

// Async-signal-safe restoration of PROT_WRITE across all sub-pages of [pBase, pBase + pLen)
// NOT still covered by another active & armed PosixPageWatchSlot.
void RestoreUnwatchedPagesAsyncSafe(size_t excludedSlotIdx, uintptr_t pBase, size_t pLen, int origProt) noexcept {
    const size_t pageSize = GetPosixPageSize();
    for (size_t off = 0u; off < pLen; off += pageSize) {
        const uintptr_t singlePage  = pBase + off;
        bool            sharedArmed = false;
        for (size_t j = 0u; j < kMaxPosixPageWatches; ++j) {
            if (j == excludedSlotIdx) continue;
            const PosixPageWatchSlot& other = g_posixSlots[j];
            if (!other.active.load(std::memory_order_acquire) ||
                !other.armed.load(std::memory_order_acquire)) {
                continue;
            }
            const uintptr_t oBase = other.pageBase.load(std::memory_order_relaxed);
            const size_t    oLen  = other.pageLen.load(std::memory_order_relaxed);
            if (singlePage >= oBase && singlePage < oBase + oLen) {
                sharedArmed = true;
                break;
            }
        }
        if (!sharedArmed) {
            (void)::mprotect(reinterpret_cast<void*>(singlePage), pageSize, origProt);
        }
    }
}

// 100% Async-Signal-Safe SIGSEGV pre-filter (shared with CrashGuard via Detail::g_posixFaultPreFilter).
bool PosixTryHandleWatchFault(int sig, const void* rawInfo, void* uctx) noexcept {
    const auto* info = static_cast<const siginfo_t*>(rawInfo);
    if (sig != SIGSEGV || info == nullptr || info->si_code != SEGV_ACCERR) {
        return false;
    }

    const uintptr_t faultAddr   = reinterpret_cast<uintptr_t>(info->si_addr);
    const size_t    pageSize    = GetPosixPageSize();
    const uintptr_t faultPage   = faultAddr & ~(static_cast<uintptr_t>(pageSize) - 1u);
    bool            matchedPage = false;
    bool            enqueuedHit = false;

    for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
        PosixPageWatchSlot& slot = g_posixSlots[i];
        if (!slot.active.load(std::memory_order_acquire) ||
            !slot.armed.load(std::memory_order_acquire)) {
            continue;
        }

        const uintptr_t pBase = slot.pageBase.load(std::memory_order_relaxed);
        const size_t    pLen  = slot.pageLen.load(std::memory_order_relaxed);
        if (faultAddr < pBase || faultAddr >= pBase + pLen) {
            continue;
        }

        const int       origProt = slot.origProt.load(std::memory_order_relaxed);
        const uintptr_t wAddr    = slot.watchAddr.load(std::memory_order_relaxed);
        const size_t    wSize    = slot.watchSize.load(std::memory_order_relaxed);

        if (faultAddr >= wAddr && faultAddr < wAddr + wSize) {
            const bool firstDisarm = slot.armed.exchange(false, std::memory_order_acq_rel);
            RecordPosixPageTombstone(pBase, pLen, origProt);
            // Restore ALL unwatched sub-pages of [pBase, pBase + pLen) so cross-page stores
            // retry cleanly on page 2 without faulting on a disarmed slot or stranding PROT_READ.
            RestoreUnwatchedPagesAsyncSafe(i, pBase, pLen, origProt);
            matchedPage = true;

            if (firstDisarm) {
                const uint64_t now  = NowNs();
                const uint64_t prev = slot.lastHitNs.load(std::memory_order_relaxed);
                if (prev == 0u || (now >= prev && (now - prev) >= kHotPageThrottleNs)) {
                    slot.lastHitNs.store(now, std::memory_order_relaxed);
                    WriteHitCallback cb = slot.callback.load(std::memory_order_acquire);
                    void*            ud = slot.userData.load(std::memory_order_acquire);
                    if (cb != nullptr) {
                        WriteHit hit{};
                        hit.watchAddr = wAddr;
                        ExtractPosixPcFp(uctx, hit.faultingPc, hit.framePointer);
                        hit.threadId    = static_cast<uint32_t>(Platform::CurrentThreadId());
                        hit.timestampNs = now;
                        EnqueueDeferredHitAsyncSafe(hit, cb, ud);
                        enqueuedHit = true;
                    }
                }
            }
        } else {
            if (pLen <= pageSize) {
                slot.armed.store(false, std::memory_order_release);
                RecordPosixPageTombstone(pBase, pLen, origProt);
                RestoreUnwatchedPagesAsyncSafe(i, pBase, pLen, origProt);
            } else if (!matchedPage) {
                // Collateral write on one sub-page of a multi-page watch: restore RW on faultPage
                // while keeping sibling sub-pages armed.
                RecordPosixPageTombstone(faultPage, pageSize, origProt);
                RestoreUnwatchedPagesAsyncSafe(i, faultPage, pageSize, origProt);
            }
            matchedPage = true;
        }
    }

    if (!matchedPage) {
        // Multi-core in-flight fault / concurrent RemoveDataWatch race guard:
        // absorb late SEGV_ACCERR faults on pages disarmed moments ago on another core.
        for (size_t k = 0u; k < kPosixTombstoneCap; ++k) {
            const PosixPageTombstone& t = g_posixTombstones[k];
            const uintptr_t tBase = t.pageBase.load(std::memory_order_acquire);
            if (tBase == 0u) continue;
            const size_t tLen = t.pageLen.load(std::memory_order_relaxed);
            if (faultAddr >= tBase && faultAddr < tBase + tLen) {
                const int tProt = t.origProt.load(std::memory_order_relaxed);
                RestoreUnwatchedPagesAsyncSafe(kMaxPosixPageWatches, faultPage, pageSize, tProt);
                matchedPage = true;
                break;
            }
        }
    }

    if (enqueuedHit && g_posixWakePipe[1] >= 0) {
        const uint8_t b = 1u;
        (void)::write(g_posixWakePipe[1], &b, 1u);
    }
    return matchedPage;
}

void ChainPosixSigsegv(int sig, siginfo_t* info, void* uctx) noexcept {
    if ((g_prevSigsegv.sa_flags & SA_SIGINFO) != 0 && g_prevSigsegv.sa_sigaction != nullptr) {
        g_prevSigsegv.sa_sigaction(sig, info, uctx);
        return;
    }
    if (g_prevSigsegv.sa_handler == SIG_IGN) {
        return;
    }
    if (g_prevSigsegv.sa_handler != SIG_DFL && g_prevSigsegv.sa_handler != nullptr) {
        g_prevSigsegv.sa_handler(sig);
        return;
    }
    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    ::sigaction(sig, &dfl, nullptr);
    ::raise(sig);
}

void PosixDataWatchSigHandler(int sig, siginfo_t* info, void* uctx) {
    const int savedErrno = errno;
    if (PosixTryHandleWatchFault(sig, info, uctx)) {
        errno = savedErrno;
        return;
    }
    errno = savedErrno;
    ChainPosixSigsegv(sig, info, uctx);
}

uint64_t InstallDataWatchPlatform(void* addr, size_t size, WriteHitCallback cb, void* ud) noexcept {
    std::lock_guard lock(g_posixWatchMutex);

    size_t freeIdx = kMaxPosixPageWatches;
    for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
        if (!g_posixSlots[i].active.load(std::memory_order_acquire)) {
            freeIdx = i;
            break;
        }
    }
    if (freeIdx >= kMaxPosixPageWatches) {
        return 0u;
    }

    const uintptr_t uAddr    = reinterpret_cast<uintptr_t>(addr);
    const size_t    pageSize = GetPosixPageSize();
    const uintptr_t pageMask = static_cast<uintptr_t>(pageSize) - 1u;
    if (uAddr > (std::numeric_limits<uintptr_t>::max)() - size) {
        return 0u;
    }
    const uintptr_t endAddr = uAddr + size;
    if (endAddr > (std::numeric_limits<uintptr_t>::max)() - pageMask) {
        return 0u;
    }
    const uintptr_t pBase = uAddr & ~pageMask;
    const uintptr_t pEnd  = (endAddr + pageMask) & ~pageMask;
    if (pEnd <= pBase) {
        return 0u;
    }
    const size_t pLen = static_cast<size_t>(pEnd - pBase);

    int origProt = PROT_READ | PROT_WRITE;
    if (!VerifyPosixWritableNonExecRange(pBase, pLen, origProt)) {
        SX_LOG_WARN(kLogTag, "Address %p (%zu B) is not in a writable non-exec VMA", addr, size);
        return 0u;
    }

    StartPosixDrainWorkerLocked();

    if (!g_sigHandlerInstalled) {
        ::sigaction(SIGSEGV, nullptr, &g_prevSigsegv);
        std::atomic_thread_fence(std::memory_order_release);

        struct sigaction sa{};
        sa.sa_sigaction = &PosixDataWatchSigHandler;
        sa.sa_flags     = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);

        struct sigaction oldSa{};
        if (::sigaction(SIGSEGV, &sa, &oldSa) != 0) {
            return 0u;
        }
        if (oldSa.sa_sigaction != &PosixDataWatchSigHandler) {
            g_prevSigsegv = oldSa;
        }
        g_sigHandlerInstalled = true;
    }
    Detail::g_posixFaultPreFilter.store(&PosixTryHandleWatchFault, std::memory_order_release);

    const uint64_t      id   = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);
    PosixPageWatchSlot& slot = g_posixSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.pageBase.store(pBase, std::memory_order_relaxed);
    slot.pageLen.store(pLen, std::memory_order_relaxed);
    slot.origProt.store(origProt, std::memory_order_relaxed);
    slot.lastHitNs.store(0u, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.armed.store(true, std::memory_order_release);
    slot.active.store(true, std::memory_order_release);

    if (::mprotect(reinterpret_cast<void*>(pBase), pLen, origProt & ~PROT_WRITE) != 0) {
        slot.armed.store(false, std::memory_order_release);
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
        return 0u;
    }

    return id;
}

bool RemoveDataWatchPlatform(uint64_t watchId) noexcept {
    bool removed = false;
    {
        std::lock_guard lock(g_posixWatchMutex);
        for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
            PosixPageWatchSlot& slot = g_posixSlots[i];
            if (!slot.active.load(std::memory_order_acquire)) {
                continue;
            }
            if (slot.id.load(std::memory_order_relaxed) == watchId) {
                const uintptr_t pBase    = slot.pageBase.load(std::memory_order_relaxed);
                const size_t    pLen     = slot.pageLen.load(std::memory_order_relaxed);
                const int       origProt = slot.origProt.load(std::memory_order_relaxed);
                (void)slot.armed.exchange(false, std::memory_order_acq_rel);
                RecordPosixPageTombstone(pBase, pLen, origProt);
                slot.active.store(false, std::memory_order_release);
                slot.id.store(0u, std::memory_order_relaxed);
                slot.callback.store(nullptr, std::memory_order_relaxed);
                slot.userData.store(nullptr, std::memory_order_relaxed);
                // Always restore unwatched sub-pages (even if previously disarmed on another sub-page)
                // while keeping PosixDataWatchSigHandler alive until Sx::Shutdown() for multi-core tombstones.
                RestoreUnwatchedPagesAsyncSafe(i, pBase, pLen, origProt);
                removed = true;
            }
        }
    }
    DrainDeferredHitRing();
    return removed;
}

void ClearAllDataWatchesPlatform() noexcept {
    std::thread toJoin;
    {
        std::lock_guard lock(g_posixWatchMutex);
        for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
            PosixPageWatchSlot& slot = g_posixSlots[i];
            if (slot.active.load(std::memory_order_acquire)) {
                const uintptr_t pBase    = slot.pageBase.load(std::memory_order_relaxed);
                const size_t    pLen     = slot.pageLen.load(std::memory_order_relaxed);
                const int       origProt = slot.origProt.load(std::memory_order_relaxed);
                (void)slot.armed.exchange(false, std::memory_order_acq_rel);
                RecordPosixPageTombstone(pBase, pLen, origProt);
                slot.active.store(false, std::memory_order_release);
                slot.id.store(0u, std::memory_order_relaxed);
                slot.callback.store(nullptr, std::memory_order_relaxed);
                slot.userData.store(nullptr, std::memory_order_relaxed);
                RestoreUnwatchedPagesAsyncSafe(i, pBase, pLen, origProt);
            }
        }
        StopPosixDrainWorker(toJoin);
    }

    if (toJoin.joinable()) {
        SX_TRY {
            toJoin.join();
        } SX_CATCH_ALL {
        }
        std::lock_guard lock(g_posixWatchMutex);
        if (g_posixDrainStop.load(std::memory_order_acquire)) {
            ClosePosixWakePipeLocked();
        }
    }
    DrainDeferredHitRing();
}

void ShutdownDataWatchPlatform() noexcept {
    ClearAllDataWatchesPlatform();
    std::lock_guard lock(g_posixWatchMutex);
    Detail::g_posixFaultPreFilter.store(nullptr, std::memory_order_release);
    if (g_sigHandlerInstalled) {
        struct sigaction cur{};
        if (::sigaction(SIGSEGV, nullptr, &cur) == 0 &&
            (cur.sa_flags & SA_SIGINFO) != 0 &&
            cur.sa_sigaction == &PosixDataWatchSigHandler) {
            (void)::sigaction(SIGSEGV, &g_prevSigsegv, nullptr);
        }
        g_sigHandlerInstalled = false;
    }
}

size_t ActiveDataWatchCountPlatform() noexcept {
    size_t count = 0u;
    for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
        if (g_posixSlots[i].active.load(std::memory_order_acquire)) {
            ++count;
        }
    }
    return count;
}

void DrainDeferredDataWatchHitsPlatform() noexcept {
    DrainDeferredHitRing();
}

#elif SX_PLATFORM_IOS && SX_ARCH_ARM64

// iOS ARM64 hardware watchpoint engine using arm_debug_state64_t (__wvr/__wcr)
// + dedicated Mach EXC_MASK_BREAKPOINT (EXC_ARM_DA_DEBUG) exception server.
// - Chains seamlessly with Titanox (in either install order) via saved ports.
// - Suspends target threads around thread_set_state.
// - Disarms __wcr[slot] one-shot on hit and dispatches callbacks on a normal
//   pthread drain thread (NEVER invoking user callbacks or FastStackWalk on the
//   foreign Mach exception server thread).
#ifndef EXC_ARM_DA_DEBUG
    #define EXC_ARM_DA_DEBUG 0x102
#endif
#ifndef MAX_TRAILER_SIZE
    #define MAX_TRAILER_SIZE sizeof(mach_msg_max_trailer_t)
#endif

constexpr size_t kIosMaxHwWatchSlots = 4u;

struct IosWatchSlot {
    std::atomic<bool>             active{false};
    std::atomic<bool>             armed{false};
    std::atomic<uint64_t>         id{0u};
    std::atomic<uintptr_t>        watchAddr{0u};
    std::atomic<size_t>           watchSize{0u};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>            userData{nullptr};
};

struct IosSavedExcPorts {
    exception_mask_t       masks[EXC_TYPES_COUNT]{};
    mach_port_t            ports[EXC_TYPES_COUNT]{};
    exception_behavior_t   behaviors[EXC_TYPES_COUNT]{};
    thread_state_flavor_t  flavors[EXC_TYPES_COUNT]{};
    mach_msg_type_number_t count = 0u;
    bool                   valid = false;
};

constexpr size_t kIosTombstoneCap = 16u;

struct IosWatchTombstone {
    std::atomic<uintptr_t> dwAddr{0u};
};

// Leak-on-exit heap sync/thread wrapper: avoids std::thread::~thread() std::terminate()
// and avoids non-standard pthread_cond_timedwait_relative_np.
struct IosDrainSyncState {
    std::mutex              mu;
    std::condition_variable cv;
    std::thread             worker;
};

IosDrainSyncState& GetIosDrainState() noexcept {
    static IosDrainSyncState* s = new IosDrainSyncState();
    return *s;
}

std::mutex            g_iosWatchMutex;
IosWatchSlot          g_iosSlots[kIosMaxHwWatchSlots]{};
IosWatchTombstone     g_iosTombstones[kIosTombstoneCap]{};
std::atomic<uint32_t> g_iosTombstoneIdx{0u};
IosSavedExcPorts      g_iosSavedBkptPorts{};
mach_port_t           g_iosExcPort        = MACH_PORT_NULL;
pthread_t             g_iosExcThread{};
bool                  g_iosExcThreadValid = false;
std::atomic<uint64_t> g_iosExcTid{0u};

std::atomic<bool>     g_iosDrainStop{false};
bool                  g_iosDrainRunning = false;

void RecordIosWatchTombstone(uintptr_t watchAddr) noexcept {
    const uintptr_t dw = watchAddr & ~static_cast<uintptr_t>(7u);
    if (dw == 0u) return;
    const uint32_t idx = g_iosTombstoneIdx.fetch_add(1u, std::memory_order_relaxed) % kIosTombstoneCap;
    g_iosTombstones[idx].dwAddr.store(dw, std::memory_order_release);
}

size_t QueryIosWatchpointSlotCount() noexcept {
    int    val = 0;
    size_t len = sizeof(val);
    if (::sysctlbyname("hw.optional.watchpoint", &val, &len, nullptr, 0) == 0 && val > 0) {
        const size_t n = static_cast<size_t>(val);
        return (n < kIosMaxHwWatchSlots) ? n : kIosMaxHwWatchSlots;
    }
    return kIosMaxHwWatchSlots;
}

uint64_t QueryIosMachThreadId(mach_port_t thread) noexcept {
    thread_identifier_info_data_t info{};
    mach_msg_type_number_t cnt = THREAD_IDENTIFIER_INFO_COUNT;
    if (::thread_info(thread, THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&info), &cnt) == KERN_SUCCESS) {
        return info.thread_id;
    }
    return 0u;
}

uint64_t CurrentIosThreadId() noexcept {
    uint64_t tid = 0u;
    if (::pthread_threadid_np(nullptr, &tid) == 0 && tid != 0u) {
        return tid;
    }
    const mach_port_t self = ::mach_thread_self();
    if (MACH_PORT_VALID(self)) {
        tid = QueryIosMachThreadId(self);
        ::mach_port_deallocate(::mach_task_self(), self);
    }
    return tid;
}

uint64_t EncodeIosArm64WatchWcr(uintptr_t addr, size_t size) noexcept {
    const uint32_t offset  = static_cast<uint32_t>(addr & 7u);
    const size_t   maxLen  = 8u - static_cast<size_t>(offset);
    const size_t   clamped = (size == 0u) ? 1u : ((size < maxLen) ? size : maxLen);
    const uint32_t bas     = ((1u << static_cast<uint32_t>(clamped)) - 1u) << offset;

    // E=1 (bit 0), PAC=0b10 (EL0 user, bits 2:1), LSC=0b10 (Store, bits 4:3), BAS (bits 12:5)
    return 1ULL | (2ULL << 1u) | (2ULL << 3u) | (static_cast<uint64_t>(bas & 0xFFu) << 5u);
}

bool ProgramIosArm64WatchpointOnPort(thread_t  thread,
                                     size_t    slotIndex,
                                     bool      enable,
                                     uintptr_t addr,
                                     size_t    size) noexcept {
#if SX_ARCH_ARM64
    if (slotIndex >= kIosMaxHwWatchSlots || !MACH_PORT_VALID(thread)) {
        return false;
    }
    arm_debug_state64_t    dbg{};
    mach_msg_type_number_t count = ARM_DEBUG_STATE64_COUNT;
    if (::thread_get_state(thread, ARM_DEBUG_STATE64, reinterpret_cast<thread_state_t>(&dbg), &count) != KERN_SUCCESS) {
        return false;
    }

    if (enable) {
        dbg.__wvr[slotIndex] = static_cast<uint64_t>(addr & ~static_cast<uintptr_t>(7u));
        dbg.__wcr[slotIndex] = EncodeIosArm64WatchWcr(addr, size);
    } else {
        dbg.__wvr[slotIndex] = 0u;
        dbg.__wcr[slotIndex] = 0u;
    }

    return ::thread_set_state(thread,
                              ARM_DEBUG_STATE64,
                              reinterpret_cast<thread_state_t>(&dbg),
                              ARM_DEBUG_STATE64_COUNT) == KERN_SUCCESS;
#else
    (void)thread; (void)slotIndex; (void)enable; (void)addr; (void)size;
    return false;
#endif
}

bool ApplyIosWatchSlotAllThreads(size_t    slotIndex,
                                 bool      enable,
                                 uintptr_t addr,
                                 size_t    size,
                                 bool      onExcServerThread) noexcept {
#if SX_ARCH_ARM64
    thread_act_array_t     threads     = nullptr;
    mach_msg_type_number_t threadCount = 0u;
    if (::task_threads(::mach_task_self(), &threads, &threadCount) != KERN_SUCCESS || threads == nullptr) {
        return false;
    }

    const mach_port_t selfPort = ::mach_thread_self();
    const uint64_t    excTid   = g_iosExcTid.load(std::memory_order_acquire);
    const uint64_t    drainTid = g_iosDrainRunning ? 0u : 0u;
    (void)drainTid;

    bool anyApplied = false;
    for (mach_msg_type_number_t i = 0u; i < threadCount; ++i) {
        const mach_port_t th = threads[i];
        if (!MACH_PORT_VALID(th)) continue;

        const uint64_t tid = QueryIosMachThreadId(th);
        if (excTid != 0u && tid == excTid) {
            continue; // Never arm watchpoints on the Mach exception server thread itself.
        }

        if (th == selfPort) {
            if (!onExcServerThread) {
                bool selfOk = false;
                SX_TRY {
                    std::thread helper([th, slotIndex, enable, addr, size, &selfOk]() noexcept {
                        if (::thread_suspend(th) == KERN_SUCCESS) {
                            selfOk = ProgramIosArm64WatchpointOnPort(th, slotIndex, enable, addr, size);
                            (void)::thread_resume(th);
                        }
                    });
                    helper.join();
                } SX_CATCH_ALL {
                }
                if (selfOk) anyApplied = true;
            }
        } else {
            // Inside Mach exception handler, the faulting thread is already kernel-suspended;
            // thread_suspend/thread_resume nests cleanly via suspend count on XNU.
            if (::thread_suspend(th) == KERN_SUCCESS) {
                if (ProgramIosArm64WatchpointOnPort(th, slotIndex, enable, addr, size)) {
                    anyApplied = true;
                }
                (void)::thread_resume(th);
            }
        }
    }

    for (mach_msg_type_number_t i = 0u; i < threadCount; ++i) {
        if (MACH_PORT_VALID(threads[i])) {
            ::mach_port_deallocate(::mach_task_self(), threads[i]);
        }
    }
    (void)::vm_deallocate(::mach_task_self(),
                          reinterpret_cast<vm_address_t>(threads),
                          static_cast<vm_size_t>(threadCount) * sizeof(thread_t));
    if (MACH_PORT_VALID(selfPort)) {
        ::mach_port_deallocate(::mach_task_self(), selfPort);
    }
    return anyApplied;
#else
    (void)slotIndex; (void)enable; (void)addr; (void)size; (void)onExcServerThread;
    return false;
#endif
}

#if SX_ARCH_ARM64
void DisarmMatchingIosWatchOnThread(thread_t thread, uintptr_t dwAddr) noexcept {
    if (!MACH_PORT_VALID(thread) || dwAddr == 0u) return;
    arm_debug_state64_t    dbg{};
    mach_msg_type_number_t count = ARM_DEBUG_STATE64_COUNT;
    if (::thread_get_state(thread, ARM_DEBUG_STATE64, reinterpret_cast<thread_state_t>(&dbg), &count) != KERN_SUCCESS) {
        return;
    }
    bool changed = false;
    for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
        if ((dbg.__wcr[i] & 1ULL) != 0u && static_cast<uintptr_t>(dbg.__wvr[i]) == dwAddr) {
            dbg.__wvr[i] = 0u;
            dbg.__wcr[i] = 0u;
            changed = true;
        }
    }
    if (changed) {
        (void)::thread_set_state(thread,
                                 ARM_DEBUG_STATE64,
                                 reinterpret_cast<thread_state_t>(&dbg),
                                 ARM_DEBUG_STATE64_COUNT);
    }
}

WriteHit BuildIosWriteHitFromState(uintptr_t                   watchAddr,
                                   const arm_thread_state64_t& ts,
                                   uint32_t                    threadId) noexcept {
    WriteHit hit{};
    hit.watchAddr = watchAddr;
#if defined(__DARWIN_OPAQUE_ARM_THREAD_STATE64) && __DARWIN_OPAQUE_ARM_THREAD_STATE64
    #if SX_WATCH_HAS_PTRAUTH
    const void* rawPc = ts.__opaque_pc;
    const void* rawFp = ts.__opaque_fp;
        #if defined(__DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH)
    if ((ts.__opaque_flags & __DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH) != 0) {
        hit.faultingPc   = reinterpret_cast<uintptr_t>(rawPc);
        hit.framePointer = reinterpret_cast<uintptr_t>(rawFp);
    } else
        #endif
    {
        // Non-faulting XPACI/XPACD strip: never call arm_thread_state64_get_pc/fp (AUTIA/AUTDA),
        // which trap on the Mach server thread under FPAC if x29 holds a non-pointer value!
        hit.faultingPc   = reinterpret_cast<uintptr_t>(
            ptrauth_strip(rawPc, ptrauth_key_process_independent_code));
        hit.framePointer = reinterpret_cast<uintptr_t>(
            ptrauth_strip(rawFp, ptrauth_key_process_independent_data));
    }
    #else
    hit.faultingPc   = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(static_cast<uintptr_t>(arm_thread_state64_get_pc(ts)))));
    hit.framePointer = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(static_cast<uintptr_t>(arm_thread_state64_get_fp(ts)))));
    #endif
#else
    hit.faultingPc   = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(static_cast<uintptr_t>(ts.__pc))));
    hit.framePointer = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(static_cast<uintptr_t>(ts.__fp))));
#endif
    hit.threadId    = threadId;
    hit.timestampNs = NowNs();
    return hit;
}

bool LookupIosSavedBkptPortLocked(mach_port_t&           outPort,
                                  exception_behavior_t&  outBehavior,
                                  thread_state_flavor_t& outFlavor) noexcept {
    if (!g_iosSavedBkptPorts.valid || g_iosSavedBkptPorts.count == 0u) {
        return false;
    }
    const exception_mask_t bit = static_cast<exception_mask_t>(1u << EXC_BREAKPOINT);
    for (mach_msg_type_number_t i = 0u; i < g_iosSavedBkptPorts.count; ++i) {
        if ((g_iosSavedBkptPorts.masks[i] & bit) != 0u &&
            MACH_PORT_VALID(g_iosSavedBkptPorts.ports[i]) &&
            g_iosSavedBkptPorts.ports[i] != g_iosExcPort) {
            if (::mach_port_mod_refs(::mach_task_self(),
                                     g_iosSavedBkptPorts.ports[i],
                                     MACH_PORT_RIGHT_SEND,
                                     1) != KERN_SUCCESS) {
                return false;
            }
            outPort     = g_iosSavedBkptPorts.ports[i];
            outBehavior = g_iosSavedBkptPorts.behaviors[i];
            outFlavor   = g_iosSavedBkptPorts.flavors[i];
            return true;
        }
    }
    return false;
}

bool IsIosExcPortStillCurrentLocked() noexcept {
    if (!MACH_PORT_VALID(g_iosExcPort)) {
        return false;
    }
    exception_mask_t       curMasks[EXC_TYPES_COUNT]{};
    mach_port_t            curPorts[EXC_TYPES_COUNT]{};
    exception_behavior_t   curBehaviors[EXC_TYPES_COUNT]{};
    thread_state_flavor_t  curFlavors[EXC_TYPES_COUNT]{};
    mach_msg_type_number_t curCount = EXC_TYPES_COUNT;
    if (::task_get_exception_ports(::mach_task_self(),
                                   EXC_MASK_BREAKPOINT,
                                   curMasks,
                                   &curCount,
                                   curPorts,
                                   curBehaviors,
                                   curFlavors) != KERN_SUCCESS) {
        return false;
    }
    bool ours    = true;
    bool sawBkpt = false;
    for (mach_msg_type_number_t i = 0u; i < curCount; ++i) {
        if ((curMasks[i] & EXC_MASK_BREAKPOINT) != 0u) {
            sawBkpt = true;
            if (curPorts[i] != g_iosExcPort) {
                ours = false;
            }
        }
        if (MACH_PORT_VALID(curPorts[i])) {
            ::mach_port_deallocate(::mach_task_self(), curPorts[i]);
        }
    }
    return sawBkpt && ours;
}

bool RestoreIosSavedBkptPortsLocked() noexcept {
    // Never overwrite EXC_MASK_BREAKPOINT if another handler (e.g. Titanox installed after Watch)
    // currently owns the task's breakpoint exception port and chains through g_iosExcPort!
    if (!IsIosExcPortStillCurrentLocked()) {
        return false;
    }
    exception_mask_t restoredMask = 0u;
    if (g_iosSavedBkptPorts.valid) {
        for (mach_msg_type_number_t i = 0u; i < g_iosSavedBkptPorts.count; ++i) {
            const exception_mask_t m = static_cast<exception_mask_t>(
                g_iosSavedBkptPorts.masks[i] & EXC_MASK_BREAKPOINT);
            if (m != 0u) {
                if (MACH_PORT_VALID(g_iosSavedBkptPorts.ports[i])) {
                    (void)::task_set_exception_ports(::mach_task_self(),
                                                     m,
                                                     g_iosSavedBkptPorts.ports[i],
                                                     g_iosSavedBkptPorts.behaviors[i],
                                                     g_iosSavedBkptPorts.flavors[i]);
                } else {
                    (void)::task_set_exception_ports(::mach_task_self(),
                                                     m,
                                                     MACH_PORT_NULL,
                                                     EXCEPTION_DEFAULT,
                                                     THREAD_STATE_NONE);
                }
                restoredMask |= m;
            }
            if (MACH_PORT_VALID(g_iosSavedBkptPorts.ports[i])) {
                ::mach_port_deallocate(::mach_task_self(), g_iosSavedBkptPorts.ports[i]);
                g_iosSavedBkptPorts.ports[i] = MACH_PORT_NULL;
            }
        }
    }
    const exception_mask_t rem = static_cast<exception_mask_t>(EXC_MASK_BREAKPOINT & ~restoredMask);
    if (rem != 0u) {
        (void)::task_set_exception_ports(
            ::mach_task_self(), rem, MACH_PORT_NULL, EXCEPTION_DEFAULT, THREAD_STATE_NONE);
    }
    g_iosSavedBkptPorts = IosSavedExcPorts{};
    return true;
}

// Forwards non-watchpoint EXC_BREAKPOINT exceptions (e.g. Titanox HW breakpoints / LLDB)
// to the saved exception port outside g_iosWatchMutex across all 6 Mach behaviors.
kern_return_t ForwardIosSavedException(mach_port_t           savedPort,
                                       exception_behavior_t  savedBehavior,
                                       thread_state_flavor_t savedFlavor,
                                       mach_port_t           thread,
                                       mach_port_t           task,
                                       exception_type_t      exception,
                                       const int64_t*        code,
                                       mach_msg_type_number_t codeCnt,
                                       arm_thread_state64_t* ioTs) noexcept {
    const bool useMachCodes = ((savedBehavior & MACH_EXCEPTION_CODES) != 0);
    const auto baseBehavior = static_cast<exception_behavior_t>(savedBehavior & ~MACH_EXCEPTION_CODES);

    mach_msg_id_t msgId    = 0;
    bool          hasPorts = false;
    bool          hasState = false;
    if (baseBehavior == EXCEPTION_DEFAULT) {
        msgId    = useMachCodes ? 2405 : 2401;
        hasPorts = true;
    } else if (baseBehavior == EXCEPTION_STATE) {
        msgId    = useMachCodes ? 2406 : 2402;
        hasState = true;
    } else if (baseBehavior == EXCEPTION_STATE_IDENTITY) {
        msgId    = useMachCodes ? 2407 : 2403;
        hasPorts = true;
        hasState = true;
    } else {
        return KERN_FAILURE;
    }

    const mach_msg_type_number_t clampedCnt = (codeCnt > 2u) ? 2u : codeCnt;
    natural_t                    reqState[1296]{};
    mach_msg_type_number_t       reqStateCnt = 0u;
    int                          reqFlavor   = static_cast<int>(ARM_THREAD_STATE64);

    if (hasState) {
        reqFlavor = (savedFlavor != THREAD_STATE_NONE)
                        ? static_cast<int>(savedFlavor)
                        : static_cast<int>(ARM_THREAD_STATE64);
        if (reqFlavor == static_cast<int>(ARM_THREAD_STATE64)) {
            reqStateCnt = ARM_THREAD_STATE64_COUNT;
            std::memcpy(reqState, ioTs, sizeof(*ioTs));
        } else {
            reqStateCnt = 1296u;
            if (::thread_get_state(thread,
                                   static_cast<thread_state_flavor_t>(reqFlavor),
                                   reinterpret_cast<thread_state_t>(reqState),
                                   &reqStateCnt) != KERN_SUCCESS) {
                return KERN_FAILURE;
            }
            if (reqStateCnt > 1296u) reqStateCnt = 1296u;
        }
    }

    union {
        mach_msg_header_t hdr;
        mig_reply_error_t err;
        uint8_t           bytes[256 + 1296 * sizeof(natural_t) + MAX_TRAILER_SIZE];
    } msgBuf{};

    const mach_port_t replyPort = ::mig_get_reply_port();
    if (!MACH_PORT_VALID(replyPort)) return KERN_FAILURE;

    size_t            off = 0u;
    mach_msg_header_t hdr{};
    hdr.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE) |
                    (hasPorts ? MACH_MSGH_BITS_COMPLEX : 0u);
    hdr.msgh_remote_port = savedPort;
    hdr.msgh_local_port  = replyPort;
    hdr.msgh_id          = msgId;
    off += sizeof(hdr);

    if (hasPorts) {
        mach_msg_body_t body{};
        body.msgh_descriptor_count = 2u;
        std::memcpy(msgBuf.bytes + off, &body, sizeof(body));
        off += sizeof(body);

        mach_msg_port_descriptor_t td{};
        td.name        = thread;
        td.disposition = MACH_MSG_TYPE_COPY_SEND;
        td.type        = MACH_MSG_PORT_DESCRIPTOR;
        std::memcpy(msgBuf.bytes + off, &td, sizeof(td));
        off += sizeof(td);

        mach_msg_port_descriptor_t kd{};
        kd.name        = task;
        kd.disposition = MACH_MSG_TYPE_COPY_SEND;
        kd.type        = MACH_MSG_PORT_DESCRIPTOR;
        std::memcpy(msgBuf.bytes + off, &kd, sizeof(kd));
        off += sizeof(kd);
    }

    const NDR_record_t ndr = NDR_record;
    std::memcpy(msgBuf.bytes + off, &ndr, sizeof(ndr));
    off += sizeof(ndr);
    std::memcpy(msgBuf.bytes + off, &exception, sizeof(exception));
    off += sizeof(exception);
    std::memcpy(msgBuf.bytes + off, &clampedCnt, sizeof(clampedCnt));
    off += sizeof(clampedCnt);

    if (useMachCodes) {
        for (mach_msg_type_number_t i = 0u; i < clampedCnt; ++i) {
            const int64_t c64 = code ? code[i] : 0;
            std::memcpy(msgBuf.bytes + off, &c64, sizeof(c64));
            off += sizeof(c64);
        }
    } else {
        for (mach_msg_type_number_t i = 0u; i < clampedCnt; ++i) {
            const integer_t c32 = code ? static_cast<integer_t>(code[i]) : 0;
            std::memcpy(msgBuf.bytes + off, &c32, sizeof(c32));
            off += sizeof(c32);
        }
    }

    if (hasState) {
        std::memcpy(msgBuf.bytes + off, &reqFlavor, sizeof(reqFlavor));
        off += sizeof(reqFlavor);
        std::memcpy(msgBuf.bytes + off, &reqStateCnt, sizeof(reqStateCnt));
        off += sizeof(reqStateCnt);
        const size_t stateBytes = static_cast<size_t>(reqStateCnt) * sizeof(natural_t);
        std::memcpy(msgBuf.bytes + off, reqState, stateBytes);
        off += stateBytes;
    }

    hdr.msgh_size = static_cast<mach_msg_size_t>(off);
    std::memcpy(msgBuf.bytes, &hdr, sizeof(hdr));

    const kern_return_t mr = ::mach_msg(&msgBuf.hdr,
                                        MACH_SEND_MSG | MACH_RCV_MSG,
                                        hdr.msgh_size,
                                        static_cast<mach_msg_size_t>(sizeof(msgBuf)),
                                        replyPort,
                                        MACH_MSG_TIMEOUT_NONE,
                                        MACH_PORT_NULL);
    if (mr != MACH_MSG_SUCCESS) {
        ::mig_dealloc_reply_port(replyPort);
        return KERN_FAILURE;
    }
    if (msgBuf.hdr.msgh_id != msgId + 100 ||
        msgBuf.hdr.msgh_size < sizeof(mig_reply_error_t) ||
        msgBuf.err.RetCode != KERN_SUCCESS) {
        return KERN_FAILURE;
    }

    if (hasState) {
        size_t rOff = sizeof(mach_msg_header_t) + sizeof(NDR_record_t) + sizeof(kern_return_t);
        if (msgBuf.hdr.msgh_size >= rOff + sizeof(int) + sizeof(mach_msg_type_number_t)) {
            int                    outFlavor = 0;
            mach_msg_type_number_t outCnt    = 0u;
            std::memcpy(&outFlavor, msgBuf.bytes + rOff, sizeof(outFlavor));
            rOff += sizeof(outFlavor);
            std::memcpy(&outCnt, msgBuf.bytes + rOff, sizeof(outCnt));
            rOff += sizeof(outCnt);
            const size_t outBytes = static_cast<size_t>(outCnt) * sizeof(natural_t);
            if (outCnt > 0u && outCnt <= 1296u && msgBuf.hdr.msgh_size >= rOff + outBytes) {
                if (outFlavor == static_cast<int>(ARM_THREAD_STATE64) &&
                    outCnt >= ARM_THREAD_STATE64_COUNT &&
                    outBytes >= sizeof(*ioTs)) {
                    std::memcpy(ioTs, msgBuf.bytes + rOff, sizeof(*ioTs));
                    return KERN_SUCCESS;
                }
                natural_t tmpState[1296]{};
                std::memcpy(tmpState, msgBuf.bytes + rOff, outBytes);
                (void)::thread_set_state(thread,
                                         static_cast<thread_state_flavor_t>(outFlavor),
                                         reinterpret_cast<thread_state_t>(tmpState),
                                         outCnt);
            }
        }
    }
    mach_msg_type_number_t refreshed = ARM_THREAD_STATE64_COUNT;
    (void)::thread_get_state(thread,
                             ARM_THREAD_STATE64,
                             reinterpret_cast<thread_state_t>(ioTs),
                             &refreshed);
    return KERN_SUCCESS;
}

boolean_t IosWatchMachExcDemux(mach_msg_header_t* inHead, mach_msg_header_t* outHead) noexcept {
    outHead->msgh_bits        = MACH_MSGH_BITS(MACH_MSGH_BITS_REMOTE(inHead->msgh_bits), 0u);
    outHead->msgh_remote_port = inHead->msgh_remote_port;
    outHead->msgh_size        = static_cast<mach_msg_size_t>(sizeof(mig_reply_error_t));
    outHead->msgh_local_port  = MACH_PORT_NULL;
    outHead->msgh_id          = inHead->msgh_id + 100;
    outHead->msgh_reserved    = 0u;

    auto* errReply = reinterpret_cast<mig_reply_error_t*>(outHead);
    errReply->NDR  = NDR_record;

    // We register EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES (routine 2407) exclusively.
    if (inHead->msgh_id != 2407 || (inHead->msgh_bits & MACH_MSGH_BITS_COMPLEX) == 0u) {
        errReply->RetCode = MIG_BAD_ID;
        return FALSE;
    }

    const auto* inBytes = reinterpret_cast<const uint8_t*>(inHead);
    const size_t inSize = static_cast<size_t>(inHead->msgh_size);
    size_t off = sizeof(mach_msg_header_t);

    if (inSize < off + sizeof(mach_msg_body_t) + 2u * sizeof(mach_msg_port_descriptor_t) +
                     sizeof(NDR_record_t) + sizeof(exception_type_t) + sizeof(mach_msg_type_number_t)) {
        errReply->RetCode = MIG_BAD_ARGUMENTS;
        return TRUE;
    }

    mach_msg_body_t body{};
    std::memcpy(&body, inBytes + off, sizeof(body));
    off += sizeof(body);
    if (body.msgh_descriptor_count != 2u) {
        errReply->RetCode = MIG_BAD_ARGUMENTS;
        return TRUE;
    }

    mach_msg_port_descriptor_t threadDesc{}, taskDesc{};
    std::memcpy(&threadDesc, inBytes + off, sizeof(threadDesc));
    off += sizeof(threadDesc);
    std::memcpy(&taskDesc, inBytes + off, sizeof(taskDesc));
    off += sizeof(taskDesc);

    off += sizeof(NDR_record_t);
    exception_type_t       exception = 0;
    mach_msg_type_number_t codeCnt   = 0u;
    std::memcpy(&exception, inBytes + off, sizeof(exception));
    off += sizeof(exception);
    std::memcpy(&codeCnt, inBytes + off, sizeof(codeCnt));
    off += sizeof(codeCnt);

    if (codeCnt > 2u || inSize < off + static_cast<size_t>(codeCnt) * sizeof(int64_t) +
                                     sizeof(int) + sizeof(mach_msg_type_number_t)) {
        errReply->RetCode = MIG_BAD_ARGUMENTS;
        return TRUE;
    }

    int64_t code[2]{0, 0};
    for (mach_msg_type_number_t i = 0u; i < codeCnt; ++i) {
        std::memcpy(&code[i], inBytes + off, sizeof(int64_t));
        off += sizeof(int64_t);
    }

    int                    flavor      = 0;
    mach_msg_type_number_t oldStateCnt = 0u;
    std::memcpy(&flavor, inBytes + off, sizeof(flavor));
    off += sizeof(flavor);
    std::memcpy(&oldStateCnt, inBytes + off, sizeof(oldStateCnt));
    off += sizeof(oldStateCnt);

    if (flavor != static_cast<int>(ARM_THREAD_STATE64) ||
        oldStateCnt < ARM_THREAD_STATE64_COUNT ||
        inSize < off + sizeof(arm_thread_state64_t)) {
        errReply->RetCode = KERN_FAILURE;
        return TRUE;
    }

    arm_thread_state64_t ts{};
    std::memcpy(&ts, inBytes + off, sizeof(ts));

    const mach_port_t threadPort = threadDesc.name;
    const mach_port_t taskPort   = taskDesc.name;
    bool              handled    = false;
    bool              wokeDrain  = false;

    if (exception == EXC_BREAKPOINT && codeCnt >= 2u && code[0] == EXC_ARM_DA_DEBUG) {
        const uintptr_t faultVa = reinterpret_cast<uintptr_t>(
            SX_STRIP_PAC(reinterpret_cast<void*>(static_cast<uintptr_t>(code[1]))));
        const uint32_t tid32 = static_cast<uint32_t>(QueryIosMachThreadId(threadPort));

        for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
            IosWatchSlot& slot = g_iosSlots[i];
            if (!slot.active.load(std::memory_order_acquire) ||
                !slot.armed.load(std::memory_order_acquire)) {
                continue;
            }
            const uintptr_t wAddr = slot.watchAddr.load(std::memory_order_relaxed);
            const size_t    wSize = slot.watchSize.load(std::memory_order_relaxed);
            const uintptr_t dwLo  = wAddr & ~static_cast<uintptr_t>(7u);
            const uintptr_t dwHi  = dwLo + 8u;
            if (faultVa < dwLo || faultVa >= dwHi) {
                continue;
            }

            // One-shot disarm across all task threads so the faulting store retires cleanly.
            const bool firstDisarm = slot.armed.exchange(false, std::memory_order_acq_rel);
            RecordIosWatchTombstone(wAddr);
            (void)ApplyIosWatchSlotAllThreads(i, false, 0u, 0u, /*onExcServerThread=*/true);
            handled = true;

            if (firstDisarm && faultVa >= wAddr && faultVa < wAddr + wSize) {
                WriteHitCallback cb = slot.callback.load(std::memory_order_acquire);
                void*            ud = slot.userData.load(std::memory_order_acquire);
                if (cb != nullptr) {
                    const WriteHit hit = BuildIosWriteHitFromState(wAddr, ts, tid32);
                    EnqueueDeferredHitAsyncSafe(hit, cb, ud);
                    wokeDrain = true;
                }
            }
        }

        if (!handled) {
            // Absorb queued multi-core simultaneous EXC_ARM_DA_DEBUG messages on a watchpoint
            // doubleword that was just disarmed by a sibling core or RemoveDataWatch/ClearAll.
            const uintptr_t faultDw = faultVa & ~static_cast<uintptr_t>(7u);
            for (size_t k = 0u; k < kIosTombstoneCap; ++k) {
                if (g_iosTombstones[k].dwAddr.load(std::memory_order_acquire) == faultDw && faultDw != 0u) {
                    DisarmMatchingIosWatchOnThread(threadPort, faultDw);
                    handled = true;
                    break;
                }
            }
        }
    }

    if (wokeDrain) {
        IosDrainSyncState& ds = GetIosDrainState();
        std::lock_guard<std::mutex> lk(ds.mu);
        ds.cv.notify_one();
    }

    if (!handled) {
        mach_port_t           fwdPort     = MACH_PORT_NULL;
        exception_behavior_t  fwdBehavior = EXCEPTION_DEFAULT;
        thread_state_flavor_t fwdFlavor   = THREAD_STATE_NONE;
        bool                  hasSaved    = false;
        {
            std::lock_guard lock(g_iosWatchMutex);
            hasSaved = LookupIosSavedBkptPortLocked(fwdPort, fwdBehavior, fwdFlavor);
        }
        if (hasSaved) {
            const kern_return_t fkr = ForwardIosSavedException(
                fwdPort, fwdBehavior, fwdFlavor, threadPort, taskPort, exception, code, codeCnt, &ts);
            ::mach_port_deallocate(::mach_task_self(), fwdPort);
            if (fkr == KERN_SUCCESS) {
                handled = true;
            }
        }
    }

    if (!handled) {
        errReply->RetCode = KERN_FAILURE;
        return TRUE;
    }

    // Write 2507 KERN_SUCCESS reply with updated ARM_THREAD_STATE64 and release transferred send rights.
    auto*       outBytes = reinterpret_cast<uint8_t*>(outHead);
    size_t      rOff     = sizeof(mach_msg_header_t);
    const NDR_record_t ndr = NDR_record;
    const kern_return_t ok = KERN_SUCCESS;
    const int outFlavor = static_cast<int>(ARM_THREAD_STATE64);
    const mach_msg_type_number_t outCnt = ARM_THREAD_STATE64_COUNT;

    std::memcpy(outBytes + rOff, &ndr, sizeof(ndr));
    rOff += sizeof(ndr);
    std::memcpy(outBytes + rOff, &ok, sizeof(ok));
    rOff += sizeof(ok);
    std::memcpy(outBytes + rOff, &outFlavor, sizeof(outFlavor));
    rOff += sizeof(outFlavor);
    std::memcpy(outBytes + rOff, &outCnt, sizeof(outCnt));
    rOff += sizeof(outCnt);
    std::memcpy(outBytes + rOff, &ts, sizeof(ts));
    rOff += sizeof(ts);
    outHead->msgh_size = static_cast<mach_msg_size_t>(rOff);

    if (MACH_PORT_VALID(threadPort)) ::mach_port_deallocate(::mach_task_self(), threadPort);
    if (MACH_PORT_VALID(taskPort))   ::mach_port_deallocate(::mach_task_self(), taskPort);
    return TRUE;
}

struct IosExcStartCtx {
    mach_port_t     port  = MACH_PORT_NULL;
    pthread_mutex_t mu    = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t  cv    = PTHREAD_COND_INITIALIZER;
    bool            ready = false;
};

void* IosWatchExcServerMain(void* arg) noexcept {
    auto*             ctx  = static_cast<IosExcStartCtx*>(arg);
    const mach_port_t port = ctx->port;

    g_iosExcTid.store(CurrentIosThreadId(), std::memory_order_release);
    ::pthread_mutex_lock(&ctx->mu);
    ctx->ready = true;
    ::pthread_cond_signal(&ctx->cv);
    ::pthread_mutex_unlock(&ctx->mu);

    constexpr mach_msg_size_t kMaxExcMsgSize =
        static_cast<mach_msg_size_t>(256u + 1296u * sizeof(natural_t) + MAX_TRAILER_SIZE);
    for (;;) {
        const kern_return_t kr = ::mach_msg_server(IosWatchMachExcDemux, kMaxExcMsgSize, port, MACH_RCV_LARGE);
        if (kr == MACH_RCV_INVALID_NAME || kr == MACH_RCV_PORT_DIED || kr == MACH_RCV_PORT_CHANGED) {
            break;
        }
    }
    return nullptr;
}

void IosDrainWorkerLoop() noexcept {
    IosDrainSyncState& ds = GetIosDrainState();
    while (!g_iosDrainStop.load(std::memory_order_acquire)) {
        {
            std::unique_lock<std::mutex> lk(ds.mu);
            if (!g_iosDrainStop.load(std::memory_order_relaxed)) {
                ds.cv.wait_for(lk, std::chrono::milliseconds(50));
            }
        }
        DrainDeferredHitRing();
    }
    DrainDeferredHitRing();
}

void StartIosDrainWorkerLocked() noexcept {
    if (g_iosDrainRunning) return;
    IosDrainSyncState& ds = GetIosDrainState();
    g_iosDrainStop.store(false, std::memory_order_release);
    SX_TRY {
        ds.worker         = std::thread(&IosDrainWorkerLoop);
        g_iosDrainRunning = true;
    } SX_CATCH_ALL {
    }
}

void StopIosDrainWorkerLocked(std::thread& outDrainToJoin) noexcept {
    if (!g_iosDrainRunning) return;
    IosDrainSyncState& ds = GetIosDrainState();
    g_iosDrainStop.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(ds.mu);
        ds.cv.notify_all();
    }
    if (ds.worker.joinable()) {
        if (ds.worker.get_id() == std::this_thread::get_id()) {
            ds.worker.detach();
        } else {
            outDrainToJoin = std::move(ds.worker);
        }
    }
    g_iosDrainRunning = false;
}

bool EnsureIosWatchServerLocked() noexcept {
    if (g_iosExcThreadValid && MACH_PORT_VALID(g_iosExcPort)) {
        StartIosDrainWorkerLocked();
        return true;
    }

    mach_port_t serverPort = MACH_PORT_NULL;
    if (::mach_port_allocate(::mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &serverPort) != KERN_SUCCESS) {
        return false;
    }
    if (::mach_port_insert_right(::mach_task_self(), serverPort, serverPort, MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS) {
        ::mach_port_mod_refs(::mach_task_self(), serverPort, MACH_PORT_RIGHT_RECEIVE, -1);
        return false;
    }

    IosExcStartCtx startCtx{};
    startCtx.port = serverPort;
    if (::pthread_create(&g_iosExcThread, nullptr, &IosWatchExcServerMain, &startCtx) != 0) {
        ::mach_port_deallocate(::mach_task_self(), serverPort);
        ::mach_port_mod_refs(::mach_task_self(), serverPort, MACH_PORT_RIGHT_RECEIVE, -1);
        return false;
    }

    ::pthread_mutex_lock(&startCtx.mu);
    while (!startCtx.ready) {
        ::pthread_cond_wait(&startCtx.cv, &startCtx.mu);
    }
    ::pthread_mutex_unlock(&startCtx.mu);

    g_iosSavedBkptPorts       = IosSavedExcPorts{};
    g_iosSavedBkptPorts.count = EXC_TYPES_COUNT;
    const auto behavior       = static_cast<exception_behavior_t>(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES);
    const kern_return_t kr    = ::task_swap_exception_ports(::mach_task_self(),
                                                            EXC_MASK_BREAKPOINT,
                                                            serverPort,
                                                            behavior,
                                                            ARM_THREAD_STATE64,
                                                            g_iosSavedBkptPorts.masks,
                                                            &g_iosSavedBkptPorts.count,
                                                            g_iosSavedBkptPorts.ports,
                                                            g_iosSavedBkptPorts.behaviors,
                                                            g_iosSavedBkptPorts.flavors);
    if (kr != KERN_SUCCESS) {
        ::mach_port_deallocate(::mach_task_self(), serverPort);
        ::mach_port_mod_refs(::mach_task_self(), serverPort, MACH_PORT_RIGHT_RECEIVE, -1);
        (void)::pthread_join(g_iosExcThread, nullptr);
        g_iosExcTid.store(0u, std::memory_order_release);
        g_iosSavedBkptPorts = IosSavedExcPorts{};
        return false;
    }

    g_iosSavedBkptPorts.valid = true;
    g_iosExcPort              = serverPort;
    g_iosExcThreadValid       = true;

    StartIosDrainWorkerLocked();
    return true;
}

void ShutdownIosWatchServerLocked(std::thread& outDrainToJoin,
                                  pthread_t&   outExcToJoin,
                                  bool&        outHasExcJoin) noexcept {
    outHasExcJoin = false;
    StopIosDrainWorkerLocked(outDrainToJoin);
    if (g_iosExcThreadValid) {
        // Only tear down g_iosExcPort if it is still the task's active EXC_MASK_BREAKPOINT port.
        // If another handler (e.g. Titanox) chained in front of g_iosExcPort, leave g_iosExcPort
        // parked in mach_msg_server so Titanox's saved forwarding port remains valid!
        if (RestoreIosSavedBkptPortsLocked()) {
            const mach_port_t port = g_iosExcPort;
            g_iosExcPort           = MACH_PORT_NULL;
            g_iosExcThreadValid    = false;
            if (MACH_PORT_VALID(port)) {
                ::mach_port_deallocate(::mach_task_self(), port);
                ::mach_port_mod_refs(::mach_task_self(), port, MACH_PORT_RIGHT_RECEIVE, -1);
            }
            outExcToJoin  = g_iosExcThread;
            outHasExcJoin = true;
            g_iosExcTid.store(0u, std::memory_order_release);
        }
    }
}
#endif // SX_ARCH_ARM64

uint64_t InstallDataWatchPlatform(void* addr, size_t size, WriteHitCallback cb, void* ud) noexcept {
#if SX_ARCH_ARM64
    std::lock_guard lock(g_iosWatchMutex);
    const size_t maxSlots = QueryIosWatchpointSlotCount();

    size_t freeIdx = maxSlots;
    for (size_t i = 0u; i < maxSlots; ++i) {
        if (!g_iosSlots[i].active.load(std::memory_order_acquire)) {
            freeIdx = i;
            break;
        }
    }
    if (freeIdx >= maxSlots) {
        return 0u;
    }

    // Fail closed BEFORE ever arming __wvr/__wcr if the Mach EXC_ARM_DA_DEBUG server cannot start!
    if (!EnsureIosWatchServerLocked()) {
        SX_LOG_WARN(kLogTag, "Failed to initialize iOS Mach watchpoint exception server; refusing to arm __wcr");
        return 0u;
    }

    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr));
    const uint64_t  id    = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);

    IosWatchSlot& slot = g_iosSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.armed.store(true, std::memory_order_release);
    slot.active.store(true, std::memory_order_release);

    if (!ApplyIosWatchSlotAllThreads(freeIdx, true, uAddr, size, /*onExcServerThread=*/false)) {
        slot.armed.store(false, std::memory_order_release);
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
        slot.callback.store(nullptr, std::memory_order_relaxed);
        slot.userData.store(nullptr, std::memory_order_relaxed);
        return 0u;
    }

    return id;
#else
    (void)addr; (void)size; (void)cb; (void)ud;
    return 0u;
#endif
}

bool RemoveDataWatchPlatform(uint64_t watchId) noexcept {
#if SX_ARCH_ARM64
    bool removed = false;
    {
        std::lock_guard lock(g_iosWatchMutex);
        for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
            IosWatchSlot& slot = g_iosSlots[i];
            if (!slot.active.load(std::memory_order_acquire)) continue;
            if (slot.id.load(std::memory_order_relaxed) == watchId) {
                const uintptr_t wAddr    = slot.watchAddr.load(std::memory_order_relaxed);
                const bool      wasArmed = slot.armed.exchange(false, std::memory_order_acq_rel);
                RecordIosWatchTombstone(wAddr);
                slot.active.store(false, std::memory_order_release);
                slot.id.store(0u, std::memory_order_relaxed);
                slot.callback.store(nullptr, std::memory_order_relaxed);
                slot.userData.store(nullptr, std::memory_order_relaxed);
                if (wasArmed) {
                    (void)ApplyIosWatchSlotAllThreads(i, false, 0u, 0u, /*onExcServerThread=*/false);
                }
                removed = true;
            }
        }
        // Keep g_iosExcPort alive across individual RemoveDataWatch calls until Sx::Shutdown()
        // so queued multi-core EXC_ARM_DA_DEBUG messages and Titanox chaining never race!
    }
    DrainDeferredHitRing();
    return removed;
#else
    (void)watchId;
    return false;
#endif
}

void ClearAllDataWatchesPlatform() noexcept {
#if SX_ARCH_ARM64
    std::thread drainToJoin;
    {
        std::lock_guard lock(g_iosWatchMutex);
        for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
            IosWatchSlot& slot = g_iosSlots[i];
            if (slot.active.load(std::memory_order_acquire)) {
                const uintptr_t wAddr    = slot.watchAddr.load(std::memory_order_relaxed);
                const bool      wasArmed = slot.armed.exchange(false, std::memory_order_acq_rel);
                RecordIosWatchTombstone(wAddr);
                slot.active.store(false, std::memory_order_release);
                slot.id.store(0u, std::memory_order_relaxed);
                slot.callback.store(nullptr, std::memory_order_relaxed);
                slot.userData.store(nullptr, std::memory_order_relaxed);
                if (wasArmed) {
                    (void)ApplyIosWatchSlotAllThreads(i, false, 0u, 0u, /*onExcServerThread=*/false);
                }
            }
        }
        StopIosDrainWorkerLocked(drainToJoin);
    }

    if (drainToJoin.joinable()) {
        SX_TRY {
            drainToJoin.join();
        } SX_CATCH_ALL {
        }
    }
    DrainDeferredHitRing();
#endif
}

void ShutdownDataWatchPlatform() noexcept {
#if SX_ARCH_ARM64
    ClearAllDataWatchesPlatform();
    std::thread drainToJoin;
    pthread_t   excToJoin{};
    bool        hasExcJoin = false;
    {
        std::lock_guard lock(g_iosWatchMutex);
        ShutdownIosWatchServerLocked(drainToJoin, excToJoin, hasExcJoin);
    }
    if (hasExcJoin && !::pthread_equal(excToJoin, ::pthread_self())) {
        (void)::pthread_join(excToJoin, nullptr);
    }
    if (drainToJoin.joinable()) {
        SX_TRY {
            drainToJoin.join();
        } SX_CATCH_ALL {
        }
    }
    DrainDeferredHitRing();
#endif
}

size_t ActiveDataWatchCountPlatform() noexcept {
    size_t count = 0u;
    for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
        if (g_iosSlots[i].active.load(std::memory_order_acquire)) {
            ++count;
        }
    }
    return count;
}

void DrainDeferredDataWatchHitsPlatform() noexcept {
    DrainDeferredHitRing();
}

#else

uint64_t InstallDataWatchPlatform(void*, size_t, WriteHitCallback, void*) noexcept { return 0u; }
bool     RemoveDataWatchPlatform(uint64_t) noexcept { return false; }
void     ClearAllDataWatchesPlatform() noexcept {}
size_t   ActiveDataWatchCountPlatform() noexcept { return 0u; }
void     DrainDeferredDataWatchHitsPlatform() noexcept {}
void     ShutdownDataWatchPlatform() noexcept {}

#endif

void ShutdownWatchManager() noexcept {
    WatchManager::ClearAll();
    ShutdownDataWatchPlatform();
}

} // namespace

// -----------------------------------------------------------------------------
// FieldRef Metadata Accessors
// -----------------------------------------------------------------------------
std::string_view FieldRef::Name() const noexcept {
    return Sx::Field(raw_).Name();
}

size_t FieldRef::Offset() const noexcept {
    return Sx::Field(raw_).Offset();
}

uint32_t FieldRef::Flags() const noexcept {
    return Sx::Field(raw_).Flags();
}

bool FieldRef::IsStatic() const noexcept {
    return Sx::Field(raw_).IsStatic();
}

// -----------------------------------------------------------------------------
// FieldWatcher Internal State & Methods
// -----------------------------------------------------------------------------
namespace Detail {

struct FieldWatcherState {
    std::unordered_map<std::string, std::vector<FieldValueSnapshot>> snapshots;
};

} // namespace Detail

FieldWatcher::FieldWatcher(const Sx::Object& obj, bool includeInherited)
    : FieldWatcher(obj.Raw(), includeInherited) {}

FieldWatcher::FieldWatcher(Il2CppObject* obj, bool includeInherited) {
    Reset(obj, includeInherited);
}

FieldWatcher::~FieldWatcher() noexcept {
    if (usesWeakHandle_ && IsInitialized()) {
        ThreadGuard threadGuard;
        target_.Reset();
    }
    delete state_;
    state_ = nullptr;
}

FieldWatcher::FieldWatcher(FieldWatcher&& other) noexcept
    : target_(std::move(other.target_))
    , fallbackRaw_(std::exchange(other.fallbackRaw_, nullptr))
    , usesWeakHandle_(std::exchange(other.usesWeakHandle_, false))
    , includeInherited_(std::exchange(other.includeInherited_, true))
    , state_(std::exchange(other.state_, nullptr)) {}

FieldWatcher& FieldWatcher::operator=(FieldWatcher&& other) noexcept {
    if (this != &other) {
        if (usesWeakHandle_ && IsInitialized()) {
            ThreadGuard threadGuard;
            target_.Reset();
        }
        delete state_;
        target_           = std::move(other.target_);
        fallbackRaw_      = std::exchange(other.fallbackRaw_, nullptr);
        usesWeakHandle_   = std::exchange(other.usesWeakHandle_, false);
        includeInherited_ = std::exchange(other.includeInherited_, true);
        state_            = std::exchange(other.state_, nullptr);
    }
    return *this;
}

void FieldWatcher::Reset(const Sx::Object& obj, bool includeInherited) noexcept {
    Reset(obj.Raw(), includeInherited);
}

void FieldWatcher::Reset(Il2CppObject* obj, bool includeInherited) noexcept {
    ClearSnapshots();
    includeInherited_ = includeInherited;
    ThreadGuard threadGuard;
    target_.Reset();
    fallbackRaw_    = nullptr;
    usesWeakHandle_ = false;

    if (obj != nullptr) {
        const Exports& ex = GetExports();
        if (ex.il2cpp_gchandle_new_weakref != nullptr) {
            target_.Reset(obj, false);
            usesWeakHandle_ = true;
        } else {
            fallbackRaw_    = obj;
            usesWeakHandle_ = false;
        }
    }
}

Il2CppObject* FieldWatcher::TargetRaw() const noexcept {
    if (usesWeakHandle_) {
        ThreadGuard threadGuard;
        return target_.Get();
    }
    return fallbackRaw_;
}

bool FieldWatcher::IsAlive() const noexcept {
    Il2CppObject* obj = TargetRaw();
    return obj != nullptr && Platform::SafeMem::IsReadable(obj, Layout().objectHeaderSize);
}

bool FieldWatcher::HasTag(std::string_view tag) const noexcept {
    if (state_ == nullptr) {
        return false;
    }
    return state_->snapshots.find(std::string(tag)) != state_->snapshots.end();
}

void FieldWatcher::ClearSnapshots() noexcept {
    if (state_ != nullptr) {
        state_->snapshots.clear();
    }
}

bool FieldWatcher::Capture(std::string_view tag) {
    ThreadGuard   threadGuard;
    Il2CppObject* obj = TargetRaw();
    if (obj == nullptr || !Platform::SafeMem::IsReadable(obj, Layout().objectHeaderSize)) {
        return false;
    }

    std::vector<FieldValueSnapshot> fields = CaptureAllInstanceFields(obj, includeInherited_);
    if (state_ == nullptr) {
        state_ = new Detail::FieldWatcherState();
    }
    state_->snapshots.insert_or_assign(std::string(tag), std::move(fields));
    return true;
}

std::vector<FieldDiff> FieldWatcher::Diff(std::string_view tag) const {
    std::vector<FieldDiff> diffs;
    if (state_ == nullptr) {
        return diffs;
    }

    auto it = state_->snapshots.find(std::string(tag));
    if (it == state_->snapshots.end()) {
        return diffs;
    }

    ThreadGuard   threadGuard;
    Il2CppObject* obj = TargetRaw();
    if (obj == nullptr || !Platform::SafeMem::IsReadable(obj, Layout().objectHeaderSize)) {
        return diffs;
    }

    const Exports& ex = GetExports();
    for (const FieldValueSnapshot& prev : it->second) {
        if (prev.field == nullptr) continue;
        const FieldValueSnapshot cur = ReadFieldSnapshotSafe(ex, obj, prev.field);
        if (HasSnapshotChanged(prev, cur)) {
            FieldDiff d{};
            d.field          = FieldRef(prev.field);
            d.offset         = prev.offset;
            d.before         = prev.formatted;
            d.after          = cur.formatted;
            d.suggestedQuery = BuildSuggestedFieldQuery(prev.field, prev.offset);
            diffs.push_back(std::move(d));
        }
    }
    return diffs;
}

// -----------------------------------------------------------------------------
// WatchManager Public API
// -----------------------------------------------------------------------------
uint64_t WatchManager::WatchField(const Sx::Object&   obj,
                                  const Sx::Field&    field,
                                  FieldChangeCallback cb,
                                  void*               userData) {
    return WatchField(obj.Raw(), field.Raw(), cb, userData);
}

uint64_t WatchManager::WatchField(Il2CppObject*       obj,
                                  FieldInfo*          field,
                                  FieldChangeCallback cb,
                                  void*               userData) {
    if (obj == nullptr || field == nullptr || cb == nullptr) {
        return 0u;
    }

    ThreadGuard    threadGuard;
    const Exports& ex = GetExports();
    if (ex.il2cpp_field_get_flags != nullptr) {
        const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
        if ((flags & (FieldAttr::Static | FieldAttr::Literal)) != 0u) {
            return 0u;
        }
    }

    EnsureShutdownHook();

    PolledFieldWatch entry{};
    entry.id       = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);
    entry.field    = field;
    entry.callback = cb;
    entry.userData = userData;

    if (ex.il2cpp_gchandle_new_weakref != nullptr) {
        entry.target.Reset(obj, false);
        entry.usesWeakHandle = true;
    } else {
        entry.fallbackRaw    = obj;
        entry.usesWeakHandle = false;
    }

    entry.lastValue = ReadFieldSnapshotSafe(ex, obj, field);

    std::lock_guard lock(g_fieldWatchMutex);
    const uint64_t  id = entry.id;
    g_fieldWatches.push_back(std::move(entry));
    return id;
}

bool WatchManager::UnwatchField(uint64_t watchId) noexcept {
    if (watchId == 0u) {
        return false;
    }
    ThreadGuard     threadGuard;
    std::lock_guard lock(g_fieldWatchMutex);
    for (auto it = g_fieldWatches.begin(); it != g_fieldWatches.end(); ++it) {
        if (it->id == watchId) {
            g_fieldWatches.erase(it);
            return true;
        }
    }
    return false;
}

size_t WatchManager::PollAll() noexcept {
    DrainDeferredDataWatchHitsPlatform();

    struct PendingDispatch {
        FieldChangeCallback cb = nullptr;
        void*               ud = nullptr;
        FieldDiff           diff{};
    };

    ThreadGuard                  threadGuard;
    std::vector<PendingDispatch> pending;
    const Exports&               ex = GetExports();

    {
        std::lock_guard lock(g_fieldWatchMutex);
        for (size_t i = 0u; i < g_fieldWatches.size(); ) {
            PolledFieldWatch& w   = g_fieldWatches[i];
            Il2CppObject*     obj = ResolvePolledTarget(w);
            if (obj == nullptr || !Platform::SafeMem::IsReadable(obj, Layout().objectHeaderSize)) {
                g_fieldWatches.erase(g_fieldWatches.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }

            SX_TRY {
                FieldValueSnapshot cur = ReadFieldSnapshotSafe(ex, obj, w.field);
                if (HasSnapshotChanged(w.lastValue, cur)) {
                    FieldDiff d{};
                    d.field          = FieldRef(w.field);
                    d.offset         = cur.offset;
                    d.before         = w.lastValue.formatted;
                    d.after          = cur.formatted;
                    d.suggestedQuery = BuildSuggestedFieldQuery(w.field, cur.offset);

                    w.lastValue = std::move(cur);
                    pending.push_back(PendingDispatch{w.callback, w.userData, std::move(d)});
                }
            } SX_CATCH_ALL {
            }
            ++i;
        }
    }

    for (const PendingDispatch& item : pending) {
        if (item.cb != nullptr) {
            SX_TRY {
                item.cb(item.diff, item.ud);
            } SX_CATCH_ALL {
            }
        }
    }

    return pending.size();
}

uint64_t WatchManager::InstallDataWatch(void*            addr,
                                        size_t           size,
                                        WriteHitCallback cb,
                                        void*            userData) {
    if (addr == nullptr || size == 0u || cb == nullptr) {
        return 0u;
    }
    EnsureShutdownHook();
    return InstallDataWatchPlatform(addr, size, cb, userData);
}

bool WatchManager::RemoveDataWatch(uint64_t watchId) noexcept {
    if (watchId == 0u) {
        return false;
    }
    return RemoveDataWatchPlatform(watchId);
}

void WatchManager::ClearAll() noexcept {
    {
        ThreadGuard     threadGuard;
        std::lock_guard lock(g_fieldWatchMutex);
        g_fieldWatches.clear();
    }
    ClearAllDataWatchesPlatform();
}

size_t WatchManager::ActiveFieldWatchCount() noexcept {
    std::lock_guard lock(g_fieldWatchMutex);
    return g_fieldWatches.size();
}

size_t WatchManager::ActiveDataWatchCount() noexcept {
    return ActiveDataWatchCountPlatform();
}

} // namespace Sx::Watch

#else // !(defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH)

namespace Sx::Watch::Detail {
void DisabledWatchAnchor() noexcept {}
} // namespace Sx::Watch::Detail

#endif // defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH
