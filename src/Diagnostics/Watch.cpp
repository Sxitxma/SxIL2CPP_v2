#include "../../include/SxIL2CPP/Diagnostics/Watch.hpp"

#if defined(SX_ENABLE_WATCH) && SX_ENABLE_WATCH

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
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
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <signal.h>
    #include <sys/mman.h>
    #include <ucontext.h>
    #include <unistd.h>
#elif SX_PLATFORM_IOS
    #include <mach/arm/thread_status.h>
    #include <mach/mach.h>
    #include <pthread.h>
    #include <sys/sysctl.h>
#endif

namespace Sx::Watch {

namespace {

constexpr std::string_view kLogTag              = "Watch";
constexpr size_t           kMaxStringPreviewLen = 256u;
constexpr size_t           kMaxStructRawBytes   = 64u;
constexpr int              kMaxHierarchyDepth   = 32;

uint64_t NowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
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
    const std::to_chars_result res = isFloat32
                                         ? std::to_chars(buf, buf + sizeof(buf), static_cast<float>(value))
                                         : std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc{}) {
        out.append(buf, static_cast<size_t>(res.ptr - buf));
    } else {
        std::snprintf(buf, sizeof(buf), "%.6g", value);
        out.append(buf);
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

    const RuntimeLayout& layout = Layout();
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
                snap.formatted = eName ? std::string(eName) : std::string("Enum");
                snap.formatted.push_back('(');
                FormatPrimitiveBytes(snap.formatted, (bsz > 0u) ? baseKind : TypeEnum::I4, buf);
                snap.formatted.push_back(')');
                return snap;
            }

            // Blittable / small value type struct (e.g. Vector3, Quaternion, Color)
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
                                        ? (std::min)(static_cast<size_t>(valSize), kMaxStructRawBytes)
                                        : 16u;
            uint8_t buf[kMaxStructRawBytes]{};
            if (!Platform::SafeMem::ReadNoFault(fieldAddr, buf, readSize)) {
                snap.formatted = "<unreadable>";
                return snap;
            }
            snap.readable = true;
            snap.rawBytes.assign(buf, buf + readSize);

