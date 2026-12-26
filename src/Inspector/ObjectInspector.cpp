#include "../../include/SxIL2CPP/Inspector/ObjectInspector.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <unordered_set>
#include <vector>

namespace Sx::Inspector {

namespace {

constexpr size_t   kThreadStaticSentinel = static_cast<size_t>(-1);
constexpr size_t   kMaxReasonableOffset  = 0x01000000u;
constexpr int      kMaxInheritanceDepth  = 64;
constexpr uint32_t kMaxArraySanityLen    = 100000000u;
constexpr size_t   kMinClassReadSpan     = 32u * sizeof(void*);

bool IsPlausibleClassPtr(const void* klass) noexcept {
    if (klass == nullptr) {
        return false;
    }
    const uintptr_t addr = reinterpret_cast<uintptr_t>(klass);
    if ((addr & (alignof(void*) - 1u)) != 0u) {
        return false;
    }
    return Platform::SafeMem::IsReadable(klass, kMinClassReadSpan);
}

bool ReadCStringSafe(const char* src, char* out, size_t cap, size_t& outLen) noexcept {
    outLen = 0u;
    if (!out || cap == 0u) {
        return false;
    }
    out[0] = '\0';
    if (src == nullptr) {
        return false;
    }
    const size_t maxChars = cap - 1u;
    size_t       pos      = 0u;
    while (pos < maxChars) {
        constexpr size_t kStep = 32u;
        char             chunk[kStep]{};
        const size_t     rem   = maxChars - pos;
        const size_t      tryN  = (rem < kStep) ? rem : kStep;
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

struct DumpContext {
    const Exports&                  ex;
    const RuntimeLayout&            layout;
    const InspectOptions&           opts;
    std::unordered_set<const void*> visiting; // Active recursion stack (true cycles)
    std::unordered_set<const void*> visited;  // Previously completed nodes (shared DAG refs)
    std::string                     out;
};

struct VisitingScope {
    DumpContext& ctx;
    const void*  ptr;

    VisitingScope(DumpContext& c, const void* p) : ctx(c), ptr(p) {
        ctx.visiting.insert(ptr);
    }
    ~VisitingScope() {
        ctx.visiting.erase(ptr);
        ctx.visited.insert(ptr);
    }

    VisitingScope(const VisitingScope&)            = delete;
    VisitingScope& operator=(const VisitingScope&) = delete;
};

void AppendIndent(std::string& out, int indent) {
    if (indent > 0) {
        out.append(static_cast<size_t>(indent) * 2u, ' ');
    }
}

void AppendPtr(std::string& out, const void* ptr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%" PRIxPTR, reinterpret_cast<uintptr_t>(ptr));
    out.append(buf);
}

void AppendHexOffset(std::string& out, size_t offset) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%zX", offset);
    out.append(buf);
}

std::string GetClassFullName(const Exports& ex, Il2CppClass* klass) {
    if (!IsPlausibleClassPtr(klass)) {
        return "<null-class>";
    }
    const char* ns   = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(klass) : nullptr;
    const char* name = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(klass) : nullptr;
    std::string result;
    char        nsBuf[256]{};
    size_t      nsLen = 0u;
    if (ReadCStringSafe(ns, nsBuf, sizeof(nsBuf), nsLen) && nsLen > 0u) {
        result.append(nsBuf, nsLen);
        result.push_back('.');
    }
    char   nameBuf[256]{};
    size_t nameLen = 0u;
    if (ReadCStringSafe(name, nameBuf, sizeof(nameBuf), nameLen) && nameLen > 0u) {
        result.append(nameBuf, nameLen);
    } else {
        result.append("<unnamed>");
    }
    return result;
}

template <typename T>
bool SafeRead(const void* addr, T& out) noexcept {
    return Platform::SafeMem::ReadNoFault(addr, out);
}

size_t EstimateFieldStorageSize(const Exports& ex, const Il2CppType* type) noexcept {
    if (type == nullptr || !ex.il2cpp_type_get_type) {
        return 1u;
    }
    if (ex.il2cpp_type_is_byref && ex.il2cpp_type_is_byref(type)) {
        return sizeof(void*);
    }

    const auto te = static_cast<TypeEnum>(ex.il2cpp_type_get_type(type) & 0xFF);
    switch (te) {
        case TypeEnum::Boolean:
        case TypeEnum::I1:
        case TypeEnum::U1:
            return 1u;
        case TypeEnum::Char:
        case TypeEnum::I2:
        case TypeEnum::U2:
            return 2u;
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::R4:
            return 4u;
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R8:
            return 8u;
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
        case TypeEnum::String:
        case TypeEnum::Class:
        case TypeEnum::Object:
        case TypeEnum::Array:
        case TypeEnum::SzArray:
            return sizeof(void*);
        case TypeEnum::ValueType:
        case TypeEnum::GenericInst: {
            if (ex.il2cpp_class_from_type && ex.il2cpp_class_is_valuetype) {
                Il2CppClass* klass = ex.il2cpp_class_from_type(type);
                if (klass != nullptr && ex.il2cpp_class_is_valuetype(klass)) {
                    if (ex.il2cpp_class_value_size) {
                        uint32_t align = 0u;
                        const int32_t vsz = ex.il2cpp_class_value_size(klass, &align);
                        if (vsz > 0) {
                            return static_cast<size_t>(vsz);
                        }
                    }
                    return 1u;
                }
            }
            return sizeof(void*);
        }
        default:
            return 1u;
    }
}

void AppendEscapedUtf16(std::string& out, const Il2CppChar* chars, size_t totalLen, size_t availLen, size_t maxLen) {
    out.push_back('"');
    const size_t limit = (std::min)(availLen, maxLen);
    for (size_t i = 0; i < limit; ++i) {
        const uint32_t unit = static_cast<uint32_t>(chars[i]);

        // Decode UTF-16 surrogate pairs into valid 4-byte UTF-8 (never CESU-8).
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            if ((i + 1u) < availLen) {
                const uint32_t low = static_cast<uint32_t>(chars[i + 1u]);
                if (low >= 0xDC00u && low <= 0xDFFFu) {
                    const uint32_t cp = 0x10000u + (((unit - 0xD800u) << 10u) | (low - 0xDC00u));
                    out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    ++i;
                    continue;
                }
            }
            char buf[12];
            std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
            out.append(buf);
            continue;
        }
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            char buf[12];
            std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
            out.append(buf);
            continue;
        }

        switch (unit) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (unit < 0x20u || unit == 0x7Fu) {
                    char buf[12];
                    std::snprintf(buf, sizeof(buf), "\\u%04X", unit);
                    out.append(buf);
                } else if (unit < 0x80u) {
                    out.push_back(static_cast<char>(unit));
                } else if (unit < 0x800u) {
                    out.push_back(static_cast<char>(0xC0u | (unit >> 6u)));
                    out.push_back(static_cast<char>(0x80u | (unit & 0x3Fu)));
                } else {
                    out.push_back(static_cast<char>(0xE0u | (unit >> 12u)));
                    out.push_back(static_cast<char>(0x80u | ((unit >> 6u) & 0x3Fu)));
                    out.push_back(static_cast<char>(0x80u | (unit & 0x3Fu)));
                }
                break;
        }
    }
    if (totalLen > maxLen) {
        out.append("...");
    }
    out.push_back('"');
}