            const char* sName = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(valClass) : nullptr;
            snap.formatted = sName ? std::string(sName) : std::string("struct");
            snap.formatted.append("{ ");
            for (size_t i = 0u; i < readSize; ++i) {
                if (i > 0u) snap.formatted.push_back(' ');
                char hx[4];
                std::snprintf(hx, sizeof(hx), "%02X", static_cast<unsigned int>(buf[i]));
                snap.formatted.append(hx);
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
        if (refCls != nullptr && ex.il2cpp_class_get_name) {
            const char* cn = ex.il2cpp_class_get_name(refCls);
            if (cn && cn[0] != '\0') {
                snap.formatted.append(cn);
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
    if (klass == nullptr) {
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
        if (parent == cur) {
            break;
        }
        cur = parent;
    }
    return out;
}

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
        Sx::RegisterShutdownHook(&WatchManager::ClearAll);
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

constexpr size_t kWinMaxHwWatchSlots = 4u;

struct WinWatchSlot {
    std::atomic<bool>     active{false};
    std::atomic<uint64_t> id{0u};
    std::atomic<uintptr_t> watchAddr{0u};
    std::atomic<size_t>   watchSize{0u};
    std::atomic<DWORD>    ownerTid{0u};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>    userData{nullptr};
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

    // Clear L_i / G_i and RW_i / LEN_i bits for this slot.
    const DrReg enableMask = static_cast<DrReg>(0x3ULL << (slotIndex * 2u));
    const DrReg ctrlMask   = static_cast<DrReg>(0xFULL << (16u + slotIndex * 4u));
    ctx.Dr7 &= ~enableMask;
    ctx.Dr7 &= ~ctrlMask;

    if (enable) {
        const uint32_t lenBits = PickWinDr7LengthBits(addr, size);
        // L_i = 1 (local enable), RW_i = 0b01 (data write only), LEN_i = lenBits.
        ctx.Dr7 |= static_cast<DrReg>(1ULL << (slotIndex * 2u));
        ctx.Dr7 |= static_cast<DrReg>(0x1ULL << (16u + slotIndex * 4u));
        ctx.Dr7 |= static_cast<DrReg>(static_cast<uint64_t>(lenBits) << (18u + slotIndex * 4u));
    }

    // Clear stale status bit in Dr6 for this slot.
    ctx.Dr6 &= ~static_cast<DrReg>(1ULL << slotIndex);

    return ::SetThreadContext(hThread, &ctx) != 0;
}

bool ClearWinDebugSlot(size_t slotIndex, DWORD ownerTid) noexcept {
    const DWORD curTid = ::GetCurrentThreadId();
    if (ownerTid == 0u || ownerTid == curTid) {
        return ProgramWinDebugSlotOnHandle(::GetCurrentThread(), slotIndex, false, 0u, 0u);
    }

    HANDLE hThread = ::OpenThread(
        THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME,
        FALSE,
        ownerTid);
    if (hThread == nullptr) {
        return false;
    }

    bool ok = false;
    if (::SuspendThread(hThread) != static_cast<DWORD>(-1)) {
        ok = ProgramWinDebugSlotOnHandle(hThread, slotIndex, false, 0u, 0u);
        ::ResumeThread(hThread);
    }
    ::CloseHandle(hThread);
    return ok;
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
    const DrReg enableMask = static_cast<DrReg>(0x3ULL << (slotIndex * 2u));
    const DrReg ctrlMask   = static_cast<DrReg>(0xFULL << (16u + slotIndex * 4u));
    ctx.Dr7 &= ~enableMask;
    ctx.Dr7 &= ~ctrlMask;
    ctx.Dr6 &= ~static_cast<DrReg>(1ULL << slotIndex);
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
            continue;
        }
        const DWORD ownerTid = slot.ownerTid.load(std::memory_order_relaxed);
        if (ownerTid != 0u && ownerTid != curTid) {
            continue;
        }

        // Clear this slot's status latch so it does not spuriously re-report.
#if SX_ARCH_X64
        ep->ContextRecord->Dr6 &= ~(1ULL << i);
#else
        ep->ContextRecord->Dr6 &= ~(1u << i);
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
#elif SX_ARCH_ARM64
            hit.faultingPc   = static_cast<uintptr_t>(ep->ContextRecord->Pc);
            hit.framePointer = static_cast<uintptr_t>(ep->ContextRecord->Fp);
#endif
            hit.threadId    = static_cast<uint32_t>(curTid);
            hit.timestampNs = NowNs();

            g_winInVehCallback = true;
            try {
                cb(hit, ud);
            } catch (...) {
            }
            g_winInVehCallback = false;

            // If the callback removed this watchpoint, mirror the cleared debug
            // register bits into ContextRecord so EXCEPTION_CONTINUE_EXECUTION
            // does not re-enable the removed watchpoint.
            if (!slot.active.load(std::memory_order_acquire)) {
                ClearWinDebugSlotInContext(*ep->ContextRecord, i);
            }
        }
    }

    return handled ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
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
    const DWORD     tid   = ::GetCurrentThreadId();

    WinWatchSlot& slot = g_winSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.ownerTid.store(tid, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.active.store(true, std::memory_order_release);

    if (!ProgramWinDebugSlotOnHandle(::GetCurrentThread(), freeIdx, true, uAddr, size)) {
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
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
            const DWORD ownerTid = slot.ownerTid.load(std::memory_order_relaxed);
            (void)ClearWinDebugSlot(i, ownerTid);
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
            removed = true;
        } else {
            ++remaining;
        }
    }