void FormatStringObject(DumpContext& ctx, Il2CppString* str) {
    if (str == nullptr) {
        ctx.out.append("null");
        return;
    }
    if (!ctx.ex.il2cpp_string_length || !ctx.ex.il2cpp_string_chars) {
        ctx.out.append("<string @ ");
        AppendPtr(ctx.out, str);
        ctx.out.push_back('>');
        return;
    }
    if (!Platform::SafeMem::IsReadable(str, ctx.layout.objectHeaderSize + sizeof(int32_t))) {
        ctx.out.append("<unreadable-string>");
        return;
    }

    const int32_t len = ctx.ex.il2cpp_string_length(str);
    if (len < 0 || len > 10000000) {
        ctx.out.append("<invalid-string>");
        return;
    }
    if (len == 0) {
        ctx.out.append("\"\"");
        return;
    }

    const Il2CppChar* chars = ctx.ex.il2cpp_string_chars(str);
    if (chars == nullptr) {
        ctx.out.append("<invalid-string>");
        return;
    }

    // Copy the bounded UTF-16 slice via ReadNoFault so concurrent game-thread
    // mutations or unmapped pages cannot fault during ImGui inspection.
    // Fast-path <= 257 UTF-16 units on the stack (zero heap allocation for default maxStringLength=256).
    constexpr size_t kStackCharCap = 257u;
    const size_t     totalLen      = static_cast<size_t>(len);
    const size_t     charsToCopy   = (ctx.opts.maxStringLength < totalLen)
                                         ? (ctx.opts.maxStringLength + 1u)
                                         : totalLen;

    Il2CppChar              stackChars[kStackCharCap]{};
    std::vector<Il2CppChar> heapChars;
    Il2CppChar*             dstChars = stackChars;
    if (charsToCopy > kStackCharCap) {
        heapChars.resize(charsToCopy);
        dstChars = heapChars.data();
    }
    if (!Platform::SafeMem::ReadNoFault(chars, dstChars, charsToCopy * sizeof(Il2CppChar))) {
        ctx.out.append("<unreadable-string>");
        return;
    }

    AppendEscapedUtf16(ctx.out, dstChars, totalLen, charsToCopy, ctx.opts.maxStringLength);
}

void FormatPrimitive(std::string& out, TypeEnum typeEnum, const void* addr) {
    char buf[64];
    switch (typeEnum) {
        case TypeEnum::Boolean: {
            uint8_t b = 0u;
            if (!SafeRead(addr, b)) { out.append("<unreadable>"); return; }
            out.append(b != 0u ? "true" : "false");
            return;
        }
        case TypeEnum::Char: {
            uint16_t ch = 0u;
            if (!SafeRead(addr, ch)) { out.append("<unreadable>"); return; }
            if (ch >= 0x20u && ch < 0x7Fu) {
                std::snprintf(buf, sizeof(buf), "'%c' (0x%04X)", static_cast<char>(ch), ch);
            } else {
                std::snprintf(buf, sizeof(buf), "'\\u%04X'", ch);
            }
            out.append(buf);
            return;
        }
        case TypeEnum::I1: {
            int8_t v = 0;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRId8, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U1: {
            uint8_t v = 0u;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRIu8, v);
            out.append(buf);
            return;
        }
        case TypeEnum::I2: {
            int16_t v = 0;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRId16, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U2: {
            uint16_t v = 0u;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRIu16, v);
            out.append(buf);
            return;
        }
        case TypeEnum::I4: {
            int32_t v = 0;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRId32, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U4: {
            uint32_t v = 0u;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRIu32, v);
            out.append(buf);
            return;
        }
        case TypeEnum::I8: {
            int64_t v = 0;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRId64, v);
            out.append(buf);
            return;
        }
        case TypeEnum::U8: {
            uint64_t v = 0u;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%" PRIu64, v);
            out.append(buf);
            return;
        }
        case TypeEnum::R4: {
            float v = 0.0f;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%.6g", static_cast<double>(v));
            out.append(buf);
            return;
        }
        case TypeEnum::R8: {
            double v = 0.0;
            if (!SafeRead(addr, v)) { out.append("<unreadable>"); return; }
            std::snprintf(buf, sizeof(buf), "%.12g", v);
            out.append(buf);
            return;
        }
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr: {
            const void* p = nullptr;
            if (!SafeRead(addr, p)) { out.append("<unreadable>"); return; }
            AppendPtr(out, p);
            return;
        }
        default:
            out.append("<unsupported>");
            return;
    }
}

void DumpObjectInternal(DumpContext& ctx, Il2CppObject* obj, int depth, int indent);
void DumpValue(DumpContext& ctx, const Il2CppType* type, const void* addr, int depth, int indent);

void DumpStructFields(DumpContext& ctx, Il2CppClass* structClass, const uint8_t* structBase, int depth, int indent) {
    ctx.out.append(GetClassFullName(ctx.ex, structClass));
    if (depth >= ctx.opts.maxDepth) {
        ctx.out.append(" { ... }");
        return;
    }
    if (!Platform::SafeMem::IsReadable(structBase, 1u)) {
        ctx.out.append(" <unreadable>");
        return;
    }

    ctx.out.append(" {\n");
    void* iter = nullptr;
    while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(structClass, &iter)) {
        const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
        if ((flags & FieldAttr::Static) != 0u || (flags & FieldAttr::Literal) != 0u) {
            continue;
        }

        const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
        const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
        const size_t      rawOff = ctx.ex.il2cpp_field_get_offset(field);

        // IL2CPP reports struct field offsets including objectHeaderSize (boxed layout).
        const size_t relOff = rawOff >= ctx.layout.objectHeaderSize
                                  ? (rawOff - ctx.layout.objectHeaderSize)
                                  : rawOff;

        AppendIndent(ctx.out, indent + 1);
        ctx.out.append(fName ? fName : "<unnamed>");
        if (ctx.opts.includeFieldOffsets) {
            ctx.out.append(" (+");
            AppendHexOffset(ctx.out, relOff);
            ctx.out.push_back(')');
        }
        ctx.out.append(" = ");
        if (relOff > kMaxReasonableOffset) {
            ctx.out.append("<invalid-offset>");
        } else if (fType != nullptr) {
            DumpValue(ctx, fType, structBase + relOff, depth + 1, indent + 1);
        } else {
            ctx.out.append("<unknown-type>");
        }
        ctx.out.push_back('\n');
    }
    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