    if (remaining == 0u && g_winVehHandle != nullptr) {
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
            const DWORD ownerTid = slot.ownerTid.load(std::memory_order_relaxed);
            (void)ClearWinDebugSlot(i, ownerTid);
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
        }
    }
    if (g_winVehHandle != nullptr) {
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

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID

// Non-root Linux/Android one-shot mprotect(PROT_READ) page trap with hot-page
// rate throttle. Immediately restores PROT_READ|PROT_WRITE on first write trap
// and NEVER attempts user-mode ARM64 PSTATE.SS single-stepping.
constexpr size_t   kMaxPosixPageWatches  = 16u;
constexpr uint64_t kHotPageThrottleNs    = 1000000ULL; // 1 ms hot-page rate throttle

struct PosixPageWatchSlot {
    std::atomic<bool>             active{false};
    std::atomic<bool>             armed{false};
    std::atomic<uint64_t>         id{0u};
    std::atomic<uintptr_t>        watchAddr{0u};
    std::atomic<size_t>           watchSize{0u};
    std::atomic<uintptr_t>        pageBase{0u};
    std::atomic<size_t>           pageLen{0u};
    std::atomic<uint64_t>         lastHitNs{0u};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>            userData{nullptr};
};

std::mutex         g_posixWatchMutex;
PosixPageWatchSlot g_posixSlots[kMaxPosixPageWatches]{};
struct sigaction   g_prevSigsegv{};
bool               g_sigHandlerInstalled = false;

size_t GetPosixPageSize() noexcept {
    const long ps = ::sysconf(_SC_PAGESIZE);
    return (ps > 0) ? static_cast<size_t>(ps) : 4096u;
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
    if (sig == SIGSEGV && info != nullptr) {
        const uintptr_t faultAddr = reinterpret_cast<uintptr_t>(info->si_addr);

        bool matchedAnyPage = false;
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

            // One-shot restore: immediately restore RW so the faulting write retries cleanly!
            slot.armed.store(false, std::memory_order_release);
            (void)::mprotect(reinterpret_cast<void*>(pBase), pLen, PROT_READ | PROT_WRITE);
            matchedAnyPage = true;

            const uintptr_t wAddr = slot.watchAddr.load(std::memory_order_relaxed);
            const size_t    wSize = slot.watchSize.load(std::memory_order_relaxed);
            if (faultAddr >= wAddr && faultAddr < wAddr + wSize) {
                const uint64_t now  = NowNs();
                const uint64_t prev = slot.lastHitNs.load(std::memory_order_relaxed);
                if (prev == 0u || (now >= prev && (now - prev) >= kHotPageThrottleNs)) {
                    slot.lastHitNs.store(now, std::memory_order_relaxed);
                    WriteHitCallback cb = slot.callback.load(std::memory_order_acquire);
                    void*            ud = slot.userData.load(std::memory_order_acquire);
                    if (cb != nullptr) {
                        WriteHit hit{};
                        hit.watchAddr   = wAddr;
                        ExtractPosixPcFp(uctx, hit.faultingPc, hit.framePointer);
                        hit.threadId    = static_cast<uint32_t>(Platform::CurrentThreadId());
                        hit.timestampNs = now;
                        cb(hit, ud);
                    }
                }
            }
        }

        if (matchedAnyPage) {
            return;
        }
    }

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
    const uintptr_t pBase    = uAddr & ~pageMask;
    const uintptr_t pEnd     = (uAddr + size + pageMask) & ~pageMask;
    if (pEnd <= pBase) {
        return 0u;
    }
    const size_t pLen = static_cast<size_t>(pEnd - pBase);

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

    const uint64_t      id   = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);
    PosixPageWatchSlot& slot = g_posixSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.pageBase.store(pBase, std::memory_order_relaxed);
    slot.pageLen.store(pLen, std::memory_order_relaxed);
    slot.lastHitNs.store(0u, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.armed.store(true, std::memory_order_release);
    slot.active.store(true, std::memory_order_release);

    if (::mprotect(reinterpret_cast<void*>(pBase), pLen, PROT_READ) != 0) {
        slot.armed.store(false, std::memory_order_release);
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
        return 0u;
    }

    return id;
}

bool RemoveDataWatchPlatform(uint64_t watchId) noexcept {
    std::lock_guard lock(g_posixWatchMutex);
    bool   removed   = false;
    size_t remaining = 0u;

    for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
        PosixPageWatchSlot& slot = g_posixSlots[i];
        if (!slot.active.load(std::memory_order_acquire)) {
            continue;
        }
        if (slot.id.load(std::memory_order_relaxed) == watchId) {
            if (slot.armed.exchange(false, std::memory_order_acq_rel)) {
                (void)::mprotect(reinterpret_cast<void*>(slot.pageBase.load(std::memory_order_relaxed)),
                                 slot.pageLen.load(std::memory_order_relaxed),
                                 PROT_READ | PROT_WRITE);
            }
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
            removed = true;
        } else {
            ++remaining;
        }
    }

    if (remaining == 0u && g_sigHandlerInstalled) {
        struct sigaction cur{};
        if (::sigaction(SIGSEGV, nullptr, &cur) == 0 &&
            (cur.sa_flags & SA_SIGINFO) != 0 &&
            cur.sa_sigaction == &PosixDataWatchSigHandler) {
            (void)::sigaction(SIGSEGV, &g_prevSigsegv, nullptr);
        }
        g_sigHandlerInstalled = false;
    }
    return removed;
}