void DumpArrayObject(DumpContext& ctx, Il2CppArray* arr, int depth, int indent) {
    if (arr == nullptr) {
        ctx.out.append("null");
        return;
    }
    if (!Platform::SafeMem::IsReadable(arr, ctx.layout.arrayHeaderSize)) {
        ctx.out.append("<unreadable-array @ ");
        AppendPtr(ctx.out, arr);
        ctx.out.push_back('>');
        return;
    }

    Il2CppClass* arrClass = ctx.ex.il2cpp_object_get_class(reinterpret_cast<Il2CppObject*>(arr));
    if (!IsPlausibleClassPtr(arrClass)) {
        ctx.out.append("<invalid-array @ ");
        AppendPtr(ctx.out, arr);
        ctx.out.push_back('>');
        return;
    }

    const uint32_t len = ctx.ex.il2cpp_array_length ? ctx.ex.il2cpp_array_length(arr) : 0u;

    ctx.out.append(GetClassFullName(ctx.ex, arrClass));
    char lenBuf[32];
    std::snprintf(lenBuf, sizeof(lenBuf), "[%u]", len);
    ctx.out.append(lenBuf);
    if (ctx.opts.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, arr);
    }

    if (depth >= ctx.opts.maxDepth || len == 0u || len > kMaxArraySanityLen || !ctx.ex.il2cpp_class_get_element_class) {
        return;
    }

    if (ctx.visiting.find(arr) != ctx.visiting.end()) {
        ctx.out.append(" <cycle>");
        return;
    }
    if (ctx.visited.find(arr) != ctx.visited.end()) {
        ctx.out.append(" <ref ");
        AppendPtr(ctx.out, arr);
        ctx.out.push_back('>');
        return;
    }
    VisitingScope visitGuard(ctx, arr);

    Il2CppClass* elemClass = ctx.ex.il2cpp_class_get_element_class(arrClass);
    if (!IsPlausibleClassPtr(elemClass)) {
        return;
    }

    int elemSize = 0;
    if (ctx.ex.il2cpp_array_element_size) {
        elemSize = ctx.ex.il2cpp_array_element_size(arrClass);
    } else if (ctx.ex.il2cpp_class_array_element_size) {
        elemSize = ctx.ex.il2cpp_class_array_element_size(elemClass);
    }
    if (elemSize <= 0) {
        return;
    }

    const Il2CppType* elemType = ctx.ex.il2cpp_class_get_type(elemClass);
    const auto*       dataBase = reinterpret_cast<const uint8_t*>(arr) + ctx.layout.arrayHeaderSize;
    const size_t      toShow   = (std::min)(static_cast<size_t>(len), ctx.opts.maxArrayElements);

    ctx.out.append(" {\n");
    for (size_t i = 0; i < toShow; ++i) {
        AppendIndent(ctx.out, indent + 1);
        char idxBuf[24];
        std::snprintf(idxBuf, sizeof(idxBuf), "[%zu] = ", i);
        ctx.out.append(idxBuf);
        if (elemType != nullptr) {
            DumpValue(ctx, elemType, dataBase + i * static_cast<size_t>(elemSize), depth + 1, indent + 1);
        } else {
            ctx.out.append("<unknown>");
        }
        ctx.out.push_back('\n');
    }
    if (static_cast<size_t>(len) > toShow) {
        AppendIndent(ctx.out, indent + 1);
        char remBuf[48];
        std::snprintf(remBuf, sizeof(remBuf), "... (%zu more elements)\n", static_cast<size_t>(len) - toShow);
        ctx.out.append(remBuf);
    }
    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

void DumpValue(DumpContext& ctx, const Il2CppType* type, const void* addr, int depth, int indent) {
    if (type == nullptr || addr == nullptr) {
        ctx.out.append("<null>");
        return;
    }

    if (ctx.ex.il2cpp_type_is_byref && ctx.ex.il2cpp_type_is_byref(type)) {
        const void* refTarget = nullptr;
        if (!SafeRead(addr, refTarget)) {
            ctx.out.append("<unreadable>");
            return;
        }
        ctx.out.append("ref ");
        AppendPtr(ctx.out, refTarget);
        return;
    }

    const auto typeEnum = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(type) & 0xFF);
    switch (typeEnum) {
        case TypeEnum::Boolean:
        case TypeEnum::Char:
        case TypeEnum::I1:
        case TypeEnum::U1:
        case TypeEnum::I2:
        case TypeEnum::U2:
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R4:
        case TypeEnum::R8:
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            FormatPrimitive(ctx.out, typeEnum, addr);
            return;

        case TypeEnum::String: {
            Il2CppString* str = nullptr;
            if (!SafeRead(addr, str)) {
                ctx.out.append("<unreadable>");
                return;
            }
            FormatStringObject(ctx, str);
            return;
        }

        case TypeEnum::SzArray:
        case TypeEnum::Array: {
            Il2CppArray* arr = nullptr;
            if (!SafeRead(addr, arr)) {
                ctx.out.append("<unreadable>");
                return;
            }
            DumpArrayObject(ctx, arr, depth, indent);
            return;
        }

        case TypeEnum::ValueType:
        case TypeEnum::GenericInst: {
            Il2CppClass* klass = ctx.ex.il2cpp_class_from_type(type);
            if (klass != nullptr && ctx.ex.il2cpp_class_is_valuetype(klass)) {
                if (ctx.ex.il2cpp_class_is_enum(klass)) {
                    ctx.out.append(GetClassFullName(ctx.ex, klass));
                    ctx.out.push_back('(');
                    TypeEnum baseEnum = TypeEnum::I4;
                    if (ctx.ex.il2cpp_class_enum_basetype) {
                        if (const Il2CppType* baseType = ctx.ex.il2cpp_class_enum_basetype(klass)) {
                            baseEnum = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(baseType) & 0xFF);
                        }
                    }
                    FormatPrimitive(ctx.out, baseEnum, addr);
                    ctx.out.push_back(')');
                    return;
                }
                DumpStructFields(ctx, klass, static_cast<const uint8_t*>(addr), depth, indent);
                return;
            }
            // Reference-type GenericInst falls through to object reference handling.
            Il2CppObject* refObj = nullptr;
            if (!SafeRead(addr, refObj)) {
                ctx.out.append("<unreadable>");
                return;
            }
            DumpObjectInternal(ctx, refObj, depth, indent);
            return;
        }

        case TypeEnum::Class:
        case TypeEnum::Object: {
            Il2CppObject* refObj = nullptr;
            if (!SafeRead(addr, refObj)) {
                ctx.out.append("<unreadable>");
                return;
            }
            DumpObjectInternal(ctx, refObj, depth, indent);
            return;
        }

        default: {
            const char* tName = ctx.ex.il2cpp_type_get_name ? ctx.ex.il2cpp_type_get_name(type) : nullptr;
            ctx.out.append("<");
            ctx.out.append(tName ? tName : "unknown");
            ctx.out.append(">");
            if (tName && ctx.ex.il2cpp_free) {
                ctx.ex.il2cpp_free(const_cast<char*>(tName));
            }
            return;
        }
    }
}