void ClearAllDataWatchesPlatform() noexcept {
    std::lock_guard lock(g_posixWatchMutex);
    for (size_t i = 0u; i < kMaxPosixPageWatches; ++i) {
        PosixPageWatchSlot& slot = g_posixSlots[i];
        if (slot.active.load(std::memory_order_acquire)) {
            if (slot.armed.exchange(false, std::memory_order_acq_rel)) {
                (void)::mprotect(reinterpret_cast<void*>(slot.pageBase.load(std::memory_order_relaxed)),
                                 slot.pageLen.load(std::memory_order_relaxed),
                                 PROT_READ | PROT_WRITE);
            }
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
        }
    }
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

#elif SX_PLATFORM_IOS

// iOS ARM64 hardware watchpoint helper using arm_debug_state64_t (__wvr/__wcr).
// Attributes writers strictly via faultingPc (__pc) + framePointer (__fp / x29)
// — NEVER invokes FastStackWalk on a foreign Mach exception server thread!
constexpr size_t kIosMaxHwWatchSlots = 4u;

struct IosWatchSlot {
    std::atomic<bool>             active{false};
    std::atomic<uint64_t>         id{0u};
    std::atomic<uintptr_t>        watchAddr{0u};
    std::atomic<size_t>           watchSize{0u};
    std::atomic<mach_port_t>      ownerThread{MACH_PORT_NULL};
    std::atomic<WriteHitCallback> callback{nullptr};
    std::atomic<void*>            userData{nullptr};
};

std::mutex   g_iosWatchMutex;
IosWatchSlot g_iosSlots[kIosMaxHwWatchSlots]{};

size_t QueryIosWatchpointSlotCount() noexcept {
    int    val = 0;
    size_t len = sizeof(val);
    if (::sysctlbyname("hw.optional.watchpoint", &val, &len, nullptr, 0) == 0 && val > 0) {
        const size_t n = static_cast<size_t>(val);
        return (n < kIosMaxHwWatchSlots) ? n : kIosMaxHwWatchSlots;
    }
    return kIosMaxHwWatchSlots;
}

// Compute ARM64 WCR value for a Store (write-only) EL0 watchpoint.
uint64_t EncodeIosArm64WatchWcr(uintptr_t addr, size_t size) noexcept {
    const uint32_t offset = static_cast<uint32_t>(addr & 7u);
    const size_t   maxLen = 8u - static_cast<size_t>(offset);
    const size_t   clamped = (size == 0u) ? 1u : ((size < maxLen) ? size : maxLen);
    const uint32_t bas    = ((1u << static_cast<uint32_t>(clamped)) - 1u) << offset;

    // E=1 (bit 0), PAC=0b10 (EL0 user, bits 2:1), LSC=0b10 (Store, bits 4:3), BAS (bits 12:5)
    return 1ULL | (2ULL << 1u) | (2ULL << 3u) | (static_cast<uint64_t>(bas & 0xFFu) << 5u);
}

bool ProgramIosArm64Watchpoint(thread_t thread, size_t slotIndex, bool enable, uintptr_t addr, size_t size) noexcept {
#if SX_ARCH_ARM64
    if (slotIndex >= kIosMaxHwWatchSlots || thread == MACH_PORT_NULL) {
        return false;
    }
    arm_debug_state64_t dbg{};
    mach_msg_type_number_t count = ARM_DEBUG_STATE64_COUNT;
    if (thread_get_state(thread, ARM_DEBUG_STATE64, reinterpret_cast<thread_state_t>(&dbg), &count) != KERN_SUCCESS) {
        return false;
    }

    if (enable) {
        dbg.__wvr[slotIndex] = static_cast<uint64_t>(addr & ~static_cast<uintptr_t>(7u));
        dbg.__wcr[slotIndex] = EncodeIosArm64WatchWcr(addr, size);
    } else {
        dbg.__wvr[slotIndex] = 0u;
        dbg.__wcr[slotIndex] = 0u;
    }

    return thread_set_state(thread,
                            ARM_DEBUG_STATE64,
                            reinterpret_cast<thread_state_t>(&dbg),
                            ARM_DEBUG_STATE64_COUNT) == KERN_SUCCESS;
#else
    (void)thread;
    (void)slotIndex;
    (void)enable;
    (void)addr;
    (void)size;
    return false;
#endif
}

#if SX_ARCH_ARM64
// Helper for attributing a captured ARM64 thread state into WriteHit without
// calling FastStackWalk on a foreign Mach exception thread.
[[maybe_unused]] WriteHit BuildIosWriteHitFromState(uintptr_t                 watchAddr,
                                                    const arm_thread_state64_t& ts,
                                                    uint32_t                  threadId) noexcept {
    WriteHit hit{};
    hit.watchAddr = watchAddr;
#if defined(__DARWIN_OPAQUE_ARM_THREAD_STATE64) && __DARWIN_OPAQUE_ARM_THREAD_STATE64
    hit.faultingPc   = static_cast<uintptr_t>(SX_STRIP_PAC(arm_thread_state64_get_pc(ts)));
    hit.framePointer = static_cast<uintptr_t>(arm_thread_state64_get_fp(ts)); // x29
#else
    hit.faultingPc   = static_cast<uintptr_t>(SX_STRIP_PAC(ts.__pc));
    hit.framePointer = static_cast<uintptr_t>(ts.__fp); // x29
#endif
    hit.threadId    = threadId;
    hit.timestampNs = NowNs();
    return hit;
}
#endif

uint64_t InstallDataWatchPlatform(void* addr, size_t size, WriteHitCallback cb, void* ud) noexcept {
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

    const thread_t  selfThread = mach_thread_self();
    const uintptr_t uAddr      = reinterpret_cast<uintptr_t>(SX_STRIP_PAC(addr));
    const uint64_t  id         = g_nextWatchId.fetch_add(1u, std::memory_order_relaxed);

    IosWatchSlot& slot = g_iosSlots[freeIdx];
    slot.id.store(id, std::memory_order_relaxed);
    slot.watchAddr.store(uAddr, std::memory_order_relaxed);
    slot.watchSize.store(size, std::memory_order_relaxed);
    slot.ownerThread.store(selfThread, std::memory_order_relaxed);
    slot.callback.store(cb, std::memory_order_relaxed);
    slot.userData.store(ud, std::memory_order_relaxed);
    slot.active.store(true, std::memory_order_release);

    if (!ProgramIosArm64Watchpoint(selfThread, freeIdx, true, uAddr, size)) {
        slot.active.store(false, std::memory_order_release);
        slot.id.store(0u, std::memory_order_relaxed);
        slot.ownerThread.store(MACH_PORT_NULL, std::memory_order_relaxed);
        mach_port_deallocate(mach_task_self(), selfThread);
        return 0u;
    }

    return id;
}

bool RemoveDataWatchPlatform(uint64_t watchId) noexcept {
    std::lock_guard lock(g_iosWatchMutex);
    for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
        IosWatchSlot& slot = g_iosSlots[i];
        if (!slot.active.load(std::memory_order_acquire)) continue;
        if (slot.id.load(std::memory_order_relaxed) == watchId) {
            const mach_port_t th = slot.ownerThread.exchange(MACH_PORT_NULL, std::memory_order_acq_rel);
            if (th != MACH_PORT_NULL) {
                (void)ProgramIosArm64Watchpoint(th, i, false, 0u, 0u);
                mach_port_deallocate(mach_task_self(), th);
            }
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
            return true;
        }
    }
    return false;
}

void ClearAllDataWatchesPlatform() noexcept {
    std::lock_guard lock(g_iosWatchMutex);
    for (size_t i = 0u; i < kIosMaxHwWatchSlots; ++i) {
        IosWatchSlot& slot = g_iosSlots[i];
        if (slot.active.load(std::memory_order_acquire)) {
            const mach_port_t th = slot.ownerThread.exchange(MACH_PORT_NULL, std::memory_order_acq_rel);
            if (th != MACH_PORT_NULL) {
                (void)ProgramIosArm64Watchpoint(th, i, false, 0u, 0u);
                mach_port_deallocate(mach_task_self(), th);
            }
            slot.active.store(false, std::memory_order_release);
            slot.id.store(0u, std::memory_order_relaxed);
            slot.callback.store(nullptr, std::memory_order_relaxed);
            slot.userData.store(nullptr, std::memory_order_relaxed);
        }
    }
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

#else

uint64_t InstallDataWatchPlatform(void*, size_t, WriteHitCallback, void*) noexcept { return 0u; }
bool     RemoveDataWatchPlatform(uint64_t) noexcept { return false; }
void     ClearAllDataWatchesPlatform() noexcept {}
size_t   ActiveDataWatchCountPlatform() noexcept { return 0u; }

#endif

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
    struct PendingDispatch {
        FieldChangeCallback cb = nullptr;
        void*               ud = nullptr;
        FieldDiff           diff{};
    };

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

            try {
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
            } catch (...) {
            }
            ++i;
        }
    }

    for (const PendingDispatch& item : pending) {
        if (item.cb != nullptr) {
            try {
                item.cb(item.diff, item.ud);
            } catch (...) {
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