void DumpClassStaticFieldsInternal(DumpContext& ctx, Il2CppClass* klass, int depth, int indent) {
    if (!ctx.ex.il2cpp_class_get_static_field_data) {
        AppendIndent(ctx.out, indent);
        ctx.out.append("<il2cpp_class_get_static_field_data unavailable>\n");
        return;
    }

    const void*    staticData = ctx.ex.il2cpp_class_get_static_field_data(klass);
    const uint32_t dataSize   = ctx.ex.il2cpp_class_get_data_size ? ctx.ex.il2cpp_class_get_data_size(klass) : 0u;

    void* iter = nullptr;
    while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(klass, &iter)) {
        const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
        if ((flags & FieldAttr::Static) == 0u) {
            continue;
        }

        const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
        const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
        const size_t      offset = ctx.ex.il2cpp_field_get_offset(field);

        AppendIndent(ctx.out, indent);
        ctx.out.append("static ");
        ctx.out.append(fName ? fName : "<unnamed>");

        if ((flags & FieldAttr::Literal) != 0u) {
            ctx.out.append(" = <const>\n");
            continue;
        }

        // FIELD_ATTRIBUTE_HAS_FIELD_RVA (0x0100): static RVA blobs are stored in
        // metadata/data sections, NOT at offset into klass->static_fields.
        if ((flags & FieldAttr::HasFieldRVA) != 0u) {
            ctx.out.append(" = <rva>\n");
            continue;
        }

        if (offset == kThreadStaticSentinel || offset > kMaxReasonableOffset) {
            ctx.out.append(" = <thread-static>\n");
            continue;
        }

        if (ctx.opts.includeFieldOffsets) {
            ctx.out.append(" (+");
            AppendHexOffset(ctx.out, offset);
            ctx.out.push_back(')');
        }
        ctx.out.append(" = ");

        if (staticData == nullptr) {
            ctx.out.append("<uninitialized>\n");
            continue;
        }

        const size_t elemSize = EstimateFieldStorageSize(ctx.ex, fType);
        if (dataSize > 0u && (offset > static_cast<size_t>(dataSize) ||
                              elemSize > static_cast<size_t>(dataSize) - offset)) {
            ctx.out.append("<out-of-bounds>\n");
            continue;
        }

        if (fType != nullptr) {
            DumpValue(ctx, fType, static_cast<const uint8_t*>(staticData) + offset, depth + 1, indent);
        } else {
            ctx.out.append("<unknown-type>");
        }
        ctx.out.push_back('\n');
    }
}

void DumpObjectInternal(DumpContext& ctx, Il2CppObject* obj, int depth, int indent) {
    if (obj == nullptr) {
        ctx.out.append("null");
        return;
    }

    if (!Platform::SafeMem::IsReadable(obj, ctx.layout.objectHeaderSize)) {
        ctx.out.append("<unreadable-object @ ");
        AppendPtr(ctx.out, obj);
        ctx.out.push_back('>');
        return;
    }

    Il2CppClass* klass = ctx.ex.il2cpp_object_get_class(obj);
    if (!IsPlausibleClassPtr(klass)) {
        ctx.out.append("<invalid-object @ ");
        AppendPtr(ctx.out, obj);
        ctx.out.push_back('>');
        return;
    }

    // Handle strings and arrays directly if passed at top level or as System.Object.
    const Il2CppType* objType = ctx.ex.il2cpp_class_get_type(klass);
    if (objType != nullptr && Platform::SafeMem::IsReadable(objType, sizeof(void*))) {
        const auto te = static_cast<TypeEnum>(ctx.ex.il2cpp_type_get_type(objType) & 0xFF);
        if (te == TypeEnum::String) {
            FormatStringObject(ctx, reinterpret_cast<Il2CppString*>(obj));
            return;
        }
        if (te == TypeEnum::SzArray || te == TypeEnum::Array) {
            DumpArrayObject(ctx, reinterpret_cast<Il2CppArray*>(obj), depth, indent);
            return;
        }
    }

    ctx.out.append(GetClassFullName(ctx.ex, klass));
    if (ctx.opts.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, obj);
    }

    if (ctx.visiting.find(obj) != ctx.visiting.end()) {
        ctx.out.append(" <cycle>");
        return;
    }
    if (ctx.visited.find(obj) != ctx.visited.end()) {
        ctx.out.append(" <ref ");
        AppendPtr(ctx.out, obj);
        ctx.out.push_back('>');
        return;
    }

    if (depth >= ctx.opts.maxDepth) {
        ctx.out.append(" { ... }");
        return;
    }

    VisitingScope visitGuard(ctx, obj);

    // Collect class hierarchy (derived -> base) with depth cap & cycle guard.
    std::vector<Il2CppClass*> chain;
    Il2CppClass* cur = klass;
    for (int step = 0; cur != nullptr && step < kMaxInheritanceDepth; ++step) {
        chain.push_back(cur);
        if (!ctx.opts.includeInherited || !ctx.ex.il2cpp_class_get_parent) {
            break;
        }
        Il2CppClass* next = ctx.ex.il2cpp_class_get_parent(cur);
        if (next == cur || (next != nullptr && !IsPlausibleClassPtr(next))) {
            break;
        }
        cur = next;
    }

    ctx.out.append(" {\n");
    const auto* objBytes = reinterpret_cast<const uint8_t*>(obj);

    for (Il2CppClass* curClass : chain) {
        void* iter = nullptr;
        while (FieldInfo* field = ctx.ex.il2cpp_class_get_fields(curClass, &iter)) {
            const uint32_t flags = static_cast<uint32_t>(ctx.ex.il2cpp_field_get_flags(field));
            if ((flags & FieldAttr::Static) != 0u || (flags & FieldAttr::Literal) != 0u) {
                continue;
            }

            const char*       fName  = ctx.ex.il2cpp_field_get_name(field);
            const Il2CppType* fType  = ctx.ex.il2cpp_field_get_type(field);
            const size_t      offset = ctx.ex.il2cpp_field_get_offset(field);

            AppendIndent(ctx.out, indent + 1);
            ctx.out.append(fName ? fName : "<unnamed>");
            if (ctx.opts.includeFieldOffsets) {
                ctx.out.append(" (+");
                AppendHexOffset(ctx.out, offset);
                ctx.out.push_back(')');
            }
            ctx.out.append(" = ");
            if (offset > kMaxReasonableOffset) {
                ctx.out.append("<invalid-offset>");
            } else if (fType != nullptr) {
                DumpValue(ctx, fType, objBytes + offset, depth + 1, indent + 1);
            } else {
                ctx.out.append("<unknown-type>");
            }
            ctx.out.push_back('\n');
        }

        if (ctx.opts.includeStatic) {
            DumpClassStaticFieldsInternal(ctx, curClass, depth, indent + 1);
        }
    }

    AppendIndent(ctx.out, indent);
    ctx.out.push_back('}');
}

bool HasRequiredInspectorExports(const Exports& ex) noexcept {
    return ex.il2cpp_object_get_class &&
           ex.il2cpp_class_get_parent &&
           ex.il2cpp_class_get_type &&
           ex.il2cpp_class_from_type &&
           ex.il2cpp_class_is_valuetype &&
           ex.il2cpp_class_is_enum &&
           ex.il2cpp_class_get_fields &&
           ex.il2cpp_type_get_type &&
           ex.il2cpp_field_get_name &&
           ex.il2cpp_field_get_type &&
           ex.il2cpp_field_get_offset &&
           ex.il2cpp_field_get_flags;
}

} // namespace

std::string DumpObject(Il2CppObject* obj, const InspectOptions& options) {
    if (obj == nullptr) {
        return "null";
    }

    if (!IsInitialized()) {
        return "<SxIL2CPP not initialized>";
    }

    const Exports& ex = GetExports();
    if (!HasRequiredInspectorExports(ex)) {
        return "<SxIL2CPP not initialized>";
    }

    DumpContext ctx{ex, Layout(), options, {}, {}, {}};
    ctx.out.reserve(512);
    DumpObjectInternal(ctx, obj, 0, 0);
    return ctx.out;
}

std::string DumpStaticFields(Il2CppClass* klass, const InspectOptions& options) {
    if (klass == nullptr) {
        return "<null-class>";
    }

    if (!IsInitialized()) {
        return "<SxIL2CPP not initialized>";
    }

    const Exports& ex = GetExports();
    if (!HasRequiredInspectorExports(ex)) {
        return "<SxIL2CPP not initialized>";
    }

    if (!IsPlausibleClassPtr(klass)) {
        return "<unreadable-class>";
    }

    DumpContext ctx{ex, Layout(), options, {}, {}, {}};
    ctx.out.reserve(512);
    ctx.out.append("static ");
    ctx.out.append(GetClassFullName(ex, klass));
    if (options.includeAddresses) {
        ctx.out.append(" @ ");
        AppendPtr(ctx.out, klass);
    }
    ctx.out.append(" {\n");

    Il2CppClass* cur = klass;
    for (int step = 0; cur != nullptr && step < kMaxInheritanceDepth; ++step) {
        DumpClassStaticFieldsInternal(ctx, cur, 0, 1);
        if (!options.includeInherited || !ex.il2cpp_class_get_parent) {
            break;
        }
        Il2CppClass* next = ex.il2cpp_class_get_parent(cur);
        if (next == cur || (next != nullptr && !IsPlausibleClassPtr(next))) {
            break;
        }
        cur = next;
    }

    ctx.out.push_back('}');
    return ctx.out;
}

} // namespace Sx::Inspector
